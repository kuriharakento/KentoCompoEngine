#pragma once
/**
 * @file CurveOption.h
 * @brief 寿命の中の変化をカーブで指定できるモジュールの共通部分
 */
#include <algorithm>
#include "effects/particle/dynamic/DynamicInput.h"

namespace KCE
{
/**
 * @brief 開始値から終了値へ進む割合を、カーブで決める設定
 *
 * - カーブがあるときは、モジュール側のイージングの代わりに使う
 * - カーブの値 0 が開始値、1 が終了値。範囲外の値も使える
 */
class CurveOption
{
public:
	void SetCurve(const AnimationCurve& curve) { curve_ = curve; useCurve_ = true; }
	void ClearCurve() { useCurve_ = false; }
	bool HasCurve() const { return useCurve_; }
	AnimationCurve& GetCurve() { return curve_; }
	const AnimationCurve& GetCurve() const { return curve_; }

private:
	AnimationCurve curve_;
	bool useCurve_ = false;
};
} // namespace KCE
