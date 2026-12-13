// アウトライン（背面法）のピクセルシェーダー
// 輪郭色で塗るだけ。線を引かない素材（outlineStrength が 0）は捨てる

struct PixelShaderInput
{
    float4 position : SV_POSITION;
    float2 texcoord : TEXCOORD0;
};

// GBufferPass.PS.hlsl の Material と同じ並び
cbuffer Material : register(b2)
{
    float4 materialColor;
    int enableLighting;
    float outlineStrength;
    float2 pad1;
    float4x4 uvTransform;
    float shininess;
    float reflectivity;
    float toonAmount;
    float rimStrength;
};

// C++ の OutlineRenderer::ConstantsForGPU と一致させる
cbuffer OutlineConstants : register(b3)
{
    float2 screenSize;
    float width;
    float pad0;
    float3 outlineColor;
    float pad2;
};

Texture2D<float4> gTexture : register(t0);
SamplerState gSampler : register(s0);

float4 main(PixelShaderInput input) : SV_TARGET
{
    if (outlineStrength <= 0.0f)
    {
        discard;
    }

    // 切り抜きのテクスチャは、G-Buffer と同じ形で抜く
    float4 transformedUV = mul(float4(input.texcoord, 0.0f, 1.0f), uvTransform);
    if (gTexture.Sample(gSampler, transformedUV.xy).a < 0.5f)
    {
        discard;
    }

    return float4(outlineColor, 1.0f);
}
