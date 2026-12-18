#pragma once
#include <cmath>
#include <cstddef>

#include "ui/UIInput.h"
#include "ui/UIRect.h"

namespace KCE
{
/**
 * @brief フォーカスを受けられる部品 1 つぶんの情報（フォーカス移動の計算用）
 */
struct UIFocusCandidate
{
	UIRectArea area;
	bool enabled = true;
};

/**
 * @brief 方向を押したとき、次にフォーカスする部品を探す
 *
 * - 押した方向にある部品のうち、「進む距離 + 横のずれ × 重み」が一番小さいものを選ぶ。
 *   横のずれを重くしているので、真横（真下）にある部品が、斜めの近い部品より優先される
 * - 今のフォーカスが無いとき（-1）は、向きによらず、最初の有効な部品を選ぶ
 * - 押した方向に部品が無いときは、今のフォーカスのままにする（端で止まる）
 *
 * @param items 部品の一覧。並びの順番は、フォーカスが無いときの「最初」を決める
 * @param count 個数
 * @param current 今フォーカスしている番号。無ければ -1
 * @param direction 押した方向
 * @return 次にフォーカスする番号。有効な部品が 1 つも無ければ -1
 */
inline int FindNextFocus(const UIFocusCandidate* items, size_t count, int current, UINavigation direction)
{
	// 横（縦）のずれに掛ける重み。大きいほど、真っ直ぐ先にある物を選びやすい
	constexpr float kCrossAxisWeight = 2.0f;
	// 同じ高さ（位置）に並んだ物を、進んだ内に数えないための余裕
	constexpr float kMinStep = 0.001f;
	constexpr float kHalf = 0.5f;

	if (!items || count == 0)
	{
		return -1;
	}
	const bool hasCurrent = current >= 0 && static_cast<size_t>(current) < count && items[current].enabled;
	if (!hasCurrent)
	{
		for (size_t i = 0; i < count; ++i)
		{
			if (items[i].enabled)
			{
				return static_cast<int>(i);
			}
		}
		return -1;
	}
	if (direction == UINavigation::None)
	{
		return current;
	}

	const UIRectArea& from = items[current].area;
	const float fromX = from.x + from.width * kHalf;
	const float fromY = from.y + from.height * kHalf;

	int best = current;
	float bestScore = 0.0f;
	for (size_t i = 0; i < count; ++i)
	{
		if (static_cast<int>(i) == current || !items[i].enabled)
		{
			continue;
		}
		const UIRectArea& to = items[i].area;
		const float dx = to.x + to.width * kHalf - fromX;
		const float dy = to.y + to.height * kHalf - fromY;

		float forward = 0.0f;
		float cross = 0.0f;
		switch (direction)
		{
		case UINavigation::Up:
			forward = -dy;
			cross = std::fabs(dx);
			break;
		case UINavigation::Down:
			forward = dy;
			cross = std::fabs(dx);
			break;
		case UINavigation::Left:
			forward = -dx;
			cross = std::fabs(dy);
			break;
		case UINavigation::Right:
			forward = dx;
			cross = std::fabs(dy);
			break;
		case UINavigation::None:
			break;
		}
		if (forward <= kMinStep)
		{
			continue;
		}
		const float score = forward + cross * kCrossAxisWeight;
		if (best == current || score < bestScore)
		{
			best = static_cast<int>(i);
			bestScore = score;
		}
	}
	return best;
}
} // namespace KCE
