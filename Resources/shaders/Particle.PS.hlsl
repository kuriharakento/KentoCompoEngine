#include "Particle.hlsli"

struct Material
{
    float4 color;
    int enableLighting;
    float4x4 uvTransform;
    float shininess;
    float reflectivity;
    float2 materialPadding;
    float4 emissiveColorIntensity;
    uint emissiveEnabled;
    uint emissiveSource;
    float bloomContribution;
    float emissivePadding;
};

struct DirectionalLight
{
    float4 color;
    float3 direction;
    float intensity;
    float4 ambient;
};


ConstantBuffer<Material> gMaterial : register(b0);
Texture2D<float4> gTexture : register(t0);
Texture2D<float4> gEmissiveTexture : register(t1);
Texture2D<float4> gDissolveNoise : register(t2);
Texture2D<float4> gColorRamp : register(t3);
Texture2D<float> gSceneDepth : register(t4);
Texture2D<float4> gSceneColor : register(t5);
Texture2D<float4> gDistortionTexture : register(t6);
SamplerState gSampler : register(s0);

// UVスクロールとカラーランプ設定（C++ 側 LookConstants と一致）
cbuffer LookConstants : register(b2)
{
    float gScrollSpeedU;
    float gScrollSpeedV;
    uint gScrollEnabled;
    uint gRampEnabled;
    uint gRampMode;      // 0: Multiply, 1: Replace
    float gRampStrength;
    uint gSoftEnabled;
    float gSoftDistance;
    uint gDistortionEnabled;
    uint gDistortionMode;      // 0: NormalMap, 1: Radial
    float gDistortionStrength; // 画面UV単位
    uint gHasDistortionTexture;
};

// ビュー定数（C++ 側 ParticleViewConstants と一致。VS の b0 と同じバッファ）
cbuffer SceneView : register(b3)
{
    row_major float4x4 gViewProjectionUnused;
    row_major float4x4 gBillboardUnused;
    row_major float4x4 gInvProjection;
    uint gHasSceneDepth;
    uint gHasSceneColor;
    uint2 gSceneViewPadding;
};

static const float kSoftMinDistance = 0.001f;

// ディゾルブ設定（C++ 側 DissolveConstants と一致）
cbuffer DissolveConstants : register(b1)
{
    float gDissolveStartAge;
    float gDissolveEndAge;
    float gDissolveEdgeWidth;
    float gDissolveNoiseScale;
    float3 gDissolveEdgeColor;
    float gDissolveEdgeIntensity;
    uint gDissolveEnabled;
    uint gDissolveHasNoiseTexture;
    uint gDissolveRandomOffset;
    uint gDissolvePadding;
};

// 粒子ごとのノイズ位置のずらし幅。適当な素数の組で、周期が揃わないようにする
static const float2 kDissolveSeedOffset = float2(17.13f, 31.71f);
static const float kDissolveMinSpan = 1e-4f;
static const uint kDissolveOctaves = 3;

float DissolveHash(float2 p)
{
    // 数式由来のハッシュ係数
    float3 p3 = frac(float3(p.xyx) * 0.1031f);
    p3 += dot(p3, p3.yzx + 33.33f);
    return frac((p3.x + p3.y) * p3.z);
}

// テクスチャが無いときのフォールバック。バリューノイズを重ねた 0..1 の値
float DissolveProceduralNoise(float2 uv)
{
    float sum = 0.0f;
    float amplitude = 0.5f;
    float2 coord = uv * 4.0f; // 基本周波数（見た目の粗さの目安）
    for (uint i = 0; i < kDissolveOctaves; ++i)
    {
        float2 cell = floor(coord);
        float2 f = frac(coord);
        float2 w = f * f * (3.0f - 2.0f * f);
        float a = DissolveHash(cell);
        float b = DissolveHash(cell + float2(1.0f, 0.0f));
        float c = DissolveHash(cell + float2(0.0f, 1.0f));
        float d = DissolveHash(cell + float2(1.0f, 1.0f));
        sum += lerp(lerp(a, b, w.x), lerp(c, d, w.x), w.y) * amplitude;
        coord *= 2.0f;
        amplitude *= 0.5f;
    }
    // 振幅の合計が 0.875 なので 0..1 に戻す
    return saturate(sum / 0.875f);
}

struct PixelShaderOutput
{
    float4 color : SV_TARGET0;
#ifndef KCE_BLOOM_TARGET_DISABLED
	float4 bloom : SV_TARGET1;
#endif
};

