#pragma once
#include <memory>
#include <string>

#include "ui/UIElement.h"
#include "ui/UIResources.h"
#include "ui/UIWidgetDesc.h"

namespace KCE
{
/**
 * @brief 設計図（UIWidgetDesc）から、部品（と子孫）を組み立てる
 * @details GPU の物（スプライト・文字）を作るので、描画の準備ができてから呼ぶ。
 *          画像や文字の準備に失敗した部品は、見た目の無い入れ物（UIElement）で代わりにする（位置や子は保たれる）
 * @param desc 設計図
 * @param resources 描画に使う物
 * @return 組み立てた部品。名前と UIRect、表示・有効まで写してある
 */
std::unique_ptr<UIElement> BuildUIElement(const UIWidgetDesc& desc, const UIResources& resources);

/**
 * @brief 木の中から、名前の部品を探す
 * @return 無ければ nullptr
 */
UIElement* FindUIElementByName(UIElement& root, const std::string& name);

/**
 * @brief 設計図の木ぜんぶを、キャンバスの根の子として組み立てる
 * @details 根（root）自身は作らず、その子だけをキャンバスの根にぶら下げる
 */
class UICanvas;
void BuildUICanvas(const UIWidgetTree& tree, const UIResources& resources, UICanvas& canvas);
} // namespace KCE
