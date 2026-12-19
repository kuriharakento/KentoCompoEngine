#include "Camera.h"
#include "DirectXCommon.h"
#include "time/TimeManager.h"
#include <algorithm>

namespace KCE
{
// フレームレート（FPS）
constexpr float kFrameRate = 60.0f;
// 1フレームあたりの時間（秒）
constexpr float kDeltaTime = 1.0f / kFrameRate;
// 重ねたシェイクの合計の上限。強いのを何発も重ねても画面が壊れないように
constexpr float kMaxShakePosition = 1.0f;     // m（軸ごと）
constexpr float kMaxShakeRotationDeg = 10.0f; // 度（軸ごと）
// 度からラジアンへ（数式由来）
constexpr float kDegToRad = 3.14159265f / 180.0f;
// 揺れの周波数・継続時間の下限。0 割りと止まったままの揺れを防ぐ
constexpr float kMinShakeFrequency = 0.01f;
constexpr float kMinShakeDuration = 0.001f;
// 向きのベクトルをゼロとみなす長さ
constexpr float kMinShakeDirectionLength = 1e-4f;
// 軸ごとのノイズの種のずらし量（位置 xyz、回転 xyz の6本）
constexpr uint32_t kShakeSeedAxisPosX = 0;
constexpr uint32_t kShakeSeedAxisPosY = 1;
constexpr uint32_t kShakeSeedAxisPosZ = 2;
constexpr uint32_t kShakeSeedAxisRotX = 3;
constexpr uint32_t kShakeSeedAxisRotY = 4;
constexpr uint32_t kShakeSeedAxisRotZ = 5;
// シェイクごとに種を進める幅（軸のずらし量より十分大きく）
constexpr uint32_t kShakeSeedStride = 16;
// 満杯のとき、強さを比べる目安で回転に掛ける重み（単位が違うので目安）
constexpr float kShakeRotationStrengthWeight = 0.05f;

Camera::Camera()
	: transform_({ 1.0f,1.0f,1.0f }, { 0.0f,0.0f,0.0f }, { 0.0f,4.0f,-10.0f })
	, fovY_(0.45f)
	, aspectRatio_(float(WinApp::kClientWidth) / float(WinApp::kClientHeight))
	, nearClip_(0.1f)
	, farClip_(5000.0f)
	, worldMatrix_(MakeAffineMatrix(transform_.scale, transform_.rotate, transform_.translate))
	, viewMatrix_(Inverse(worldMatrix_))
	, projectionMatrix_(MakePerspectiveFovMatrix(fovY_, aspectRatio_, nearClip_, farClip_))
	, viewProjectionMatrix_(viewMatrix_* projectionMatrix_)
{
}

void Camera::Update()
{
	UpdateShake();

	// ズームタイマーが有効ならオフセットを更新
	if (zoomTimer_ > 0.0f) {
		zoomTimer_ -= kDeltaTime;
		if (zoomTimer_ < 0.0f) zoomTimer_ = 0.0f;
		float progress = 1.0f - (zoomTimer_ / zoomDuration_);
		// 減衰計算（3乗することで、引き始めはスッと戻り、最後の着地はゆっくりになる）
		float damping = (1.0f - progress) * (1.0f - progress) * (1.0f - progress);
		zoomFovOffset_ = startZoomFovOffset_ * damping;
	} else {
		zoomFovOffset_ = 0.0f;
	}

	// ワールド行列の更新
	const Vector3 eyePosition = transform_.translate + shakeOffset_;
	if (useQuaternionRotation_)
	{
		// クォータニオンの回転行列をそのまま使う。
		// オイラー角に落としてから MakeAffineMatrix に渡すと、
		// 特異点付近で補間結果と食い違うため経由しない。
		// シェイクの回転は小さい角度なので、カメラのローカルで後ろから掛ける
		const Quaternion shaken = rotationQuaternion_ * Quaternion::FromEuler(shakeRotateOffset_);
		worldMatrix_ = Multiply(
			Multiply(MakeScaleMatrix(transform_.scale), shaken.ToMatrix()),
			MakeTranslateMatrix(eyePosition)
		);
	}
	else
	{
		// 小さい角度なので、オイラー角のまま足して問題ない
		worldMatrix_ = MakeAffineMatrix(transform_.scale, transform_.rotate + shakeRotateOffset_, eyePosition);
	}
	// ビュー行列の更新
	viewMatrix_ = Inverse(worldMatrix_);
	// 透視投影行列の更新
	projectionMatrix_ = MakePerspectiveFovMatrix(fovY_ + zoomFovOffset_, aspectRatio_, nearClip_, farClip_);
	// ビュープロジェクション行列の更新
	viewProjectionMatrix_ = viewMatrix_ * projectionMatrix_;

	// GPU定数バッファの更新
	if (constantData_)
	{
		constantData_->view = viewMatrix_;
		constantData_->projection = projectionMatrix_;
		constantData_->eye = eyePosition;
		constantData_->padding = 0.0f;
	}
}

void Camera::StartShake(float intensity, float duration)
{
	// 昔の口は位置だけ。減衰は線形、時計は Game（昔の挙動に近づける）
	ShakeProfile profile;
	profile.positionIntensity = intensity;
	profile.rotationIntensity = 0.0f;
	profile.duration = duration;
	profile.falloff = ShakeFalloff::Linear;
	profile.clock = "Game";
	StartShake(profile);
}

void Camera::StartShake(const ShakeProfile& profile, const Vector3& direction)
{
	// 新しい枠の強さの目安（満杯のときの比較用）
	const auto strengthOf = [](float position, float rotation, float remainRatio)
	{
		return (position + rotation * kShakeRotationStrengthWeight) * remainRatio;
	};
	const float newStrength = strengthOf(profile.positionIntensity, profile.rotationIntensity, 1.0f);

	// 空き枠を探す。無ければ一番弱い枠を候補にする
	ShakeSlot* target = nullptr;
	float weakest = 0.0f;
	for (ShakeSlot& slot : shakeSlots_)
	{
		if (!slot.active)
		{
			target = &slot;
			break;
		}
		const float remain = 1.0f - slot.elapsed / slot.duration;
		const float strength = strengthOf(slot.positionIntensity, slot.rotationIntensity, remain);
		if (!target || strength < weakest)
		{
			target = &slot;
			weakest = strength;
		}
	}
	// 満杯で、新しいほうが弱いなら捨てる
	if (target->active && newStrength <= weakest)
	{
		return;
	}

	// 時計は名前から1回だけ探す。見つからなければ Real
	TimeManager& time = TimeManager::GetInstance();
	ClockId clock = time.FindClock(profile.clock);
	if (!clock.IsSpecified())
	{
		clock = time.RealClock();
	}

	ShakeSlot& slot = *target;
	slot.active = true;
	slot.elapsed = 0.0f;
	slot.duration = (std::max)(profile.duration, kMinShakeDuration);
	slot.positionIntensity = profile.positionIntensity;
	slot.rotationIntensity = profile.rotationIntensity;
	slot.frequency = (std::max)(profile.frequency, kMinShakeFrequency);
	slot.falloff = profile.falloff;
	slot.directionBias = std::clamp(profile.directionBias, 0.0f, 1.0f);
	slot.direction = { 0.0f, 0.0f, 0.0f };
	if (direction.Length() > kMinShakeDirectionLength)
	{
		slot.direction = direction.Normalize();
	}
	slot.clock = clock;
	slot.seed = (shakeSeedCounter_++) * kShakeSeedStride;
}

void Camera::UpdateShake()
{
	TimeManager& time = TimeManager::GetInstance();
	Vector3 position = { 0.0f, 0.0f, 0.0f };
	Vector3 rotation = { 0.0f, 0.0f, 0.0f };

	for (ShakeSlot& slot : shakeSlots_)
	{
		if (!slot.active) { continue; }

		// 枠ごとの時計で進める（Real ならヒットストップ中も進む）
		slot.elapsed += time.GetDeltaTime(slot.clock);
		if (slot.elapsed >= slot.duration)
		{
			slot.active = false;
			continue;
		}

		const float amplitude = EvaluateShakeFalloff(slot.falloff, slot.elapsed / slot.duration);
		const float t = slot.elapsed * slot.frequency;

		// 位置: 向きがあるなら、その軸に沿った前後の揺れと全軸ノイズを混ぜる
		Vector3 noise = {
			ValueNoise1D(slot.seed + kShakeSeedAxisPosX, t),
			ValueNoise1D(slot.seed + kShakeSeedAxisPosY, t),
			ValueNoise1D(slot.seed + kShakeSeedAxisPosZ, t),
		};
		if (slot.directionBias > 0.0f && slot.direction.LengthSquared() > 0.0f)
		{
			noise = noise * (1.0f - slot.directionBias) + slot.direction * (noise.x * slot.directionBias);
		}
		position = position + noise * (slot.positionIntensity * amplitude);

		// 回転: 位置とは別の強さ（度）。ノイズの種も別
		const Vector3 rotNoise = {
			ValueNoise1D(slot.seed + kShakeSeedAxisRotX, t),
			ValueNoise1D(slot.seed + kShakeSeedAxisRotY, t),
			ValueNoise1D(slot.seed + kShakeSeedAxisRotZ, t),
		};
		rotation = rotation + rotNoise * (slot.rotationIntensity * amplitude);
	}

	// 合計は上限で抑える（重ねても画面が壊れない）
	shakeOffset_ = {
		std::clamp(position.x, -kMaxShakePosition, kMaxShakePosition),
		std::clamp(position.y, -kMaxShakePosition, kMaxShakePosition),
		std::clamp(position.z, -kMaxShakePosition, kMaxShakePosition),
	};
	shakeRotateOffset_ = {
		std::clamp(rotation.x, -kMaxShakeRotationDeg, kMaxShakeRotationDeg) * kDegToRad,
		std::clamp(rotation.y, -kMaxShakeRotationDeg, kMaxShakeRotationDeg) * kDegToRad,
		std::clamp(rotation.z, -kMaxShakeRotationDeg, kMaxShakeRotationDeg) * kDegToRad,
	};
}

void Camera::StartZoom(float fovOffset, float duration)
{
	zoomFovOffset_ = fovOffset;
	startZoomFovOffset_ = fovOffset;
	zoomDuration_ = duration;
	zoomTimer_ = duration;
}

void Camera::InitializeConstantBuffer(DirectXCommon* dxCommon)
{
	if (constantBuffer_) return; // 既に初期化済み

	constantBuffer_ = dxCommon->CreateBufferResource(sizeof(CameraGPUData));
	constantBuffer_->Map(0, nullptr, reinterpret_cast<void**>(&constantData_));

	// 初期値を設定
	if (constantData_)
	{
		constantData_->view = viewMatrix_;
		constantData_->projection = projectionMatrix_;
		constantData_->eye = transform_.translate;
		constantData_->padding = 0.0f;
	}
}

D3D12_GPU_VIRTUAL_ADDRESS Camera::GetConstantBufferAddress() const
{
	if (constantBuffer_)
	{
		return constantBuffer_->GetGPUVirtualAddress();
	}
	return 0;
}
} // namespace KCE
