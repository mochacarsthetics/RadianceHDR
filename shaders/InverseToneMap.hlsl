// Radiance HDR — Inverse Tone Mapping & Calibration Shader (SM 5.0)
// Converts captured 8-bit SDR frames into linear scRGB HDR10 (R16G16B16A16_FLOAT)
// where 1.0 = 80 nits (Windows DWM scRGB reference).

Texture2D<float4> SdrTex : register(t0);
SamplerState LinearClamp : register(s0);

cbuffer HdrParams : register(b0)
{
    float peakBrightness;   // Monitor peak luminance in nits (e.g. 283 or 1000)
    float paperWhite;       // Diffuse SDR white in nits (e.g. 140 or 220)
    float highlightRolloff; // 0.0..1.0 highlight boost strength (lower = only the brightest highlights expand)
    float contrast;         // 0.7..1.5 midtone S-curve contrast
    float saturation;       // 0.5..1.6 chroma saturation
    float gamutExpansion;   // 0.0..1.0 Rec.709 -> Display-P3 gamut expansion
    float blackFloor;       // 0.0..0.05 near-black toe compensation
    float huePreservation;  // 0.0..1.0 luminance vs per-channel highlight boost
    float sdrDecodeGamma;   // 1.8..2.6 pure power-law SDR EOTF decode
    float deband;           // 0.0..1.0 edge-preserving deband + IGN dither
    float splitScreen;      // 0.0 or 1.0 split-screen SDR vs HDR comparison
    float splitPosition;    // 0.0..1.0 normalized horizontal divider
    float calibMode;        // 0=Live, 1=White Clipping, 2=Black Floor, 3=Deband Gradient
    float texWidth;         // Source/target texture width in pixels
    float texHeight;        // Source/target texture height in pixels
    float frameIndex;       // Frame counter for subtle temporal dither stability

    float4 srcRect;         // xy = UV offset, zw = UV scale of the client area inside the captured window
    float sceneApl;         // Smoothed average picture level of the source (0..1, gamma-encoded)
    float3 _pad0;
};

struct VSOut
{
    float4 pos : SV_Position;
    float2 uv  : TEXCOORD0;
};

VSOut VSMain(uint vid : SV_VertexID)
{
    VSOut o;
    float2 uv = float2((vid << 1) & 2, vid & 2);
    o.uv = uv;
    o.pos = float4(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, 0.0, 1.0);
    return o;
}

static const float3 Luma709 = float3(0.2126, 0.7152, 0.0722);

// Interleaved Gradient Noise (0..1)
float IgnNoise(float2 pix)
{
    float3 magic = float3(0.06711056, 0.00583715, 52.9829189);
    return frac(magic.z * frac(dot(pix, magic.xy)));
}

// Triangular noise in [-1, 1]
float TriangularIgn(float2 pix, float frameOffset)
{
    float n1 = IgnNoise(pix + frameOffset);
    float n2 = IgnNoise(pix + float2(17.0, 31.0) + frameOffset);
    return n1 - n2;
}

float3 DebandSdr(float2 uv, float2 texel, float strength, float2 pix)
{
    float3 center = SdrTex.SampleLevel(LinearClamp, uv, 0).rgb;
    if (strength <= 0.001)
        return center;

    float radius = lerp(2.0, 10.0, saturate(strength));
    float threshold = lerp(0.004, 0.025, saturate(strength));

    // 4-tap rotated grid offsets
    float2 o1 = float2( 0.7071,  0.7071) * radius * texel;
    float2 o2 = float2(-0.7071,  0.7071) * radius * texel;
    float2 o3 = float2(-0.7071, -0.7071) * radius * texel;
    float2 o4 = float2( 0.7071, -0.7071) * radius * texel;

    float3 s1 = SdrTex.SampleLevel(LinearClamp, uv + o1, 0).rgb;
    float3 s2 = SdrTex.SampleLevel(LinearClamp, uv + o2, 0).rgb;
    float3 s3 = SdrTex.SampleLevel(LinearClamp, uv + o3, 0).rgb;
    float3 s4 = SdrTex.SampleLevel(LinearClamp, uv + o4, 0).rgb;

    float3 avg = 0.25 * (s1 + s2 + s3 + s4);
    float3 diff = abs(center - avg);
    float maxDiff = max(diff.r, max(diff.g, diff.b));

    // Edge-preserving blend: only smooth flat/banded regions
    float weight = saturate(1.0 - maxDiff / max(threshold, 1e-5)) * saturate(strength);
    float3 smoothed = lerp(center, avg, weight);

    // Triangular IGN dither to break 8-bit quantization steps
    float dither = TriangularIgn(pix, frac(frameIndex * 0.6180339) * 13.0);
    smoothed += dither * (saturate(strength) / 255.0);
    return saturate(smoothed);
}

