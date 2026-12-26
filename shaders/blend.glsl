// blend.glsl — shared GLSL functions for Repaint shaders
// Included via: #include blend.glsl  (at column 0)
// ── Blend mode constants (must match bmBlends enum in repaint.h) ────
#define MODE_NGAMMA     0
#define MODE_NLINEAR    1
#define MODE_NOKLAB     2
#define MODE_ERASEA     3
#define MODE_ERASECLR   4
#define MODE_SCREEN     5
#define MODE_DODGE      6
#define MODE_LIGHTEN    7
#define MODE_DARKEN     8
#define MODE_BURN       9
#define MODE_MULT       10
#define MODE_OVERLAY    11
#define MODE_COLOR      12
#define MODE_LUMINOSITY 13
#define MODE_SATURATION 14
#define MODE_LIN_DODGE  15
#define MODE_LIN_LIGHT  16
#define MODE_HUE        17

// ── Chroma key erase coefficients ─────────────────────────────────────
#define CHROMA_KEY_HUE_WIDTH      2.0   // higher = narrower hue range
#define CHROMA_KEY_LIGHTNESS_POW  2.0   // lightness mismatch falloff

// constants
// correction for simple color blend
vec3 blendWeightCorr = vec3(1.000);          // is roughly square of the next..
// and then correction for bilinear sampler.
vec3 bilinearStdWeightCorr = vec3(1.000);

// ── OKLab color space ──────────────────────────────────────────────

vec3 rgbToOklab(vec3 c) {
    vec3 lin = c * c;
    float l = 0.4122214708 * lin.r + 0.5363325363 * lin.g + 0.0514459929 * lin.b;
    float m = 0.2119034982 * lin.r + 0.6806995451 * lin.g + 0.1073969566 * lin.b;
    float s = 0.0883024619 * lin.r + 0.2817188376 * lin.g + 0.6299787005 * lin.b;
    float l_ = pow(max(l, 0.0), 1.0/3.0);
    float m_ = pow(max(m, 0.0), 1.0/3.0);
    float s_ = pow(max(s, 0.0), 1.0/3.0);
    return vec3(
    0.2104542553*l_ + 0.7936177850*m_ - 0.0040720468*s_,
    1.9779984951*l_ - 2.4285922050*m_ + 0.4505937099*s_,
    0.0259040371*l_ + 0.7827717662*m_ - 0.8086757660*s_
    );
}

vec3 oklabToRgbLinear(vec3 lab) {
    float l_ = lab.x + 0.3963377774*lab.y + 0.2158037573*lab.z;
    float m_ = lab.x - 0.1055613458*lab.y - 0.0638541728*lab.z;
    float s_ = lab.x - 0.0894841775*lab.y - 1.2914855480*lab.z;
    float l = l_*l_*l_;
    float m = m_*m_*m_;
    float s = s_*s_*s_;
    return vec3(
    +4.0767416621*l - 3.3077115913*m + 0.2309699292*s,
    -1.2684380046*l + 2.6097574011*m - 0.3413193965*s,
    -0.0041960863*l - 0.7034186147*m + 1.7076147010*s
    );
}

vec3 oklabToRgb(vec3 lab) {
    return sqrt(max(oklabToRgbLinear(lab), 0.0));
}

// ── HSL helpers ────────────────────────────────────────────────────

vec3 rgb2hsl(vec3 c) {
    float mx = max(c.r, max(c.g, c.b)), mn = min(c.r, min(c.g, c.b));
    float d = mx - mn;
    float h = 0.0, s = 0.0, l = (mx + mn) * 0.5;
    if (d > 0.001) {
        s = (l <= 0.5) ? d / (mx + mn) : d / (2.0 - mx - mn);
        if      (c.r == mx) h = (c.g - c.b) / d + (c.g < c.b ? 6.0 : 0.0);
        else if (c.g == mx) h = (c.b - c.r) / d + 2.0;
        else                h = (c.r - c.g) / d + 4.0;
        h /= 6.0;
    }
    return vec3(h, s, l);
}

