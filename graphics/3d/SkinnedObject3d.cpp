#include "SkinnedObject3d.h"

#include "Object3dCommon.h"
#include "math/MatrixFunc.h"
#include "math/MathUtils.h"
#include "manager/system/SrvManager.h"
#include "manager/graphics/ModelManager.h"
#include "manager/scene/LightManager.h"
#include "graphics/FrameConstantAllocator.h"
#include "manager/scene/CameraManager.h"

namespace KCE
{
SkinnedObject3d::~SkinnedObject3d()
{
	if (wvpResource_)
	{
		wvpResource_->Unmap(0, nullptr);
		wvpResource_.Reset();
	}
	if (cameraResource_)
	{
		cameraResource_->Unmap(0, nullptr);
		cameraResource_.Reset();
	}
	if (directionalLightResource_)
	{
		directionalLightResource_->Unmap(0, nullptr);
		directionalLightResource_.Reset();
	}
}

void SkinnedObject3d::Initialize(Object3dCommon* object3dCommon, Camera* camera)
{
	object3dCommon_ = object3dCommon;
	camera_ = camera;

	// スキニング計算用クラスを初期化
	skinningCompute_ = std::make_unique<SkinningCompute>();
	skinningCompute_->Initialize(object3dCommon_->GetDXCommon(), object3dCommon_->GetSrvManager());

	// 描画リソースの作成
	CreateDrawResources();

	// トランスフォームの初期化
	transform_ = Transform();
	worldMatrix_ = MakeIdentity4x4();

	// ライトの初期化
	directionalLight_.color = { 1.0f, 1.0f, 1.0f, 1.0f };
	directionalLight_.direction = { 0.0f, -1.0f, 0.0f };
	directionalLight_.intensity = 1.0f;
}

void SkinnedObject3d::Update(float deltaTime, Camera* camera)
{
	// カメラを更新
	if (camera)
	{
		camera_ = camera;
	}

	// アニメーターを更新
	animator_.Update(deltaTime);

	// ワールド行列を更新
	UpdateTransform();

	// アニメーターにワールド行列を設定（ボーンアタッチ用）
	animator_.SetWorldMatrix(worldMatrix_);

	// WVP行列を計算
	if (camera_ && wvpData_)
	{
		Matrix4x4 viewMatrix = camera_->GetViewMatrix();
		Matrix4x4 projectionMatrix = camera_->GetProjectionMatrix();
		Matrix4x4 viewProjectionMatrix = Multiply(viewMatrix, projectionMatrix);
		Matrix4x4 wvpMatrix = Multiply(worldMatrix_, viewProjectionMatrix);

		wvpData_->WVP = wvpMatrix;
		wvpData_->World = worldMatrix_;
		wvpData_->WorldInverseTranspose = MathUtils::Transpose(Inverse(worldMatrix_));
	}

	// カメラ情報を更新
	if (camera_ && cameraData_)
	{
		cameraData_->worldPos = camera_->GetTranslate();
	}

	// ライト情報を更新（LightManagerからディレクショナルライトを同期）
	if (directionalLightData_)
	{
		if (lightManager_)
		{
			// LightManagerからディレクショナルライトを取得して同期
			directionalLight_ = lightManager_->GetDirectionalLight();
		}
		*directionalLightData_ = directionalLight_;
	}
}


void SkinnedObject3d::DispatchSkinning()
{
	if (!model_ || !skinningCompute_)
	{
		return;
	}

	// ボーン行列を更新
	skinningCompute_->UpdateBoneMatrices(animator_.GetFinalBoneMatrices());

	// リソースを準備
	skinningCompute_->PrepareResources(
		model_->GetTotalVertexCount(),
		model_->GetSkinnedVertexInputBuffer(),
		model_->GetSkinnedVertexOutputBuffer()
	);

	// スキニング計算を実行
	skinningCompute_->Dispatch(model_->GetResourceState());

	// Dispatch後はVB状態になっているので更新
	model_->SetResourceState(D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER);
}

void SkinnedObject3d::Draw()
{
	if (!model_)
	{
		return;
	}

	// スキニング計算を実行（頂点変形）
	// 注意: これによりコンピュートパイプラインが設定されるため、後続の描画処理で
	// グラフィックスパイプラインを再設定する必要がある（CommonRenderingSettingで行われる）
	DispatchSkinning();

	// グラフィックスパイプラインを設定（コンピュートシェーダー後のリセット）
	if (renderQueue_ == RenderQueue::Transparent)
	{
		object3dCommon_->TransparentRenderingSetting();
	}
	else
	{
		object3dCommon_->CommonRenderingSetting();
	}

	auto* commandList = object3dCommon_->GetDXCommon()->GetCommandList();
	D3D12_GPU_VIRTUAL_ADDRESS transformAddress = 0;
	D3D12_GPU_VIRTUAL_ADDRESS cameraAddress = 0;
	if (!AllocateViewConstants(transformAddress, &cameraAddress)) return;

	// WVP行列を設定
	commandList->SetGraphicsRootConstantBufferView(1, transformAddress);

	// ディレクショナルライトを設定
	commandList->SetGraphicsRootConstantBufferView(3, directionalLightResource_->GetGPUVirtualAddress());

	// カメラ情報を設定
	commandList->SetGraphicsRootConstantBufferView(4, cameraAddress);

	// ライトマネージャーの描画（ルートパラメータ5,6,7等の設定）
	if (lightManager_)
	{
		lightManager_->Draw();
	}

	// モデルを描画
	model_->Draw();
}

void SkinnedObject3d::DrawShadowOnly()
{
	if (!model_)
	{
		return;
	}

	auto* commandList = object3dCommon_->GetDXCommon()->GetCommandList();
	D3D12_GPU_VIRTUAL_ADDRESS transformAddress = 0;
	if (!AllocateViewConstants(transformAddress, nullptr)) return;

	// WVP行列（TransformationMatrix）を設定（ルートパラメータ1）
	// シャドウマップパイプラインではWorld行列を使用する
	commandList->SetGraphicsRootConstantBufferView(1, transformAddress);

	// モデルを描画
	model_->DrawShadow();

	// 暗黙的なプロモーションによりVB状態になるため状態を更新
	model_->SetResourceState(D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER);
}

bool SkinnedObject3d::PrepareGBufferDraw()
{
	if (!model_ || !skinningCompute_)
	{
		return false;
	}
	DispatchSkinning();
	return true;
}

void SkinnedObject3d::DrawGBuffer()
{
	if (!model_)
	{
		return;
	}

	auto* commandList = object3dCommon_->GetDXCommon()->GetCommandList();
	D3D12_GPU_VIRTUAL_ADDRESS transformAddress = 0;
	D3D12_GPU_VIRTUAL_ADDRESS cameraAddress = 0;
	if (!AllocateViewConstants(transformAddress, &cameraAddress)) return;

	// WVP行列を設定
	commandList->SetGraphicsRootConstantBufferView(0, transformAddress);

	// カメラ情報を設定
	commandList->SetGraphicsRootConstantBufferView(1, cameraAddress);

	// モデルを描画
	model_->DrawGBuffer();

	// 描画によりVB状態になるため状態を更新
	model_->SetResourceState(D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER);
}

void SkinnedObject3d::DrawOutline()
{
	if (!model_)
	{
		return;
	}

	auto* commandList = object3dCommon_->GetDXCommon()->GetCommandList();
	D3D12_GPU_VIRTUAL_ADDRESS transformAddress = 0;
	D3D12_GPU_VIRTUAL_ADDRESS cameraAddress = 0;
	if (!AllocateViewConstants(transformAddress, &cameraAddress)) return;

	// ルートパラメータは DrawGBuffer と同じ（0: 座標変換、1: カメラ）
	commandList->SetGraphicsRootConstantBufferView(0, transformAddress);
	commandList->SetGraphicsRootConstantBufferView(1, cameraAddress);
	model_->DrawOutline();

	// 描画によりVB状態になるため状態を更新
	model_->SetResourceState(D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER);
}

void SkinnedObject3d::PlayAnimation(uint32_t animationIndex, bool loop, float fadeSec)
{
	if (!model_)
	{
		return;
	}

	const auto& animations = model_->GetAnimations();
	if (animationIndex >= animations.size())
	{
		return;
	}

	animator_.PlayAnimation(&animations[animationIndex], loop, fadeSec);
}

void SkinnedObject3d::PlayAnimation(const std::string& animationName, bool loop, float fadeSec)
{
	if (!model_)
	{
		return;
	}

	const auto& animations = model_->GetAnimations();
	for (const auto& anim : animations)
	{
		if (anim.name == animationName)
		{
			animator_.PlayAnimation(&anim, loop, fadeSec);
			return;
		}
	}
}

void SkinnedObject3d::RestartAnimation(const std::string& animationName, bool loop, float fadeSec)
{
	if (!model_)
	{
		return;
	}

	for (const AnimationClip& clip : model_->GetAnimations())
	{
		if (clip.name == animationName)
		{
			animator_.RestartAnimation(&clip, loop, fadeSec);
			return;
		}
	}
}

void SkinnedObject3d::StopAnimation()
{
	animator_.StopAnimation();
}

bool SkinnedObject3d::IsAnimationPlaying() const
{
	return animator_.IsPlaying();
}

Matrix4x4 SkinnedObject3d::GetBoneWorldMatrix(const std::string& boneName) const
{
	return animator_.GetBoneWorldMatrix(boneName);
}

void SkinnedObject3d::SetModel(std::unique_ptr<SkinnedModel> model)
{
	model_ = std::move(model);

	if (model_)
	{
		// アニメーターを初期化
		animator_.Initialize(&model_->GetModelData().skeleton);
	}
}

void SkinnedObject3d::SetModel(const std::string& filePath, const std::string& modelType)
{
	// モデルを作成して初期化
	auto model = std::make_unique<SkinnedModel>();
	if (!model->Initialize(
		ModelManager::GetInstance()->GetModelCommon(),
		"Resources/models",
		filePath,
		modelType
	))
	{
		// 読み込みに失敗したモデルは保持せず、既存の描画時nullptr判定でスキップする。
		model_.reset();
		return;
	}

	// モデルを設定
	SetModel(std::move(model));
}

void SkinnedObject3d::SetColor(const Vector4& color)
{
	if (model_)
	{
		model_->SetColor(color);
	}
}

void SkinnedObject3d::SetEnableLighting(bool enable)
{
	if (model_)
	{
		model_->SetEnableLighting(enable);
	}
}

void SkinnedObject3d::SetShininess(float shininess)
{
	// SkinnedModelにSetShininess未実装のため、後で追加が必要
	(void)shininess;
}

Vector4 SkinnedObject3d::GetColor() const
{
	if (model_)
	{
		return model_->GetColor();
	}
	return Vector4(1.0f, 1.0f, 1.0f, 1.0f);
}

bool SkinnedObject3d::IsEnableLighting() const
{
	if (model_)
	{
		return model_->IsEnableLighting();
	}
	return true;
}

void SkinnedObject3d::UpdateTransform()
{
	worldMatrix_ = MakeAffineMatrix(transform_.scale, transform_.rotate, transform_.translate);
}

bool SkinnedObject3d::AllocateViewConstants(D3D12_GPU_VIRTUAL_ADDRESS& transformAddress, D3D12_GPU_VIRTUAL_ADDRESS* cameraAddress)
{
	auto* allocator = object3dCommon_->GetFrameConstantAllocator();
	if (!allocator) return false;

	Camera* drawCamera = camera_;
	if (auto* cameraManager = object3dCommon_->GetCameraManager())
	{
		drawCamera = cameraManager->GetActiveCamera();
	}

	TransformationMatrix constants{};
	constants.World = worldMatrix_;
	constants.WVP = drawCamera ? worldMatrix_ * drawCamera->GetViewProjectionMatrix() : worldMatrix_;
	constants.WorldInverseTranspose = MathUtils::Transpose(Inverse(worldMatrix_));
	auto transformAllocation = allocator->Allocate(sizeof(constants));
	if (!transformAllocation.cpuAddress) return false;
	*static_cast<TransformationMatrix*>(transformAllocation.cpuAddress) = constants;
	transformAddress = transformAllocation.gpuAddress;

	if (cameraAddress)
	{
		auto cameraAllocation = allocator->Allocate(sizeof(CameraForGPU));
		if (!cameraAllocation.cpuAddress) return false;
		CameraForGPU cameraConstants{};
		if (drawCamera) cameraConstants.worldPos = drawCamera->GetTranslate();
		*static_cast<CameraForGPU*>(cameraAllocation.cpuAddress) = cameraConstants;
		*cameraAddress = cameraAllocation.gpuAddress;
	}
	return true;
}

void SkinnedObject3d::UpdateWorldMatrix()
{
	// ワールド行列を更新
	UpdateTransform();

	// WVPデータがあれば更新
	if (wvpData_)
	{
		wvpData_->World = worldMatrix_;
		wvpData_->WorldInverseTranspose = MathUtils::Transpose(Inverse(worldMatrix_));
	}
}

void SkinnedObject3d::UpdateMatrixWithWorld(const Matrix4x4& worldMatrix, Camera* camera)
{
	worldMatrix_ = worldMatrix;

	// カメラを更新
	if (camera)
	{
		camera_ = camera;
	}

	// WVPデータがあれば更新
	if (wvpData_)
	{
		if (camera_)
		{
			Matrix4x4 viewMatrix = camera_->GetViewMatrix();
			Matrix4x4 projectionMatrix = camera_->GetProjectionMatrix();
			Matrix4x4 viewProjectionMatrix = Multiply(viewMatrix, projectionMatrix);
			wvpData_->WVP = Multiply(worldMatrix_, viewProjectionMatrix);
		}
		else
		{
			wvpData_->WVP = worldMatrix_;
		}
		wvpData_->World = worldMatrix_;
		wvpData_->WorldInverseTranspose = MathUtils::Transpose(Inverse(worldMatrix_));
	}
}

void SkinnedObject3d::CreateDrawResources()
{
	auto* dxCommon = object3dCommon_->GetDXCommon();

	// WVP行列リソースの作成
	wvpResource_ = dxCommon->CreateBufferResource(sizeof(TransformationMatrix));
	wvpResource_->Map(0, nullptr, reinterpret_cast<void**>(&wvpData_));
	wvpData_->WVP = MakeIdentity4x4();
	wvpData_->World = MakeIdentity4x4();
	wvpData_->WorldInverseTranspose = MakeIdentity4x4();

	// カメラリソースの作成
	cameraResource_ = dxCommon->CreateBufferResource(sizeof(CameraForGPU));
	cameraResource_->Map(0, nullptr, reinterpret_cast<void**>(&cameraData_));
	cameraData_->worldPos = { 0.0f, 0.0f, 0.0f };
	cameraData_->padding = 0.0f;

	// ディレクショナルライトリソースの作成
	directionalLightResource_ = dxCommon->CreateBufferResource(sizeof(DirectionalLight));
	directionalLightResource_->Map(0, nullptr, reinterpret_cast<void**>(&directionalLightData_));
	*directionalLightData_ = directionalLight_;
}
} // namespace KCE
