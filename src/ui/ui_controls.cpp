#include "repaint.h"
#include "imgui.h"
#include "imgui_internal.h"

// ── Shared blend mode names ──────────────────────────────────────────
const char* g_blendModeNames[] = {
    "N-Gamma","N-Linear","N-OKLab","EraseA","EraseColor","Screen",
    "Color Dodge","Lighten","Darken","Burn","Multiply","Overlay","Color",
    "Luminosity","Saturation","LinDodge","LinLight","Hue"
};
extern const int g_blendModeCount = 18;

Texture2D penModeTex[PEN_MODE_COUNT];
static const char* PenIconNames[PEN_MODE_COUNT] = {
    "tct_none", "tct_pressure", "tct_vel", "tct_dir", "tct_rot", "tct_tilt",
    "tct_relang", "tct_htilt", "tct_vtilt", "tct_lenpx", "tct_acc",
    "tct_xtilt", "tct_ytilt"
};

const char* PenModeNames[PEN_MODE_COUNT] = {
    "Off", "Pressure", "Velocity", "Direction", "Rotation", "Tilt",
    "Rel Ang", "H-Tilt", "V-Tilt", "Length", "Accel",
    "X-Tilt", "Y-Tilt"
};

void DualSlider_Init(DualSlider* slider) {
    slider->DsRange = 0.25f;
    slider->ActivePick = -1;
    slider->orient = 0;
    slider->Soff = 2;
    slider->sliderrad = 2;
    slider->colorMode = -1;
    slider->gradStart = Color{200, 200, 200, 255};
    slider->gradEnd = Color{255, 255, 255, 255};
    slider->shade = Color{144, 144, 144, 255};
    slider->hlite = Color{250, 250, 250, 255};
    slider->midtone = Color{240, 240, 240, 255};
    slider->showValue = true;
    slider->noGradient = false;
    slider->label[0] = '\0';
}



void LoadPenIcons(void) {
    for (int i = 0; i < PEN_MODE_COUNT; i++) {
        char path[128];
        sprintf(path, "resources/%s.png", PenIconNames[i]);
        if (FileExists(path)) {
            Image img = LoadImage(path);
            ImageResize(&img, 29, 29);
            penModeTex[i] = LoadTextureFromImage(img);
            UnloadImage(img);
        } else {
            penModeTex[i] = Texture2D{0};
        }
    }
}

Texture2D GetPenModeIcon(int mode) {
    if (mode >= 0 && mode < PEN_MODE_COUNT)
        return penModeTex[mode];
    return Texture2D{0};
}

void UnloadPenIcons(void) {
    for (int i = 0; i < PEN_MODE_COUNT; i++) {
        if (penModeTex[i].id > 0) UnloadTexture(penModeTex[i]);
    }
}

void BParam_Init(BParam* bp, int id, const char* name, float outMin, float outMax, float outDef) {
    DualSlider_Init(&bp->slider);
    bp->defClipmaxF = (outMax > outMin) ? (outDef - outMin) / (outMax - outMin) : 1.0f;
    bp->defClipmaxF = fmaxf(0.0f, fminf(1.0f, bp->defClipmaxF));
    bp->user.clipminF = 0.0f;
    bp->user.clipmaxF = bp->defClipmaxF;
    bp->user.jitter = 0.0f;
    bp->run.clipminF = 0.0f;
    bp->run.clipmaxF = bp->defClipmaxF;
    bp->slider.showValue = false;
    bp->iconTex = Texture2D{0};
    bp->iconLoaded = false;
    bp->penMode = csNone;
    bp->outMin = outMin;
    bp->outMax = outMax;
    bp->power = 1.0f;
    bp->id = id;
    strncpy(bp->name, name, sizeof(bp->name) - 1);
    bp->tooltip[0] = '\0';
}

void BParam_SetIcon(BParam* bp, const char* filename) {
    char path[128];
    sprintf(path, "resources/%s.png", filename);
    if (FileExists(path)) {
        Image img = LoadImage(path);
        ImageResize(&img, 29, 29);
        bp->iconTex = LoadTextureFromImage(img);
        bp->iconLoaded = bp->iconTex.id > 0;
        UnloadImage(img);
    } else {
        bp->iconTex = Texture2D{0};   // <-- added
        bp->iconLoaded = false;
    }
}

float BParam_GetValue(BParam* bp) {
    float n = bp->user.clipmaxF;
    if (bp->power != 1.0f)
        n = powf(n, bp->power);
    float range = bp->outMax - bp->outMin;
    return n * range + bp->outMin;
}

