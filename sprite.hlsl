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

float4 main(float4 position : SV_Position, float2 uv : TEXCOORD0) : SV_Target {
    uint2 tile = uint2(tileIndex % 4, tileIndex / 4);
    float2 tileSize = textureResolution / 4.0;
    // Sample between texel centers so bilinear filtering stays inside the tile.
    float2 atlasPixel = tile * tileSize + 0.5 + saturate(uv) * (tileSize - 1.0);
    float spriteValue = spriteSheet.Sample(spriteSampler, atlasPixel / textureResolution).r;
    
    float4 output;
    output.rgb = float3(0.9, 0.6, 0.2);
    output.a = saturate(1.0 - spriteValue);

    return output;
}
