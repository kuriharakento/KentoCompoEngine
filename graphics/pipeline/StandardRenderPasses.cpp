#include "graphics/pipeline/StandardRenderPasses.h"

#include "base/Camera.h"
#include "base/DirectXCommon.h"
#include "base/RenderTexture.h"
#include "editor/SpriteAnimationEditor.h"
#include "effects/particle/ParticleManager.h"
#include "graphics/2d/SpriteCommon.h"
#include "graphics/2d/TextOverlay.h"
#include "graphics/2d/SpriteLayer.h"
#include "graphics/text/Text3DRenderer.h"
#include "graphics/3d/Object3dCommon.h"
#include "graphics/3d/Skybox.h"
#include "graphics/deferred/DeferredRenderer.h"
#include "graphics/deferred/GBuffer.h"
#include "graphics/atmosphere/BeamRenderer.h"
#include "graphics/atmosphere/FogRenderer.h"
#include "graphics/atmosphere/VolumetricLightRenderer.h"
#include "graphics/postfx/DepthOfFieldRenderer.h"
#include "graphics/postfx/FxaaRenderer.h"
#include "graphics/view/PlanarReflection.h"
#include "graphics/npr/OutlineRenderer.h"
#include "graphics/view/RenderView.h"
#include "graphics/shadow/ShadowMapPipeline.h"
#include "gameobject/base/GameObject.h"
#include "gameobject/manager/GameObjectManager.h"
#include "manager/effect/PostProcessManager.h"
#include "manager/effect/ParticlePipelineManager.h"
#include "manager/graphics/LineManager.h"
#include "manager/graphics/ShadowMapManager.h"
#include "manager/scene/CameraManager.h"
#include "manager/scene/LightManager.h"
#include "manager/system/SrvManager.h"
#include "scene/manager/SceneManager.h"

