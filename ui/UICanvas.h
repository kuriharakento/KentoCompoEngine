#pragma once
#include <vector>

#include "ui/UIElement.h"
#include "ui/UIFocus.h"
#include "ui/UIInput.h"
#include "ui/UIMotion.h"

namespace KCE
{
/**
 * @brief UI 部品の木を持ち、入力（マウス・方向・決定）を部品へ振り分ける
 *
 * - 根（GetRoot）の下に部品を足していく。根は画面いっぱいに広がる
 * - 毎フレーム Update（長方形の決め直し → 入力の処理 → 部品の更新）してから Draw する
 * - マウスが乗った部品にフォーカスが移る（マウスが動いたときだけ）。方向を押すと、フォーカスが隣へ移る
 * - 押した部品の上で離したときだけ、決定（Activate）される。押したまま別の所へ動かして離すと、何も起きない
 * - 決定ボタン（submit）は、フォーカス中の部品を決定する
 * - 重なっているときは、あとに描く（上にある）部品が先にマウスを受ける
 */
class UICanvas
{
public:
	UICanvas();

	UIElement& GetRoot() { return root_; }
	const UIElement& GetRoot() const { return root_; }

	/** @brief 画面の長方形。既定は 1920x1080 の仮想画面 */
	void SetScreenArea(const UIRectArea& area) { screenArea_ = area; }
	const UIRectArea& GetScreenArea() const { return screenArea_; }

	/**
	 * @brief 1 フレームぶんの更新
	 * @param input そのフレームの入力
	 * @param deltaTime 経過時間（秒）
	 */
	void Update(const UIInput& input, float deltaTime);

	/** @brief 描く（Update の後） */
	void Draw();

	/** @brief 動きの再生。Update のたびに進む。再生は部品の名前から行うなら UILayout::Play が便利 */
	UIMotionPlayer& GetMotions() { return motions_; }

	/** @brief フォーカス中の部品。無ければ nullptr。借りるだけ */
	UIElement* GetFocused() const { return focused_; }
	/** @brief マウスが乗っている部品。無ければ nullptr。借りるだけ */
	UIElement* GetHovered() const { return hovered_; }
	/**
	 * @brief フォーカスを決める
	 * @param element フォーカスする部品。操作できない物・この木に無い物を渡しても、次の Update で外れる
	 */
	void SetFocus(UIElement* element) { focused_ = element; }

private:
	/** @brief 操作できる部品（表示中・有効）を、描く順に集める。操作できない部品の押下・フォーカスは外す */
	void CollectInteractive(UIElement& element, bool parentActive);
	static bool Contains(const UIRectArea& area, const Vector2& point);

	UIElement root_;
	UIRectArea screenArea_{ 0.0f, 0.0f, 1920.0f, 1080.0f };
	UIMotionPlayer motions_;

	// 以下の部品は、すべて木の中の物を借りているだけ（所有しない）。毎フレーム集め直すので、消えた物は次の Update で外れる
	UIElement* focused_ = nullptr;
	UIElement* hovered_ = nullptr;
	UIElement* pressed_ = nullptr;

	// 前のフレームのマウスの位置（動いたかを見る）
	Vector2 lastPointer_{ 0.0f, 0.0f };
	bool lastPointerVisible_ = false;

	// 毎フレームの作業用。使い回して、フレームごとに確保しない
	std::vector<UIElement*> interactives_;
	std::vector<UIFocusCandidate> candidates_;
};
} // namespace KCE
