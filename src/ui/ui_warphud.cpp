#include "repaint.h"
#include "RaylibUtils.h"
#include "layerstack.h"
#include "viewport_manager.h"
#include "render_utils.h"
#include "InputQueue.h"
#include "rlgl.h"
#include "imgui.h"
#include "external/glad.h"
#include <math.h>

extern bool layersDirty;

// ── Model ─────────────────────────────────────────────────────────────
// Editing hierarchy:
//   1. Corners — primary, freely draggable (arbitrary quad).
//   2. Fractions — one per edge, projective parameters along the corner
//      homography; tuned by sliding the midpoint handles along their edge
//      (or by dragging their inner connection lines). Corner drags
//      preserve them; handles reposition with the new perspective.
//   3. Center — derived from the corners + fractions as the intersection
//      of the lines joining opposite edge midpoint handles. Not draggable.
//
// Corners: 0=TL, 1=TR, 2=BR, 3=BL.
// Edge fractions: left (TL->BL), right (TR->BR), top (TL->TR),
//                 bottom (BL->BR). Midpoint handles are derived from them.

static const float kWarpFracMin = 0.01f;
static const float kWarpFracMax = 0.99f;

static Vector2 g_center  = {0,0};   // derived
static Vector2 g_left    = {0,0};   // derived from left edge fraction
static Vector2 g_right   = {0,0};
static Vector2 g_top     = {0,0};
static Vector2 g_bottom  = {0,0};

static Vector2 g_corners[4] = {{0,0},{0,0},{0,0},{0,0}};
// Midpoint fractions as parameters on the corner homography's unit grid:
// left/right run top->bottom (v), top/bottom run left->right (u).
static float   g_fracLeft = 0.5f, g_fracRight = 0.5f;
static float   g_fracTop  = 0.5f, g_fracBottom = 0.5f;
static float   g_baseH[9] = {1,0,0, 0,1,0, 0,0,1}; // unit square -> canvas
static bool    g_baseValid = false;

// Drag state: 1=L,2=R,3=T,4=B,5=TL,6=TR,7=BR,8=BL (center is derived)
static int    g_dragWhich = -1;
static Vector2 g_dragOfs  = {0,0};
static int    g_hoverWhich = -1;

static RenderTexture2D g_warpRT = {0};
static int g_warpW = 0, g_warpH = 0;
static float g_aspectRatio = 1.0f;
static bool g_warpValid = false;
static bool g_warpDirty = true;
static bool g_needReset = true;

static Shader g_warpShader = {0};
static int locSrcTex=-1, locSrcSize=-1, locGridP=-1;
static Texture2D g_whiteTex = {0};

// ── Solvers ───────────────────────────────────────────────────────────

static bool Solve8x8(float A[64], float b[8], float x[8]) {
    for (int col = 0; col < 8; col++) {
        int best = col;
        for (int row = col + 1; row < 8; row++)
            if (fabsf(A[row * 8 + col]) > fabsf(A[best * 8 + col]))
                best = row;
        if (fabsf(A[best * 8 + col]) < 1e-12f) return false;
        if (best != col) {
            for (int j = col; j < 8; j++) { float t = A[col * 8 + j]; A[col * 8 + j] = A[best * 8 + j]; A[best * 8 + j] = t; }
            float t = b[col]; b[col] = b[best]; b[best] = t;
        }
        float piv = A[col * 8 + col];
        for (int row = col + 1; row < 8; row++) {
            float f = A[row * 8 + col] / piv;
            for (int j = col; j < 8; j++) A[row * 8 + j] -= f * A[col * 8 + j];
            b[row] -= f * b[col];
        }
    }
    for (int i = 7; i >= 0; i--) {
        float sum = b[i];
        for (int j = i + 1; j < 8; j++) sum -= A[i * 8 + j] * x[j];
        x[i] = sum / A[i * 8 + i];
    }
    return true;
}

