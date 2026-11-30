#include "MotionComponents.h"
#include "engine/gameobject/base/GameObject.h"
#include "engine/gameobject/component/base/ComponentFactory.h"
#include <algorithm>
#include <cmath>
#include <numbers>

// ファクトリに登録
REGISTER_COMPONENT(Rotator)
REGISTER_COMPONENT(Bobbing)
REGISTER_COMPONENT(Pulse)

namespace KCE::GameObjectComponent
{
	namespace
	{
		constexpr float kDegreesToRadians = std::numbers::pi_v<float> / 180.0f;
		constexpr float kTwoPi = std::numbers::pi_v<float> * 2.0f;
			// Pulse の倍率の下限。0 以下になると、拡大率が潰れて戻せなくなる
			constexpr float kMinFactor = 0.01f;
	}

	void ForceLinkMotionComponents() {}

	Rotator::Rotator()
	{
		Register("degPerSec", &degPerSec_);
	}

	void Rotator::Update()
	{
		// 持ち主の時計で進める（止めたり倍速にしたりできるように）
		const float step = GetDeltaTime() * kDegreesToRadians;
		if (step == 0.0f)
		{
			return;
		}
		GameObject* owner = GetOwner();
		owner->SetRotation(owner->GetRotation() + degPerSec_ * step);
	}

	Bobbing::Bobbing()
	{
		Register("amplitude", &amplitude_);
		Register("frequency", &frequency_);
		Register("phase", &phase_);
	}

	void Bobbing::Update()
	{
		const float deltaTime = GetDeltaTime();
		if (deltaTime == 0.0f)
		{
			return;
		}
		time_ += deltaTime;
		const Vector3 offset = amplitude_ * std::sin(kTwoPi * (frequency_ * time_ + phase_));
		GameObject* owner = GetOwner();
		owner->SetPosition(owner->GetPosition() + (offset - appliedOffset_));
		appliedOffset_ = offset;
	}

	void Bobbing::OnUpdateResumed()
	{
		time_ = 0.0f;
		appliedOffset_ = Vector3{};
	}

	Pulse::Pulse()
	{
		Register("amplitude", &amplitude_);
		Register("frequency", &frequency_);
		Register("phase", &phase_);
		Register("upOnly", &upOnly_);
	}

	void Pulse::Update()
	{
		const float deltaTime = GetDeltaTime();
		if (deltaTime == 0.0f)
		{
			return;
		}
		time_ += deltaTime;
		float wave = std::sin(kTwoPi * (frequency_ * time_ + phase_));
		if (upOnly_)
		{
			// -1〜1 を 0〜1 にする
			wave = wave * 0.5f + 0.5f;
		}
		const auto factorOf = [wave](float amplitude) { return (std::max)(1.0f + amplitude * wave, kMinFactor); };
		const Vector3 factor{ factorOf(amplitude_.x), factorOf(amplitude_.y), factorOf(amplitude_.z) };

		GameObject* owner = GetOwner();
		const Vector3 scale = owner->GetScale();
		// 前のフレームの倍率を外して、新しい倍率を掛ける（前の倍率は下限があるので、0 割りにならない）
		owner->SetScale(Vector3{
			scale.x / appliedFactor_.x * factor.x,
			scale.y / appliedFactor_.y * factor.y,
			scale.z / appliedFactor_.z * factor.z });
		appliedFactor_ = factor;
	}

	void Pulse::OnUpdateResumed()
	{
		time_ = 0.0f;
		appliedFactor_ = Vector3{ 1.0f, 1.0f, 1.0f };
	}
}