void BParam_SetValue(BParam* bp, float val) {
    float range = bp->outMax - bp->outMin;
    if (range > 0.0001f) {
        float n = (val - bp->outMin) / range;
        if (bp->power != 1.0f)
            n = powf(n, 1.0f / bp->power);
        bp->user.clipmaxF = fmaxf(0.0f, fminf(1.0f, n));
    } else {
        bp->user.clipmaxF = 1.0f;
    }
}

void BParam_SnapRunState(BParam* bp) {
    bp->run.clipminF = bp->user.clipminF;
    bp->run.clipmaxF = bp->user.clipmaxF;
}

bool DrawSelector(const char* label, int* current, const char* names[], int count, int columns, float height, const Texture2D* icons) {
    if (label) ImGui::Text("%s", label);
    int prev = *current;
    if (count < 1) return false;
    if (*current < 0 || *current >= count) *current = 0;

    if (columns < 1) columns = 1;
    int rows = (count + columns - 1) / columns;
    float padTopBot  = 1.0f;
    float listH = rows * ImGui::GetFontSize();

    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(1, 1, 1, 1));
    ImGui::PushStyleColor(ImGuiCol_Header,        ImVec4(0.50f, 0.70f, 0.95f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_HeaderHovered, ImVec4(0.88f, 0.93f, 0.98f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_HeaderActive,  ImVec4(0.80f, 0.90f, 0.98f, 1.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_SelectableTextAlign, ImVec2(0.5f, 0.5f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(0, padTopBot));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 0));
    ImGui::BeginChild("##sel", ImVec2(0, listH),
        ImGuiChildFlags_Borders, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    bool mouseDown = ImGui::IsMouseDown(0);
    float itemW = ImGui::GetContentRegionAvail().x / columns;
    for (int row = 0; row < rows; row++) {
        for (int col = 0; col < columns; col++) {
            int i = row * columns + col;
            if (i >= count) break;
            if (col > 0) ImGui::SameLine(0, 0);
            ImGui::PushID(i);
            ImGui::PushItemWidth(itemW);
            if (icons && icons[i].id > 0) {
                ImGui::Image((ImTextureID)(intptr_t)icons[i].id, ImVec2(16, 16));
                ImGui::SameLine();
            }
            ImGui::Selectable(names[i], *current == i, 0, ImVec2(itemW, 0));
            if (mouseDown && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem))
                *current = i;
            ImGui::PopItemWidth();
            ImGui::PopID();
        }
    }
    ImGui::EndChild();
    ImGui::PopStyleVar(4);
    ImGui::PopStyleColor(4);
    return *current != prev;
}

void DrawRadioGroup(const char* label, int* current, const char* items[], int itemCount) {
    if (label) ImGui::Text("%s", label);

    float totalW = ImGui::GetContentRegionAvail().x;

    for (int i = 0; i < itemCount; i++) {
        ImGui::PushID(i);

        bool isSel = (*current == i);
        ImVec4 bg = isSel
            ? ImVec4(1.0f, 1.0f, 1.0f, 1.0f)
            : ImVec4(0.78f, 0.78f, 0.78f, 1.0f);

        ImGui::PushStyleColor(ImGuiCol_Button, bg);
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.9f, 0.9f, 0.9f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.85f, 0.85f, 0.85f, 1.0f));

        if (ImGui::Button(items[i], ImVec2(totalW, 0)))
            *current = i;

        ImGui::PopStyleColor(3);
        ImGui::PopID();
    }
}

void DrawSingleSlider(const char* label, float* val, float vmin, float vmax, const char* display_fmt) {
    char buf[64];
    snprintf(buf, sizeof(buf), "##%s", label ? label : "sl");
    ImGui::SetNextItemWidth(-1);
    if (label)
        ImGui::SliderFloat(buf, val, vmin, vmax, display_fmt);
    else
        ImGui::SliderFloat(buf, val, vmin, vmax, display_fmt);
}

void DrawSingleSliderInt(const char* label, int* val, int vmin, int vmax, const char* display_fmt) {
    char buf[64];
    snprintf(buf, sizeof(buf), "##%s", label ? label : "sl");
    ImGui::SetNextItemWidth(-1);
    if (label)
        ImGui::SliderInt(buf, val, vmin, vmax, display_fmt);
    else
        ImGui::SliderInt(buf, val, vmin, vmax, display_fmt);
}