static bool SolveHomography(const Vector2 src[4], const Vector2 dst[4], float H[9]) {
    float A[64], b[8];
    for(int i=0;i<4;i++){
        float x=src[i].x,y=src[i].y,xp=dst[i].x,yp=dst[i].y;
        int r0=i*2,r1=i*2+1;
        A[r0*8+0]=x;A[r0*8+1]=y;A[r0*8+2]=1;A[r0*8+3]=0;A[r0*8+4]=0;A[r0*8+5]=0;A[r0*8+6]=-xp*x;A[r0*8+7]=-xp*y;b[r0]=xp;
        A[r1*8+0]=0;A[r1*8+1]=0;A[r1*8+2]=0;A[r1*8+3]=x;A[r1*8+4]=y;A[r1*8+5]=1;A[r1*8+6]=-yp*x;A[r1*8+7]=-yp*y;b[r1]=yp;
    }
    float x[8]; if(!Solve8x8(A,b,x))return false;
    for(int j=0;j<8;j++)H[j]=x[j]; H[8]=1; return true;
}

// ── Geometry helpers ──────────────────────────────────────────────────

static float Dot2(Vector2 a, Vector2 b) { return a.x*b.x+a.y*b.y; }
static Vector2 Sub2(Vector2 a, Vector2 b) { return {a.x-b.x,a.y-b.y}; }
static Vector2 Add2(Vector2 a, Vector2 b) { return {a.x+b.x,a.y+b.y}; }
static Vector2 Mul2(Vector2 a, float s) { return {a.x*s,a.y*s}; }

static void CornersBbox(const Vector2 c[4], float* ox,float* oy,float* bw,float* bh) {
    float mnx=c[0].x,mxx=c[0].x,mny=c[0].y,mxy=c[0].y;
    for(int i=1;i<4;i++){
        if(c[i].x<mnx)mnx=c[i].x;if(c[i].x>mxx)mxx=c[i].x;
        if(c[i].y<mny)mny=c[i].y;if(c[i].y>mxy)mxy=c[i].y;
    }
    *ox=mnx;*oy=mny;*bw=mxx-mnx;*bh=mxy-mny;
}

static void ComputeDestCorners(const Vector2 src[4], Vector2 dst[4], float aspectRatio) {
    float ox,oy,bw,bh; CornersBbox(src,&ox,&oy,&bw,&bh);
    float cx=ox+bw*0.5f, cy=oy+bh*0.5f;
    float outH=bh;
    float outW=bh*aspectRatio;
    dst[0]={cx-outW*0.5f, cy-outH*0.5f};
    dst[1]={cx+outW*0.5f, cy-outH*0.5f};
    dst[2]={cx+outW*0.5f, cy+outH*0.5f};
    dst[3]={cx-outW*0.5f, cy+outH*0.5f};
}

// ── Derived edge handles and center ──────────────────────────────────
//
// Fractions are parameters on the corner homography's unit grid:
//   u in [0,1] left->right, v in [0,1] top->bottom.
// Edge handles: left = H(0,fL), right = H(1,fR), top = H(fT,0),
// bottom = H(fB,1). So 0.5 is the projective midpoint of each edge and
// the grid matches the corner homography exactly at the defaults.

static Vector2 Lerp2(Vector2 a, Vector2 b, float t) {
    return {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t};
}

static Vector2 ApplyHomographyPoint(const float H[9], float u, float v) {
    float w = H[6]*u + H[7]*v + H[8];
    if (fabsf(w) < 1e-7f) return Vector2{0,0};
    return Vector2{
        (H[0]*u + H[1]*v + H[2]) / w,
        (H[3]*u + H[4]*v + H[5]) / w
    };
}

// edgeId: 1=left, 2=right, 3=top, 4=bottom
static Vector2 EdgePoint(const float H[9], int edgeId, float t) {
    switch (edgeId) {
        case 1: return ApplyHomographyPoint(H, 0.0f, t);
        case 2: return ApplyHomographyPoint(H, 1.0f, t);
        case 3: return ApplyHomographyPoint(H, t, 0.0f);
        default:return ApplyHomographyPoint(H, t, 1.0f);
    }
}