float hue2rgb(float p, float q, float t) {
    if (t < 0.0) t += 1.0; if (t > 1.0) t -= 1.0;
    if (t < 1.0/6.0) return p + (q - p)*6.0*t;
    if (t < 1.0/2.0) return q;
    if (t < 2.0/3.0) return p + (q - p)*(2.0/3.0 - t)*6.0;
    return p;
}

vec3 hsl2rgb(vec3 hsl) {
    float h = hsl.x, s = hsl.y, l = hsl.z;
    if (s < 0.001) return vec3(l);
    float q = (l < 0.5) ? l*(1.0 + s) : l + s - l*s;
    float p = 2.0*l - q;
    return vec3(hue2rgb(p, q, h + 1.0/3.0), hue2rgb(p, q, h), hue2rgb(p, q, h - 1.0/3.0));
}

// Find the HSL lightness that gives the requested OKLab lightness for a
// fixed hue and HSL saturation. HSL lightness is monotonic in OKLab L, so a
// short binary search is enough. Every result stays inside the sRGB gamut.
float hslLightnessForOklabL(float h, float s, float targetL) {
    float lo = 0.0, hi = 1.0;
    for (int i = 0; i < 8; i++) {
        float mid = (lo + hi) * 0.5;
        float l = rgbToOklab(hsl2rgb(vec3(h, s, mid))).x;
        if (l < targetL) lo = mid;
        else hi = mid;
    }
    return (lo + hi) * 0.5;
}

// ── Blend mode dispatch ────────────────────────────────────────────

