#include "ui/UIGauge.h"

#include <algorithm>

#include "manager/graphics/TextureManager.h"
#include "ui/UISpriteLayout.h"

namespace KCE
{
bool UIGauge::Initialize(const UIResources& resources, const std::string& backTexturePath, const std::string& fillTexturePath)
{
	if (!resources.spriteCommon)
	{
		return false;
	}
	TextureManager::GetInstance()->LoadTexture(backTexturePath, ResourceLifetime::Scene);
	TextureManager::GetInstance()->LoadTexture(fillTexturePath, ResourceLifetime::Scene);
	back_ = std::make_unique<Sprite>();
	back_->Initialize(resources.spriteCommon, backTexturePath);
	fill_ = std::make_unique<Sprite>();
	fill_->Initialize(resources.spriteCommon, fillTexturePath);
	return true;
}

void UIGauge::SetRatio(float ratio)
{
	ratio_ = (std::min)((std::max)(ratio, 0.0f), 1.0f);
}

void UIGauge::SetBackColor(const Vector4& color)
{
	backColor_ = color;
}

void UIGauge::SetFillColor(const Vector4& color)
{
	fillColor_ = color;
}

void UIGauge::SetBackBorder(const SpriteBorder& border)
{
	if (back_) { back_->SetBorder(border); }
}

void UIGauge::SetFillBorder(const SpriteBorder& border)
{
	if (fill_) { fill_->SetBorder(border); }
}

void UIGauge::OnLayout()
{
	const UIRectArea& area = GetArea();
	if (back_)
	{
		ApplyUIRectToSprite(area, *back_);
	}
	// 中身は、余白を引いた内側の幅に、割合を掛ける
	const float innerWidth = (std::max)(0.0f, area.width - padding_ * 2.0f);
	const float innerHeight = (std::max)(0.0f, area.height - padding_ * 2.0f);
	fillArea_ = { area.x + padding_, area.y + padding_, innerWidth * ratio_, innerHeight };
	if (fill_)
	{
		ApplyUIRectToSprite(fillArea_, *fill_);
	}
}

void UIGauge::OnDraw()
{
	const Vector4& tint = GetEffectiveTint();
	if (back_)
	{
		back_->SetColor(MultiplyColor(backColor_, tint));
		back_->Update();
		back_->Draw();
	}
	if (fill_ && ratio_ > 0.0f && fillArea_.width > 0.0f)
	{
		fill_->SetColor(MultiplyColor(fillColor_, tint));
		fill_->Update();
		fill_->Draw();
	}
}
} // namespace KCE