// Convert a dragged point into the edge's projective parameter t.
static float ParamForEdgeTarget(const float H[9], int edgeId, Vector2 target,
                                float tmin, float tmax) {
    if (!g_baseValid) {
        Vector2 a, b;
        switch (edgeId) {
            case 1: a=g_corners[0]; b=g_corners[3]; break;
            case 2: a=g_corners[1]; b=g_corners[2]; break;
            case 3: a=g_corners[0]; b=g_corners[1]; break;
            default:a=g_corners[3]; b=g_corners[2]; break;
        }
        Vector2 ab = Sub2(b, a);
        float len2 = Dot2(ab, ab);
        if (len2 < 1e-6f) return 0.5f;
        float t = Dot2(Sub2(target, a), ab) / len2;
        return fminf(fmaxf(t, tmin), tmax);
    }
    Vector2 p0 = EdgePoint(H, edgeId, 0.0f), p1 = EdgePoint(H, edgeId, 1.0f);
    Vector2 d = Sub2(p1, p0);
    float len2 = Dot2(d, d);
    if (len2 < 1e-6f) return 0.5f;
    float sTarget = Dot2(Sub2(target, p0), d) / len2;
    float lo = tmin, hi = tmax;
    for (int i = 0; i < 24; i++) {
        float mid = (lo + hi) * 0.5f;
        Vector2 p = EdgePoint(H, edgeId, mid);
        float s = Dot2(Sub2(p, p0), d) / len2;
        if (s < sTarget) lo = mid; else hi = mid;
    }
    return (lo + hi) * 0.5f;
}

static Vector2 IntersectLines(Vector2 a1, Vector2 a2, Vector2 b1, Vector2 b2, bool* ok) {
    Vector2 da = Sub2(a2, a1), db = Sub2(b2, b1);
    float det = da.x * db.y - da.y * db.x;
    if (fabsf(det) < 1e-6f) { if (ok) *ok = false; return a1; }
    float t = ((b1.x - a1.x) * db.y - (b1.y - a1.y) * db.x) / det;
    if (ok) *ok = true;
    return Add2(a1, Mul2(da, t));
}

// Rebuild edge midpoint handles from corners + fractions and derive the
// center as the intersection of the lines joining opposite handles.
static void RecomputeDerivedPoints(void) {
    Vector2 unit[4] = {{0,0},{1,0},{1,1},{0,1}};
    g_baseValid = SolveHomography(unit, g_corners, g_baseH);

    if (g_baseValid) {
        g_left   = EdgePoint(g_baseH, 1, g_fracLeft);
        g_right  = EdgePoint(g_baseH, 2, g_fracRight);
        g_top    = EdgePoint(g_baseH, 3, g_fracTop);
        g_bottom = EdgePoint(g_baseH, 4, g_fracBottom);
    } else {
        g_left   = Lerp2(g_corners[0], g_corners[3], g_fracLeft);
        g_right  = Lerp2(g_corners[1], g_corners[2], g_fracRight);
        g_top    = Lerp2(g_corners[0], g_corners[1], g_fracTop);
        g_bottom = Lerp2(g_corners[3], g_corners[2], g_fracBottom);
    }

    bool ok = false;
    g_center = IntersectLines(g_left, g_right, g_top, g_bottom, &ok);
    if (!ok) {
        // Degenerate quad: fall back to the corner average.
        g_center = Mul2(Add2(Add2(g_corners[0], g_corners[1]),
                             Add2(g_corners[2], g_corners[3])), 0.25f);
    }
    g_warpDirty = true;
}

// ── Reset ────────────────────────────────────────────────────────────

static void ResetModel() {
    int cw = LayerStack_RenderW(), ch = LayerStack_RenderH();
    if(cw<1||ch<1){cw=512;ch=512;}
    float mx=cw*0.2f,my=ch*0.2f;
    g_corners[0]={mx,my};                    // TL
    g_corners[1]={(float)cw-mx,my};          // TR
    g_corners[2]={(float)cw-mx,(float)ch-my};// BR
    g_corners[3]={mx,(float)ch-my};          // BL
    g_fracLeft = g_fracRight = g_fracTop = g_fracBottom = 0.5f;
    RecomputeDerivedPoints();
    g_warpValid=true; g_warpDirty=true;
}

