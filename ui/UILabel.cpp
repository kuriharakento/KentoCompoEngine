#include "ui/UILabel.h"

#include "graphics/2d/SpriteCommon.h"

namespace KCE
{
namespace
{
constexpr float kHalf = 0.5f;
} // namespace

bool UILabel::Initialize(const UIResources& resources)
{
	if (!resources.textPipeline || !resources.glyphAtlas)
	{
		return false;
	}
	text_.Initialize(resources.textPipeline, resources.glyphAtlas);
	text_.SetFontSize(fontSize_);
	spriteCommon_ = resources.spriteCommon;
	return true;
}

void UILabel::SetFontSize(float pixelSize)
{
	fontSize_ = pixelSize;
	text_.SetFontSize(pixelSize);
}

void UILabel::OnLayout()
{
	const UIRectArea& area = GetArea();
	text_.SetAlign(align_);
	float x = area.x;
	switch (align_)
	{
	case TextAlign::Left:
		break;
	case TextAlign::Center:
		x = area.x + area.width * kHalf;
		break;
	case TextAlign::Right:
		x = area.x + area.width;
		break;
	}
	const float y = verticalCenter_ ? area.y + (area.height - fontSize_) * kHalf : area.y;
	text_.SetPosition({ x, y });
}

void UILabel::OnDraw()
{
	text_.SetColor(MultiplyColor(baseColor_, GetEffectiveTint()));
	text_.Draw();
	// 文字用の設定になっているので、スプライトを描く部品のために戻す
	if (spriteCommon_)
	{
		spriteCommon_->CommonRenderingSetting();
	}
}
} // namespace KCE
