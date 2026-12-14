#include "graphics/npr/OutlineRenderer.h"
#include "manager/editor/EditorWidgets.h"

#include "DirectXTex/d3dx12.h"
#include "base/DirectXCommon.h"
#include "base/Logger.h"
#include "graphics/FrameConstantAllocator.h"
#include "graphics/RenderFormats.h"
#include "manager/editor/SettingsJson.h"
#include "manager/editor/SettingsStore.h"

#ifdef USE_IMGUI
#include "externals/imgui/imgui.h"
#include "manager/editor/DebugUIManager.h"
#endif

namespace KCE
{
namespace
{
// ルートパラメータ 0〜3 は GBufferPipeline と同じ並びにする（各オブジェクトの DrawGBuffer がそのまま使えるように）
/** @brief 0: 座標変換（b0, VS） */
/** @brief 1: カメラ（b1） */
/** @brief 2: 材質（b2, PS） */
/** @brief 3: テクスチャ（t0, PS） */
/** @brief ルートパラメータ: 輪郭の定数（b3） */
constexpr UINT kRootParamConstants = 4;
constexpr UINT kRootParamCount = 5;

// G-Buffer の深度フォーマット（GBufferPipeline の DSVFormat と同じ）
constexpr DXGI_FORMAT kDepthFormat = DXGI_FORMAT_D24_UNORM_S8_UINT;
} // namespace

OutlineRenderer::~OutlineRenderer()
{
#ifdef USE_IMGUI
	if (DebugUIManager::HasInstance())
	{
		DebugUIManager::GetInstance()->Unregister(this);
	}
#endif
}

void OutlineRenderer::Initialize(DirectXCommon* dxCommon)
{
	dxCommon_ = dxCommon;

	std::string error;
	if (!CreateRootSignature(error) || !CreatePipeline(error))
	{
		// 失敗してもアプリは止めない。線が描かれないだけにする
		Logger::Log("OutlineRenderer: 初期化に失敗しました\n" + error + "\n", Logger::LogLevel::Error);
	}
}

bool OutlineRenderer::CreateRootSignature(std::string& outError)
{
	CD3DX12_DESCRIPTOR_RANGE textureRange{};
	textureRange.Init(D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 0);

	CD3DX12_ROOT_PARAMETER rootParams[kRootParamCount]{};
	rootParams[0].InitAsConstantBufferView(0, 0, D3D12_SHADER_VISIBILITY_VERTEX);
	rootParams[1].InitAsConstantBufferView(1, 0, D3D12_SHADER_VISIBILITY_ALL);
	rootParams[2].InitAsConstantBufferView(2, 0, D3D12_SHADER_VISIBILITY_PIXEL);
	rootParams[3].InitAsDescriptorTable(1, &textureRange, D3D12_SHADER_VISIBILITY_PIXEL);
	rootParams[kRootParamConstants].InitAsConstantBufferView(3, 0, D3D12_SHADER_VISIBILITY_ALL);

	// アルファテスト用（G-Buffer と同じ見た目で抜くため、サンプラーも合わせる）
	CD3DX12_STATIC_SAMPLER_DESC sampler(0, D3D12_FILTER_MIN_MAG_MIP_LINEAR,
		D3D12_TEXTURE_ADDRESS_MODE_WRAP, D3D12_TEXTURE_ADDRESS_MODE_WRAP, D3D12_TEXTURE_ADDRESS_MODE_WRAP);
	sampler.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

	CD3DX12_ROOT_SIGNATURE_DESC desc{};
	desc.Init(_countof(rootParams), rootParams, 1, &sampler, D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT);

	Microsoft::WRL::ComPtr<ID3DBlob> signatureBlob;
	Microsoft::WRL::ComPtr<ID3DBlob> errorBlob;
	if (FAILED(D3D12SerializeRootSignature(&desc, D3D_ROOT_SIGNATURE_VERSION_1, &signatureBlob, &errorBlob)))
	{
		outError = errorBlob ? static_cast<const char*>(errorBlob->GetBufferPointer()) : "ルートシグネチャのシリアライズに失敗";
		return false;
	}
	if (FAILED(dxCommon_->GetDevice()->CreateRootSignature(0, signatureBlob->GetBufferPointer(), signatureBlob->GetBufferSize(), IID_PPV_ARGS(&rootSignature_))))
	{
		outError = "ルートシグネチャの生成に失敗";
		return false;
	}
	return true;
}

bool OutlineRenderer::CreatePipeline(std::string& outError)
{
	if (!rootSignature_)
	{
		outError = "ルートシグネチャがありません";
		return false;
	}

	auto vs = dxCommon_->TryCompileShader(L"Resources/shaders/OutlineHull.VS.hlsl", L"vs_6_0", &outError);
	if (!vs) { return false; }
	auto ps = dxCommon_->TryCompileShader(L"Resources/shaders/OutlineHull.PS.hlsl", L"ps_6_0", &outError);
	if (!ps) { return false; }

	// スロット0は G-Buffer と同じ頂点（位置・UV）。押し出しの向きは、スロット1の法線（同じ位置で平均したもの）を読む。
	// スロット1の頂点は VertexData と同じ並びなので、法線はその先頭から位置(16)+UV(8)の後ろにある
	constexpr UINT kSmoothNormalOffset = 24;
	D3D12_INPUT_ELEMENT_DESC inputLayout[] = {
		{ "POSITION", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, D3D12_APPEND_ALIGNED_ELEMENT, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
		{ "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, D3D12_APPEND_ALIGNED_ELEMENT, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
		{ "NORMAL", 1, DXGI_FORMAT_R32G32B32_FLOAT, 1, kSmoothNormalOffset, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
	};

	D3D12_GRAPHICS_PIPELINE_STATE_DESC desc{};
	desc.pRootSignature = rootSignature_.Get();
	desc.VS = { vs->GetBufferPointer(), vs->GetBufferSize() };
	desc.PS = { ps->GetBufferPointer(), ps->GetBufferSize() };
	desc.InputLayout = { inputLayout, _countof(inputLayout) };
	desc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
	desc.NumRenderTargets = 1;
	desc.RTVFormats[0] = kSceneColorFormat;
	desc.DSVFormat = kDepthFormat;
	desc.SampleDesc.Count = 1;
	desc.SampleMask = UINT_MAX;
	desc.BlendState = CD3DX12_BLEND_DESC(D3D12_DEFAULT);
	desc.RasterizerState = CD3DX12_RASTERIZER_DESC(D3D12_DEFAULT);
	// 表の面を捨てて裏面だけ描く。これが背面法の肝
	desc.RasterizerState.CullMode = D3D12_CULL_MODE_FRONT;

	// 深度は読むだけ。本体より奥にある殻のうち、本体からはみ出た部分だけが残る
	desc.DepthStencilState.DepthEnable = TRUE;
	desc.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
	desc.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_LESS_EQUAL;
	desc.DepthStencilState.StencilEnable = FALSE;

	Microsoft::WRL::ComPtr<ID3D12PipelineState> pipeline;
	if (FAILED(dxCommon_->GetDevice()->CreateGraphicsPipelineState(&desc, IID_PPV_ARGS(&pipeline))))
	{
		outError = "アウトラインのパイプラインの生成に失敗";
		return false;
	}

	pipelineState_ = pipeline;
	return true;
}

bool OutlineRenderer::ReloadShaders(std::string& outError)
{
	return CreatePipeline(outError);
}

bool OutlineRenderer::BeginDraw(uint32_t screenWidth, uint32_t screenHeight, D3D12_CPU_DESCRIPTOR_HANDLE sceneColorRtv,
	D3D12_CPU_DESCRIPTOR_HANDLE dsv, FrameConstantAllocator* allocator)
{
	if (!settings_.enabled || !pipelineState_ || !allocator || screenWidth == 0 || screenHeight == 0)
	{
		return false;
	}

	auto allocation = allocator->Allocate(sizeof(ConstantsForGPU));
	if (!allocation.cpuAddress)
	{
		return false;
	}

	ConstantsForGPU constants{};
	constants.screenSize = { static_cast<float>(screenWidth), static_cast<float>(screenHeight) };
	constants.width = settings_.width;
	constants.color = settings_.color;
	*static_cast<ConstantsForGPU*>(allocation.cpuAddress) = constants;

	auto* commandList = dxCommon_->GetCommandList();
	commandList->OMSetRenderTargets(1, &sceneColorRtv, FALSE, &dsv);
	commandList->SetGraphicsRootSignature(rootSignature_.Get());
	commandList->SetPipelineState(pipelineState_.Get());
	commandList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
	commandList->SetGraphicsRootConstantBufferView(kRootParamConstants, allocation.gpuAddress);
	return true;
}

void OutlineRenderer::RegisterSettings()
{
	SettingsStore::GetInstance()->RegisterItem(this, "outline",
		[this]()
		{
			return nlohmann::json{ { "enabled", settings_.enabled }, { "width", settings_.width },
				{ "color", { settings_.color.x, settings_.color.y, settings_.color.z } } };
		},
		[this](const nlohmann::json& json)
		{
			SettingsJson::Read(json, "enabled", settings_.enabled);
			SettingsJson::Read(json, "width", settings_.width);
			SettingsJson::Read(json, "color", settings_.color);
		});
}

#ifdef USE_IMGUI
void OutlineRenderer::RegisterDebugUI()
{
	DebugUIManager::GetInstance()->RegisterSettingsPage(this, "レンダリング", "アウトライン", [this]() { DrawImGui(); });
}

void OutlineRenderer::DrawImGui()
{
	ImGui::TextDisabled("線を引くかは素材ごと（SetOutlineStrength）。既定は 0");
	ImGui::TextDisabled("ディファードで描くオブジェクトの外側のシルエットだけに効く");
	ImGui::Separator();
	ImGui::Checkbox(KCE::EditorWidgets::Property("有効"), &settings_.enabled);
	ImGui::DragFloat(KCE::EditorWidgets::Property("太さ"), &settings_.width, 0.05f, 0.5f, 16.0f, "%.2f px");
	ImGui::ColorEdit3(KCE::EditorWidgets::Property("色"), &settings_.color.x);
	if (ImGui::Button("リセット"))
	{
		const bool enabled = settings_.enabled;
		settings_ = Settings{};
		settings_.enabled = enabled;
	}
}
#endif
} // namespace KCE
