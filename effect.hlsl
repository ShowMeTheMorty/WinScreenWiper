cbuffer Frame : register(b0) {
    float2 resolution;         // Render target size in pixels
    float time;                 // Seconds since launch
    float deltaTime;            // Seconds since the previous frame
    float2 textureResolution;  // Input texture size in pixels
    float2 padding;
};

Texture2D inputTexture : register(t0);
Texture2D sparkleTexture : register(t1);
SamplerState inputSampler : register(s0);

// Sparkle controls
static const float sparkleLoopSeconds = 2.0;        // Time between flashes on the same texel
static const float sparkleRiseSeconds = 0.235;      // Time to reach peak brightness
static const float sparkleFadeSeconds = 0.160;      // Time to fade after the peak
static const float2 sparkleDensity = float2(0.82, 0.96);  // Green values for zero and full strength
static const float2 sparkleStrength = float2(0.5, 1.0);  // Dim-to-bright range from blue
static const float3 sparkleColor = float3(0.9, 0.5, 0.28); // Additive highlight color
static const float sparkleBrightness = 2.0;         // Overall highlight intensity

static const float sdfEdge = 0.5;

// Outside pulse controls
static const float outsidePulseTravelSeconds = 5.5;
static const float outsidePulsePauseSeconds = 7.75;
static const float outsidePulseEndSdf = 0.06;    // Lower values let the pulse travel farther
static const float outsidePulseWidth = 0.02;    // Full width of the bright core, in SDF units
static const float outsidePulseSoftness = 0.039; // Feather on each side, in SDF units
static const float3 outsidePulseColor = float3(0.2, 0.0, 0.0);
static const float outsidePulseBrightness = 0.65;

float3 evaluateSparkle(float2 uv, float seconds) {
    uint width, height;
    sparkleTexture.GetDimensions(width, height);
    int2 size = int2(width, height);
    int2 texel = clamp(int2(uv * size), int2(0, 0), size - 1);
    float3 noise = sparkleTexture.Load(int3(texel, 0)).rgb;

    // Red sets the phase, with one distinct phase for each 8-bit value.
    float phase = (noise.r * 255.0 + 0.5) / 256.0;
    float ageSeconds = (frac(seconds / sparkleLoopSeconds - phase + 0.5) - 0.5)
        * sparkleLoopSeconds;
    float rise = smoothstep(-sparkleRiseSeconds, 0.0, ageSeconds);
    float fade = 1.0 - smoothstep(0.0, sparkleFadeSeconds, ageSeconds);
    float density = smoothstep(sparkleDensity.x, sparkleDensity.y, noise.g);
    float strength = lerp(sparkleStrength.x, sparkleStrength.y, noise.b);

    return sparkleColor * sparkleBrightness * rise * fade * density * strength;
}

float3 evaluateOutsidePulse(float sdf, float seconds) {
    float travelSeconds = max(outsidePulseTravelSeconds, 0.0001);
    float cycleSeconds = travelSeconds + max(outsidePulsePauseSeconds, 0.0);
    float progress = saturate(fmod(seconds, cycleSeconds) / travelSeconds);

    float endSdf = clamp(outsidePulseEndSdf, 0.0, sdfEdge);
    float halfWidth = 0.5 * max(outsidePulseWidth, 0.0);
    float feather = max(outsidePulseSoftness, 0.0001);
    float radius = halfWidth + feather;
    // Move the entire band out of the visible range at both ends of the loop.
    float center = lerp(sdfEdge + radius, endSdf - radius, progress);
    float band = 1.0 - smoothstep(halfWidth, radius, abs(sdf - center));
    float endFade = smoothstep(endSdf, endSdf + feather, sdf);

    return outsidePulseColor * outsidePulseBrightness * band * endFade;
}

float4 main(float4 position : SV_Position, float2 uv : TEXCOORD0) : SV_Target {

  float GOLDEN_RATIO = 1.6180339887;
    float3 tex = inputTexture.Sample(inputSampler, uv).rgb;

    float sdfData = tex.r;
    float stencil = tex.b;
    float glow = tex.g;

    float3 output;

    float edge = 1.0 - saturate(abs(sdfEdge - sdfData) * 20);

    if (sdfData > sdfEdge) {
        // inside
        output = float3(0.2, 0.4, 0.1) + evaluateSparkle(uv, time);
    } else {
        // outside
        output = float3(0.03, 0.03, 0.03) + evaluateOutsidePulse(sdfData, time);
    }

    output = edge * float3(0.9, 0.2, 0.2) + (1.0 - edge) * output;

    return float4(output, 1.0);
}
