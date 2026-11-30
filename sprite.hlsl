cbuffer Frame : register(b0) {
    float2 resolution;         // Render target size in pixels
    float time;
    float deltaTime;
    float2 textureResolution;  // Sprite sheet size in pixels
    float2 padding;
};

cbuffer Sprite : register(b1) {
    float2 spriteTopLeft;      // Render-target pixels
    float spriteSize;          // Side length in pixels
    uint tileIndex;            // Zero-based, left to right and then top to bottom
};

Texture2D spriteSheet : register(t0);
SamplerState spriteSampler : register(s0);
Texture2D inputTexture : register(t2);
SamplerState inputSampler : register(s2);

#include "sparkle.hlsli"

float4 main(float4 position : SV_Position, float2 uv : TEXCOORD0, float2 screenUV : TEXCOORD1) : SV_Target {
    uint2 tile = uint2(tileIndex % 4, tileIndex / 4);
    float2 tileSize = textureResolution / 4.0;
    // Sample between texel centers so bilinear filtering stays inside the tile.
    float2 atlasPixel = tile * tileSize + 0.5 + saturate(uv) * (tileSize - 1.0);
    float spriteValue = spriteSheet.Sample(spriteSampler, atlasPixel / textureResolution).r;

    float4 mainSample = inputTexture.Sample(inputSampler, screenUV);
    
    float sdf = mainSample.r * 2;
    sdf = sdf * sdf * sdf;

    float3 c1 = float3(0.9, 0.4, 0.1);
    float3 c2 = float3(0.1, 0.4, 0.9);
    float3 c = c2 * sdf + c1 * (1 - sdf);

    float4 output;
    output.rgb = c;
    output.rgb = output.rgb * evaluateSparkle(uv, spriteSize.xx, time, 2.0, 2.0, 2.0, 2.0) + output.rgb * 0.6;
    output.a = saturate(1.0 - spriteValue);

    if (mainSample.b > 0) output.a = 0;
    output.a *= 1 - mainSample.g;

    return output;
}