// ── Warp render ───────────────────────────────────────────────────────

static void EnsureShader() {
    if(g_warpShader.id)return;
    char fs[512]; snprintf(fs,sizeof(fs),"%sshaders/warp.fs",GetApplicationDirectory());
    g_warpShader=LoadShaderWithIncludes(0,fs);
    locSrcTex=GetShaderLocation(g_warpShader,"srcTex");
    locSrcSize=GetShaderLocation(g_warpShader,"srcSize");
    locGridP=GetShaderLocation(g_warpShader,"gridP");
    if(locGridP<0)locGridP=GetShaderLocation(g_warpShader,"gridP[0]");
    if(locSrcTex>=0){int u=1;SetShaderValue(g_warpShader,locSrcTex,&u,SHADER_UNIFORM_INT);}
}

// Build the 3x3 homogeneous grid used by warp.fs:
//   rows = v (0 top, 0.5 middle, 1 bottom), cols = u (0 left, 0.5 middle, 1 right)
// Node points are corners + derived edge midpoint handles + derived center.
// Weights are the projective denominator of the corner homography at those
// nodes; with a projectively consistent grid this reproduces the homography
// exactly, while moving handles deforms the correction smoothly.
static void BuildGridUniform(float out[27]) {
    Vector2 node[3][3] = {
        { g_corners[0], g_top,       g_corners[1] }, // top: TL, T, TR
        { g_left,       g_center,    g_right      }, // mid: L,  C, R
        { g_corners[3], g_bottom,    g_corners[2] }, // bot: BL, B, BR
    };
    Vector2 unit[4] = { {0,0}, {1,0}, {1,1}, {0,1} };
    float Hn[9] = {0};
    bool haveH = SolveHomography(unit, g_corners, Hn);
    bool weightsOk = haveH;
    float lam[3][3];
    for (int j = 0; j < 3 && weightsOk; j++) {
        for (int i = 0; i < 3; i++) {
            float w = Hn[6] * (i * 0.5f) + Hn[7] * (j * 0.5f) + Hn[8];
            lam[j][i] = w;
            if (!(w > 0.0001f)) { weightsOk = false; break; }
        }
    }
    if (!weightsOk) {
        for (int j = 0; j < 3; j++)
            for (int i = 0; i < 3; i++) lam[j][i] = 1.0f;
    }
    for (int j = 0; j < 3; j++) {
        for (int i = 0; i < 3; i++) {
            int k = (j * 3 + i) * 3;
            out[k + 0] = lam[j][i] * node[j][i].x;
            out[k + 1] = lam[j][i] * node[j][i].y;
            out[k + 2] = lam[j][i];
        }
    }
}

// ── Common warp render helper ─────────────────────────────────────────
// Renders the warp into an RT at the DESTINATION bbox size.
// Returns the RT or {0} on failure. Caller owns the RT.