vec4 applyBlend(int mode, vec4 dst, vec3 srcRGB, float srcA) {
    vec3 srcPremul = srcRGB * srcA;
    vec3 outRGB;
    float outA;
    // erasers
    if (mode == MODE_ERASEA) {
        outRGB = dst.rgb;
        vec3 keyLab = rgbToOklab(srcRGB);
        //outA = clamp( dst.a*(1.0 -srcA),0,1);
        outA = mix(keyLab.x, dst.a, 1.0-srcA);
        return vec4(outRGB, outA);
    } else if (mode == MODE_ERASECLR) {
        vec3 keyLab = rgbToOklab(srcRGB);
        float kc = length(keyLab.yz);
        // Saturation-to-0..1 factor (max chroma in OKLab ≈ 0.3)
        float satFactor = clamp(kc * 4.0, 0.0, 1.0);

        // Desaturated brush → chroma-boost key.
        // If the pixel's chroma-based alpha would be lower than current alpha, apply it
        // and boost saturation. If current alpha is already lower, leave pixel unchanged.
        if (kc < 0.02) {
            float keyLum    = keyLab.x;
            vec3  pLab      = rgbToOklab(dst.rgb);
            float pc        = length(pLab.yz);         // canvas chroma
            float lumDiff   = abs(pLab.x - keyLum);
            float diff     = clamp(lumDiff * 2.0, 0.0, 1.0);

            if (diff < dst.a) {
                float targetA   = mix(diff,dst.a,1.0-srcA);
                // Apply erasure and boost saturation
                float boost = 1+abs(targetA-dst.a);
                if (pc > 0.001)
                pLab.yz *= boost;
                outRGB = oklabToRgb(pLab);
                outA = targetA;
            } else {
                outRGB = dst.rgb;
                outA   = dst.a;
            }
            return vec4(outRGB, outA);
        }

        // Colored brush → chroma key erase
        // High saturation → strict (narrow hue + tight lightness),
        // low saturation → broad (wide hue + loose lightness).
        float hueWidth = mix(0.5, 8.0, satFactor);
        float lightPow = mix(1.0, 8.0, satFactor);

        vec2 kd = keyLab.yz / kc;
        vec3 pLab = rgbToOklab(dst.rgb);
        float pc = length(pLab.yz);
        float proj = max(dot(pLab.yz, kd), 0.0);

        float hueMatch = pow(proj / max(pc, 0.001), hueWidth);
        float lightWeight = 1.0 - pow(abs(pLab.x - keyLab.x), lightPow);
        lightWeight = clamp(lightWeight, 0.0, 1.0);

        float erase = hueMatch * lightWeight * srcA;

        pLab.y -= proj * srcA * kd.x;
        pLab.z -= proj * srcA * kd.y;

        outRGB = oklabToRgb(pLab);
        outA   = dst.a * (1.0 - clamp(erase, 0.0, 1.0));
        outA   = min(outA, dst.a);
        return vec4(outRGB, outA);
    }

    // color modes
    if (dst.a <= 0.00000001) { // for color modes assume 0 alpha regions are not dark but have color.
        return vec4(clamp(srcRGB, 0.0, 1.0), clamp(srcA, 0.0, 1.0));
    }
/*
claude formulas
} else if (mode == 9) { // linear dodge (add)
    outRGB = dst.rgb + srcRGB;
    outRGB = mix(outRGB, dst.rgb, 1.0-srcA);
    outA   = srcA + dst.a*(1.0 - srcA);
} else if (mode == 10) { // linear light
    outRGB = dst.rgb + 2.0*srcRGB - 1.0;
    outRGB = mix(outRGB, dst.rgb, 1.0-srcA);
    outA   = srcA + dst.a*(1.0 - srcA);
}
*/
    if (mode == MODE_NGAMMA) {
        vec3 srcLin = srcRGB*srcRGB;
        vec3 dstLin = dst.rgb*dst.rgb;
        outRGB = sqrt(blendWeightCorr * mix(srcLin,dstLin,1-srcA));
        outA   = srcA + dst.a*(1.0 - srcA);
    } else if (mode == MODE_NLINEAR) {
        vec3 dstPremul = dst.rgb*dst.a;
        outA   = srcA + dst.a*(1.0 - srcA);
        outRGB = (outA > 0.00001)
        ? (srcPremul + dstPremul*(1.0 - srcA)) / outA
        : srcRGB;
    } else if (mode == MODE_NOKLAB) {
        vec3 srcLab = rgbToOklab(srcRGB);
        vec3 dstLab = rgbToOklab(dst.rgb);
        float wSrc  = srcA;
        float wDst  = dst.a*(1.0 - srcA);
        float wTotal = wSrc + wDst;
        vec3 blendedLab;
        if (wTotal > 0.00001) blendedLab = (srcLab*wSrc + dstLab*wDst) / wTotal;
        else blendedLab = srcLab;
        outRGB = oklabToRgb(blendedLab);
        outA   = wTotal;
    } else if (mode == MODE_SCREEN) {
        outRGB = 1.0 - (1.0 - dst.rgb)*(1.0 - srcPremul);
        outA   = 1.0 - (1.0 - dst.a)*(1.0 - srcA);
    } else if (mode == MODE_DODGE) {   // linear dodge (add)
        outRGB = dst.rgb + srcPremul;
        outA   = min(1.0, dst.a + srcA);
    } else if (mode == MODE_LIGHTEN) { // lighten
        outRGB = max(dst.rgb, srcRGB);
        outRGB = mix(outRGB, dst.rgb, 1-srcA);
        outA   = srcA + dst.a*(1.0 - srcA);
    } else if (mode == MODE_DARKEN) { // darken
        outRGB = min(dst.rgb, srcRGB);
        outRGB = mix(outRGB, dst.rgb, 1-srcA);
        outA   = srcA + dst.a*(1.0 - srcA);
    } else if (mode == MODE_LIN_DODGE) { // linear dodge with gamma (add)
        outRGB = dst.rgb * dst.rgb + srcRGB*srcRGB;
        outRGB = sqrt(mix(outRGB, dst.rgb*dst.rgb, 1.0-srcA));
        outA   = srcA + dst.a*(1.0 - srcA);
    } else if (mode == MODE_LIN_LIGHT) { // linear light
        outRGB = dst.rgb + 2.0*srcRGB - 1.0;
        outRGB = mix(outRGB, dst.rgb, 1.0-srcA);
        outA   = srcA + dst.a*(1.0 - srcA);
    } else if (mode == MODE_BURN) { // color burn
        outRGB = 1.0 - (1.0 - dst.rgb) / max(srcRGB, vec3(0.0001));
        outRGB = mix(outRGB, dst.rgb, 1.0 - srcA);
        outA   = srcA + dst.a*(1.0 - srcA);
    } else if (mode == MODE_MULT) {
        outRGB = dst.rgb * mix(vec3(1.0), srcRGB, srcA);
        outA   = dst.a;
    } else if (mode == MODE_OVERLAY) {
        vec3 ov;
        if (dst.rgb.r < 0.5) ov.r = 2.0*dst.rgb.r*srcRGB.r;
        else ov.r = 1.0 - 2.0*(1.0 - dst.rgb.r)*(1.0 - srcRGB.r);
        if (dst.rgb.g < 0.5) ov.g = 2.0*dst.rgb.g*srcRGB.g;
        else ov.g = 1.0 - 2.0*(1.0 - dst.rgb.g)*(1.0 - srcRGB.g);
        if (dst.rgb.b < 0.5) ov.b = 2.0*dst.rgb.b*srcRGB.b;
        else ov.b = 1.0 - 2.0*(1.0 - dst.rgb.b)*(1.0 - srcRGB.b);
        outRGB = dst.rgb*(1.0 - srcA) + ov*srcA;
        outA   = srcA + dst.a*(1.0 - srcA);
    } else if (mode == MODE_COLOR) {
        vec3 srcHSL = rgb2hsl(srcRGB);
        vec3 dstHSL = rgb2hsl(dst.rgb);
        vec3 col = hsl2rgb(vec3(srcHSL.x, srcHSL.y, dstHSL.z));
        outRGB = dst.rgb*(1.0 - srcA) + col*srcA;
        outA   = dst.a;
    } else if (mode == MODE_HUE) {
        // Hue only: keep destination HSL saturation and OKLab lightness
        // (luminosity), replace hue with the brush hue. Hue is interpolated
        // around the color wheel for partial coverage, so soft/overlapping
        // stamps never mix RGB into a desaturated or darker color.
        // Achromatic destinations (B&W gradients) and achromatic brush
        // colors have no hue and leave the destination unchanged.
        vec3 srcHSL = rgb2hsl(srcRGB);
        vec3 dstHSL = rgb2hsl(dst.rgb);
        if (srcHSL.y < 0.0001 || dstHSL.y < 0.0001) {
            outRGB = dst.rgb;
        } else {
            float dH = srcHSL.x - dstHSL.x;
            dH -= floor(dH + 0.5);                 // shortest hue delta
            float h = dstHSL.x + dH * clamp(srcA, 0.0, 1.0);
            h -= floor(h);
            float targetL = rgbToOklab(dst.rgb).x;
            float l = hslLightnessForOklabL(h, dstHSL.y, targetL);
            outRGB = hsl2rgb(vec3(h, dstHSL.y, l));
        }
        outA = dst.a;
    } else if (mode == MODE_LUMINOSITY) {
        vec3 srcLab = rgbToOklab(srcRGB);
        vec3 dstLab = rgbToOklab(dst.rgb);
        vec3 lum = oklabToRgb(vec3(srcLab.x, dstLab.y, dstLab.z));
        outRGB = dst.rgb*(1.0 - srcA) + lum*srcA;
        outA   = dst.a;
    } else if (mode == MODE_SATURATION) {
        vec3 srcLab = rgbToOklab(srcRGB);
        vec3 dstLab = rgbToOklab(dst.rgb);
        float cDst = sqrt(dstLab.y*dstLab.y + dstLab.z*dstLab.z);
        float cSrc = sqrt(srcLab.y*srcLab.y + srcLab.z*srcLab.z);
        vec3 sat;
        if (cDst > 0.001) {
            sat = oklabToRgb(vec3(dstLab.x, dstLab.y/cDst*cSrc, dstLab.z/cDst*cSrc));
        } else {
            sat = oklabToRgb(vec3(dstLab.x, srcLab.y, srcLab.z));
        }
        outRGB = dst.rgb*(1.0 - srcA) + sat*srcA;
        outA   = dst.a;
    } else {
        outRGB = srcPremul + dst.rgb*(1.0 - srcA);
        outA   = srcA + dst.a*(1.0 - srcA);
    }

    return vec4(outRGB, outA);
}

