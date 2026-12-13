#include "SpriteRenderer.h"
#include <numbers>
#include "effects/particle/ParticleManager.h"
#include "manager/effect/ParticlePipelineManager.h"
#include "manager/scene/CameraManager.h"
#include "base/Camera.h"
#include "manager/system/SrvManager.h"
#include "manager/graphics/TextureManager.h"
#include "base/DirectXCommon.h"
#include "base/GraphicsTypes.h"
#include "base/Logger.h"
#include "effects/particle/diagnostics/ParticleDiagnostics.h"

namespace KCE
{
SpriteRenderer::~SpriteRenderer()
{
	if (instancingResource_)
	{
		instancingResource_->Unmap(0, nullptr);
		instancingResource_.Reset();
	}
	if (materialResource_)
	{
		materialResource_->Unmap(0, nullptr);
		materialResource_.Reset();
	}
	if (dissolveResource_)
	{
		dissolveResource_->Unmap(0, nullptr);
		dissolveResource_.Reset();
	}
	if (lookResource_)
	{
		lookResource_->Unmap(0, nullptr);
		lookResource_.Reset();
	}
	vertexResource_.Reset();

	// SRV解放
	if (instancingSrvIndex_ != SrvManager::kInvalidSrvIndex)
	{
		ParticleManager::GetInstance()->GetSrvManager()->Free(instancingSrvIndex_);
	}
}

void SpriteRenderer::Initialize(const std::string& texturePath)
{
	// デフォルトで白テクスチャをロード
	// 引数がある場合はそれをロード
	std::string path = texturePath.empty() ? "./Resources/uvChecker.png" : texturePath;
	texturePath_ = path;
	TextureManager::GetInstance()->LoadTexture(path);
	TextureManager::GetInstance()->TryGetTextureIndexByFilePath(path, textureIndex_);
	SetEmissiveTexture("");
	SetDissolveNoiseTexture("");
	SetColorRampTexture("");
	SetDistortionTexture("");

	auto* pm = ParticleManager::GetInstance();
	InitializeBuffers(pm->GetDxCommon(), pm->GetSrvManager());
}


void SpriteRenderer::InitializeBuffers(DirectXCommon* dxCommon, SrvManager* srvManager)
{
	D3D12_INDIRECT_ARGUMENT_DESC indirectArg{};
	indirectArg.Type = D3D12_INDIRECT_ARGUMENT_TYPE_DRAW;
	D3D12_COMMAND_SIGNATURE_DESC signatureDesc{};
	signatureDesc.ByteStride = sizeof(D3D12_DRAW_ARGUMENTS);
	signatureDesc.NumArgumentDescs = 1;
	signatureDesc.pArgumentDescs = &indirectArg;
	dxCommon->GetDevice()->CreateCommandSignature(&signatureDesc, nullptr, IID_PPV_ARGS(&drawCommandSignature_));
	materialResource_ = dxCommon->CreateBufferResource(sizeof(Material));
	materialResource_->Map(0, nullptr, reinterpret_cast<void**>(&materialData_));
	materialData_->color = Vector4(1.0f, 1.0f, 1.0f, 1.0f);
	materialData_->uvTransform = MakeIdentity4x4();
	materialData_->enableLighting = false;

	// ディゾルブ定数（b1）。毎フレーム Draw で書き換える
	dissolveResource_ = dxCommon->CreateBufferResource(sizeof(DissolveConstants));
	dissolveResource_->Map(0, nullptr, reinterpret_cast<void**>(&dissolveData_));
	*dissolveData_ = MakeDissolveConstants(dissolveSettings_, false);

	// UVスクロール／カラーランプ定数（b2）。毎フレーム Draw で書き換える
	lookResource_ = dxCommon->CreateBufferResource(sizeof(LookConstants));
	lookResource_->Map(0, nullptr, reinterpret_cast<void**>(&lookData_));
	*lookData_ = MakeLookConstants(uvScrollSettings_, colorRampSettings_, false, softParticleSettings_, distortionSettings_, false);

	// TRIANGLE_STRIP用の4頂点（順序: 左上, 右上, 左下, 右下）
	std::vector<VertexData> vertices = {
		{ { -1.0f,  1.0f, 0.0f, 1.0f }, { 0.0f, 0.0f }, { 0.0f, 0.0f, 1.0f } }, // 左上
		{ {  1.0f,  1.0f, 0.0f, 1.0f }, { 1.0f, 0.0f }, { 0.0f, 0.0f, 1.0f } }, // 右上
		{ { -1.0f, -1.0f, 0.0f, 1.0f }, { 0.0f, 1.0f }, { 0.0f, 0.0f, 1.0f } }, // 左下
		{ {  1.0f, -1.0f, 0.0f, 1.0f }, { 1.0f, 1.0f }, { 0.0f, 0.0f, 1.0f } }, // 右下
	};

	vertexResource_ = dxCommon->CreateBufferResource(sizeof(VertexData) * vertices.size());
	void* vertData = nullptr;
	vertexResource_->Map(0, nullptr, &vertData);
	std::memcpy(vertData, vertices.data(), sizeof(VertexData) * vertices.size());
	vertexResource_->Unmap(0, nullptr);

	vertexBufferView_.BufferLocation = vertexResource_->GetGPUVirtualAddress();
	vertexBufferView_.StrideInBytes = sizeof(VertexData);
	vertexBufferView_.SizeInBytes = static_cast<UINT>(sizeof(VertexData) * vertices.size());

	instancingResource_ = dxCommon->CreateBufferResource(sizeof(ParticleGPU) * kMaxParticles);
	instancingResource_->Map(0, nullptr, reinterpret_cast<void**>(&instancingData_));

	if (!srvManager->TryAllocate(instancingSrvIndex_))
	{
		Logger::Log("SpriteRenderer initialization failed: descriptor heap exhausted\n", Logger::LogLevel::Error);
		return;
	}
	srvManager->CreateSRVforStructuredBuffer(
		instancingSrvIndex_,
		instancingResource_.Get(),
		kMaxParticles,
		sizeof(ParticleGPU)
	);
}

void SpriteRenderer::Update(const std::vector<Particle>& particles, CameraManager* camera)
{
	ParticleScopeTimer timer(ParticleProfileScope::RendererUpdatePerCall);

	if (isGPUMode_)
	{
		instanceCount_ = 0;
		return;
	}

	if (particles.empty())
	{
		instanceCount_ = 0;
		return;
	}

	// ビルボードとViewProjectionは描画時のビュー定数で合成する。ここでカメラを使うのは距離ソートのときだけ
	instanceCount_ = 0;
	const std::vector<SortKey>* order = nullptr;
	if (sortByDistance_ && camera && camera->GetActiveCamera())
	{
		const Matrix4x4& cameraWorld = camera->GetActiveCamera()->GetWorldMatrix();
		order = &BuildBackToFrontOrder(particles,
			{ cameraWorld.m[3][0], cameraWorld.m[3][1], cameraWorld.m[3][2] },
			{ cameraWorld.m[2][0], cameraWorld.m[2][1], cameraWorld.m[2][2] });
	}
	const size_t count = order ? order->size() : particles.size();
	for (size_t i = 0; i < count; ++i)
	{
		if (instanceCount_ >= kMaxParticles) break;
		const Particle& particle = order ? particles[(*order)[i].index] : particles[i];
		if (!particle.IsAlive()) continue;

		UpdateInstanceData(particle);
		++instanceCount_;
	}
}

void SpriteRenderer::SetTexture(const std::string& texturePath)
{
	auto* textures = TextureManager::GetInstance();
	textures->LoadTexture(texturePath);
	uint32_t newIndex = SrvManager::kInvalidSrvIndex;
	if (!textures->TryGetTextureIndexByFilePath(texturePath, newIndex)) return;
	texturePath_ = texturePath;
	textureIndex_ = newIndex;
}

void SpriteRenderer::SetEmissiveTexture(const std::string& texturePath)
{
	emissiveTexturePath_ = texturePath;
	// Emissive texture未指定時は、全経路で共有する無発光テクスチャを使用する。
	const std::string fallback = "./Resources/textures/emissive_black_1x1.png";
	const std::string path = emissiveTexturePath_.empty() || !TextureManager::GetInstance()->CheckTextureExists(emissiveTexturePath_) ? fallback : emissiveTexturePath_;
	TextureManager::GetInstance()->LoadTextureLinear(path);
	emissiveTextureIndex_ = TextureManager::GetInstance()->GetLinearTextureIndexByFilePath(path);
}

void SpriteRenderer::SetDissolveNoiseTexture(const std::string& texturePath)
{
	dissolveNoiseTexturePath_ = texturePath;
	auto* textures = TextureManager::GetInstance();
	// 未指定や読み込み失敗のときは、無発光テクスチャを仮に結んでシェーダー内のノイズに任せる
	const std::string fallback = "./Resources/textures/emissive_black_1x1.png";
	hasDissolveNoiseTexture_ = !texturePath.empty() && textures->CheckTextureExists(texturePath);
	const std::string path = hasDissolveNoiseTexture_ ? texturePath : fallback;
	textures->LoadTextureLinear(path);
	dissolveNoiseTextureIndex_ = textures->GetLinearTextureIndexByFilePath(path);
}

void SpriteRenderer::SetColorRampTexture(const std::string& texturePath)
{
	colorRampTexturePath_ = texturePath;
	auto* textures = TextureManager::GetInstance();
	// ランプは色なのでベーステクスチャと同じ読み方（sRGB）で読む。失敗時は無発光テクスチャを仮に結んで無効にする
	uint32_t index = SrvManager::kInvalidSrvIndex;
	hasColorRampTexture_ = false;
	if (!texturePath.empty())
	{
		textures->LoadTexture(texturePath);
		hasColorRampTexture_ = textures->TryGetTextureIndexByFilePath(texturePath, index);
	}
	if (!hasColorRampTexture_)
	{
		const std::string fallback = "./Resources/textures/emissive_black_1x1.png";
		textures->LoadTextureLinear(fallback);
		index = textures->GetLinearTextureIndexByFilePath(fallback);
	}
	colorRampTextureIndex_ = index;
}

void SpriteRenderer::SetDistortionTexture(const std::string& texturePath)
{
	distortionTexturePath_ = texturePath;
	auto* textures = TextureManager::GetInstance();
	// 法線マップは数値なので線形で読む。未指定や失敗のときは、無発光テクスチャを仮に結んで Radial として動かす
	const std::string fallback = "./Resources/textures/emissive_black_1x1.png";
	hasDistortionTexture_ = !texturePath.empty() && textures->CheckTextureExists(texturePath);
	const std::string path = hasDistortionTexture_ ? texturePath : fallback;
	textures->LoadTextureLinear(path);
	distortionTextureIndex_ = textures->GetLinearTextureIndexByFilePath(path);
}

void SpriteRenderer::Draw(DirectXCommon* dxCommon, SrvManager* srvManager, D3D12_GPU_VIRTUAL_ADDRESS viewConstants)
{
	const uint32_t particleSrvIndex = isGPUMode_ ? gpuSrvIndex_ : instancingSrvIndex_;
	if (!srvManager || !srvManager->IsAllocated(particleSrvIndex) || !srvManager->IsAllocated(textureIndex_)) return;
	ParticleScopeTimer timer(ParticleProfileScope::RendererDrawRecordingPerCall);

	if (materialData_)
	{
		materialData_->color = tintColor_;
		materialData_->emissiveColorIntensity = { emissiveSettings_.color.x, emissiveSettings_.color.y, emissiveSettings_.color.z, emissiveSettings_.intensity };
		materialData_->emissiveEnabled = emissiveSettings_.enabled ? 1u : 0u;
		materialData_->emissiveSource = static_cast<uint32_t>(emissiveSettings_.source);
		materialData_->bloomContribution = emissiveSettings_.bloomContribution;
	}

	uint32_t drawCount = isGPUMode_ ? gpuParticleCount_ : instanceCount_;
	if (drawCount == 0) return;
	if (viewConstants == 0) return;
	if (!dissolveResource_ || !srvManager->IsAllocated(dissolveNoiseTextureIndex_)) return;
	if (!lookResource_ || !srvManager->IsAllocated(colorRampTextureIndex_) || !srvManager->IsAllocated(distortionTextureIndex_)) return;

	// ディゾルブ設定をGPUへ
	*dissolveData_ = MakeDissolveConstants(dissolveSettings_, hasDissolveNoiseTexture_);
	*lookData_ = MakeLookConstants(uvScrollSettings_, colorRampSettings_, hasColorRampTexture_, softParticleSettings_, distortionSettings_, hasDistortionTexture_);

	// コマンドリスト取得
	auto commandList = dxCommon->GetCommandList();
	auto pipelineManager = ParticleManager::GetInstance()->GetPipelineManager();

	// パイプライン設定
	commandList->SetPipelineState(pipelineManager->GetPipelineState(blendMode_, emissiveSettings_.enabled));
	commandList->SetGraphicsRootSignature(pipelineManager->GetRootSignature());

	// プリミティブトポロジ設定
	commandList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);