static RenderTexture2D RenderWarpRT() {
    RenderTexture2D empty = {0};
    if(!g_warpValid)return empty;
    int cw=LayerStack_RenderW(),ch=LayerStack_RenderH();
    if(cw<1||ch<1)return empty;
    RenderTexture2D* comp=ViewportManager_Composite();
    if(!comp||comp->id==0)return empty;

    Vector2 dst[4]; ComputeDestCorners(g_corners,dst,g_aspectRatio);
    float dstBX,dstBY,dstBW,dstBH;
    CornersBbox(dst,&dstBX,&dstBY,&dstBW,&dstBH);
    int dW=(int)(dstBW+0.5f),dH=(int)(dstBH+0.5f);
    if(dW<2)dW=2;if(dH<2)dH=2;

    float gridData[27];
    BuildGridUniform(gridData);

    EnsureShader();
    if(g_whiteTex.id==0){Image w=GenImageColor(2,2,WHITE);g_whiteTex=LoadTextureFromImage(w);UnloadImage(w);}

    RenderTexture2D rt = LoadRenderTexture(dW,dH);
    if(rt.id==0)return empty;

    BeginTextureMode(rt);
    rlSetBlendMode(RL_BLEND_CUSTOM);rlSetBlendFactors(RL_ONE,RL_ZERO,RL_FUNC_ADD);
    ClearBackground((Color){0,0,0,0});
    rlActiveTextureSlot(1);rlEnableTexture(comp->texture.id);rlActiveTextureSlot(0);
    BeginShaderMode(g_warpShader);
    float sS[2]={(float)cw,(float)ch};
    if(locSrcSize>=0)SetShaderValue(g_warpShader,locSrcSize,sS,SHADER_UNIFORM_VEC2);
    if(locGridP>=0)SetShaderValueV(g_warpShader,locGridP,gridData,SHADER_UNIFORM_VEC3,9);
    DrawTexturePro(g_whiteTex,(Rectangle){0,0,2,2},(Rectangle){0,0,(float)dW,(float)dH},{0,0},0,WHITE);
    EndShaderMode();
    rlActiveTextureSlot(1);rlDisableTexture();rlActiveTextureSlot(0);
    EndTextureMode();rlSetBlendMode(RL_BLEND_ALPHA);

    return rt;
}

static void UpdateWarpPreview() {
    if(!g_warpValid)return;
    // Recreate g_warpRT on each update (size may change with aspect ratio)
    if(g_warpRT.id)UnloadRenderTexture(g_warpRT);
    g_warpRT = RenderWarpRT();
    g_warpW = g_warpRT.id ? (int)g_warpRT.texture.width : 0;
    g_warpH = g_warpRT.id ? (int)g_warpRT.texture.height : 0;
    g_warpDirty = false;
}

// ── Manual GPU readback (avoids raylib LoadImageFromTexture issues) ──
// Creates an RGBA8 Image from a RenderTexture2D's color attachment
// using a temporary FBO + glReadPixels.

static Image ReadRTImage(RenderTexture2D rt) {
    Image img = {0};
    int w = (int)rt.texture.width, h = (int)rt.texture.height;
    if (w < 1 || h < 1) return img;
    // Cap at reasonable size to prevent OOM
    if (w > 8192) w = 8192; if (h > 8192) h = 8192;

    void* pixels = calloc(1, (size_t)w * h * 4);
    if (!pixels) return img;

    rlDrawRenderBatchActive();
    glFinish();

    GLuint fbo = 0;
    glGenFramebuffers(1, &fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                           GL_TEXTURE_2D, rt.texture.id, 0);
    glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glDeleteFramebuffers(1, &fbo);

    img.data = pixels;
    img.width = w;
    img.height = h;
    img.mipmaps = 1;
    img.format = PIXELFORMAT_UNCOMPRESSED_R8G8B8A8;
    return img;
}

static void AcceptWarp(AppState* state) {
    if(!g_warpValid)return;
    RenderTexture2D rt = RenderWarpRT();
    if(rt.id==0)return;
    Image img = ReadRTImage(rt);
    UnloadRenderTexture(rt);
    if(!img.data){printf("[WARP] Accept readback failed\n");return;}
    ImageFlipVertical(&img);
    // ViewportManager_CreateLayerFromImage takes ownership of img.data
    // (it calls UnloadImage internally). DO NOT call UnloadImage again.
    int nl=ViewportManager_CreateLayerFromImage(img);
    if(nl>=0){state->activeLayer=nl;layersDirty=true;}
    // img.data was consumed — do not unload here
    HudSetActive(state,HUD_NONE);
}

// ── Hit test ──────────────────────────────────────────────────────────

static float DistSqPointSegment(Vector2 p, Vector2 a, Vector2 b) {
    Vector2 ab = Sub2(b, a), ap = Sub2(p, a);
    float len2 = Dot2(ab, ab);
    if (len2 < 1e-6f) { Vector2 d = Sub2(p, a); return Dot2(d, d); }
    float t = fminf(fmaxf(Dot2(ap, ab) / len2, 0.0f), 1.0f);
    Vector2 d = Sub2(p, Add2(a, Mul2(ab, t)));
    return Dot2(d, d);
}

