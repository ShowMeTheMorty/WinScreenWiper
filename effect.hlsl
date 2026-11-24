cbuffer Frame : register(b0) {
    float2 resolution;         // Render target size in pixels
    float time;                 // Seconds since launch
    float deltaTime;            // Seconds since the previous frame
    float2 textureResolution;  // Input texture size in pixels
    float2 padding;
};

Texture2D inputTexture : register(t0);
SamplerState inputSampler : register(s0);

float4 main(float4 position : SV_Position, float2 uv : TEXCOORD0) : SV_Target {

  float GOLDEN_RATIO = 1.6180339887;
    float3 tex = inputTexture.Sample(inputSampler, uv).rgb;

    float sdfData = tex.r;
    float stencil = tex.b;
    float glow = tex.g;

    float inner_radius = 0.06;
    float outer_radius = 0.22;
    float inner_timescale = -0.4;
    float outer_timescale = 0.4 * GOLDEN_RATIO * (glow + 1.0);

    float inner_diff = abs(sin(time * inner_timescale) * 0.5 + 0.5 - sdfData);
    float outer_diff = abs(sin(time * outer_timescale) * 0.5 + 0.5 - sdfData);
    float radius = sdfData > 0.5 ? inner_radius : outer_radius;

    float3 output;

    if (sdfData > 0.5) {
        float normalisedRadius = 1.0 - saturate(inner_diff / radius);
        output = normalisedRadius;

        output *= float3(0.2, 0.4, 0.9);
    } else {
        float normalisedRadius = 1.0 - saturate(outer_diff / radius);
        output = normalisedRadius;

        float3 green = float3(0.1, 1.0, 0.4);
        float3 red = float3(0.6, 0.1, 0.1);

        output *= glow * green + (1.0 - glow) * red;
      output += glow * green;
    }

    return float4(output, 1.0);
}