	// 頂点バッファ設定 (SpriteRendererはVB不要だが、一応セットするならここ)
	D3D12_VERTEX_BUFFER_VIEW vbView{};
	vbView.BufferLocation = vertexResource_->GetGPUVirtualAddress();
	vbView.SizeInBytes = sizeof(VertexData) * 4;
	vbView.StrideInBytes = sizeof(VertexData);
    
    commandList->IASetVertexBuffers(0, 1, &vbView);

	// マテリアル (Slot 0 - CBV)
	commandList->SetGraphicsRootConstantBufferView(0, materialResource_->GetGPUVirtualAddress());

	// テクスチャ (Slot 2)
	commandList->SetGraphicsRootDescriptorTable(2, srvManager->GetGPUDescriptorHandle(textureIndex_));
	commandList->SetGraphicsRootDescriptorTable(4, srvManager->GetGPUDescriptorHandle(emissiveTextureIndex_));
	commandList->SetGraphicsRootConstantBufferView(ParticlePipelineManager::kRootParamDissolveConstants, dissolveResource_->GetGPUVirtualAddress());
	commandList->SetGraphicsRootDescriptorTable(ParticlePipelineManager::kRootParamDissolveNoise, srvManager->GetGPUDescriptorHandle(dissolveNoiseTextureIndex_));
	commandList->SetGraphicsRootConstantBufferView(ParticlePipelineManager::kRootParamLookConstants, lookResource_->GetGPUVirtualAddress());
	commandList->SetGraphicsRootDescriptorTable(ParticlePipelineManager::kRootParamColorRamp, srvManager->GetGPUDescriptorHandle(colorRampTextureIndex_));
	// ビュー定数をPSにも結ぶ。シーン深度が無いビューでは、無発光テクスチャを仮に結んでPS側で無効にする（hasSceneDepth=0）
	commandList->SetGraphicsRootConstantBufferView(ParticlePipelineManager::kRootParamSceneView, viewConstants);
	const uint32_t sceneDepthIndex = pipelineManager->HasSceneDepth() ? pipelineManager->GetSceneDepthSrvIndex() : emissiveTextureIndex_;
	commandList->SetGraphicsRootDescriptorTable(ParticlePipelineManager::kRootParamSceneDepth, srvManager->GetGPUDescriptorHandle(sceneDepthIndex));
	// 撮影したシーンカラー。無いビューでは無発光テクスチャを仮に結び、PS側で無効にする（hasSceneColor=0）
	const uint32_t sceneColorIndex = pipelineManager->HasSceneColor() ? pipelineManager->GetSceneColorSrvIndex() : emissiveTextureIndex_;
	commandList->SetGraphicsRootDescriptorTable(ParticlePipelineManager::kRootParamSceneColor, srvManager->GetGPUDescriptorHandle(sceneColorIndex));
	commandList->SetGraphicsRootDescriptorTable(ParticlePipelineManager::kRootParamDistortionTexture, srvManager->GetGPUDescriptorHandle(distortionTextureIndex_));

