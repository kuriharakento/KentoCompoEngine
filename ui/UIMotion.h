#pragma once
#include <functional>
#include <vector>

#include "ui/UIElement.h"
#include "ui/UIMotionDesc.h"

namespace KCE
{
/**
 * @brief カーブを通した進み具合
 * @param ease カーブの種類
 * @param progress 進み具合 0〜1（範囲外は端に収める）
 * @param bezier ease が CubicBezier のときの制御点 (x1, y1, x2, y2)。ほかの種類では使わない
 * @return 変換後の進み具合。端（0 と 1）は 0 と 1 になる。Back・Elastic・ベジェは途中で範囲を出ることがある
 */
float ApplyUIMotionEase(UIMotionEase ease, float progress, const Vector4& bezier = Vector4{ 0.25f, 0.1f, 0.25f, 1.0f });

/** @brief 待ちを含めた、動きが終わるまでの時間（秒） */
float GetUIMotionTotalTime(const UIMotionDesc& motion);

/**
 * @brief 動き開始からの時間に応じて、部品の動き（UIAnimation）のうち、その動きが担当する項目だけを書き換える
 * @param motion 動き
 * @param time 再生を始めてからの時間（秒）。待ちの間は開始時の状態、終わったあとは終了時の状態
 * @param animation 書き換える先。Fade は tint の透明度、Slide は offset、Pop は scale、Shake は offset.x だけを書く
 */
void ApplyUIMotion(const UIMotionDesc& motion, float time, UIAnimation& animation);

/**
 * @brief 動きを再生する。UICanvas が 1 つ持ち、Update のたびに進める
 *
 * - 1 つの部品に同時に動かせる動きは 1 つ。あとから再生したものが、前のものを置き換える（前の終了通知は呼ばれない）
 * - Fade と Slide は、終わった状態のまま残る。Pop と Shake は、終わると元の状態に戻る
 * - 終了通知の中で、次の動きを再生してよい（動きをつなぐのはこれで行う）
 */
class UIMotionPlayer
{
public:
	/**
	 * @brief 動きを再生する
	 * @param target 動かす部品。借りるだけ（再生中に木から消えたら、次の Update で外す）
	 * @param motion 動き（中身をコピーして持つ）
	 * @param onFinished 終わったときに呼ぶ。不要なら空
	 */
	void Play(UIElement& target, const UIMotionDesc& motion, std::function<void()> onFinished = {});

	/**
	 * @brief 再生中の動きを進めて、部品へ反映する
	 * @param root 部品の木の根。再生中の部品がまだ木にあるかを確かめるのに使う
	 * @param deltaTime 経過時間（秒）
	 */
	void Update(UIElement& root, float deltaTime);

	/** @brief 再生中の動きをすべてやめる。部品は、そのときの状態のまま */
	void StopAll() { active_.clear(); }
	/** @brief その部品の動きが再生中か */
	bool IsPlaying(const UIElement& target) const;
	bool IsAnyPlaying() const { return !active_.empty(); }

private:
	struct Active
	{
		UIElement* target = nullptr;
		UIMotionDesc motion;
		float time = 0.0f;
		std::function<void()> onFinished;
	};
	std::vector<Active> active_;
	// 終わった動きの通知。使い回して、フレームごとに確保しない
	std::vector<std::function<void()>> finished_;
};
} // namespace KCE