float3 ApplyInverseToneMap(float3 sdrRgb, float apl)
{
    // 1. Decode SDR with tunable pure power-law gamma
    float gammaVal = clamp(sdrDecodeGamma, 1.2, 3.0);
    float3 lin = pow(max(sdrRgb, 0.0), gammaVal);

    // 2. Black floor toe compensation (removes near-black grey washout)
    float y0 = dot(lin, Luma709);
    float toe = blackFloor * (1.0 - smoothstep(0.0, 0.12, y0));
    lin = max(lin - toe, 0.0);

    // 3. Contrast S-curve anchored at 0.18 middle grey
    float y1 = dot(lin, Luma709);
    if (y1 > 1e-6)
    {
        float newY = 0.18 * pow(max(y1 / 0.18, 1e-6), contrast);
        lin *= (newY / y1);
    }

    // 4. Inverse Tone Mapping (expand specular highlights into HDR headroom)
    //    Only content above a knee is expanded, so midtones, skin, ground and most of a
    //    sunny sky stay near paper white instead of being pushed toward peak.
    float safePaperWhite = max(paperWhite, 40.0);
    float headroom = max(peakBrightness / safePaperWhite, 1.0);
    float boost = saturate(highlightRolloff);
    float knee = lerp(0.82, 0.55, boost);   // SDR luminance where expansion starts
    float p = lerp(2.6, 1.6, boost);        // >1 keeps the curve C1-smooth at the knee
    float rollMask = smoothstep(0.0, 0.05, boost);

    // Scene-adaptive headroom: bright, full-screen scenes (sunny skies, snow, white menus)
    // get far less expansion. Mimics how real HDR grades bright scenes and avoids
    // hitting the panel's full-field brightness limiter / Mini-LED blooming.
    float aplDim = smoothstep(0.30, 0.65, saturate(apl));
    float extra = (headroom - 1.0) * lerp(1.0, 0.30, aplDim) * rollMask;

    float y2 = dot(lin, Luma709);
    float t = saturate((y2 - knee) / (1.0 - knee));
    float yHdr = y2 + extra * pow(t, p);
    float3 rgbLum = lin * (yHdr / max(y2, 1e-6));

    float3 tc = saturate((lin - knee) / (1.0 - knee));
    float3 rgbChan = lin + extra * pow(tc, p);
    lin = lerp(rgbChan, rgbLum, saturate(huePreservation));

    // 5. Saturation adjustment
    float y3 = dot(lin, Luma709);
    lin = lerp(y3.xxx, lin, saturation);

    // 6. Gamut Expansion (Rec.709 -> Display-P3 matrix in linear scRGB)
    float yBeforeGamut = dot(lin, Luma709);
    float3 p3Expanded;
    p3Expanded.r = dot(lin, float3( 1.2249401, -0.2249401,  0.0000000));
    p3Expanded.g = dot(lin, float3(-0.0420569,  1.0420569,  0.0000000));
    p3Expanded.b = dot(lin, float3(-0.0196376, -0.0786361,  1.0982737));
    lin = lerp(lin, p3Expanded, saturate(gamutExpansion));

    // Preserve luminance across gamut expansion so D65 white & brightness stay locked
    float yAfterGamut = dot(lin, Luma709);
    if (yAfterGamut > 1e-6)
        lin *= (yBeforeGamut / yAfterGamut);

    // 7. Scale to Windows scRGB nits (1.0 = 80 nits) and soft-cap at peakBrightness
    float3 scRgb = lin * (safePaperWhite / 80.0);
    float maxSc = peakBrightness / 80.0;
    float yOut = dot(scRgb, Luma709);
    if (yOut > maxSc && yOut > 1e-6)
        scRgb *= (maxSc / yOut);
    float chMax = max(scRgb.r, max(scRgb.g, scRgb.b));
    if (chMax > maxSc * 1.25)
        scRgb *= (maxSc * 1.25 / chMax);

    return scRgb;
}

