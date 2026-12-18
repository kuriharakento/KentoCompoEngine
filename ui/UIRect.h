#pragma once
#include <algorithm>

#include "math/Vector2.h"

namespace KCE
{
/**
 * @brief 画面（またはパネル）の上の長方形。左上が基準で、Y は下向き
 */
struct UIRectArea
{
	float x = 0.0f;
	float y = 0.0f;
	float width = 0.0f;
	float height = 0.0f;
};

/**
 * @brief 親の長方形に対して、自分の長方形をどう決めるか（アンカー + オフセット）
 *
 * - anchorMin / anchorMax は、親の長方形の中の位置（0〜1。左上が 0,0、右下が 1,1）
 * - offsetMin / offsetMax は、そのアンカーの位置からのずれ（ピクセル。右・下が正）
 * - 左上の角 = 親の(anchorMin) + offsetMin、右下の角 = 親の(anchorMax) + offsetMax
 * - anchorMin == anchorMax なら、親が伸び縮みしても大きさは変わらない（位置だけ追う）
 * - anchorMin != anchorMax なら、その方向は親に合わせて伸び縮みする（余白を保つ）
 */
struct UIRect
{
	Vector2 anchorMin{ 0.0f, 0.0f };
	Vector2 anchorMax{ 0.0f, 0.0f };
	Vector2 offsetMin{ 0.0f, 0.0f };
	Vector2 offsetMax{ 0.0f, 0.0f };

	/**
	 * @brief 大きさが決まった物を、アンカーの点から置く
	 * @param anchor 親の中の基準点（0〜1）。右上なら (1, 0)
	 * @param pivot 自分の中の基準点（0〜1）。中心なら (0.5, 0.5)
	 * @param anchoredPosition アンカーの点から、自分の基準点までのずれ（ピクセル）
	 * @param size 大きさ（ピクセル）
	 */
	static UIRect Anchored(const Vector2& anchor, const Vector2& pivot, const Vector2& anchoredPosition, const Vector2& size)
	{
		UIRect rect;
		rect.anchorMin = anchor;
		rect.anchorMax = anchor;
		rect.offsetMin = { anchoredPosition.x - pivot.x * size.x, anchoredPosition.y - pivot.y * size.y };
		rect.offsetMax = { rect.offsetMin.x + size.x, rect.offsetMin.y + size.y };
		return rect;
	}

	/**
	 * @brief 親いっぱいに広げて、四辺に余白を残す
	 * @param left 左の余白（ピクセル）
	 * @param top 上の余白（ピクセル）
	 * @param right 右の余白（ピクセル）
	 * @param bottom 下の余白（ピクセル）
	 */
	static UIRect Stretch(float left, float top, float right, float bottom)
	{
		UIRect rect;
		rect.anchorMin = { 0.0f, 0.0f };
		rect.anchorMax = { 1.0f, 1.0f };
		rect.offsetMin = { left, top };
		rect.offsetMax = { -right, -bottom };
		return rect;
	}
};

/**
 * @brief 親の長方形から、自分の長方形を決める
 * @param rect 自分のアンカーとオフセット
 * @param parent 親の長方形
 * @return 自分の長方形。幅や高さが負になるときは 0 にする
 */
inline UIRectArea ResolveUIRect(const UIRect& rect, const UIRectArea& parent)
{
	const float minX = parent.x + parent.width * rect.anchorMin.x + rect.offsetMin.x;
	const float minY = parent.y + parent.height * rect.anchorMin.y + rect.offsetMin.y;
	const float maxX = parent.x + parent.width * rect.anchorMax.x + rect.offsetMax.x;
	const float maxY = parent.y + parent.height * rect.anchorMax.y + rect.offsetMax.y;
	return { minX, minY, (std::max)(0.0f, maxX - minX), (std::max)(0.0f, maxY - minY) };
}

/**
 * @brief 親子のつながりを持つ UIRect。親をたどって、画面の上での長方形を決める
 *
 * - 親は所有しない。親は、この子より長生きさせること（子を先に壊す）
 * - 親の持ち主は循環させないこと。念のため、たどる段数に上限がある
 */
class UILayoutNode
{
public:
	void SetRect(const UIRect& rect) { rect_ = rect; }
	const UIRect& GetRect() const { return rect_; }

	/**
	 * @brief 親を決める
	 * @param parent 親。所有しない（この子より長生きさせる）。nullptr なら画面が親
	 */
	void SetParent(const UILayoutNode* parent) { parent_ = parent; }
	const UILayoutNode* GetParent() const { return parent_; }

	/**
	 * @brief 画面の上での長方形を決める
	 * @param screen 画面全体の長方形（根の親）
	 * @return 自分の長方形。親の循環が深すぎるときは、画面を返す
	 */
	UIRectArea Resolve(const UIRectArea& screen) const
	{
		return ResolveWithDepth(screen, 0);
	}

private:
	// 親をたどる段数の上限。循環して無限に回るのを防ぐ
	static constexpr int kMaxDepth = 32;

	UIRectArea ResolveWithDepth(const UIRectArea& screen, int depth) const
	{
		if (depth >= kMaxDepth)
		{
			return screen;
		}
		const UIRectArea parentArea = parent_ ? parent_->ResolveWithDepth(screen, depth + 1) : screen;
		return ResolveUIRect(rect_, parentArea);
	}

	UIRect rect_;
	// 親。所有しない（この子より長生きさせる）
	const UILayoutNode* parent_ = nullptr;
};
} // namespace KCE
