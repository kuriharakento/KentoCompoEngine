#pragma once

namespace KCE
{
class SpriteCommon;
class TextSpritePipeline;
class GlyphAtlas;

/**
 * @brief UI の部品が、描くために借りるもの
 *
 * - すべて所有しない。持ち主（Framework）は、UI の部品より長生きする（シーンの間は生きている）
 * - 文字を出さない部品だけなら、文字用の 2 つは nullptr でよい
 */
struct UIResources
{
	SpriteCommon* spriteCommon = nullptr;
	TextSpritePipeline* textPipeline = nullptr;
	GlyphAtlas* glyphAtlas = nullptr;
};
} // namespace KCE