PixelShaderOutput main(VertexShaderOutput input)
{
    PixelShaderOutput output;
    // texcoord はセル内の 0..1。スクロールはセルの中で循環させ、その後でシートのセルに写す
    float2 cellUV = input.texcoord;
    if (gScrollEnabled != 0)
    {
        cellUV = frac(cellUV + float2(gScrollSpeedU, gScrollSpeedV) * (1.0f + input.custom.y) * input.dissolve.x);
    }
    float2 sheetUV = input.sheet.xy + cellUV * input.sheet.zw;
    float4 transformedUV = mul(float4(sheetUV, 0.0f, 1.0f), gMaterial.uvTransform);
    float4 textureColor = gTexture.Sample(gSampler, transformedUV.xy);

	// カラーランプ: 年齢で横方向に引く。端の texel が反対側と混ざらないよう半 texel 内側に寄せる
	float4 rampColor = 1.0f.xxxx;
	float rampStrength = 0.0f;
	if (gRampEnabled != 0)
	{
		uint rampWidth, rampHeight;
		gColorRamp.GetDimensions(rampWidth, rampHeight);
		float halfTexel = 0.5f / max(rampWidth, 1u);
		float rampU = lerp(halfTexel, 1.0f - halfTexel, saturate(input.dissolve.x));
		rampColor = gColorRamp.SampleLevel(gSampler, float2(rampU, 0.5f), 0.0f);
		rampStrength = saturate(gRampStrength);
	}

	// Soft Particle: シーンの深度との差が小さいほど透明にして、壁や床との境目をぼかす
	float softFade = 1.0f;
	if (gSoftEnabled != 0 && gHasSceneDepth != 0)
	{
		uint depthWidth, depthHeight;
		gSceneDepth.GetDimensions(depthWidth, depthHeight);
		float2 pixel = min(input.position.xy, float2(depthWidth, depthHeight) - 1.0f);
		float sceneDepth = gSceneDepth.Load(int3(pixel, 0));
		float2 uv = input.position.xy / float2(depthWidth, depthHeight);
		float2 ndc = float2(uv.x * 2.0f - 1.0f, 1.0f - uv.y * 2.0f);
		float4 sceneView = mul(float4(ndc, sceneDepth, 1.0f), gInvProjection);
		float sceneViewZ = sceneView.z / sceneView.w;
		// SV_POSITION.w は 1/(ビュー空間の深度)
		float particleViewZ = rcp(input.position.w);
		float fade = saturate((sceneViewZ - particleViewZ) / max(gSoftDistance, kSoftMinDistance));
		softFade = isfinite(fade) ? fade : 1.0f;
	}

	float finalAlpha = saturate(gMaterial.color.a * textureColor.a * input.color.a * lerp(1.0f, rampColor.a, rampStrength) * softFade);
	if (!isfinite(finalAlpha) || finalAlpha <= 0.001f)
    {
        discard;
    }
	float4 baseColor = gMaterial.color * textureColor * input.color;
	baseColor.rgb = gRampMode == 0
		? baseColor.rgb * lerp(1.0f.xxx, rampColor.rgb, rampStrength)
		: lerp(baseColor.rgb, rampColor.rgb, rampStrength);
	output.color = saturate(baseColor);
	output.color.a = finalAlpha;

	// Distortion: 粒子の位置のシーンカラーを、ずらした位置から引き直して置き換える。
	// 描画前に撮ったシーンを読むので、歪みの上に別の粒子は映らない。合成は Alpha ブレンドで、
	// 粒子の透明度（形のマスク）がそのまま歪みの強さになる
	if (gDistortionEnabled != 0 && gHasSceneColor != 0)
	{
		uint colorWidth, colorHeight;
		gSceneColor.GetDimensions(colorWidth, colorHeight);
		float2 screenUV = input.position.xy / float2(colorWidth, colorHeight);

		float2 direction;
		if (gDistortionMode == 0 && gHasDistortionTexture != 0)
		{
			// 0.5 を中立にした RG を -1..1 にする
			direction = gDistortionTexture.SampleLevel(gSampler, transformedUV.xy, 0.0f).rg * 2.0f - 1.0f;
		}
		else
		{
			// 粒子の中心から外向き。縁に向かって大きくなる
			direction = (cellUV - 0.5f) * 2.0f;
		}
		float2 offsetUV = direction * gDistortionStrength * finalAlpha;
		float2 sampleUV = clamp(screenUV + offsetUV, 0.0f, 1.0f);
		output.color.rgb = gSceneColor.SampleLevel(gSampler, sampleUV, 0.0f).rgb;
	}

	// ディゾルブ: ノイズの低い所から消し、消える境目に縁の色を足す
	float3 dissolveEdgeEmission = 0.0f.xxx;
	if (gDissolveEnabled != 0)
	{
		float span = max(gDissolveEndAge - gDissolveStartAge, kDissolveMinSpan);
		float progress = saturate((input.dissolve.x + input.custom.x - gDissolveStartAge) / span);
		float2 noiseUV = input.texcoord * gDissolveNoiseScale;
		if (gDissolveRandomOffset != 0)
		{
			noiseUV += input.dissolve.y * kDissolveSeedOffset;
		}
		float noise = gDissolveHasNoiseTexture != 0
			? gDissolveNoise.SampleLevel(gSampler, noiseUV, 0.0f).r
			: DissolveProceduralNoise(noiseUV);
		// progress=0 で全部残り、progress=1 でノイズ値に関わらず全部消える
		float remain = noise - (progress * (1.0f + gDissolveEdgeWidth) - gDissolveEdgeWidth);
		if (remain <= 0.0f)
		{
			discard;
		}
		float edge = gDissolveEdgeWidth > 0.0f ? saturate(1.0f - remain / gDissolveEdgeWidth) : 0.0f;
		dissolveEdgeEmission = gDissolveEdgeColor * gDissolveEdgeIntensity * edge;
		output.color.rgb += dissolveEdgeEmission;
	}
#ifndef KCE_BLOOM_TARGET_DISABLED
	float3 emissiveMask = gMaterial.emissiveSource == 0 ? 1.0f.xxx :
		(gMaterial.emissiveSource == 1 ? textureColor.rgb : gEmissiveTexture.Sample(gSampler, transformedUV.xy).rgb);
	float3 emission = emissiveMask * gMaterial.emissiveColorIntensity.rgb * gMaterial.emissiveColorIntensity.a;
	if (!all(isfinite(emission)) || !isfinite(gMaterial.bloomContribution))
	{
		emission = 0.0f;
	}
	// ディゾルブの縁はエミッシブ有効時だけブルームにも乗せる
	emission += dissolveEdgeEmission;
	emission = clamp(emission, 0.0f, 64.0f);
	float contribution = saturate(gMaterial.bloomContribution);
	output.bloom = gMaterial.emissiveEnabled != 0
		? float4(emission * finalAlpha * contribution, finalAlpha)
		: 0.0f;
#endif

    return output;
}