static int HitTest(Vector2 mp, const Camera2D* cam) {
    // 1) Nearest handle wins; corners come first so they win exact ties.
    // Center is derived and intentionally not hittable.
    struct { Vector2 p; int id; } h[8] = {
        {g_corners[0],5},{g_corners[1],6},{g_corners[2],7},{g_corners[3],8},
        {g_left,1},{g_right,2},{g_top,3},{g_bottom,4},
    };
    float bestD2 = 18.0f * 18.0f;
    int best = -1;
    for (int i = 0; i < 8; i++) {
        Vector2 s = GetWorldToScreen2D(h[i].p, *cam);
        float dx = mp.x - s.x, dy = mp.y - s.y;
        float d2 = dx*dx + dy*dy;
        if (d2 < bestD2) { bestD2 = d2; best = h[i].id; }
    }
    if (best >= 0) return best;

    // 2) Inner connection lines (center -> midpoint handles): clicking near
    // one picks the midpoint at its end, so dragging the line slides it.
    Vector2 cS = GetWorldToScreen2D(g_center, *cam);
    Vector2 dcs = Sub2(mp, cS);
    if (Dot2(dcs, dcs) < 10.0f * 10.0f) return -1; // keep center inert
    struct { Vector2 p; int id; } ln[4] = {
        {g_left,1},{g_right,2},{g_top,3},{g_bottom,4},
    };
    float bestLine2 = 12.0f * 12.0f;
    int bestLine = -1;
    for (int i = 0; i < 4; i++) {
        Vector2 eS = GetWorldToScreen2D(ln[i].p, *cam);
        float d2 = DistSqPointSegment(mp, cS, eS);
        if (d2 < bestLine2) { bestLine2 = d2; bestLine = ln[i].id; }
    }
    return bestLine;
}

// ── Module ────────────────────────────────────────────────────────────

static void CancelActiveStroke() {
    if (viewport.wasMouseDown) {
        InputEntry ee; memset(&ee, 0, sizeof(ee));
        ee.type = InputEntry::End;
        g_inputQueue.AddEntry(ee);
        viewport.wasMouseDown = false;
    }
}

