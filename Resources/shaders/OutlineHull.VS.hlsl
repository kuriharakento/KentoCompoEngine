// アウトライン（背面法）の頂点シェーダー
// 法線方向へ、画面上で一定のピクセル幅だけ頂点を押し出す。裏面だけを描くので外側のシルエットになる

struct VertexShaderInput
{
    float4 position : POSITION0;
    float2 texcoord : TEXCOORD0;
    // 押し出しに使う法線。同じ位置の頂点で平均してあるので、継ぎ目でも殻が割れない（スロット1）
    float3 normal : NORMAL1;
};

struct VertexShaderOutput
{
    float4 position : SV_POSITION;
    float2 texcoord : TEXCOORD0;
};

// GBufferPass.VS.hlsl と同じ並び
cbuffer TransformationMatrix : register(b0)
{
    row_major float4x4 WVP;
    row_major float4x4 World;
    row_major float4x4 WorldInverseTranspose;
};

// C++ の OutlineRenderer::ConstantsForGPU と一致させる
cbuffer OutlineConstants : register(b3)
{
    float2 screenSize;
    float width;
    float pad0;
    float3 outlineColor;
    float pad1;
};

VertexShaderOutput main(VertexShaderInput input)
{
    VertexShaderOutput output;

    float4 clip = mul(input.position, WVP);

    // 法線をクリップ空間へ。xy だけ使い、ピクセル単位の向きにそろえる
    float2 normalClip = mul(float4(input.normal, 0.0f), WVP).xy;
    float2 directionPx = normalClip * screenSize;
    float lengthPx = length(directionPx);

    if (lengthPx > 1e-5f)
    {
        directionPx /= lengthPx;
        // ピクセル → NDC（幅2）。w を掛けて、透視除算の後に一定のピクセル幅になるようにする
        float2 offsetNdc = directionPx * width * 2.0f / screenSize;
        clip.xy += offsetNdc * clip.w;
    }

    output.position = clip;
    output.texcoord = input.texcoord;
    return output;
}
