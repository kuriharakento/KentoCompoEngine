#include "PostEffect.hlsli"

// ブルームの縮小パス。13タップで半分の大きさへ落とす。
// 最初の1段だけは、ちらつき対策の平均と、しきい値の抽出も行う

Texture2D<float4> gTexture : register(t0);
SamplerState gSampler : register(s0);

cbuffer BloomParams : register(b0)
{
    float2 texelSize; // 読む側の1テクセル
    float threshold;
    float knee;
    float scatter;    // 縮小では使わない
    int prefilter;    // 0: 縮小のみ / 1: 平均の重み付け / 2: 重み付けとしきい値
};

float3 Fetch(float2 uv, float x, float y)
{
    return gTexture.Sample(gSampler, uv + texelSize * float2(x, y)).rgb;
}

// 明るいほど重みを下げる（Karis average）。1点だけ極端に明るい画素がちらつくのを抑える
float KarisWeight(float3 color)
{
    return 1.0 / (1.0 + max(color.r, max(color.g, color.b)));
}

// しきい値を超えた分だけを取り出す。境目は knee の幅で二次曲線にする
float3 SoftThreshold(float3 color)
{
    float brightness = max(color.r, max(color.g, color.b));
    float soft = clamp(brightness - threshold + knee, 0.0, 2.0 * knee);
    soft = soft * soft / (4.0 * knee + 0.0001);
    return color * max(soft, brightness - threshold) / max(brightness, 0.0001);
}

float4 main(VertexShaderOutput input) : SV_TARGET0
{
    float2 uv = input.texcoord;

    float3 a = Fetch(uv, -2, -2), b = Fetch(uv, 0, -2), c = Fetch(uv, 2, -2);
    float3 d = Fetch(uv, -2, 0),  e = Fetch(uv, 0, 0),  f = Fetch(uv, 2, 0);
    float3 g = Fetch(uv, -2, 2),  h = Fetch(uv, 0, 2),  i = Fetch(uv, 2, 2);
    float3 j = Fetch(uv, -1, -1), k = Fetch(uv, 1, -1);
    float3 l = Fetch(uv, -1, 1),  m = Fetch(uv, 1, 1);

    // 重なり合う5つの 2x2 の塊に分ける。中央が半分、四隅が残りの半分
    float3 groups[5] =
    {
        (j + k + l + m) * 0.25,
        (a + b + d + e) * 0.25,
        (b + c + e + f) * 0.25,
        (d + e + g + h) * 0.25,
        (e + f + h + i) * 0.25
    };
    static const float kWeights[5] = { 0.5, 0.125, 0.125, 0.125, 0.125 };

    float3 result = 0.0;
    float total = 0.0;
    for (int n = 0; n < 5; ++n)
    {
        float weight = kWeights[n] * (prefilter != 0 ? KarisWeight(groups[n]) : 1.0);
        result += groups[n] * weight;
        total += weight;
    }
    result /= total;

    if (prefilter == 2)
    {
        result = SoftThreshold(result);
    }
    return float4(max(result, 0.0), 1.0);
}