// ── Mode-aware bilinear fetch (gamma, oklab, or premultiplied) ──────
// px is in texelFetch pixel-space (Y=0 at bottom). Handles half-texel shift internally.
// seamless=true wraps coordinates with mod; false clamps to edge.

vec4 sampleBilinear(sampler2D tex, vec2 px, vec2 texSize, int bmidx, bool seamless) {
    vec2 fpx = px - vec2(0.5);
    vec2 ipx = floor(fpx);
    vec2 f   = fract(fpx);

    float w00 = (1.0-f.x)*(1.0-f.y);
    float w10 =     f.x  *(1.0-f.y);
    float w01 = (1.0-f.x)*    f.y;
    float w11 =     f.x  *    f.y;

    ivec2 c00, c10, c01, c11;
    if (seamless) {
        ivec2 sz = ivec2(texSize);
        c00 = ivec2(mod(ipx + vec2(0,0), vec2(sz)));
        c10 = ivec2(mod(ipx + vec2(1,0), vec2(sz)));
        c01 = ivec2(mod(ipx + vec2(0,1), vec2(sz)));
        c11 = ivec2(mod(ipx + vec2(1,1), vec2(sz)));
    } else {
        ivec2 maxC = ivec2(texSize - vec2(1.0));
        c00 = clamp(ivec2(ipx) + ivec2(0,0), ivec2(0), maxC);
        c10 = clamp(ivec2(ipx) + ivec2(1,0), ivec2(0), maxC);
        c01 = clamp(ivec2(ipx) + ivec2(0,1), ivec2(0), maxC);
        c11 = clamp(ivec2(ipx) + ivec2(1,1), ivec2(0), maxC);
    }

    vec4 tl = texelFetch(tex, c00, 0);
    vec4 tr = texelFetch(tex, c10, 0);
    vec4 bl = texelFetch(tex, c01, 0);
    vec4 br = texelFetch(tex, c11, 0);

    if (bmidx == MODE_NGAMMA) {
        vec3 tl_g = tl.rgb*tl.rgb;
        vec3 tr_g = tr.rgb*tr.rgb;
        vec3 bl_g = bl.rgb*bl.rgb;
        vec3 br_g = br.rgb*br.rgb;

        vec3 accum = tl_g*w00 + tr_g*w10 + bl_g*w01 + br_g*w11;
        float wsum = w00 + w10 + w01 + w11;

        vec3 linear_mix = tl.rgb*w00 + tr.rgb*w10 + bl.rgb*w01 + br.rgb*w11;
        vec3 gamma_mix  = sqrt(accum / wsum);
        vec3 result = gamma_mix * (dot(linear_mix, vec3(0.333)) / (dot(gamma_mix, vec3(0.333)) + 1e-6));

        float a = (tl.a*w00 + tr.a*w10 + bl.a*w01 + br.a*w11) / wsum;
        return vec4(gamma_mix, a);
    }
    else if (bmidx == MODE_NOKLAB) {
        vec3 ll = rgbToOklab(tl.rgb);
        vec3 lr = rgbToOklab(tr.rgb);
        vec3 bl2 = rgbToOklab(bl.rgb);
        vec3 br2 = rgbToOklab(br.rgb);
        vec3 mixed = mix(mix(ll, lr, f.x), mix(bl2, br2, f.x), f.y);
        float a    = mix(mix(tl.a, tr.a, f.x), mix(bl.a, br.a, f.x), f.y);
        return vec4(oklabToRgb(mixed), a);
    }  else {
        float w00 = (1.0-f.x)*(1.0-f.y);
        float w10 =     f.x  *(1.0-f.y);
        float w01 = (1.0-f.x)*    f.y;
        float w11 =     f.x  *    f.y;


        //vec3 accum = tl_g*w00 + tr_g*w10 + bl_g*w01 + br_g*w11;
        float wsum = w00 + w10 + w01 + w11;

        vec3 linear_mix = tl.rgb*w00 + tr.rgb*w10 + bl.rgb*w01 + br.rgb*w11;

        float a = (tl.a*w00 + tr.a*w10 + bl.a*w01 + br.a*w11) / wsum;

        return vec4(linear_mix * bilinearStdWeightCorr, a);
    }
}
