#pragma once
#include "graphics/2d/Sprite.h"
#include "ui/UIRect.h"

namespace KCE
{
/**
 * @brief 決まった長方形を、スプライトの位置と大きさに写す
 * @details スプライトの位置は「アンカーポイント（SetAnchorPoint）の点」なので、
 *          長方形の左上から、アンカーポイントぶんだけ内側へ進めた点を位置にする。
 *          回転は、そのアンカーポイントを中心に回る
 * @param area 画面の上での長方形（UILayoutNode::Resolve の結果）
 * @param sprite 動かすスプライト
 */
inline void ApplyUIRectToSprite(const UIRectArea& area, Sprite& sprite)
{
	const Vector2& pivot = sprite.GetAnchorPoint();
	sprite.SetSize({ area.width, area.height });
	sprite.SetPosition({ area.x + area.width * pivot.x, area.y + area.height * pivot.y });
}
} // namespace KCE
