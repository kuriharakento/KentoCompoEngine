#pragma once
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "math/Vector4.h"
#include "ui/UIRect.h"

namespace KCE
{
/**
 * @brief 部品の見た目に上乗せする動き（シーケンサなどが毎フレーム書く）
 *
 * - レイアウト（アンカーとオフセット）は書き換えず、その上に重ねる。画面や親が変わっても動きが崩れない
 * - offset は位置のずれ（ピクセル）、scale は中心を基準にした拡大率、tint は色の乗算
 * - offset / scale / tint は子にも効く（親が動けば子も動く、親が透明なら子も透明）。rotation は自分の画像だけ回る
 */
struct UIAnimation
{
	Vector2 offset{ 0.0f, 0.0f };
	Vector2 scale{ 1.0f, 1.0f };
	// ラジアン。画像（UIImage）だけに効く
	float rotation = 0.0f;
	Vector4 tint{ 1.0f, 1.0f, 1.0f, 1.0f };
};

/**
 * @brief 長方形に、中心を基準にした拡大とずれを掛ける
 * @param area レイアウトで決まった長方形
 * @param animation 上乗せする動き
 * @return 動きを掛けた長方形。拡大率が負でも幅・高さは 0 以上にする
 */
inline UIRectArea ApplyUIAnimationToArea(const UIRectArea& area, const UIAnimation& animation)
{
	constexpr float kHalf = 0.5f;
	const float width = (std::max)(0.0f, area.width * animation.scale.x);
	const float height = (std::max)(0.0f, area.height * animation.scale.y);
	const float centerX = area.x + area.width * kHalf + animation.offset.x;
	const float centerY = area.y + area.height * kHalf + animation.offset.y;
	return { centerX - width * kHalf, centerY - height * kHalf, width, height };
}

/** @brief 色を成分ごとに掛ける */
inline Vector4 MultiplyColor(const Vector4& a, const Vector4& b)
{
	return Vector4{ a.x * b.x, a.y * b.y, a.z * b.z, a.w * b.w };
}

/**
 * @brief UI 部品の基底。長方形（UIRect）と、子の部品を持つ
 *
 * - そのまま使うと、見た目の無い入れ物（グループ）になる。子をまとめて動かす・隠す・無効にするのに使う
 * - 子は親が所有する。親を壊すと子も壊れる
 * - 長方形は、毎フレーム Layout で親から決め直す（親が動けば子も動く）
 * - 非表示（SetVisible(false)）にすると、子も描かれず、操作も受けない。無効（SetEnabled(false)）も、子ごと操作を受けない
 * - 見た目を持つ部品は、OnLayout / OnUpdate / OnDraw を継承して作る
 */
class UIElement
{
public:
	UIElement() = default;
	virtual ~UIElement() = default;
	UIElement(const UIElement&) = delete;
	UIElement& operator=(const UIElement&) = delete;

	void SetName(std::string name) { name_ = std::move(name); }
	const std::string& GetName() const { return name_; }

	/** @brief 親に対する長方形（アンカーとオフセット）を決める */
	void SetRect(const UIRect& rect) { rect_ = rect; }
	const UIRect& GetRect() const { return rect_; }

	/** @brief 直近の Layout で決まった、画面の上での長方形（動きを掛けた後） */
	const UIRectArea& GetArea() const { return area_; }

	/** @brief 見た目に上乗せする動き。次の Layout から効く */
	void SetAnimation(const UIAnimation& animation) { animation_ = animation; }
	const UIAnimation& GetAnimation() const { return animation_; }
	/** @brief 動きを無しに戻す */
	void ResetAnimation() { animation_ = UIAnimation{}; }
	/** @brief 親の色の乗算も含めた、描くときの色の乗算。直近の Layout で決まる */
	const Vector4& GetEffectiveTint() const { return effectiveTint_; }

	void SetVisible(bool visible) { visible_ = visible; }
	bool IsVisible() const { return visible_; }
	void SetEnabled(bool enabled) { enabled_ = enabled; }
	bool IsEnabled() const { return enabled_; }

	/**
	 * @brief 子を足して所有する
	 * @param child 子。所有権はこの部品へ移る
	 * @return 足した子（借りるだけ。この部品が生きている間だけ有効）
	 */
	template<class T>
	T* AddChild(std::unique_ptr<T> child)
	{
		T* raw = child.get();
		AttachChild(std::unique_ptr<UIElement>(std::move(child)));
		return raw;
	}

	/** @brief 親。根は nullptr。所有しない（親が子を所有している） */
	UIElement* GetParent() const { return parent_; }
	const std::vector<std::unique_ptr<UIElement>>& GetChildren() const { return children_; }

	/**
	 * @brief 親の長方形から、自分と子の長方形を決め直す
	 * @param parentArea 親の長方形（根なら画面）
	 * @param parentTint 親の色の乗算（根なら無し）
	 */
	void Layout(const UIRectArea& parentArea, const Vector4& parentTint = Vector4{ 1.0f, 1.0f, 1.0f, 1.0f });
	/** @brief 自分と子を更新する。非表示なら子も含めて何もしない */
	void UpdateTree(float deltaTime);
	/** @brief 自分と子を描く（親が先、子があと）。非表示なら子も含めて何もしない */
	void DrawTree();

	/** @return マウスやフォーカスで操作できる部品なら真（ボタンなど） */
	virtual bool IsInteractive() const { return false; }
	/** @brief 決定された（クリック、または決定ボタン）。操作できる部品が継承する */
	virtual void Activate() {}

	/** @brief フォーカス中か。UICanvas が毎フレーム決める */
	void SetFocused(bool focused) { focused_ = focused; }
	bool IsFocused() const { return focused_; }
	/** @brief 押されている最中か（押して、まだ離していない）。UICanvas が毎フレーム決める */
	void SetPressed(bool pressed) { pressed_ = pressed; }
	bool IsPressed() const { return pressed_; }

protected:
	/** @brief 長方形が決まった後に呼ばれる。見た目（スプライトの位置など）を合わせる */
	virtual void OnLayout() {}
	virtual void OnUpdate(float deltaTime) { (void)deltaTime; }
	virtual void OnDraw() {}

private:
	void AttachChild(std::unique_ptr<UIElement> child);

	std::string name_;
	UIRect rect_ = UIRect::Stretch(0.0f, 0.0f, 0.0f, 0.0f);
	UIRectArea area_;
	UIAnimation animation_;
	Vector4 effectiveTint_{ 1.0f, 1.0f, 1.0f, 1.0f };
	bool visible_ = true;
	bool enabled_ = true;
	bool focused_ = false;
	bool pressed_ = false;
	// 親。所有しない（親が子を所有するので、子より先に死なない）
	UIElement* parent_ = nullptr;
	std::vector<std::unique_ptr<UIElement>> children_;
};
} // namespace KCE
