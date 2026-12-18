#include "ui/UIImage.h"

#include "manager/graphics/TextureManager.h"
#include "ui/UISpriteLayout.h"

namespace KCE
{
bool UIImage::Initialize(const UIResources& resources, const std::string& texturePath)
{
	if (!resources.spriteCommon)
	{
		return false;
	}
	TextureManager::GetInstance()->LoadTexture(texturePath, ResourceLifetime::Scene);
	sprite_ = std::make_unique<Sprite>();
	sprite_->Initialize(resources.spriteCommon, texturePath);
	return true;
}

void UIImage::SetColor(const Vector4& color)
{
	baseColor_ = color;
}

void UIImage::SetBorder(const SpriteBorder& border)
{
	if (sprite_)
	{
		sprite_->SetBorder(border);
	}
}

void UIImage::SetFillCenter(bool fill)
{
	if (sprite_)
	{
		sprite_->SetFillCenter(fill);
	}
}

void UIImage::OnLayout()
{
	if (sprite_)
	{
		ApplyUIRectToSprite(GetArea(), *sprite_);
		sprite_->SetRotation(GetAnimation().rotation);
	}
}

void UIImage::OnDraw()
{
	if (sprite_)
	{
		sprite_->SetColor(MultiplyColor(baseColor_, GetEffectiveTint()));
		sprite_->Update();
		sprite_->Draw();
	}
}
} // namespace KCE
