#pragma once
namespace StashEarly {
inline constexpr char vertexShader[] = R"hlsl(
        ByteAddressBuffer geometry : register(t0);
        cbuffer DrawRange : register(b1) { uint firstVertex; }
        struct Varying { float4 p : SV_Position; float2 uv : TEXCOORD0; float4 color : COLOR0; };
        Varying main(uint vertex : SV_VertexID) {
            uint offset = (firstVertex + vertex) * 20;
            float4 values = asfloat(geometry.Load4(offset));
            uint rgba = geometry.Load(offset + 16);
            Varying output;
            output.p = float4(values.xy, 0, 1);
            output.uv = values.zw;
            output.color = float4(rgba & 255, (rgba >> 8) & 255, (rgba >> 16) & 255, rgba >> 24) / 255.0;
            return output;
        }
    )hlsl";
inline constexpr char pixelShader[] = R"hlsl(
        ByteAddressBuffer atlas : register(t1);
        cbuffer Grid : register(b0) { float4 rect; int2 dimensions; }
        float4 sampleTexel(int2 p) {
            int2 i = clamp(p, 0, dimensions - 1);
            uint tilesX = (dimensions.x + 63) / 64;
            uint tile = atlas.Load(4 * ((i.y >> 6) * tilesX + (i.x >> 6)));
            if (tile == 0) return 0;
            uint rgba = atlas.Load(4 * (tile + (i.y & 63) * 64 + (i.x & 63)));
            return float4(rgba & 255, (rgba >> 8) & 255, (rgba >> 16) & 255, rgba >> 24) / 255.0;
        }
        float4 main(float4 p : SV_Position, float2 uv : TEXCOORD0, float4 color : COLOR0) : SV_Target {
            clip(float4(p.xy - rect.xy, rect.zw - p.xy));
            float2 texel = uv * dimensions - 0.5;
            int2 start = int2(floor(texel));
            float2 t = frac(texel);
            float4 above = lerp(sampleTexel(start), sampleTexel(start + int2(1, 0)), t.x);
            float4 below = lerp(sampleTexel(start + int2(0, 1)), sampleTexel(start + int2(1, 1)), t.x);
            return lerp(above, below, t.y) * color;
        }
    )hlsl";
}