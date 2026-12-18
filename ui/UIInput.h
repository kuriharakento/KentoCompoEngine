#pragma once
#include "math/Vector2.h"

namespace KCE
{
/**
 * @brief 十字キー・スティックなどで押した方向（UI のフォーカス移動に使う）
 */
enum class UINavigation
{
	None,
	Up,
	Down,
	Left,
	Right,
};

/**
 * @brief UI に渡す、そのフレームの入力
 *
 * - エンジンは GameInput のようなゲーム側の入力に依存しない。ゲームがここへ詰めて UICanvas::Update に渡す
 * - 「押した」「離した」「方向」「決定」は、そのフレームに起きたときだけ真にする（押しっぱなしでは真にしない）
 */
struct UIInput
{
	//! マウスの位置。1920x1080 の仮想画面の座標（Sprite と同じ）
	Vector2 pointer{ 0.0f, 0.0f };
	//! マウスが使える状態か。偽なら、位置を見ない（パッドだけで遊んでいるとき、画面外のとき）
	bool pointerVisible = false;
	//! このフレームにボタンを押した
	bool pointerPressed = false;
	//! このフレームにボタンを離した
	bool pointerReleased = false;
	//! このフレームに押した方向
	UINavigation navigation = UINavigation::None;
	//! このフレームに「決定」を押した（フォーカス中の部品を押す）
	bool submit = false;
};
} // namespace KCE
