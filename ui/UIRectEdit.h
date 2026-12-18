#pragma once
#include <algorithm>
#include <cmath>
#include <cstddef>

#include "math/Vector2.h"
#include "ui/UIRect.h"

namespace KCE
{
/**
 * @brief 2D 配置エディタで掴める場所
 */
enum class UIHandle
{
	None,
	Move,		//!< 中身（掴んで動かす）
	TopLeft,
	Top,
	TopRight,
	Right,
	BottomRight,
	Bottom,
	BottomLeft,
	Left,
};

/**
 * @brief 点が、長方形のどこを掴んでいるか
 * @details 四隅、四辺の中点、中身の順に調べる（小さい長方形で重なったら、四隅が先）。
 *          ハンドルは、長方形の縁の点を中心にした正方形
 * @param area 長方形
 * @param point 調べる点（長方形と同じ座標系）
 * @param handleRadius ハンドルの半径（長方形と同じ単位）
 * @return 掴んだ場所。どこでもなければ None
 */
inline UIHandle HitTestUIHandle(const UIRectArea& area, const Vector2& point, float handleRadius)
{
	constexpr float kHalf = 0.5f;
	const float left = area.x;
	const float right = area.x + area.width;
	const float top = area.y;
	const float bottom = area.y + area.height;
	const float centerX = area.x + area.width * kHalf;
	const float centerY = area.y + area.height * kHalf;

	const auto isNear = [&](float x, float y)
	{
		return std::fabs(point.x - x) <= handleRadius && std::fabs(point.y - y) <= handleRadius;
	};
	if (isNear(left, top)) { return UIHandle::TopLeft; }
	if (isNear(right, top)) { return UIHandle::TopRight; }
	if (isNear(right, bottom)) { return UIHandle::BottomRight; }
	if (isNear(left, bottom)) { return UIHandle::BottomLeft; }
	if (isNear(centerX, top)) { return UIHandle::Top; }
	if (isNear(right, centerY)) { return UIHandle::Right; }
	if (isNear(centerX, bottom)) { return UIHandle::Bottom; }
	if (isNear(left, centerY)) { return UIHandle::Left; }
	if (point.x >= left && point.x <= right && point.y >= top && point.y <= bottom)
	{
		return UIHandle::Move;
	}
	return UIHandle::None;
}

/**
 * @brief ハンドルをドラッグしたときの動かし方
 */
struct UIDragOptions
{
	//! 四隅のときだけ、縦横の比を保つ
	bool keepAspect = false;
	//! 反対側の辺も、逆向きに同じだけ動かす（中心を動かさずに広げる）
	bool fromCenter = false;
	//! これより小さくならない（ピクセル）
	float minSize = 1.0f;
};

/**
 * @brief ハンドルを delta だけドラッグしたあとの長方形
 * @param handle 掴んだ場所
 * @param start 掴んだ瞬間の長方形（ドラッグの間は変えずに渡す）
 * @param delta 掴んだ位置からのマウスの移動量
 * @param options 比の固定、中心から広げる、最小の大きさ
 * @return ドラッグ後の長方形。反転はしない（最小の大きさで止まる）
 */
inline UIRectArea ApplyUIHandleDrag(UIHandle handle, const UIRectArea& start, const Vector2& delta, const UIDragOptions& options)
{
	if (handle == UIHandle::None)
	{
		return start;
	}
	if (handle == UIHandle::Move)
	{
		return { start.x + delta.x, start.y + delta.y, start.width, start.height };
	}

	const bool moveLeft = handle == UIHandle::TopLeft || handle == UIHandle::Left || handle == UIHandle::BottomLeft;
	const bool moveRight = handle == UIHandle::TopRight || handle == UIHandle::Right || handle == UIHandle::BottomRight;
	const bool moveTop = handle == UIHandle::TopLeft || handle == UIHandle::Top || handle == UIHandle::TopRight;
	const bool moveBottom = handle == UIHandle::BottomLeft || handle == UIHandle::Bottom || handle == UIHandle::BottomRight;
	const bool isCorner = (moveLeft || moveRight) && (moveTop || moveBottom);

	// 動かす辺の移動量。中心から広げるときは、反対側へ逆向きに同じだけ
	float dLeft = moveLeft ? delta.x : 0.0f;
	float dRight = moveRight ? delta.x : 0.0f;
	float dTop = moveTop ? delta.y : 0.0f;
	float dBottom = moveBottom ? delta.y : 0.0f;
	if (options.fromCenter)
	{
		if (moveLeft) { dRight = -delta.x; }
		if (moveRight) { dLeft = -delta.x; }
		if (moveTop) { dBottom = -delta.y; }
		if (moveBottom) { dTop = -delta.y; }
	}

	float width = start.width - dLeft + dRight;
	float height = start.height - dTop + dBottom;

	// 四隅で比を保つ。大きいほうの変化に合わせる
	if (options.keepAspect && isCorner && start.width > 0.0f && start.height > 0.0f)
	{
		const float scale = (std::max)(width / start.width, height / start.height);
		width = start.width * scale;
		height = start.height * scale;
	}

	width = (std::max)(width, options.minSize);
	height = (std::max)(height, options.minSize);

	// 動かさない側の辺（または中心）を基準に置く
	float x = start.x;
	float y = start.y;
	if (options.fromCenter)
	{
		x = start.x + (start.width - width) * 0.5f;
		y = start.y + (start.height - height) * 0.5f;
	}
	else
	{
		if (moveLeft) { x = start.x + start.width - width; }
		if (moveTop) { y = start.y + start.height - height; }
	}
	return { x, y, width, height };
}

/**
 * @brief 画面の上での長方形から、アンカーはそのままにオフセットだけを求め直す
 * @details ResolveUIRect(返した UIRect, parent) が area になる。ドラッグで動かした結果を、UIRect へ書き戻すのに使う
 * @param original もとの UIRect（アンカーを引き継ぐ）
 * @param parent 親の長方形
 * @param area 求めたい、画面の上での長方形
 */
inline UIRect RectFromArea(const UIRect& original, const UIRectArea& parent, const UIRectArea& area)
{
	UIRect rect = original;
	const float anchorMinX = parent.x + parent.width * original.anchorMin.x;
	const float anchorMinY = parent.y + parent.height * original.anchorMin.y;
	const float anchorMaxX = parent.x + parent.width * original.anchorMax.x;
	const float anchorMaxY = parent.y + parent.height * original.anchorMax.y;
	rect.offsetMin = { area.x - anchorMinX, area.y - anchorMinY };
	rect.offsetMax = { area.x + area.width - anchorMaxX, area.y + area.height - anchorMaxY };
	return rect;
}

/**
 * @brief 値を、格子の目盛りに丸める
 * @param step 目盛りの間隔。0 以下なら丸めない
 */
inline float SnapToGrid(float value, float step)
{
	if (step <= 0.0f)
	{
		return value;
	}
	return std::round(value / step) * step;
}

/**
 * @brief 値が、近くの線に近ければ、その線に合わせる
 * @param value 合わせたい値
 * @param lines 線の位置の並び
 * @param count 線の数
 * @param threshold この距離以内なら合わせる
 * @param snapped 合わせた線の位置（合わせたときだけ書く）
 * @return 合わせたら真
 */
inline bool SnapValueToLines(float value, const float* lines, size_t count, float threshold, float& snapped)
{
	bool found = false;
	float bestDistance = threshold;
	for (size_t i = 0; i < count; ++i)
	{
		const float distance = std::fabs(lines[i] - value);
		if (distance <= bestDistance)
		{
			bestDistance = distance;
			snapped = lines[i];
			found = true;
		}
	}
	return found;
}

/**
 * @brief 長方形の両端と中央のうち、近くの線に一番近いものを線に合わせるための移動量を求める
 * @param minEdge 左（上）の端
 * @param maxEdge 右（下）の端
 * @param lines 線の位置の並び
 * @param count 線の数
 * @param threshold この距離以内なら合わせる
 * @param offset 動かす量（合わせたときだけ書く）
 * @param hitLine 合わせた線の位置（合わせたときだけ書く。ガイドの表示用）
 * @return 合わせたら真
 */
inline bool SnapSpanToLines(float minEdge, float maxEdge, const float* lines, size_t count, float threshold, float& offset, float& hitLine)
{
	constexpr float kHalf = 0.5f;
	const float candidates[3] = { minEdge, (minEdge + maxEdge) * kHalf, maxEdge };
	bool found = false;
	float bestDistance = threshold;
	for (const float candidate : candidates)
	{
		for (size_t i = 0; i < count; ++i)
		{
			const float distance = std::fabs(lines[i] - candidate);
			if (distance <= bestDistance)
			{
				bestDistance = distance;
				offset = lines[i] - candidate;
				hitLine = lines[i];
				found = true;
			}
		}
	}
	return found;
}
} // namespace KCE
