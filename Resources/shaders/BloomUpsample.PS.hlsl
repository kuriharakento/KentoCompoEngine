#include "PostEffect.hlsli"

// ブルームの拡大パス。1段小さい画像を 3x3 でなめらかに拡大する。
// アルファに scatter を返し、描画先（1段大きい画像）とブレンドする

Texture2D<float4> gTexture : register(t0);
SamplerState gSampler : register(s0);

cbuffer BloomParams : register(b0)
{
    float2 texelSize; // 読む側の1テクセル
    float threshold;
    float knee;
    float scatter;    // 小さい画像をどれだけ混ぜるか。大きいほど裾が広がる
    int prefilter;
};

float3 Fetch(float2 uv, float x, float y)
{
    return gTexture.Sample(gSampler, uv + texelSize * float2(x, y)).rgb;
}

float4 main(VertexShaderOutput input) : SV_TARGET0
{
    float2 uv = input.texcoord;
    float3 result = Fetch(uv, 0, 0) * 4.0;
    result += (Fetch(uv, -1, 0) + Fetch(uv, 1, 0) + Fetch(uv, 0, -1) + Fetch(uv, 0, 1)) * 2.0;
    result += Fetch(uv, -1, -1) + Fetch(uv, 1, -1) + Fetch(uv, -1, 1) + Fetch(uv, 1, 1);
    return float4(result / 16.0, scatter);
}