namespace KCE
{
namespace
{
/** @brief シャドウ行列のCBVを差すルートパラメータ番号 */
constexpr UINT kRootParamShadowMatrix = 10;
/** @brief カスケードシャドウデータのCBVを差すルートパラメータ番号 */
constexpr UINT kRootParamCascadeShadowData = 11;
/** @brief カスケードシャドウマップのSRVを差す先頭のルートパラメータ番号（t6〜t9） */
constexpr UINT kRootParamCascadeShadowSrvBase = 12;
/** @brief シャドウマップ描画時に行列を差すルートパラメータ番号 */
constexpr UINT kRootParamShadowPassMatrix = 0;
constexpr uint64_t kShadowHashOffset = 14695981039346656037ull;
constexpr uint64_t kShadowHashPrime = 1099511628211ull;

void HashShadowBytes(uint64_t& hash, const void* data, size_t size)
{
	const auto* bytes = static_cast<const uint8_t*>(data);
	for (size_t index = 0; index < size; ++index)
	{
		hash ^= bytes[index];
		hash *= kShadowHashPrime;
	}
}

template<class Value>
void HashShadowValue(uint64_t& hash, const Value& value)
{
	HashShadowBytes(hash, &value, sizeof(value));
}

void HashShadowCaster(uint64_t& hash, const GameObject& object, bool& hasAnimatedCaster)
{
	const auto* renderable = object.GetRenderable3d();
	const bool isActive = object.IsActive() && !object.IsPendingDestroy();
	bool castsShadow = renderable != nullptr;
	if (const auto* object3d = object.GetObject3d())
	{
		castsShadow = object3d->GetCastShadow();
	}

	HashShadowValue(hash, &object);
	HashShadowValue(hash, renderable);
	HashShadowValue(hash, isActive);
	HashShadowValue(hash, castsShadow);
	if (isActive && castsShadow)
	{
		HashShadowValue(hash, object.GetPosition());
		HashShadowValue(hash, object.GetRotation());
		HashShadowValue(hash, object.GetScale());
		HashShadowValue(hash, object.GetModel());
		hasAnimatedCaster = hasAnimatedCaster || object.GetSkinnedObject3d() != nullptr;
	}

	// コンポーネントが持つスキンモデルも動く影の元
	for (const auto* renderer : object.GetRenderableComponents())
	{
		if (isActive && renderer->GetCastShadow() && dynamic_cast<const SkinnedObject3d*>(renderer->GetRenderable3d()))
		{
			hasAnimatedCaster = true;
		}
	}

	for (const auto& [name, child] : object.GetChildren())
	{
		if (child)
		{
			HashShadowCaster(hash, *child, hasAnimatedCaster);
		}
	}
}

uint64_t GetShadowCasterState(bool& hasAnimatedCaster)
{
	uint64_t hash = kShadowHashOffset;
	hasAnimatedCaster = false;
	if (!GameObjectManager::HasInstance())
	{
		return hash;
	}

	const auto& objects = GameObjectManager::GetInstance()->GetGameObjects();
	HashShadowValue(hash, objects.size());
	for (const GameObject* object : objects)
	{
		if (object)
		{
			HashShadowCaster(hash, *object, hasAnimatedCaster);
		}
	}
	return hash;
}

uint64_t GetSpotLightShadowState(const CPUSpotLight& light)
{
	uint64_t hash = kShadowHashOffset;
	HashShadowValue(hash, light.gpuData.position);
	HashShadowValue(hash, light.gpuData.direction);
	HashShadowValue(hash, light.gpuData.distance);
	HashShadowValue(hash, light.gpuData.cosAngle);
	return hash;
}
/** @brief ポイントライトのキューブマップの面数 */
constexpr uint32_t kPointLightFaceCount = 6;
} // namespace

void ApplyCommon3DRenderingSetting(const RenderPassContext& ctx)
{
	if (ctx.objectCommon)
	{
		ctx.objectCommon->CommonRenderingSetting();
	}

	if (!ctx.shadowMapManager || !ctx.shadowMapManager->HasCascadeShadowMaps() || !ctx.srvManager)
	{
		return;
	}

	auto& cascadeShadowMap = ctx.shadowMapManager->GetCascadeShadowMap();

	// 4つのカスケードシャドウマップSRVをバインドする
	for (uint32_t i = 0; i < ShadowMapConfig::kCascadeCount; ++i)
	{
		ctx.srvManager->SetGraphicsRootDescriptorTable(kRootParamCascadeShadowSrvBase + i, cascadeShadowMap.srvIndices[i]);
	}

	if (!ctx.lightManager || !ctx.dxCommon)
	{
		return;
	}

	const D3D12_GPU_VIRTUAL_ADDRESS cascadeDataAddress = ctx.lightManager->GetCascadeShadowDataGPUAddress();
	if (cascadeDataAddress != 0)
	{
		ctx.dxCommon->GetCommandList()->SetGraphicsRootConstantBufferView(kRootParamCascadeShadowData, cascadeDataAddress);
	}
}

void ApplyCommon2DRenderingSetting(const RenderPassContext& ctx)
{
	if (ctx.spriteCommon)
	{
		ctx.spriteCommon->CommonRenderingSetting();
	}
}

///=============================================================================
///						シャドウマップ生成パス
///=============================================================================

void ShadowMapPass::Execute(const RenderPassContext& ctx)
{
	if (!ctx.lightManager || !ctx.shadowMapManager || !ctx.shadowMapPipeline || !ctx.cameraManager)
	{
		return;
	}

	auto* commandList = ctx.dxCommon->GetCommandList();
	ctx.shadowMapManager->BeginFrame();
	// まとめて描く分でパイプラインを切り替えた後に戻せるよう、影の描画設定を教えておく
	GameObjectManager::GetInstance()->SetShadowMapPipeline(ctx.shadowMapPipeline);
	// GameObject は影の管理を自分では持たない。まとめて描く影と Forward が使えるよう、ここから渡す
	GameObjectManager::GetInstance()->SetShadowMapManager(ctx.shadowMapManager);

	// カスケードシャドウ行列を計算する
	ctx.lightManager->UpdateCascadeShadowMatrices(
		ctx.cameraManager->GetActiveCamera(),
		ctx.shadowNearPlane, ctx.shadowFarPlane);

	// カスケードシャドウマップ描画
	for (uint32_t cascade = 0; cascade < ShadowMapConfig::kCascadeCount; ++cascade)
	{
		ctx.shadowMapManager->BeginCascadeShadowPass(cascade);
		ctx.shadowMapPipeline->SetPipeline();

		const D3D12_GPU_VIRTUAL_ADDRESS cascadeMatrixAddress = ctx.lightManager->GetCascadeLightViewProjectionGPUAddress(cascade);
		if (cascadeMatrixAddress != 0)
		{
			commandList->SetGraphicsRootConstantBufferView(kRootParamShadowPassMatrix, cascadeMatrixAddress);
			ctx.shadowMapManager->SetCurrentShadowMatrixAddress(cascadeMatrixAddress);
		}

		// このカスケードの範囲に入らない GameObject は影を描かない（深度は GPU でも切られるので結果は同じ）
		GameObjectManager::GetInstance()->SetShadowCullingViewProjection(&ctx.lightManager->GetCascadeViewProjection(cascade));
		ctx.sceneManager->DrawShadow();
		GameObjectManager::GetInstance()->DrawShadow();
		GameObjectManager::GetInstance()->SetShadowCullingViewProjection(nullptr);
		ctx.shadowMapManager->EndShadowPass();
	}

	// スポットライトシャドウマップ描画
	bool hasAnimatedCaster = false;
	const uint64_t casterState = GetShadowCasterState(hasAnimatedCaster);
	auto& spotLights = ctx.lightManager->GetSpotLights();
	for (auto& [name, light] : spotLights)
	{
		if (!light.shadowEnabled)
		{
			continue;
		}

		if (!ctx.shadowMapManager->HasSpotLightShadowMap(name))
		{
			ctx.shadowMapManager->CreateSpotLightShadowMap(name);
		}

		const uint64_t lightState = GetSpotLightShadowState(light);
		if (!hasAnimatedCaster &&
			!ctx.shadowMapManager->NeedsSpotLightShadowRedraw(name, lightState, casterState))
		{
			continue;
		}

		ctx.shadowMapManager->BeginSpotLightShadowPass(name);
		ctx.shadowMapPipeline->SetPipeline();

		const D3D12_GPU_VIRTUAL_ADDRESS spotMatrixAddress = ctx.lightManager->GetSpotLightShadowMatrixGPUAddress(name);
		if (spotMatrixAddress != 0)
		{
			commandList->SetGraphicsRootConstantBufferView(kRootParamShadowPassMatrix, spotMatrixAddress);
			ctx.shadowMapManager->SetCurrentShadowMatrixAddress(spotMatrixAddress);
		}

		// スポットライトの照らす範囲に入らない GameObject は影を描かない
		GameObjectManager::GetInstance()->SetShadowCullingViewProjection(&ctx.lightManager->GetSpotLightShadowMatrix(name));
		ctx.sceneManager->DrawShadow();
		GameObjectManager::GetInstance()->DrawShadow();
		GameObjectManager::GetInstance()->SetShadowCullingViewProjection(nullptr);
		ctx.shadowMapManager->EndShadowPass();
		ctx.shadowMapManager->MarkSpotLightShadowRedrawn(name, lightState, casterState);
	}

	// ポイントライトシャドウマップ描画（6面キューブマップ）
	auto& pointLights = ctx.lightManager->GetPointLights();
	for (auto& [name, light] : pointLights)
	{
		if (!light.shadowEnabled)
		{
			continue;
		}

		if (!ctx.shadowMapManager->HasPointLightShadowMap(name))
		{
			ctx.shadowMapManager->CreatePointLightShadowMap(name);
		}

		ctx.lightManager->UpdatePointLightShadowMatrix(name, ctx.shadowNearPlane, light.gpuData.radius);

		for (uint32_t face = 0; face < kPointLightFaceCount; ++face)
		{
			ctx.shadowMapManager->BeginPointLightShadowPass(name, face);
			ctx.shadowMapPipeline->SetPipeline();

			const D3D12_GPU_VIRTUAL_ADDRESS pointMatrixAddress = ctx.lightManager->GetPointLightShadowMatrixGPUAddress(name, face);
			if (pointMatrixAddress != 0)
			{
				commandList->SetGraphicsRootConstantBufferView(kRootParamShadowPassMatrix, pointMatrixAddress);
				ctx.shadowMapManager->SetCurrentShadowMatrixAddress(pointMatrixAddress);
			}

			ctx.sceneManager->DrawShadow();
			GameObjectManager::GetInstance()->DrawShadow();
			// 6面は同じ深度バッファの別の面。リソースの状態は最初の面で DEPTH_WRITE にして、最後の面の後でまとめて戻す
			if (face + 1 == kPointLightFaceCount)
			{
				ctx.shadowMapManager->EndShadowPass();
			}
		}
	}
}

///=============================================================================
///						ディファードレンダリング
///=============================================================================

void GBufferPass::Execute(const RenderPassContext& ctx)
{
	if (!ctx.deferredRenderer || !ctx.view)
	{
		return;
	}

	ctx.deferredRenderer->BeginGeometryPass(ctx.view->GetGBuffer());
	ctx.sceneManager->DrawGBuffer();
	// GameObject はシーンを問わずここで描く。シーンの物を先に描くのは、GameObject が描画の設定を切り替えることがあるため
	GameObjectManager::GetInstance()->DrawGBuffer(ctx.cameraManager);
	ctx.deferredRenderer->EndGeometryPass(ctx.view->GetGBuffer());
}

void LightingPass::Execute(const RenderPassContext& ctx)
{
	if (!ctx.deferredRenderer || !ctx.view || !ctx.view->IsValid())
	{
		return;
	}

	RenderTexture* sceneColor = ctx.view->GetSceneColor();

	// ここでシーン用レンダーターゲットへの描画を開始する。
	// 以降のフォワード系パスは同じターゲットへ描き足していく。
	sceneColor->BeginRender();

	// ビューにカメラが割り当てられていなければアクティブカメラで描く
	Camera* camera = ctx.view->GetCamera();
	if (!camera && ctx.cameraManager)
	{
		camera = ctx.cameraManager->GetActiveCamera();
	}

	ctx.deferredRenderer->ExecuteLightPass(
		ctx.view->GetGBuffer(),
		camera,
		sceneColor->GetRTVHandle(),
		ctx.lightManager,
		ctx.shadowMapManager,
		ctx.frameConstantAllocator,
		ctx.view->IsTransparentBackground());
}

///=============================================================================
///						フォワードレンダリング
///=============================================================================

void ForwardOpaquePass::Execute(const RenderPassContext& ctx)
{
	if (!ctx.view || !ctx.view->IsValid())
	{
		return;
	}

	auto* commandList = ctx.dxCommon->GetCommandList();
	GBuffer* gBuffer = ctx.view->GetGBuffer();

	// 3D共通設定
	ApplyCommon3DRenderingSetting(ctx);

	// 深度バッファを書き込み可能状態に遷移する
	gBuffer->TransitionDepthToDepthWrite();

	// シーン用レンダーターゲットとG-Bufferの深度を束ねる
	auto dsvHandle = gBuffer->GetDSVHandle();
	auto rtvHandle = ctx.view->GetSceneColor()->GetRTVHandle();
	commandList->OMSetRenderTargets(1, &rtvHandle, FALSE, &dsvHandle);

	// シャドウマップリソースをバインドする
	if (ctx.lightManager)
	{
		commandList->SetGraphicsRootConstantBufferView(kRootParamShadowMatrix, ctx.lightManager->GetShadowMatrixGPUAddress());
		commandList->SetGraphicsRootConstantBufferView(kRootParamCascadeShadowData, ctx.lightManager->GetCascadeShadowDataGPUAddress());
	}

	if (ctx.shadowMapManager && ctx.shadowMapManager->GetCascadeShadowMap().isEnabled && ctx.srvManager)
	{
		for (uint32_t i = 0; i < ShadowMapConfig::kCascadeCount; ++i)
		{
			commandList->SetGraphicsRootDescriptorTable(
				kRootParamCascadeShadowSrvBase + i,
				ctx.srvManager->GetGPUDescriptorHandle(ctx.shadowMapManager->GetCascadeShadowMap().srvIndices[i]));
		}
	}

	// フォワードパス対象オブジェクトの描画。GameObject はシーンを問わず、シーンの物のあとに描く
	ctx.sceneManager->Draw3D();
	GameObjectManager::GetInstance()->Draw3D(ctx.cameraManager);
	// 地面のグリッドは、シーンを問わず設定どおりに描く。線を省くビューでは、下で捨てられる
	LineManager::GetInstance()->DrawConfiguredGrid();

	// 線を省くビューでは、このビューの Draw3D で積まれた分を描かずに捨てる。
	// 残すと次の本編でもう一度描かれて、線が二重に見える
	if (ctx.view && !ctx.view->IsPassEnabled(RenderViewPass::DebugLines))
	{
		LineManager::GetInstance()->Clear();
		return;
	}

#ifdef _DEBUG
	// デバッグライン描画
	if (ctx.lightManager)
	{
		ctx.lightManager->DrawDebugLines();
	}
	if (ctx.cameraManager)
	{
		ctx.cameraManager->DrawDebugLines();
	}
#endif

	LineManager::GetInstance()->RenderLines();
}

void SkyboxPass::Execute(const RenderPassContext& ctx)
{
	if (!ctx.skybox)
	{
		return;
	}
	// UI 用のビューなど、背景を描きたくないビューは省く
	if (ctx.view && !ctx.view->IsPassEnabled(RenderViewPass::Skybox))
	{
		return;
	}

	// サブビューの描画中はアクティブカメラが差し替わっているので、
	// ここで引けばそのビューのカメラになる
	Camera* camera = ctx.cameraManager ? ctx.cameraManager->GetActiveCamera() : nullptr;
	ctx.skybox->Draw(camera, ctx.frameConstantAllocator);
}

void TransparentPass::Execute(const RenderPassContext& ctx)
{
	if (!ctx.view || !ctx.view->IsValid() || !ctx.objectCommon)
	{
		return;
	}

	// 現在のビューへ再バインドする。シーン描画中の深度はDEPTH_WRITE状態で、
	// 書き込みの有無はPSOで制御する。SRVからの遷移をここで重複させない。
	auto rtv = ctx.view->GetSceneColor()->GetRTVHandle();
	auto dsv = ctx.view->GetGBuffer()->GetDSVHandle();
	ctx.dxCommon->GetCommandList()->OMSetRenderTargets(1, &rtv, FALSE, &dsv);
	ApplyCommon3DRenderingSetting(ctx);
	ctx.objectCommon->TransparentRenderingSetting();
	if (ctx.lightManager)
	{
		ctx.dxCommon->GetCommandList()->SetGraphicsRootConstantBufferView(kRootParamShadowMatrix, ctx.lightManager->GetShadowMatrixGPUAddress());
	}
	ctx.sceneManager->DrawTransparent();

	// パーティクルだけは発光バッファにも書ける。光らせたいものがここしか無いので、
	// MRT にするのもこの描画の間だけにして、他のパスは1枚のままにしておく
	RenderTexture* bloomMask = ctx.view->GetBloomMask();
	const bool selectiveBloom = ctx.postProcessManager && bloomMask &&
		ctx.postProcessManager->IsSelectiveBloomEnabled();
	auto* particlePipeline = ParticleManager::GetInstance()->GetPipelineManager();
	particlePipeline->SetSelectiveBloomOutputEnabled(selectiveBloom);

	// Soft Particle: 深度テストをしたまま同じ深度を読むため、描く間だけリードオンリーDSVに切り替える。
	// 深度書き込みはパーティクルのPSOで切ってあるので、DSVの書き込み可否は変わらない
	GBuffer* gBuffer = ctx.view->GetGBuffer();

	// Distortion: 使うエミッターがあるときだけ、パーティクルの前のシーンカラーを撮って読ませる（全画面コピー）
	if (ParticleManager::GetInstance()->UsesSceneColor())
	{
		if (RenderTexture* grab = ctx.view->EnsureSceneColorGrab())
		{
			grab->CopyFrom(*ctx.view->GetSceneColor());
			particlePipeline->SetSceneColorSrvIndex(grab->GetSRVIndex());
		}
	}

	// GPUパーティクルの深度衝突が、次のフレームでこの深度を読む
	GBuffer::SetParticleCollisionSource(gBuffer);
	gBuffer->TransitionDepthToTestAndSRV();
	const auto readOnlyDsv = gBuffer->GetReadOnlyDSVHandle();
	particlePipeline->SetSceneDepthSrvIndex(gBuffer->GetDepthSRVIndex());
	if (selectiveBloom)
	{
		bloomMask->PrepareAsRenderTarget();
		const D3D12_CPU_DESCRIPTOR_HANDLE targets[] = { rtv, bloomMask->GetRTVHandle() };
		ctx.dxCommon->GetCommandList()->OMSetRenderTargets(2, targets, FALSE, &readOnlyDsv);
	}
	else
	{
		ctx.dxCommon->GetCommandList()->OMSetRenderTargets(1, &rtv, FALSE, &readOnlyDsv);
	}
	ParticleManager::GetInstance()->Draw(ctx.cameraManager ? ctx.cameraManager->GetActiveCamera() : nullptr, ctx.frameConstantAllocator);

	// 深度を後続のパスが期待する DEPTH_WRITE に戻し、書き込み可能なDSVで描画先を元の1枚に戻す
	particlePipeline->SetSceneDepthSrvIndex(ParticlePipelineManager::kInvalidSceneDepthSrv);
	particlePipeline->SetSceneColorSrvIndex(ParticlePipelineManager::kInvalidSceneDepthSrv);
	gBuffer->TransitionDepthFromTestAndSRV();
	if (selectiveBloom)
	{
		// ポストプロセスが読めるようにする
		bloomMask->EndRender();
	}
	ctx.dxCommon->GetCommandList()->OMSetRenderTargets(1, &rtv, FALSE, &dsv);
}

bool Text3DPass::ShouldExecute(const RenderPassContext& ctx) const
{
	return IsEnabled() && (!ctx.view || ctx.view->IsPassEnabled(RenderViewPass::Text3D));
}

bool OutlinePass::ShouldExecute(const RenderPassContext& ctx) const
{
	return IsEnabled() && (!ctx.view || ctx.view->IsPassEnabled(RenderViewPass::Outline));
}

bool FogPass::ShouldExecute(const RenderPassContext& ctx) const
{
	return IsEnabled() && (!ctx.view || ctx.view->IsPassEnabled(RenderViewPass::Fog));
}

bool BeamPass::ShouldExecute(const RenderPassContext& ctx) const
{
	return IsEnabled() && (!ctx.view || ctx.view->IsPassEnabled(RenderViewPass::Beams));
}

void Text3DPass::Execute(const RenderPassContext& ctx)
{
	if (!ctx.text3DRenderer || !ctx.view || !ctx.view->IsValid() || !ctx.cameraManager)
	{
		return;
	}
	// サブビューの描画中はアクティブカメラが差し替わっているので、そのビューのカメラになる
	ctx.text3DRenderer->Draw(
		ctx.cameraManager->GetActiveCamera(),
		ctx.view->GetSceneColor()->GetRTVHandle(),
		ctx.view->GetGBuffer()->GetDSVHandle(),
		ctx.frameConstantAllocator);
}

void OutlinePass::Execute(const RenderPassContext& ctx)
{
	if (!ctx.outlineRenderer || !ctx.view || !ctx.view->IsValid() || !ctx.cameraManager || !ctx.sceneManager)
	{
		return;
	}

	GBuffer* gBuffer = ctx.view->GetGBuffer();
	if (!ctx.outlineRenderer->BeginDraw(
		gBuffer->GetWidth(), gBuffer->GetHeight(),
		ctx.view->GetSceneColor()->GetRTVHandle(),
		gBuffer->GetDSVHandle(),
		ctx.frameConstantAllocator))
	{
		return;
	}

	// 殻は各オブジェクトの DrawGBuffer をそのまま呼んで描く（パイプラインだけ差し替えてある）
	ctx.sceneManager->DrawOutline();
	GameObjectManager::GetInstance()->DrawOutline(ctx.cameraManager);
}

void FogPass::Execute(const RenderPassContext& ctx)
{
	if (!ctx.fogRenderer || !ctx.view || !ctx.view->IsValid() || !ctx.cameraManager)
	{
		return;
	}

	// サブビューの描画中はアクティブカメラが差し替わっているので、そのビューのカメラになる
	ctx.fogRenderer->Draw(
		ctx.cameraManager->GetActiveCamera(),
		ctx.view->GetGBuffer(),
		ctx.view->GetSceneColor()->GetRTVHandle(),
		ctx.frameConstantAllocator);
}

void BeamPass::Execute(const RenderPassContext& ctx)
{
	if (!ctx.beamRenderer || !ctx.view || !ctx.view->IsValid() || !ctx.cameraManager)
	{
		return;
	}

	ctx.beamRenderer->Draw(
		ctx.cameraManager->GetActiveCamera(),
		ctx.view->GetGBuffer(),
		ctx.view->GetSceneColor()->GetRTVHandle(),
		ctx.lightManager,
		ctx.frameConstantAllocator);
}

void ParticlePreviewPass::Execute(const RenderPassContext& ctx)
{
	if (!ctx.view || !ctx.view->IsValid() || !ctx.dxCommon)
	{
		return;
	}
	ParticleManager* particles = ctx.view->GetParticleSource();
	Camera* camera = ctx.view->GetCamera();

	auto* commandList = ctx.dxCommon->GetCommandList();
	RenderTexture* sceneColor = ctx.view->GetSceneColor();
	GBuffer* gBuffer = ctx.view->GetGBuffer();

	// 描画先にしてビューポートを合わせる。深度は G-Buffer のものを、書ける状態にして使う
	sceneColor->BeginRender();
	gBuffer->TransitionDepthToDepthWrite();
	const auto rtv = sceneColor->GetRTVHandle();
	const auto dsv = gBuffer->GetDSVHandle();
	commandList->OMSetRenderTargets(1, &rtv, FALSE, &dsv);

	// シーンは描かないので、背景色で塗るだけ
	commandList->ClearRenderTargetView(rtv, ctx.view->GetBackgroundColor(), 0, nullptr);
	commandList->ClearDepthStencilView(dsv, D3D12_CLEAR_FLAG_DEPTH, 1.0f, 0, 0, nullptr);

	// このビュー専用のライン（グリッドやエミッタの向きなど）。不透明なので半透明のパーティクルより先に描く
	if (LineManager* lines = ctx.view->GetDebugLineSource())
	{
		lines->SetFrameConstantAllocator(ctx.frameConstantAllocator);
		lines->RenderLines();
		commandList->OMSetRenderTargets(1, &rtv, FALSE, &dsv);
	}

	if (!particles || !camera || !particles->GetPipelineManager())
	{
		return;
	}
	// 発光バッファは持たないので、1枚にだけ書く PSO にする（本編の半透明パスが毎回設定し直す）
	particles->GetPipelineManager()->SetSelectiveBloomOutputEnabled(false);

	// Soft Particle 用に深度を読める状態にする。描くレンダラーが参照するのはグローバルのパイプラインなので、そちらへ設定する
	auto* globalPipeline = ParticleManager::GetInstance()->GetPipelineManager();
	if (particles->UsesSceneColor())
	{
		if (RenderTexture* grab = ctx.view->EnsureSceneColorGrab())
		{
			grab->CopyFrom(*sceneColor);
			globalPipeline->SetSceneColorSrvIndex(grab->GetSRVIndex());
		}
	}
	// GPUパーティクルの深度衝突が、次のフレームでこの深度を読む
	GBuffer::SetParticleCollisionSource(gBuffer);
	gBuffer->TransitionDepthToTestAndSRV();
	const auto readOnlyDsv = gBuffer->GetReadOnlyDSVHandle();
	commandList->OMSetRenderTargets(1, &rtv, FALSE, &readOnlyDsv);
	globalPipeline->SetSceneDepthSrvIndex(gBuffer->GetDepthSRVIndex());
	particles->Draw(camera, ctx.frameConstantAllocator);
	// 2D はプレビューの中で 16:9 を保つ
	const float viewWidth = static_cast<float>(ctx.view->GetWidth());
	const float viewHeight = static_cast<float>(ctx.view->GetHeight());
	const Vector4 rect = ParticleManager::ComputeScreenRect(viewWidth, viewHeight);
	const D3D12_VIEWPORT screenViewport = { rect.x * viewWidth, rect.y * viewHeight, rect.z * viewWidth, rect.w * viewHeight, 0.0f, 1.0f };
	commandList->RSSetViewports(1, &screenViewport);
	particles->DrawScreen(ctx.frameConstantAllocator);
	globalPipeline->SetSceneDepthSrvIndex(ParticlePipelineManager::kInvalidSceneDepthSrv);
	globalPipeline->SetSceneColorSrvIndex(ParticlePipelineManager::kInvalidSceneDepthSrv);
	gBuffer->TransitionDepthFromTestAndSRV();
	commandList->OMSetRenderTargets(1, &rtv, FALSE, &dsv);
}

void SceneColorResolvePass::Execute(const RenderPassContext& ctx)
{
	if (!ctx.view || !ctx.view->IsValid())
	{
		return;
	}

	// 深度バッファをSRV状態へ戻す
	ctx.view->GetGBuffer()->TransitionDepthToSRV();

	// シーン用レンダーターゲットを読める状態にする
	ctx.view->GetSceneColor()->EndRender();
}

void ReflectionPass::Execute(const RenderPassContext& ctx)
{
	if (!ctx.planarReflection || !ctx.view || !ctx.view->IsValid() || !ctx.cameraManager)
	{
		return;
	}
	ctx.planarReflection->Composite(
		ctx.cameraManager->GetActiveCamera(),
		ctx.view->GetGBuffer(),
		ctx.view->GetSceneColor()->GetRTVHandle(),
		ctx.frameConstantAllocator);
}

void VolumetricLightPass::Execute(const RenderPassContext& ctx)
{
	if (!ctx.volumetricLightRenderer || !ctx.view || !ctx.view->IsValid() || !ctx.cameraManager)
	{
		return;
	}
	ctx.volumetricLightRenderer->Draw(
		ctx.cameraManager->GetActiveCamera(),
		ctx.view->GetGBuffer(),
		ctx.view->GetSceneColor()->GetRTVHandle(),
		ctx.view->GetWidth(),
		ctx.view->GetHeight(),
		ctx.lightManager,
		ctx.shadowMapManager,
		ctx.beamRenderer,
		ctx.frameConstantAllocator);
}

void DepthOfFieldPass::Execute(const RenderPassContext& ctx)
{
	if (!ctx.depthOfFieldRenderer || !ctx.view || !ctx.view->IsValid() || !ctx.cameraManager)
	{
		return;
	}
	ctx.depthOfFieldRenderer->Draw(ctx.cameraManager->GetActiveCamera(), ctx.view, ctx.frameConstantAllocator);
}

///=============================================================================
///						ポストプロセスと2D
///=============================================================================

void SubViewRenderPass::Execute(const RenderPassContext& ctx)
{
	(void)ctx;
	if (callback_)
	{
		callback_();
	}
}

void BackBufferPreparePass::Execute(const RenderPassContext& ctx)
{
	// バックバッファをクリアして描画対象にする
	ctx.dxCommon->PreDraw();
}

void PostProcessPass::Execute(const RenderPassContext& ctx)
{
	if (!ctx.postProcessManager || !ctx.view || !ctx.view->IsValid())
	{
		return;
	}

	// FXAA を掛けるときは、一度 FXAA の入力へ描かせてから、均しながら本来の出力先へ書く。
	// 出力先が nullptr の場合はバックバッファへ直接描かれる
	const bool useFxaa = ctx.fxaaRenderer && ctx.fxaaRenderer->IsActive();
	// 選択的ブルームなら、明るさで拾わずに発光バッファをぼかす
	RenderTexture* bloomMask = ctx.postProcessManager->IsSelectiveBloomEnabled() ? ctx.view->GetBloomMask() : nullptr;
	ctx.postProcessManager->Draw(ctx.view->GetSceneColor(), useFxaa ? ctx.fxaaRenderer->GetInputTarget() : ctx.outputTarget, bloomMask);
	if (useFxaa)
	{
		ctx.fxaaRenderer->Apply(ctx.outputTarget, ctx.frameConstantAllocator);
	}
}

void Sprite2DPass::Execute(const RenderPassContext& ctx)
{
	if (!ctx.drawSprites2D)
	{
		return;
	}
	// レンダーターゲットへ出力している場合、ポストプロセスが
	// EndRender を呼んだ後なので、クリアせずに描画対象へ戻す
	if (ctx.outputTarget)
	{
		ctx.outputTarget->PreDrawForImGui();
	}

	ApplyCommon2DRenderingSetting(ctx);
	// ビューが 2D の描き方を決めているとき（UI エディタのプレビュー）は、その処理だけ
	if (ctx.view && ctx.view->HasCustom2DDraw())
	{
		ctx.view->DrawCustom2D();
		return;
	}
	// Level に置いたスプライトは、シーンの 2D より奥に描く
	if (ctx.spriteLayer)
	{
		ctx.spriteLayer->Draw();
	}
	// GameObject のスプライト（SpriteRendererComponent など）。order の小さい順で、シーンの 2D より奥に描く
	if (GameObjectManager::HasInstance())
	{
		GameObjectManager::GetInstance()->DrawSprites2D();
	}
	ctx.sceneManager->Draw2D();

	// スプライトアニメーションエディタの画面表示プレビュー
	if (ctx.spriteAnimationEditor)
	{
		ctx.spriteAnimationEditor->DrawScenePreview();
	}

	// 画面座標の Sprite パーティクルは、シーンの 2D より手前に重ねる
	if (auto* pipeline = ParticleManager::GetInstance()->GetPipelineManager())
	{
		pipeline->SetDisplayOutputEnabled(true);
		ParticleManager::GetInstance()->DrawScreen(ctx.frameConstantAllocator);
		pipeline->SetDisplayOutputEnabled(false);
		// ルートシグネチャが変わったので、続く 2D のために戻す
		ApplyCommon2DRenderingSetting(ctx);
	}

	// 歌詞や会話はシーンの 2D より手前に重ねる
	if (ctx.textOverlay)
	{
		ctx.textOverlay->Draw();
	}

	if (ctx.outputTarget)
	{
		ctx.outputTarget->EndRender();
	}
}

///=============================================================================
///						標準パイプラインの構築
///=============================================================================

void BuildStandardRenderPipeline(RenderPipeline& pipeline)
{
	pipeline.Clear();

	pipeline.AddPass(std::make_unique<ShadowMapPass>());
	pipeline.AddPass(std::make_unique<GBufferPass>());
	pipeline.AddPass(std::make_unique<LightingPass>());
	// 輪郭線は背面法の殻。深度を読む（書き込み可能な状態が要る）ので、フォワード描画の後に置く。
	// フォワードの物体にも手前から隠される
	pipeline.AddPass(std::make_unique<ForwardOpaquePass>());
	pipeline.AddPass(std::make_unique<OutlinePass>());
	pipeline.AddPass(std::make_unique<SkyboxPass>());
	// 反射は床の面の上なので霧より前、光の筋は空気なので半透明とビームの後
	pipeline.AddPass(std::make_unique<ReflectionPass>());
	pipeline.AddPass(std::make_unique<FogPass>());
	pipeline.AddPass(std::make_unique<TransparentPass>());
	pipeline.AddPass(std::make_unique<Text3DPass>());
	pipeline.AddPass(std::make_unique<BeamPass>());
	pipeline.AddPass(std::make_unique<VolumetricLightPass>());
	pipeline.AddPass(std::make_unique<SceneColorResolvePass>());
	// 被写界深度は光の筋や反射も含めてぼかしたいので、シーンが出来上がってから
	pipeline.AddPass(std::make_unique<DepthOfFieldPass>());
	pipeline.AddPass(std::make_unique<SubViewRenderPass>());
	pipeline.AddPass(std::make_unique<BackBufferPreparePass>());
	pipeline.AddPass(std::make_unique<PostProcessPass>());
	pipeline.AddPass(std::make_unique<Sprite2DPass>());
}

void BuildSceneOnlyRenderPipeline(RenderPipeline& pipeline)
{
	pipeline.Clear();

	// シャドウマップは本編のパイプラインが作ったものをそのまま使う
	pipeline.AddPass(std::make_unique<GBufferPass>());
	pipeline.AddPass(std::make_unique<LightingPass>());
	// 輪郭線は背面法の殻。深度を読むので、フォワード描画の後に置く
	pipeline.AddPass(std::make_unique<ForwardOpaquePass>());
	pipeline.AddPass(std::make_unique<OutlinePass>());
	pipeline.AddPass(std::make_unique<SkyboxPass>());
	pipeline.AddPass(std::make_unique<FogPass>());
	pipeline.AddPass(std::make_unique<TransparentPass>());
	// モニターや床の反射にも文字が映るように、サブビューでも描く
	pipeline.AddPass(std::make_unique<Text3DPass>());
	pipeline.AddPass(std::make_unique<BeamPass>());
	pipeline.AddPass(std::make_unique<SceneColorResolvePass>());
}

void BuildParticlePreviewRenderPipeline(RenderPipeline& pipeline)
{
	pipeline.Clear();
	pipeline.AddPass(std::make_unique<ParticlePreviewPass>());
	pipeline.AddPass(std::make_unique<SceneColorResolvePass>());
}
} // namespace KCE