float3 RenderCalibrationPattern(float2 uv, float2 pix)
{
    float safePaperWhite = max(paperWhite, 40.0);
    float bgNits = safePaperWhite * 0.15;
    float3 bg = (bgNits / 80.0).xxx;
    float3 result = bg;

    // Mode 1: Peak White Clipping (8 steps from 0.65x to 1.15x of peakBrightness)
    if (calibMode < 1.5)
    {
        float inBandY = step(0.24, uv.y) * step(uv.y, 0.76);
        float inBandX = step(0.08, uv.x) * step(uv.x, 0.92);
        if (inBandX > 0.5 && inBandY > 0.5)
        {
            float t = (uv.x - 0.08) / 0.84;
            int idx = clamp((int)floor(t * 8.0), 0, 7);
            float localX = frac(t * 8.0);
            // Step 5 (6th patch) = 1.00x peakBrightness
            float mults[8] = { 0.65, 0.75, 0.85, 0.92, 0.96, 1.00, 1.06, 1.15 };
            float targetNits = peakBrightness * mults[idx];

            result = (localX < 0.05 || localX > 0.95) ? (bg * 0.4) : (targetNits / 80.0).xxx;
        }
        else
        {
            // Cyan reference marker beneath step 5 (1.00x peak)
            float step5Start = 0.08 + (5.0 / 8.0) * 0.84;
            float step5End   = 0.08 + (6.0 / 8.0) * 0.84;
            if (uv.x >= step5Start + 0.01 && uv.x <= step5End - 0.01 && uv.y > 0.78 && uv.y < 0.805)
                result = float3(0.37, 0.87, 0.93) * (safePaperWhite / 80.0);
        }
    }
    // Mode 2: Black Floor (8 near-black SDR patches processed through live decode gamma + blackFloor)
    else if (calibMode < 2.5)
    {
        result = float3(0.001, 0.001, 0.001);
        if (uv.x >= 0.08 && uv.x <= 0.92 && uv.y >= 0.24 && uv.y <= 0.76)
        {
            float t = (uv.x - 0.08) / 0.84;
            int idx = clamp((int)floor(t * 8.0), 0, 7);
            float localX = frac(t * 8.0);
            float levels[8] = { 0.000, 0.004, 0.008, 0.014, 0.024, 0.040, 0.065, 0.100 };
            result = (localX < 0.05 || localX > 0.95)
                ? float3(0.0, 0.0, 0.0)
                : ApplyInverseToneMap(levels[idx].xxx, 0.0);
        }
    }
    // Mode 3: 8-bit Banded Sky Gradient (Top) vs Debanded + IGN Dithered Gradient (Bottom)
    else
    {
        float3 gradCol = lerp(float3(0.03, 0.07, 0.16), float3(0.28, 0.56, 0.82), saturate(uv.x));
        float3 q8 = floor(gradCol * 255.0 + 0.5) / 255.0;

        if (uv.y < 0.495)
        {
            result = ApplyInverseToneMap(q8, 0.0);
        }
        else if (uv.y > 0.505)
        {
            float dither = TriangularIgn(pix, frac(frameIndex * 0.6180339) * 13.0);
            float3 smoothCol = lerp(q8, gradCol, saturate(deband));
            smoothCol = saturate(smoothCol + dither * (saturate(deband) / 255.0));
            result = ApplyInverseToneMap(smoothCol, 0.0);
        }
        else
        {
            result = float3(0.37, 0.87, 0.93) * (safePaperWhite / 80.0);
        }
    }

    return result;
}

float3 SrgbToLinear(float3 c)
{
    c = saturate(c);
    return (c <= 0.04045) ? c / 12.92 : pow((c + 0.055) / 1.055, 2.4);
}

float4 PSMain(VSOut i) : SV_Target
{
    float2 safeSize = max(float2(texWidth, texHeight), float2(1.0, 1.0));
    float2 texel = 1.0 / safeSize;

    if (calibMode > 0.5)
    {
        return float4(RenderCalibrationPattern(i.uv, i.uv * safeSize), 1.0);
    }

    // Map overlay UV -> captured-window UV (crops title bar / borders of non-borderless windows)
    float2 scale = (srcRect.z > 0.0 && srcRect.w > 0.0) ? srcRect.zw : float2(1.0, 1.0);
    float2 srcUv = srcRect.xy + i.uv * scale;
    float2 pix = srcUv * safeSize;

    // Split-screen divider line (2px cyan-to-pink Radiance gradient)
    if (splitScreen > 0.5)
    {
        float distPx = abs(i.uv.x - splitPosition) * safeSize.x * scale.x;
        if (distPx < 1.25)
        {
            float3 glow = lerp(float3(0.373, 0.867, 0.925), float3(0.957, 0.604, 0.824), i.uv.y);
            return float4(glow * (max(paperWhite, 80.0) / 80.0), 1.0);
        }
        if (i.uv.x < splitPosition)
        {
            // Reference: how Windows itself shows SDR in HDR mode (piecewise sRGB at paper white)
            float3 rawSdr = SdrTex.SampleLevel(LinearClamp, srcUv, 0).rgb;
            return float4(SrgbToLinear(rawSdr) * (max(paperWhite, 40.0) / 80.0), 1.0);
        }
    }

    float3 sdr = DebandSdr(srcUv, texel, deband, pix);
    float3 hdr = ApplyInverseToneMap(sdr, sceneApl);
    return float4(hdr, 1.0);
}