bool WarpHudModule::HandleInput(InputState& input, const DrawRect& rect) {
    if(!ImGui::IsAnyItemActive()&&input.KeyPressed(KEY_FIVE)){
        if(g_activeHud==HUD_WARP)HudSetActive(state,HUD_NONE);
        else{
            CancelActiveStroke();
            g_needReset=true;HudSetActive(state,HUD_WARP);DisplayInfoText("Perspective Rectification");
        }
        return true;
    }
    if(g_activeHud!=HUD_WARP)return false;
    if(g_needReset){ResetModel();g_needReset=false;}

    if(input.KeyPressed(KEY_R)){ResetModel();return true;}
    if(input.KeyPressed(KEY_ENTER)){AcceptWarp(state);return true;}
    if(input.KeyPressed(KEY_ESCAPE)){HudSetActive(state,HUD_NONE);return true;}
    if(ImGui::GetIO().WantCaptureMouse||ImGui::IsAnyItemHovered()){
        input.mouseCaptured=true;g_hoverWhich=-1;return true;
    }
    // Pan/zoom pass through; viewport painting is suppressed while HUD_WARP is active.
    if(IsKeyDown(KEY_SPACE)||GetMouseWheelMove()!=0){
        return false;
    }
    if(!rect.Contains(input.MousePos())){
        g_hoverWhich=-1;input.mouseCaptured=true;return true;
    }

    Vector2 mp=input.MousePos(),cv=GetScreenToWorld2D(mp,state->camera);
    bool isDown=IsMouseButtonDown(MOUSE_BUTTON_LEFT);
    g_hoverWhich=(g_dragWhich>=0)?g_dragWhich:HitTest(mp,&state->camera);

    // --- start drag ---
    if(isDown&&g_dragWhich<0&&g_hoverWhich>=0){
        g_dragWhich=g_hoverWhich;
        Vector2*pt=nullptr;
        if(g_dragWhich==1)pt=&g_left;
        else if(g_dragWhich==2)pt=&g_right;
        else if(g_dragWhich==3)pt=&g_top;
        else if(g_dragWhich==4)pt=&g_bottom;
        else pt=&g_corners[g_dragWhich-5];
        g_dragOfs={pt->x-cv.x,pt->y-cv.y};
        input.mouseCaptured=true;return true;
    }

    // --- drag move ---
    if(isDown&&g_dragWhich>=0){
        Vector2 np={cv.x+g_dragOfs.x,cv.y+g_dragOfs.y};
        switch(g_dragWhich){
            case 1: // left edge handle — slide parameter only
                g_fracLeft = ParamForEdgeTarget(g_baseH, 1, np, kWarpFracMin, kWarpFracMax);
                RecomputeDerivedPoints(); break;
            case 2: // right edge handle
                g_fracRight = ParamForEdgeTarget(g_baseH, 2, np, kWarpFracMin, kWarpFracMax);
                RecomputeDerivedPoints(); break;
            case 3: // top edge handle
                g_fracTop = ParamForEdgeTarget(g_baseH, 3, np, kWarpFracMin, kWarpFracMax);
                RecomputeDerivedPoints(); break;
            case 4: // bottom edge handle
                g_fracBottom = ParamForEdgeTarget(g_baseH, 4, np, kWarpFracMin, kWarpFracMax);
                RecomputeDerivedPoints(); break;
            case 5: g_corners[0]=np; RecomputeDerivedPoints(); break; // TL
            case 6: g_corners[1]=np; RecomputeDerivedPoints(); break; // TR
            case 7: g_corners[2]=np; RecomputeDerivedPoints(); break; // BR
            case 8: g_corners[3]=np; RecomputeDerivedPoints(); break; // BL
        }
        input.mouseCaptured=true;return true;
    }

    g_dragWhich=-1;
    input.mouseCaptured=true;
    return true;
}

void WarpHudModule::DrawGL(const DrawRect& rect) {
    if(g_activeHud!=HUD_WARP)return;
    if(LayerStack_RenderW()<1||LayerStack_RenderH()<1)return;
    if(g_warpDirty)UpdateWarpPreview();

    Vector2 cS=GetWorldToScreen2D(g_center,state->camera);
    Vector2 lS=GetWorldToScreen2D(g_left,state->camera);
    Vector2 rS=GetWorldToScreen2D(g_right,state->camera);
    Vector2 tS=GetWorldToScreen2D(g_top,state->camera);
    Vector2 bS=GetWorldToScreen2D(g_bottom,state->camera);

    // Quad rectangle + inner connections — XOR lines, same as transform mode.
    rlDrawRenderBatchActive();
    glEnable(GL_COLOR_LOGIC_OP);
    glLogicOp(GL_XOR);
    DrawLineV(cS,lS,WHITE);
    DrawLineV(cS,rS,WHITE);
    DrawLineV(cS,tS,WHITE);
    DrawLineV(cS,bS,WHITE);
    for(int i=0;i<4;i++){
        Vector2 a=GetWorldToScreen2D(g_corners[i],state->camera);
        Vector2 b=GetWorldToScreen2D(g_corners[(i+1)%4],state->camera);
        DrawLineV(a,b,WHITE);
    }
    rlDrawRenderBatchActive();
    glDisable(GL_COLOR_LOGIC_OP);

    // Edge midpoint handles (derived; dragging slides along the edge)
    struct{Vector2 p;int id;Color c;}ax[]={
        {g_left,1,(Color){100,200,255,255}},
        {g_right,2,(Color){100,200,255,255}},
        {g_top,3,(Color){255,150,100,255}},
        {g_bottom,4,(Color){255,150,100,255}},
    };
    // Derived center marker — informational only, not draggable.
    {
        float r=fmaxf(5.0f/state->camera.zoom,4.0f);
        DrawRing(cS, r*0.55f, r, 0.0f, 360.0f, 20, (Color){255,255,100,255});
        DrawCircleLinesV(cS, r, BLACK);
    }
    for(int i=0;i<4;i++){
        Vector2 sp=GetWorldToScreen2D(ax[i].p,state->camera);
        float r=fmaxf(5.0f/state->camera.zoom,4.0f);
        Color c=(g_dragWhich==ax[i].id)?YELLOW:(g_hoverWhich==ax[i].id)?LIME:ax[i].c;
        DrawCircleV(sp,r,c);DrawCircleLinesV(sp,r,BLACK);
    }

    // Corner handles
    for(int i=0;i<4;i++){
        Vector2 sp=GetWorldToScreen2D(g_corners[i],state->camera);
        float r=fmaxf(4.0f/state->camera.zoom,3.0f);
        int id=5+i;
        Color c=(g_dragWhich==id)?YELLOW:(g_hoverWhich==id)?LIME:(Color){200,200,200,200};
        DrawCircleV(sp,r,c);DrawCircleLinesV(sp,r,BLACK);
    }
}

