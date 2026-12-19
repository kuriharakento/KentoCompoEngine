#include "ui/UIMotion.h"

#include <algorithm>
#include <cmath>

namespace KCE
{
namespace
{
constexpr float kPi = 3.14159265f;
// 揺れの回数（動いている間に何往復するか）
constexpr float kShakeCycles = 4.0f;

// イージング式の定数（easings.net の式に由来する）
constexpr float kHalf = 0.5f;
constexpr float kExpoRate = 10.0f;
constexpr float kBackC1 = 1.70158f;
constexpr float kBackC2 = kBackC1 * 1.525f;
constexpr float kBackC3 = kBackC1 + 1.0f;
constexpr float kElasticC4 = 2.0f * kPi / 3.0f;
constexpr float kElasticC5 = 2.0f * kPi / 4.5f;
// 弾むカーブの式の係数
constexpr float kBounceN1 = 7.5625f;
constexpr float kBounceD1 = 2.75f;
// ベジェの x から媒介変数を探す二分法の回数（24 回で、1 / 1600 万の精度）
constexpr int kBezierIterations = 24;

float PowerIn(float t, float power) { return std::pow(t, power); }
float PowerOut(float t, float power) { return 1.0f - std::pow(1.0f - t, power); }
float PowerInOut(float t, float power)
{
	return t < kHalf ? std::pow(2.0f, power - 1.0f) * std::pow(t, power) : 1.0f - std::pow(-2.0f * t + 2.0f, power) * kHalf;
}

float BounceOut(float t)
{
	if (t < 1.0f / kBounceD1) { return kBounceN1 * t * t; }
	if (t < 2.0f / kBounceD1) { t -= 1.5f / kBounceD1; return kBounceN1 * t * t + 0.75f; }
	if (t < 2.5f / kBounceD1) { t -= 2.25f / kBounceD1; return kBounceN1 * t * t + 0.9375f; }
	t -= 2.625f / kBounceD1;
	return kBounceN1 * t * t + 0.984375f;
}

// CSS の cubic-bezier() と同じ。x（時間）から媒介変数を二分法で求めて、y を返す
float SolveCubicBezier(const Vector4& b, float x)
{
	const float x1 = std::clamp(b.x, 0.0f, 1.0f);
	const float x2 = std::clamp(b.z, 0.0f, 1.0f);
	const auto sample = [](float p1, float p2, float s)
	{
		const float u = 1.0f - s;
		return 3.0f * u * u * s * p1 + 3.0f * u * s * s * p2 + s * s * s;
	};
	float low = 0.0f;
	float high = 1.0f;
	float s = x;
	for (int i = 0; i < kBezierIterations; ++i)
	{
		s = (low + high) * kHalf;
		if (sample(x1, x2, s) < x) { low = s; }
		else { high = s; }
	}
	return sample(b.y, b.w, s);
}

float Lerp(float from, float to, float t) { return from + (to - from) * t; }

// 部品の木に target があるか
bool IsInTree(const UIElement& root, const UIElement* target)
{
	if (&root == target) { return true; }
	for (const auto& child : root.GetChildren())
	{
		if (IsInTree(*child, target)) { return true; }
	}
	return false;
}
} // namespace

float ApplyUIMotionEase(UIMotionEase ease, float progress, const Vector4& bezier)
{
	const float t = std::clamp(progress, 0.0f, 1.0f);
	// 端は必ず 0 と 1 にする（式の丸め誤差で、終わりの状態がずれないように）
	if (t <= 0.0f) { return 0.0f; }
	if (t >= 1.0f) { return 1.0f; }

	switch (ease)
	{
	case UIMotionEase::Linear: return t;

	case UIMotionEase::SineIn: return 1.0f - std::cos(t * kPi * kHalf);
	case UIMotionEase::SineOut: return std::sin(t * kPi * kHalf);
	case UIMotionEase::SineInOut: return -(std::cos(kPi * t) - 1.0f) * kHalf;

	case UIMotionEase::QuadIn: return PowerIn(t, 2.0f);
	case UIMotionEase::QuadOut: return PowerOut(t, 2.0f);
	case UIMotionEase::QuadInOut: return PowerInOut(t, 2.0f);
	case UIMotionEase::CubicIn: return PowerIn(t, 3.0f);
	case UIMotionEase::CubicOut: return PowerOut(t, 3.0f);
	case UIMotionEase::CubicInOut: return PowerInOut(t, 3.0f);
	case UIMotionEase::QuartIn: return PowerIn(t, 4.0f);
	case UIMotionEase::QuartOut: return PowerOut(t, 4.0f);
	case UIMotionEase::QuartInOut: return PowerInOut(t, 4.0f);
	case UIMotionEase::QuintIn: return PowerIn(t, 5.0f);
	case UIMotionEase::QuintOut: return PowerOut(t, 5.0f);
	case UIMotionEase::QuintInOut: return PowerInOut(t, 5.0f);

	case UIMotionEase::ExpoIn: return std::pow(2.0f, kExpoRate * t - kExpoRate);
	case UIMotionEase::ExpoOut: return 1.0f - std::pow(2.0f, -kExpoRate * t);
	case UIMotionEase::ExpoInOut:
		return t < kHalf ? std::pow(2.0f, kExpoRate * 2.0f * t - kExpoRate) * kHalf
			: (2.0f - std::pow(2.0f, -kExpoRate * 2.0f * t + kExpoRate)) * kHalf;

	case UIMotionEase::CircIn: return 1.0f - std::sqrt(1.0f - t * t);
	case UIMotionEase::CircOut: return std::sqrt(1.0f - (t - 1.0f) * (t - 1.0f));
	case UIMotionEase::CircInOut:
		return t < kHalf ? (1.0f - std::sqrt(1.0f - 4.0f * t * t)) * kHalf
			: (std::sqrt(1.0f - (-2.0f * t + 2.0f) * (-2.0f * t + 2.0f)) + 1.0f) * kHalf;

	case UIMotionEase::BackIn: return kBackC3 * t * t * t - kBackC1 * t * t;
	case UIMotionEase::BackOut:
	{
		const float u = t - 1.0f;
		return 1.0f + kBackC3 * u * u * u + kBackC1 * u * u;
	}
	case UIMotionEase::BackInOut:
	{
		if (t < kHalf)
		{
			const float u = 2.0f * t;
			return u * u * ((kBackC2 + 1.0f) * u - kBackC2) * kHalf;
		}
		const float u = 2.0f * t - 2.0f;
		return (u * u * ((kBackC2 + 1.0f) * u + kBackC2) + 2.0f) * kHalf;
	}

	case UIMotionEase::ElasticIn: return -std::pow(2.0f, kExpoRate * t - kExpoRate) * std::sin((kExpoRate * t - 10.75f) * kElasticC4);
	case UIMotionEase::ElasticOut: return std::pow(2.0f, -kExpoRate * t) * std::sin((kExpoRate * t - 0.75f) * kElasticC4) + 1.0f;
	case UIMotionEase::ElasticInOut:
		return t < kHalf
			? -(std::pow(2.0f, 20.0f * t - 10.0f) * std::sin((20.0f * t - 11.125f) * kElasticC5)) * kHalf
			: std::pow(2.0f, -20.0f * t + 10.0f) * std::sin((20.0f * t - 11.125f) * kElasticC5) * kHalf + 1.0f;

	case UIMotionEase::BounceIn: return 1.0f - BounceOut(1.0f - t);
	case UIMotionEase::BounceOut: return BounceOut(t);
	case UIMotionEase::BounceInOut:
		return t < kHalf ? (1.0f - BounceOut(1.0f - 2.0f * t)) * kHalf : (1.0f + BounceOut(2.0f * t - 1.0f)) * kHalf;

	case UIMotionEase::CubicBezier: return SolveCubicBezier(bezier, t);
	}
	return t;
}

float GetUIMotionTotalTime(const UIMotionDesc& motion)
{
	return (std::max)(motion.delay, 0.0f) + (std::max)(motion.duration, 0.0f);
}

void ApplyUIMotion(const UIMotionDesc& motion, float time, UIAnimation& animation)
{
	const float local = time - (std::max)(motion.delay, 0.0f);
	const float progress = motion.duration > 0.0f ? std::clamp(local / motion.duration, 0.0f, 1.0f) : 1.0f;
	const float eased = ApplyUIMotionEase(motion.ease, progress, motion.bezier);
	const bool finished = progress >= 1.0f;

	switch (motion.kind)
	{
	case UIMotionKind::Fade:
		animation.tint.w = std::clamp(Lerp(motion.fromAlpha, motion.toAlpha, eased), 0.0f, 1.0f);
		break;
	case UIMotionKind::Slide:
		animation.offset.x = Lerp(motion.fromOffset.x, motion.toOffset.x, eased);
		animation.offset.y = Lerp(motion.fromOffset.y, motion.toOffset.y, eased);
		break;
	case UIMotionKind::Pop:
	{
		// 途中で一番大きくなり、終わりで元の大きさに戻る（正弦の半周期）
		const float grow = finished ? 0.0f : motion.popScale * std::sin(kPi * eased);
		animation.scale = { 1.0f + grow, 1.0f + grow };
		break;
	}
	case UIMotionKind::Shake:
		// だんだん小さくなる横揺れ。終わりでぴたりと止める
		animation.offset.x = finished ? 0.0f : motion.shakeAmplitude * std::sin(2.0f * kPi * kShakeCycles * progress) * (1.0f - progress);
		break;
	}
}

void UIMotionPlayer::Play(UIElement& target, const UIMotionDesc& motion, std::function<void()> onFinished)
{
	// 同じ部品の前の動きは置き換える
	for (Active& active : active_)
	{
		if (active.target == &target)
		{
			active.motion = motion;
			active.time = 0.0f;
			active.onFinished = std::move(onFinished);
			return;
		}
	}
	active_.push_back({ &target, motion, 0.0f, std::move(onFinished) });
}

void UIMotionPlayer::Update(UIElement& root, float deltaTime)
{
	finished_.clear();
	for (size_t i = 0; i < active_.size();)
	{
		Active& active = active_[i];
		// 木から消えた部品は外す
		if (!IsInTree(root, active.target))
		{
			active_.erase(active_.begin() + static_cast<std::ptrdiff_t>(i));
			continue;
		}

		active.time += (std::max)(deltaTime, 0.0f);
		UIAnimation animation = active.target->GetAnimation();
		ApplyUIMotion(active.motion, active.time, animation);
		active.target->SetAnimation(animation);

		if (active.time >= GetUIMotionTotalTime(active.motion))
		{
			if (active.onFinished) { finished_.push_back(std::move(active.onFinished)); }
			active_.erase(active_.begin() + static_cast<std::ptrdiff_t>(i));
			continue;
		}
		++i;
	}

	// 通知は、一覧をいじり終わってから呼ぶ（通知の中で次の動きを再生できるように）
	for (const auto& notify : finished_) { notify(); }
	finished_.clear();
}

bool UIMotionPlayer::IsPlaying(const UIElement& target) const
{
	return std::any_of(active_.begin(), active_.end(), [&target](const Active& a) { return a.target == &target; });
}
} // namespace KCE
