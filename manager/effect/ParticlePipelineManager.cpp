#include "ParticlePipelineManager.h"
#include "graphics/RenderFormats.h"

#include <cassert>
#include <chrono>

// system
#include "base/DirectXCommon.h"
#include "base/Logger.h"

namespace KCE
{
void ParticlePipelineManager::Initialize(DirectXCommon* dxCommon)
{
	const auto prewarmStart = std::chrono::steady_clock::now();
	dxCommon_ = dxCommon;
	particleVertexShader_ = dxCommon_->CompileSharder(L"Resources/shaders/Particle.VS.hlsl", L"vs_6_0");
	particlePixelShader_ = dxCommon_->CompileSharder(L"Resources/shaders/Particle.PS.hlsl", L"ps_6_0");
	particleSingleTargetPixelShader_ = dxCommon_->CompileSharder(L"Resources/shaders/ParticleSingleTarget.PS.hlsl", L"ps_6_0");
	ribbonVertexShader_ = dxCommon_->CompileSharder(L"Resources/shaders/Ribbon.VS.hlsl", L"vs_6_0");
	ribbonPixelShader_ = dxCommon_->CompileSharder(L"Resources/shaders/Ribbon.PS.hlsl", L"ps_6_0");
	ribbonSingleTargetPixelShader_ = dxCommon_->CompileSharder(L"Resources/shaders/RibbonSingleTarget.PS.hlsl", L"ps_6_0");
	assert(particleVertexShader_ && particlePixelShader_ && particleSingleTargetPixelShader_ &&
		ribbonVertexShader_ && ribbonPixelShader_ && ribbonSingleTargetPixelShader_);
	// 共通のルートシグネチャを生成
	CreateRootSignature();

	// 各ブレンドモードに対応するパイプラインステートを生成
	const BlendMode modes[] = { BlendMode::Alpha, BlendMode::Additive, BlendMode::Multiply,
		BlendMode::Subtractive, BlendMode::Screen, BlendMode::Darken, BlendMode::Lighten,
		BlendMode::ColorBurn, BlendMode::ColorDodge };
	for (const BlendMode mode : modes) {
		CreateGraphicsPipelineState(mode, false, true);
		CreateGraphicsPipelineState(mode, true, true);
		CreateGraphicsPipelineState(mode, false, false);
		CreateGraphicsPipelineState(mode, false, false, true);
	}

	// リボン用パイプラインを生成
	CreateRibbonRootSignature();
	for (const BlendMode mode : modes) {
		CreateRibbonPipelineState(mode, false, true);
		CreateRibbonPipelineState(mode, true, true);
		CreateRibbonPipelineState(mode, false, false);
	}
	prewarmMilliseconds_ = std::chrono::duration<double, std::milli>(
		std::chrono::steady_clock::now() - prewarmStart).count();
	Logger::Log("Particle selective-bloom PSO prewarm: " + std::to_string(prewarmMilliseconds_) + " ms (63 permutations)\n");
}

ID3D12PipelineState* ParticlePipelineManager::GetPipelineState(BlendMode mode, bool bloomEnabled) const
{
	const auto& pipelines = !selectiveBloomOutputEnabled_ ? singleTargetPipelines_
		: (bloomEnabled ? bloomPipelines_ : pipelines_);
	auto it = pipelines.find(mode);
	if (it != pipelines.end())
	{
		return it->second.Get();
	}
	const auto fallback = pipelines.find(BlendMode::Alpha);
	return fallback != pipelines.end() ? fallback->second.Get() : nullptr;
}

ID3D12PipelineState* ParticlePipelineManager::GetDisplayPipelineState(BlendMode mode) const
{
	auto it = displayPipelines_.find(mode);
	if (it == displayPipelines_.end()) it = displayPipelines_.find(BlendMode::Alpha);
	return it != displayPipelines_.end() ? it->second.Get() : nullptr;
}

void ParticlePipelineManager::CreateRootSignature()
{
	/*--------------[ ディスクリプタレンジの生成 ]-----------------*/

	// テクスチャ用のディスクリプタレンジ
	D3D12_DESCRIPTOR_RANGE descriptorRange[1] = {};
	descriptorRange[0].BaseShaderRegister = 0;
	descriptorRange[0].NumDescriptors = 1;
	descriptorRange[0].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
	descriptorRange[0].OffsetInDescriptorsFromTableStart = D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND;

	// インスタンシング用のディスクリプタレンジ
	D3D12_DESCRIPTOR_RANGE descriptorRangeForInstancing[1] = {};
	descriptorRangeForInstancing[0].BaseShaderRegister = 0;
	descriptorRangeForInstancing[0].NumDescriptors = 1;
	descriptorRangeForInstancing[0].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
	descriptorRangeForInstancing[0].OffsetInDescriptorsFromTableStart = D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND;

	/*--------------[ RootSignatureの生成 ]-----------------*/

	// RootSignature作成
	D3D12_ROOT_SIGNATURE_DESC descriptionRootSignature{};
	descriptionRootSignature.Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;

	// RootParameter作成（4つのルートパラメータを設定）
	D3D12_DESCRIPTOR_RANGE emissiveRange = descriptorRange[0];
	emissiveRange.BaseShaderRegister = 1;
	D3D12_DESCRIPTOR_RANGE dissolveNoiseRange = descriptorRange[0];
	dissolveNoiseRange.BaseShaderRegister = 2;
	D3D12_DESCRIPTOR_RANGE colorRampRange = descriptorRange[0];
	colorRampRange.BaseShaderRegister = 3;
	D3D12_DESCRIPTOR_RANGE sceneDepthRange = descriptorRange[0];
	sceneDepthRange.BaseShaderRegister = 4;
	D3D12_DESCRIPTOR_RANGE sceneColorRange = descriptorRange[0];
	sceneColorRange.BaseShaderRegister = 5;
	D3D12_DESCRIPTOR_RANGE distortionTextureRange = descriptorRange[0];
	distortionTextureRange.BaseShaderRegister = 6;
	D3D12_ROOT_PARAMETER rootParameters[13] = {};
	// マテリアル用CBV（PixelShaderで使用）
	rootParameters[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
	rootParameters[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
	rootParameters[0].Descriptor.ShaderRegister = 0;

	// インスタンシング用ディスクリプタテーブル（VertexShaderで使用）
	rootParameters[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
	rootParameters[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_VERTEX;
	rootParameters[1].DescriptorTable.pDescriptorRanges = descriptorRangeForInstancing;
	rootParameters[1].DescriptorTable.NumDescriptorRanges = _countof(descriptorRangeForInstancing);

	// テクスチャ用ディスクリプタテーブル（PixelShaderで使用）
	rootParameters[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
	rootParameters[2].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
	rootParameters[2].DescriptorTable.pDescriptorRanges = descriptorRange;
	rootParameters[2].DescriptorTable.NumDescriptorRanges = _countof(descriptorRange);

	// 追加の定数バッファ（PixelShaderで使用）
	rootParameters[3].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
	rootParameters[3].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
	rootParameters[3].Descriptor.RegisterSpace = 0;
	rootParameters[3].Descriptor.ShaderRegister = 1;
	rootParameters[4].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
	rootParameters[4].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
	rootParameters[4].DescriptorTable.pDescriptorRanges = &emissiveRange;
	rootParameters[4].DescriptorTable.NumDescriptorRanges = 1;

	// 描画するカメラのビュー定数（VertexShaderで使用）。ビューごとに差し替える
	rootParameters[kRootParamViewConstants].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
	rootParameters[kRootParamViewConstants].ShaderVisibility = D3D12_SHADER_VISIBILITY_VERTEX;
	rootParameters[kRootParamViewConstants].Descriptor.ShaderRegister = 0;

	// ディゾルブ用ノイズテクスチャ（PixelShaderで使用）
	rootParameters[kRootParamDissolveNoise].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
	rootParameters[kRootParamDissolveNoise].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
	rootParameters[kRootParamDissolveNoise].DescriptorTable.pDescriptorRanges = &dissolveNoiseRange;
	rootParameters[kRootParamDissolveNoise].DescriptorTable.NumDescriptorRanges = 1;

	// UVスクロールとカラーランプの設定（PixelShaderで使用）
	rootParameters[kRootParamLookConstants].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
	rootParameters[kRootParamLookConstants].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
	rootParameters[kRootParamLookConstants].Descriptor.ShaderRegister = 2;

	// カラーランプ用テクスチャ（PixelShaderで使用）
	rootParameters[kRootParamColorRamp].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
	rootParameters[kRootParamColorRamp].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
	rootParameters[kRootParamColorRamp].DescriptorTable.pDescriptorRanges = &colorRampRange;
	rootParameters[kRootParamColorRamp].DescriptorTable.NumDescriptorRanges = 1;

	// ビュー定数をピクセルシェーダーにも見せる（Soft Particle の逆射影行列など）。VS の b0 と同じバッファを結ぶ
	rootParameters[kRootParamSceneView].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
	rootParameters[kRootParamSceneView].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
	rootParameters[kRootParamSceneView].Descriptor.ShaderRegister = 3;

	// シーン深度（PixelShaderで使用）
	rootParameters[kRootParamSceneDepth].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
	rootParameters[kRootParamSceneDepth].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
	rootParameters[kRootParamSceneDepth].DescriptorTable.pDescriptorRanges = &sceneDepthRange;
	rootParameters[kRootParamSceneDepth].DescriptorTable.NumDescriptorRanges = 1;

	// 撮影したシーンカラー（PixelShaderで使用）
	rootParameters[kRootParamSceneColor].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
	rootParameters[kRootParamSceneColor].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
	rootParameters[kRootParamSceneColor].DescriptorTable.pDescriptorRanges = &sceneColorRange;
	rootParameters[kRootParamSceneColor].DescriptorTable.NumDescriptorRanges = 1;

	// Distortion の NormalMap 用テクスチャ（PixelShaderで使用）
	rootParameters[kRootParamDistortionTexture].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
	rootParameters[kRootParamDistortionTexture].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
	rootParameters[kRootParamDistortionTexture].DescriptorTable.pDescriptorRanges = &distortionTextureRange;
	rootParameters[kRootParamDistortionTexture].DescriptorTable.NumDescriptorRanges = 1;

	// サンプラーの設定
	D3D12_STATIC_SAMPLER_DESC staticSamplers[1] = {};
	staticSamplers[0].Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;        // バイリニアフィルタ
	staticSamplers[0].AddressU = D3D12_TEXTURE_ADDRESS_MODE_WRAP;     // 0～1の範囲外をリピート
	staticSamplers[0].AddressV = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
	staticSamplers[0].AddressW = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
	staticSamplers[0].ComparisonFunc = D3D12_COMPARISON_FUNC_NEVER;    // 比較しない
	staticSamplers[0].MaxLOD = D3D12_FLOAT32_MAX;                      // ありったけのMipmapを使う
	staticSamplers[0].ShaderRegister = 0;
	staticSamplers[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
	descriptionRootSignature.pStaticSamplers = staticSamplers;
	descriptionRootSignature.NumStaticSamplers = _countof(staticSamplers);

	descriptionRootSignature.pParameters = rootParameters;
	descriptionRootSignature.NumParameters = _countof(rootParameters);

	// シリアライズしてバイナリ化
	HRESULT hr;
	Microsoft::WRL::ComPtr<ID3DBlob> signatureBlob = nullptr;
	Microsoft::WRL::ComPtr<ID3DBlob> errorBlob = nullptr;
	hr = D3D12SerializeRootSignature(&descriptionRootSignature, D3D_ROOT_SIGNATURE_VERSION_1, &signatureBlob, &errorBlob);
	if (FAILED(hr))
	{
		Logger::Log(reinterpret_cast<char*>(errorBlob->GetBufferPointer()));
		assert(false);
	}
	// バイナリをもとに生成
	hr = dxCommon_->GetDevice()->CreateRootSignature(
		0,
		signatureBlob->GetBufferPointer(),
		signatureBlob->GetBufferSize(),
		IID_PPV_ARGS(&rootSignature_));
	assert(SUCCEEDED(hr));
}

void ParticlePipelineManager::CreateGraphicsPipelineState(BlendMode mode, bool bloomEnabled, bool bloomTargetEnabled, bool displayOutput)
{
	// ルートシグネチャは初期化時に生成済みとする
	HRESULT hr;

	/*--------------[ インプットレイアウトの設定 ]-----------------*/

	D3D12_INPUT_ELEMENT_DESC inputElementDescs[3] = {};
	// 位置
	inputElementDescs[0].SemanticName = "POSITION";
	inputElementDescs[0].SemanticIndex = 0;
	inputElementDescs[0].Format = DXGI_FORMAT_R32G32B32A32_FLOAT;
	inputElementDescs[0].AlignedByteOffset = D3D12_APPEND_ALIGNED_ELEMENT;

	// テクスチャ座標
	inputElementDescs[1].SemanticName = "TEXCOORD";
	inputElementDescs[1].SemanticIndex = 0;
	inputElementDescs[1].Format = DXGI_FORMAT_R32G32_FLOAT;
	inputElementDescs[1].AlignedByteOffset = D3D12_APPEND_ALIGNED_ELEMENT;

	// 法線
	inputElementDescs[2].SemanticName = "NORMAL";
	inputElementDescs[2].SemanticIndex = 0;
	inputElementDescs[2].Format = DXGI_FORMAT_R32G32B32_FLOAT;
	inputElementDescs[2].AlignedByteOffset = D3D12_APPEND_ALIGNED_ELEMENT;

	D3D12_INPUT_LAYOUT_DESC inputLayoutDesc{};
	inputLayoutDesc.pInputElementDescs = inputElementDescs;
	inputLayoutDesc.NumElements = _countof(inputElementDescs);

	/*--------------[ ブレンドステートの設定 ]-----------------*/

	D3D12_BLEND_DESC blendDesc{};
	blendDesc.RenderTarget[0].BlendEnable = TRUE;

	// ブレンドモードに応じてブレンドステートを設定
	switch (mode)
	{
	case BlendMode::Alpha:
		blendDesc.RenderTarget[0].SrcBlend = D3D12_BLEND_SRC_ALPHA;
		blendDesc.RenderTarget[0].DestBlend = D3D12_BLEND_INV_SRC_ALPHA;
		blendDesc.RenderTarget[0].BlendOp = D3D12_BLEND_OP_ADD;
		break;
	case BlendMode::Additive:
		blendDesc.RenderTarget[0].SrcBlend = D3D12_BLEND_SRC_ALPHA;
		blendDesc.RenderTarget[0].DestBlend = D3D12_BLEND_ONE;
		blendDesc.RenderTarget[0].BlendOp = D3D12_BLEND_OP_ADD;
		break;
	case BlendMode::Subtractive:
		blendDesc.RenderTarget[0].SrcBlend = D3D12_BLEND_SRC_ALPHA;
		blendDesc.RenderTarget[0].DestBlend = D3D12_BLEND_ONE;
		blendDesc.RenderTarget[0].BlendOp = D3D12_BLEND_OP_REV_SUBTRACT;
		break;
	case BlendMode::Multiply:
		blendDesc.RenderTarget[0].SrcBlend = D3D12_BLEND_DEST_COLOR;
		blendDesc.RenderTarget[0].DestBlend = D3D12_BLEND_ZERO;
		blendDesc.RenderTarget[0].BlendOp = D3D12_BLEND_OP_ADD;
		break;
	case BlendMode::Screen:
		blendDesc.RenderTarget[0].SrcBlend = D3D12_BLEND_ONE;
		blendDesc.RenderTarget[0].DestBlend = D3D12_BLEND_INV_SRC_COLOR;
		blendDesc.RenderTarget[0].BlendOp = D3D12_BLEND_OP_ADD;
		break;
	case BlendMode::Darken:
		blendDesc.RenderTarget[0].SrcBlend = D3D12_BLEND_ONE;
		blendDesc.RenderTarget[0].DestBlend = D3D12_BLEND_ONE;
		blendDesc.RenderTarget[0].BlendOp = D3D12_BLEND_OP_MIN;
		break;
	case BlendMode::Lighten:
		blendDesc.RenderTarget[0].SrcBlend = D3D12_BLEND_ONE;
		blendDesc.RenderTarget[0].DestBlend = D3D12_BLEND_ONE;
		blendDesc.RenderTarget[0].BlendOp = D3D12_BLEND_OP_MAX;
		break;
	case BlendMode::ColorBurn:
		blendDesc.RenderTarget[0].SrcBlend = D3D12_BLEND_ZERO;
		blendDesc.RenderTarget[0].DestBlend = D3D12_BLEND_INV_SRC_COLOR;
		blendDesc.RenderTarget[0].BlendOp = D3D12_BLEND_OP_ADD;
		break;
	case BlendMode::ColorDodge:
		blendDesc.RenderTarget[0].SrcBlend = D3D12_BLEND_ONE;
		blendDesc.RenderTarget[0].DestBlend = D3D12_BLEND_INV_SRC_COLOR;
		blendDesc.RenderTarget[0].BlendOp = D3D12_BLEND_OP_ADD;
		break;
	}
	blendDesc.RenderTarget[0].SrcBlendAlpha = D3D12_BLEND_ONE;
	blendDesc.RenderTarget[0].DestBlendAlpha = D3D12_BLEND_INV_SRC_ALPHA;
	blendDesc.RenderTarget[0].BlendOpAlpha = D3D12_BLEND_OP_ADD;
	blendDesc.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;

	/*--------------[ ラスタライザステートの設定 ]-----------------*/

	D3D12_RASTERIZER_DESC rasterizerDesc{};
	rasterizerDesc.CullMode = D3D12_CULL_MODE_NONE;   // カリングなし
	rasterizerDesc.FillMode = D3D12_FILL_MODE_SOLID; // ソリッド描画
	rasterizerDesc.DepthClipEnable = TRUE;

	/*--------------[ シェーダーのコンパイル ]-----------------*/

	Microsoft::WRL::ComPtr<IDxcBlob> vertexShaderBlob = particleVertexShader_;
	assert(vertexShaderBlob != nullptr);

	Microsoft::WRL::ComPtr<IDxcBlob> pixelShaderBlob = bloomTargetEnabled
		? particlePixelShader_ : particleSingleTargetPixelShader_;
	assert(pixelShaderBlob != nullptr);

	/*--------------[ 深度ステンシルステートの設定 ]-----------------*/

	D3D12_DEPTH_STENCIL_DESC depthStencilDesc{};
	depthStencilDesc.DepthEnable = true;
	depthStencilDesc.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO; // 深度書き込みを無効化（パーティクル用）
	depthStencilDesc.DepthFunc = D3D12_COMPARISON_FUNC_LESS_EQUAL;

	/*--------------[ パイプラインステートオブジェクトの生成 ]-----------------*/

	D3D12_GRAPHICS_PIPELINE_STATE_DESC graphicsPipelineStateDesc{};
	graphicsPipelineStateDesc.pRootSignature = rootSignature_.Get();
	graphicsPipelineStateDesc.InputLayout = inputLayoutDesc;
	graphicsPipelineStateDesc.VS = { vertexShaderBlob->GetBufferPointer(),vertexShaderBlob->GetBufferSize() };
	graphicsPipelineStateDesc.PS = { pixelShaderBlob->GetBufferPointer(),pixelShaderBlob->GetBufferSize() };
	graphicsPipelineStateDesc.BlendState = blendDesc;
	graphicsPipelineStateDesc.RasterizerState = rasterizerDesc;
	graphicsPipelineStateDesc.DepthStencilState = depthStencilDesc;
	graphicsPipelineStateDesc.DSVFormat = DXGI_FORMAT_D24_UNORM_S8_UINT;
	graphicsPipelineStateDesc.NumRenderTargets = bloomTargetEnabled ? 2 : 1;
	graphicsPipelineStateDesc.RTVFormats[0] = displayOutput ? kDisplayColorFormat : kSceneColorFormat;
	// 2D は描いた順に重ねるので深度を使わない
	if (displayOutput) graphicsPipelineStateDesc.DepthStencilState.DepthEnable = false;
	if (bloomTargetEnabled)
	{
		graphicsPipelineStateDesc.RTVFormats[1] = kSceneColorFormat;
	}
	graphicsPipelineStateDesc.BlendState.IndependentBlendEnable = TRUE;
	auto& bloomBlend = graphicsPipelineStateDesc.BlendState.RenderTarget[1];
	bloomBlend.BlendEnable = bloomEnabled ? TRUE : FALSE;
	bloomBlend.SrcBlend = D3D12_BLEND_ONE;
	bloomBlend.DestBlend = mode == BlendMode::Alpha ? D3D12_BLEND_INV_SRC_ALPHA : D3D12_BLEND_ONE;
	bloomBlend.BlendOp = D3D12_BLEND_OP_ADD;
	bloomBlend.SrcBlendAlpha = D3D12_BLEND_ONE;
	bloomBlend.DestBlendAlpha = D3D12_BLEND_ONE;
	bloomBlend.BlendOpAlpha = D3D12_BLEND_OP_ADD;
	bloomBlend.RenderTargetWriteMask = bloomEnabled ? D3D12_COLOR_WRITE_ENABLE_ALL : 0;
	graphicsPipelineStateDesc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
	graphicsPipelineStateDesc.SampleDesc.Count = 1;
	graphicsPipelineStateDesc.SampleMask = D3D12_DEFAULT_SAMPLE_MASK;

	Microsoft::WRL::ComPtr<ID3D12PipelineState> pipelineState;
	hr = dxCommon_->GetDevice()->CreateGraphicsPipelineState(&graphicsPipelineStateDesc, IID_PPV_ARGS(&pipelineState));
	assert(SUCCEEDED(hr));
	if (SUCCEEDED(hr)) ++psoCreationCount_;

	// 生成したパイプラインステートをマップに登録
	auto& target = displayOutput ? displayPipelines_
		: (!bloomTargetEnabled ? singleTargetPipelines_
			: (bloomEnabled ? bloomPipelines_ : pipelines_));
	target[mode] = pipelineState;
}

ID3D12PipelineState* ParticlePipelineManager::GetRibbonPipelineState(BlendMode mode, bool bloomEnabled) const
{
	const auto& pipelines = !selectiveBloomOutputEnabled_ ? ribbonSingleTargetPipelines_
		: (bloomEnabled ? ribbonBloomPipelines_ : ribbonPipelines_);
	auto it = pipelines.find(mode);
	if (it != pipelines.end())
	{
		return it->second.Get();
	}
	// Bloom有効状態を維持したAlphaへフォールバックする。
	auto defaultIt = pipelines.find(BlendMode::Alpha);
	if (defaultIt != pipelines.end())
	{
		return defaultIt->second.Get();
	}
	return nullptr;
}

void ParticlePipelineManager::CreateRibbonRootSignature()
{
	// テクスチャ用ディスクリプタレンジ
	D3D12_DESCRIPTOR_RANGE descriptorRange[1] = {};
	descriptorRange[0].BaseShaderRegister = 0;
	descriptorRange[0].NumDescriptors = 1;
	descriptorRange[0].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
	descriptorRange[0].OffsetInDescriptorsFromTableStart = D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND;

	D3D12_ROOT_SIGNATURE_DESC descriptionRootSignature{};
	descriptionRootSignature.Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;

	// RootParameter作成（3つ: ViewProjection CBV, Material CBV, Texture SRV）
	D3D12_DESCRIPTOR_RANGE emissiveRange = descriptorRange[0];
	emissiveRange.BaseShaderRegister = 1;
	D3D12_ROOT_PARAMETER rootParameters[4] = {};

	// ViewProjection CBV (b0) - VertexShader
	rootParameters[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
	rootParameters[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_VERTEX;
	rootParameters[0].Descriptor.ShaderRegister = 0;

	// Material CBV (b0) - PixelShader
	rootParameters[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
	rootParameters[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
	rootParameters[1].Descriptor.ShaderRegister = 0;

	// テクスチャ SRV (t0) - PixelShader
	rootParameters[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
	rootParameters[2].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
	rootParameters[2].DescriptorTable.pDescriptorRanges = descriptorRange;
	rootParameters[2].DescriptorTable.NumDescriptorRanges = 1;
	rootParameters[3].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
	rootParameters[3].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
	rootParameters[3].DescriptorTable.pDescriptorRanges = &emissiveRange;
	rootParameters[3].DescriptorTable.NumDescriptorRanges = 1;

	// サンプラー
	D3D12_STATIC_SAMPLER_DESC staticSamplers[1] = {};
	staticSamplers[0].Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
	staticSamplers[0].AddressU = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
	staticSamplers[0].AddressV = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
	staticSamplers[0].AddressW = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
	staticSamplers[0].ComparisonFunc = D3D12_COMPARISON_FUNC_NEVER;
	staticSamplers[0].MaxLOD = D3D12_FLOAT32_MAX;
	staticSamplers[0].ShaderRegister = 0;
	staticSamplers[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

	descriptionRootSignature.pParameters = rootParameters;
	descriptionRootSignature.NumParameters = _countof(rootParameters);
	descriptionRootSignature.pStaticSamplers = staticSamplers;
	descriptionRootSignature.NumStaticSamplers = _countof(staticSamplers);

	HRESULT hr;
	Microsoft::WRL::ComPtr<ID3DBlob> signatureBlob = nullptr;
	Microsoft::WRL::ComPtr<ID3DBlob> errorBlob = nullptr;
	hr = D3D12SerializeRootSignature(&descriptionRootSignature, D3D_ROOT_SIGNATURE_VERSION_1, &signatureBlob, &errorBlob);
	if (FAILED(hr))
	{
		Logger::Log(reinterpret_cast<char*>(errorBlob->GetBufferPointer()));
		assert(false);
	}

	hr = dxCommon_->GetDevice()->CreateRootSignature(
		0,
		signatureBlob->GetBufferPointer(),
		signatureBlob->GetBufferSize(),
		IID_PPV_ARGS(&ribbonRootSignature_));
	assert(SUCCEEDED(hr));
}

void ParticlePipelineManager::CreateRibbonPipelineState(BlendMode mode, bool bloomEnabled, bool bloomTargetEnabled)
{
	HRESULT hr;

	// インプットレイアウト (RibbonVertex: position(float3), texcoord(float2), color(float4))
	D3D12_INPUT_ELEMENT_DESC inputElementDescs[3] = {};
	inputElementDescs[0].SemanticName = "POSITION";
	inputElementDescs[0].SemanticIndex = 0;
	inputElementDescs[0].Format = DXGI_FORMAT_R32G32B32_FLOAT; // Vector3
	inputElementDescs[0].AlignedByteOffset = D3D12_APPEND_ALIGNED_ELEMENT;
	inputElementDescs[0].InputSlotClass = D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA;

	inputElementDescs[1].SemanticName = "TEXCOORD";
	inputElementDescs[1].SemanticIndex = 0;
	inputElementDescs[1].Format = DXGI_FORMAT_R32G32_FLOAT; // Vector2
	inputElementDescs[1].AlignedByteOffset = D3D12_APPEND_ALIGNED_ELEMENT;
	inputElementDescs[1].InputSlotClass = D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA;

	inputElementDescs[2].SemanticName = "COLOR";
	inputElementDescs[2].SemanticIndex = 0;
	inputElementDescs[2].Format = DXGI_FORMAT_R32G32B32A32_FLOAT; // Vector4
	inputElementDescs[2].AlignedByteOffset = D3D12_APPEND_ALIGNED_ELEMENT;
	inputElementDescs[2].InputSlotClass = D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA;

	D3D12_INPUT_LAYOUT_DESC inputLayoutDesc{};
	inputLayoutDesc.pInputElementDescs = inputElementDescs;
	inputLayoutDesc.NumElements = _countof(inputElementDescs);

	// ブレンドステート
	D3D12_BLEND_DESC blendDesc{};
	blendDesc.AlphaToCoverageEnable = FALSE;
	blendDesc.IndependentBlendEnable = FALSE;
	blendDesc.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
	blendDesc.RenderTarget[0].BlendEnable = TRUE;

	switch (mode)
	{
	case BlendMode::Alpha:
		// Premultiplied Alpha ブレンド（黒縁問題を防ぐ）
		blendDesc.RenderTarget[0].SrcBlend = D3D12_BLEND_ONE;  // 事前乗算済みなのでONE
		blendDesc.RenderTarget[0].BlendOp = D3D12_BLEND_OP_ADD;
		blendDesc.RenderTarget[0].DestBlend = D3D12_BLEND_INV_SRC_ALPHA;
		break;
	case BlendMode::Additive:
		blendDesc.RenderTarget[0].SrcBlend = D3D12_BLEND_ONE;  // 加算も事前乗算対応
		blendDesc.RenderTarget[0].BlendOp = D3D12_BLEND_OP_ADD;
		blendDesc.RenderTarget[0].DestBlend = D3D12_BLEND_ONE;
		break;
	case BlendMode::Subtractive:
		blendDesc.RenderTarget[0].SrcBlend = D3D12_BLEND_ONE;  // 減算も事前乗算対応
		blendDesc.RenderTarget[0].BlendOp = D3D12_BLEND_OP_REV_SUBTRACT;
		blendDesc.RenderTarget[0].DestBlend = D3D12_BLEND_ONE;
		break;
	case BlendMode::Multiply:
		blendDesc.RenderTarget[0].SrcBlend = D3D12_BLEND_DEST_COLOR; // 乗算
		blendDesc.RenderTarget[0].BlendOp = D3D12_BLEND_OP_ADD;
		blendDesc.RenderTarget[0].DestBlend = D3D12_BLEND_ZERO;
		break;
	case BlendMode::Screen:
		blendDesc.RenderTarget[0].SrcBlend = D3D12_BLEND_ONE; // スクリーン
		blendDesc.RenderTarget[0].BlendOp = D3D12_BLEND_OP_ADD;
		blendDesc.RenderTarget[0].DestBlend = D3D12_BLEND_INV_SRC_COLOR;
		break;
	case BlendMode::Darken:
		blendDesc.RenderTarget[0].SrcBlend = D3D12_BLEND_ONE;
		blendDesc.RenderTarget[0].BlendOp = D3D12_BLEND_OP_MIN;
		blendDesc.RenderTarget[0].DestBlend = D3D12_BLEND_ONE;
		break;
	case BlendMode::Lighten:
		blendDesc.RenderTarget[0].SrcBlend = D3D12_BLEND_ONE;
		blendDesc.RenderTarget[0].BlendOp = D3D12_BLEND_OP_MAX;
		blendDesc.RenderTarget[0].DestBlend = D3D12_BLEND_ONE;
		break;
	case BlendMode::ColorBurn:
		blendDesc.RenderTarget[0].SrcBlend = D3D12_BLEND_ZERO;
		blendDesc.RenderTarget[0].BlendOp = D3D12_BLEND_OP_ADD;
		blendDesc.RenderTarget[0].DestBlend = D3D12_BLEND_INV_SRC_COLOR;
		break;
	case BlendMode::ColorDodge:
		blendDesc.RenderTarget[0].SrcBlend = D3D12_BLEND_ONE;
		blendDesc.RenderTarget[0].BlendOp = D3D12_BLEND_OP_ADD;
		blendDesc.RenderTarget[0].DestBlend = D3D12_BLEND_INV_SRC_COLOR;
		break;
	default:
		// デフォルトもPremultiplied Alpha
		blendDesc.RenderTarget[0].SrcBlend = D3D12_BLEND_ONE;
		blendDesc.RenderTarget[0].BlendOp = D3D12_BLEND_OP_ADD;
		blendDesc.RenderTarget[0].DestBlend = D3D12_BLEND_INV_SRC_ALPHA;
		break;
	}
	blendDesc.RenderTarget[0].SrcBlendAlpha = D3D12_BLEND_ONE;
	blendDesc.RenderTarget[0].BlendOpAlpha = D3D12_BLEND_OP_ADD;
	blendDesc.RenderTarget[0].DestBlendAlpha = D3D12_BLEND_INV_SRC_ALPHA;

	// ラスタライザーステート
	D3D12_RASTERIZER_DESC rasterizerDesc{};
	rasterizerDesc.CullMode = D3D12_CULL_MODE_NONE; // 両面描画
	rasterizerDesc.FillMode = D3D12_FILL_MODE_SOLID;
	rasterizerDesc.DepthClipEnable = TRUE;

	// シェーダーコンパイル
	Microsoft::WRL::ComPtr<IDxcBlob> vertexShaderBlob = ribbonVertexShader_;
	assert(vertexShaderBlob != nullptr);

	Microsoft::WRL::ComPtr<IDxcBlob> pixelShaderBlob = bloomTargetEnabled
		? ribbonPixelShader_ : ribbonSingleTargetPixelShader_;
	assert(pixelShaderBlob != nullptr);

	// 深度ステンシルステート
	D3D12_DEPTH_STENCIL_DESC depthStencilDesc{};
	depthStencilDesc.DepthEnable = true;
	depthStencilDesc.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
	depthStencilDesc.DepthFunc = D3D12_COMPARISON_FUNC_LESS_EQUAL;

	// パイプラインステート
	D3D12_GRAPHICS_PIPELINE_STATE_DESC graphicsPipelineStateDesc{};
	graphicsPipelineStateDesc.pRootSignature = ribbonRootSignature_.Get();
	graphicsPipelineStateDesc.InputLayout = inputLayoutDesc;
	graphicsPipelineStateDesc.VS = { vertexShaderBlob->GetBufferPointer(), vertexShaderBlob->GetBufferSize() };
	graphicsPipelineStateDesc.PS = { pixelShaderBlob->GetBufferPointer(), pixelShaderBlob->GetBufferSize() };
	graphicsPipelineStateDesc.BlendState = blendDesc;
	graphicsPipelineStateDesc.RasterizerState = rasterizerDesc;
	graphicsPipelineStateDesc.DepthStencilState = depthStencilDesc;
	graphicsPipelineStateDesc.DSVFormat = DXGI_FORMAT_D24_UNORM_S8_UINT;
	graphicsPipelineStateDesc.NumRenderTargets = bloomTargetEnabled ? 2 : 1;
	graphicsPipelineStateDesc.RTVFormats[0] = kSceneColorFormat;
	if (bloomTargetEnabled)
	{
		graphicsPipelineStateDesc.RTVFormats[1] = kSceneColorFormat;
	}
	graphicsPipelineStateDesc.BlendState.IndependentBlendEnable = TRUE;
	auto& bloomBlend = graphicsPipelineStateDesc.BlendState.RenderTarget[1];
	bloomBlend.BlendEnable = bloomEnabled ? TRUE : FALSE;
	bloomBlend.SrcBlend = D3D12_BLEND_ONE;
	bloomBlend.DestBlend = mode == BlendMode::Alpha ? D3D12_BLEND_INV_SRC_ALPHA : D3D12_BLEND_ONE;
	bloomBlend.BlendOp = D3D12_BLEND_OP_ADD;
	bloomBlend.SrcBlendAlpha = D3D12_BLEND_ONE;
	bloomBlend.DestBlendAlpha = D3D12_BLEND_ONE;
	bloomBlend.BlendOpAlpha = D3D12_BLEND_OP_ADD;
	bloomBlend.RenderTargetWriteMask = bloomEnabled ? D3D12_COLOR_WRITE_ENABLE_ALL : 0;
	graphicsPipelineStateDesc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
	graphicsPipelineStateDesc.SampleDesc.Count = 1;
	graphicsPipelineStateDesc.SampleMask = D3D12_DEFAULT_SAMPLE_MASK;

	Microsoft::WRL::ComPtr<ID3D12PipelineState> pipelineState;
	hr = dxCommon_->GetDevice()->CreateGraphicsPipelineState(&graphicsPipelineStateDesc, IID_PPV_ARGS(&pipelineState));
	assert(SUCCEEDED(hr));
	if (SUCCEEDED(hr)) ++psoCreationCount_;

	auto& target = !bloomTargetEnabled ? ribbonSingleTargetPipelines_
		: (bloomEnabled ? ribbonBloomPipelines_ : ribbonPipelines_);
	target[mode] = pipelineState;
}
} // namespace KCE