void WarpHudModule::DrawGUI(const DrawRect& rect) {
    if(g_activeHud!=HUD_WARP)return;
    ImGui::SetNextWindowPos(ImVec2(rect.x+rect.w-270,rect.y+10),ImGuiCond_Once);
    ImGui::SetNextWindowSize(ImVec2(250,0),ImGuiCond_Once);
    ImGui::Begin("Perspective Warp",NULL,ImGuiWindowFlags_NoCollapse|ImGuiWindowFlags_AlwaysAutoResize);
    ImGui::TextWrapped("Set the 4 corners; drag edge handles or inner lines to tune fractions.");
    ImGui::Separator();
    ImGui::Text("Output proportions"); ImGui::SameLine();
    DrawSingleSlider("##ar",&g_aspectRatio,0.25f,4.0f,"W:H %.2f");
    if(ImGui::IsItemActive())g_warpDirty=true;
    ImGui::Separator();

    if(g_warpDirty)UpdateWarpPreview();
    float av=ImGui::GetContentRegionAvail().x;
    // Square preview frame — image centered inside with true aspect ratio
    ImVec2 po=ImGui::GetCursorScreenPos();ImDrawList*dl=ImGui::GetWindowDrawList();
    dl->AddRectFilled(po,ImVec2(po.x+av,po.y+av),IM_COL32(50,50,55,255));
    if(g_warpValid&&g_warpRT.id&&g_warpW>0&&g_warpH>0){
        float imgAR=(float)g_warpW/(float)g_warpH;
        float dw=av, dh=av;
        if(imgAR>1.0f){dw=av;dh=av/imgAR;}
        else{dw=av*imgAR;dh=av;}
        float dx=(av-dw)*0.5f, dy=(av-dh)*0.5f;
        dl->AddImage((ImTextureID)(intptr_t)g_warpRT.texture.id,
            ImVec2(po.x+dx,po.y+dy),ImVec2(po.x+dx+dw,po.y+dy+dh),
            ImVec2(0,1),ImVec2(1,0));
    }else{const char*t="No preview";ImVec2 ts=ImGui::CalcTextSize(t);
        dl->AddText(ImVec2(po.x+(av-ts.x)*.5f,po.y+(av-ts.y)*.5f),IM_COL32(130,130,150,180),t);}
    ImGui::Dummy(ImVec2(av,av+4));
    if(ImGui::Button("Accept Warp",ImVec2(ImGui::GetContentRegionAvail().x,28)))AcceptWarp(state);
    ImGui::Spacing();
    if(ImGui::Button("Reset",ImVec2(ImGui::GetContentRegionAvail().x,0)))ResetModel();
    if(g_warpValid)ImGui::TextColored(ImVec4(.3f,.85f,.3f,1),"Ready  [R]eset  [Enter] Accept  [Esc] Cancel");
    else ImGui::TextColored(ImVec4(.9f,.3f,.3f,1),"Invalid shape");
    ImGui::End();
}

void WarpHudModule::OnExit(){g_dragWhich=-1;g_hoverWhich=-1;}
