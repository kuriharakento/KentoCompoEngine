#pragma once
#include <string>

#include "graphics/2d/TextSprite.h"
#include "ui/UIElement.h"
#include "ui/UIResources.h"

namespace KCE
{
/**
 * @brief 文字を 1 つ描く部品
 *
 * - 文字は TextSprite（日本語対応）。揃え（Left / Center / Right）は、長方形の左端 / 中央 / 右端が基準になる
 * - 縦は、既定では長方形の真ん中に 1 行を置く（SetVerticalCenter(false) で上揃え）
 * - 文字を描くと、スプライト用の設定が上書きされるので、描いたあとで戻す（続く部品が Sprite を描けるように）
 */
class UILabel : public UIElement
{
public:
	/**
	 * @brief 初期化
	 * @param resources textPipeline と glyphAtlas が必要
	 * @return 作れたら真。文字用の物が無いときは偽
	 */
	bool Initialize(const UIResources& resources);

	/** @brief 表示する文字列（UTF-8）。改行は '\n' */
	void SetText(const std::string& utf8Text) { text_.SetText(utf8Text); }
	/** @brief 文字の大きさ（ピクセル） */
	void SetFontSize(float pixelSize);
	void SetColor(const Vector4& color) { baseColor_ = color; }
	void SetAlign(TextAlign align) { align_ = align; }
	/** @brief 縦を長方形の真ん中に置くか。偽なら上揃え */
	void SetVerticalCenter(bool center) { verticalCenter_ = center; }
	/** @brief 先頭から何文字まで出すか（タイプライター送り用）。TextSprite::kShowAll で全部 */
	void SetVisibleCount(size_t count) { text_.SetVisibleCount(count); }

protected:
	void OnLayout() override;
	void OnDraw() override;

private:
	TextSprite text_;
	// 文字を描いたあとで、スプライト用の設定へ戻すのに使う。所有しない（Framework が先に死なない）
	SpriteCommon* spriteCommon_ = nullptr;
	TextAlign align_ = TextAlign::Left;
	bool verticalCenter_ = true;
	float fontSize_ = 48.0f;
	// 動きの色（tint）を掛ける前の色。描くときに掛ける
	Vector4 baseColor_{ 1.0f, 1.0f, 1.0f, 1.0f };
};
} // namespace KCE
