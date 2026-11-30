cbuffer Frame : register(b0) {
    float2 resolution;         // Render target size in pixels
    float time;                 // Seconds since launch
    float deltaTime;            // Seconds since the previous frame
    float2 textureResolution;  // Input texture size in pixels
    float2 padding;
};

Texture2D inputTexture : register(t0);
SamplerState inputSampler : register(s0);

#include "sparkle.hlsli"

static const float sdfEdge = 0.5;

// Outside pulse controls
static const float outsidePulseTravelSeconds = 10.5;
static const float outsidePulsePauseSeconds = 0.75;
static const float outsidePulseEndSdf = 0.06;    // Lower values let the pulse travel farther
static const float outsidePulseAttackWidth = 0.004; // Rise on the leading side, in SDF units
static const float outsidePulseTailLength = 0.29;    // Fade behind the front, in SDF units
static const float outsidePulseBrightness = 0.65;

// Inside pulse controls
static const float3 innerEdgeColor = float3(0.8, 0.0, 0.0);
static const float3 innerFillColor = float3(0.1, 0.7, 0.05);
static const float innerPulseTravelSeconds = 6.0;
static const float innerPulsePauseSeconds = 10.0;
static const float innerPulseEndSdf = 1.0;      // Higher values reach deeper inside
static const float innerPulseAttackWidth = 0.06;
static const float innerPulseStrength = 1.0;    // 1.0 fully swaps the edge and fill colors
static const float innerPulseStencilOffsetSeconds = 0.12; // Delay per unit of stencil wave

// Blue-channel stencil wave controls
static const float stencilWaveRate = 0.6;     // Loops per second
static const float stencilWaveSoftness = 0.62;
static const float stencilWaveAmplitude = 10.0;
static const float stencilWaveBaseline = 1.0;

float evaluateOutsidePulse(float sdf, float seconds) {
    float travelSeconds = max(outsidePulseTravelSeconds, 0.0001);
    float cycleSeconds = travelSeconds + max(outsidePulsePauseSeconds, 0.0);
    float progress = saturate(fmod(seconds, cycleSeconds) / travelSeconds);

    float endSdf = clamp(outsidePulseEndSdf, 0.0, sdfEdge);
    float attackWidth = max(outsidePulseAttackWidth, 0.0001);
    float tailLength = max(outsidePulseTailLength, 0.0001);
    // Start before the outline and let the whole tail clear the cutoff before pausing.
    float frontSdf = lerp(sdfEdge + attackWidth, endSdf - tailLength, progress);
    // Higher SDF values are behind the front as it moves outward.
    float distanceBehindFront = sdf - frontSdf;
    float attack = smoothstep(-attackWidth, 0.0, distanceBehindFront);
    float tail = saturate(1.0 - distanceBehindFront / tailLength);
    float endFade = smoothstep(endSdf, endSdf + attackWidth, sdf);

    return outsidePulseBrightness * attack * tail * tail * endFade;
}

float evaluateInnerPulse(float sdf, float seconds, float stencilWave) {
    float travelSeconds = max(innerPulseTravelSeconds, 0.0001);
    float cycleSeconds = travelSeconds + max(innerPulsePauseSeconds, 0.0);
    float shiftedSeconds = seconds - stencilWave * innerPulseStencilOffsetSeconds;
    float cyclePosition = max(shiftedSeconds, 0.0) / cycleSeconds;
    float progress = saturate(frac(cyclePosition) * cycleSeconds / travelSeconds);
    // Odd cycles start with the swapped palette.
    float previousSwap = 2.0 * frac(floor(cyclePosition) * 0.5);

    float endSdf = clamp(innerPulseEndSdf, sdfEdge, 1.0);
    float attackWidth = max(innerPulseAttackWidth, 0.0001);
    float endFadeSdf = endSdf + attackWidth;
    float frontSdf = lerp(sdfEdge - attackWidth, endFadeSdf, progress);
    float crossed = smoothstep(-attackWidth, 0.0, frontSdf - sdf);
    float endFade = 1.0 - smoothstep(endSdf, endFadeSdf, sdf);

    float paletteSwap = lerp(previousSwap, 1.0 - previousSwap, crossed);
    return saturate(innerPulseStrength * paletteSwap * endFade);
}

float4 main(float4 position : SV_Position, float2 uv : TEXCOORD0) : SV_Target {

  float GOLDEN_RATIO = 1.6180339887;
    float3 tex = inputTexture.Sample(inputSampler, uv).rgb;

    float sdfData = tex.r;
    float stencil = tex.b;
    float glow = tex.g;

    float3 output;


    if (sdfData > sdfEdge) {
        // inside
        float edge = 1.0 - saturate(abs(sdfEdge - sdfData) * 11);
        float stencilWave = stencilWaveBaseline + stencilWaveAmplitude
            * evaluatePhaseCloseness(stencil, time * stencilWaveRate, stencilWaveSoftness);
        float paletteSwap = evaluateInnerPulse(sdfData, time, stencilWave);
        float edgeColorWeight = lerp(edge, 1.0 - edge, paletteSwap);
        output = lerp(innerFillColor, innerEdgeColor, edgeColorWeight);
        output = output * evaluateSparkle(uv, resolution, time, 1, edge*3+1, 1) + output * 0.5;

      } else {
        // outside
        float pulse = evaluateOutsidePulse(sdfData, time);
        float3 pulseColour = glow * float3(0.0,1.0,0.0) + (1.0-glow) * float3(1.0,0.0,0.0);
        float3 colouredPulse = pulseColour * evaluateSparkle(
            uv, resolution, time, pulse*1 + 1.0 + glow * 4, pulse*(glow+1)*2, 3.0);
        output = float3(0.0, 0.0, 0.0) + colouredPulse;
    }
    output += float3(0, 0.1, 0) * glow;


    return float4(output, 1.0);
}
