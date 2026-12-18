#pragma once
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "ui/UIRect.h"

namespace KCE
{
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

	/** @brief 直近の Layout で決まった、画面の上での長方形 */
	const UIRectArea& GetArea() const { return area_; }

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
	 */
	void Layout(const UIRectArea& parentArea);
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
	bool visible_ = true;
	bool enabled_ = true;
	bool focused_ = false;
	bool pressed_ = false;
	// 親。所有しない（親が子を所有するので、子より先に死なない）
	UIElement* parent_ = nullptr;
	std::vector<std::unique_ptr<UIElement>> children_;
};
} // namespace KCE