	// インスタンシングデータ (Slot 1 - VertexShader用)
	commandList->SetGraphicsRootDescriptorTable(1, srvManager->GetGPUDescriptorHandle(particleSrvIndex));
	// 描画するビューのカメラ（VertexShader用）
	commandList->SetGraphicsRootConstantBufferView(ParticlePipelineManager::kRootParamViewConstants, viewConstants);

	// 描画
	if (isGPUMode_ && gpuDrawArguments_ && drawCommandSignature_)
	{
		commandList->ExecuteIndirect(drawCommandSignature_.Get(), 1, gpuDrawArguments_, 0, nullptr, 0);
	}
	else
	{
		commandList->DrawInstanced(4, drawCount, 0, 0);
	}
}

void SpriteRenderer::SetGPUMode(bool enable, uint32_t srvIndex, uint32_t count, ID3D12Resource* drawArguments)
{
	isGPUMode_ = enable;
	gpuSrvIndex_ = srvIndex;
	gpuParticleCount_ = count;
	gpuDrawArguments_ = drawArguments;
}

void SpriteRenderer::UpdateInstanceData(const Particle& particle)
{
	// ビルボード時は頂点シェーダーが「スケール・Z回転」の後にカメラの回転を挟む
	Matrix4x4 worldMatrix = MakeScaleMatrix(particle.scale) * MakeRotateZMatrix(particle.rotation.z) * MakeTranslateMatrix(particle.position);

	if (instancingData_)
	{
		instancingData_[instanceCount_].world = worldMatrix;
		instancingData_[instanceCount_].color = particle.color;
		instancingData_[instanceCount_].uvOffsetScale = MakeSheetUvOffsetScale(particle.spriteIndex, sheetColumns_, sheetRows_);
		instancingData_[instanceCount_].billboard = isBillboard_ ? 1u : 0u;
		instancingData_[instanceCount_].age01 = (std::clamp)(particle.NormalizedAge(), 0.0f, 1.0f);
		instancingData_[instanceCount_].seed = ParticleSeed01(particle.id);
		instancingData_[instanceCount_].customData0 = particle.customData0;
		instancingData_[instanceCount_].customData1 = particle.customData1;
	}
}
} // namespace KCE
