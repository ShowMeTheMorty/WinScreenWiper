#ifndef WINSCREENWIPER_SPARKLE_HLSLI
#define WINSCREENWIPER_SPARKLE_HLSLI

Texture2D sparkleTexture : register(t1);
SamplerState sparkleSampler : register(s1);

// Sparkle controls shared by the fullscreen and sprite passes.
static const float sparkleLoopSeconds = 2.0;        // Time between flashes on the same texel
static const float sparkleRiseSeconds = 0.235;      // Time to reach peak brightness
static const float sparkleFadeSeconds = 0.160;      // Time to fade after the peak
static const float2 sparkleDensity = float2(0.82, 0.96);  // Green values for zero and full strength
static const float2 sparkleStrength = float2(0.5, 1.0);  // Dim-to-bright range from blue
static const float3 sparkleColor = float3(1.0, 1.0, 1.0); // Additive highlight color
static const float sparkleBrightness = 2.0;         // Overall highlight intensity

// drawSizePx is the screen size of the area covered by the local UVs.
float3 evaluateSparkle(float2 uv, float2 drawSizePx, float seconds,
    float densityMultiplier, float brightnessMultiplier, float flashLengthMultiplier, float sizeMultiplier) {
    if (densityMultiplier <= 0.0 || brightnessMultiplier <= 0.0 ||
        flashLengthMultiplier <= 0.0 || sizeMultiplier <= 0.0)
        return float3(0.0, 0.0, 0.0);

    uint width, height;
    sparkleTexture.GetDimensions(width, height);
    int2 size = int2(width, height);
    int2 texel = clamp(int2(uv * size), int2(0, 0), size - 1);
    float3 noise = sparkleTexture.Load(int3(texel, 0)).rgb;

    // Give each texel a small, feathered point measured in render-target pixels.
    float2 texelCenter = (float2(texel) + 0.5) / float2(size);
    float distancePx = length((uv - texelCenter) * drawSizePx);
    float dotMask = 1.0 - smoothstep(0.6 * sizeMultiplier, 1.4 * sizeMultiplier, distancePx);

    // Red sets the phase, with one distinct phase for each 8-bit value.
    float phase = (noise.r * 255.0 + 0.5) / 256.0;
    float ageSeconds = (frac(seconds / sparkleLoopSeconds - phase + 0.5) - 0.5)
        * sparkleLoopSeconds;
    // Keep the flash at zero at the loop seam, even for large multipliers.
    float halfLoopSeconds = sparkleLoopSeconds * 0.5;
    float riseSeconds = min(sparkleRiseSeconds * flashLengthMultiplier, halfLoopSeconds);
    float fadeSeconds = min(sparkleFadeSeconds * flashLengthMultiplier, halfLoopSeconds);
    float rise = smoothstep(-riseSeconds, 0.0, ageSeconds);
    float fade = 1.0 - smoothstep(0.0, fadeSeconds, ageSeconds);
    // Scale the fraction of green values that pass the density gate.
    float densityValue = 1.0 - (1.0 - noise.g) / densityMultiplier;
    float density = smoothstep(sparkleDensity.x, sparkleDensity.y, densityValue);
    float strength = lerp(sparkleStrength.x, sparkleStrength.y, noise.b);

    return sparkleColor * (sparkleBrightness * brightnessMultiplier)
        * rise * fade * density * strength * dotMask;
}

float3 evaluateSparkle(float2 uv, float2 drawSizePx, float seconds,
    float densityMultiplier, float brightnessMultiplier, float flashLengthMultiplier) {
    return evaluateSparkle(uv, drawSizePx, seconds, densityMultiplier,
        brightnessMultiplier, flashLengthMultiplier, 1.0);
}

float evaluatePhaseCloseness(float value, float phase, float softness) {
    // Measure the shortest distance on the looping 0–1 range.
    float distance = abs(frac(value - phase + 0.5) - 0.5);
    return 1.0 - smoothstep(0.0, max(softness, 0.0001), distance);
}

#endif
