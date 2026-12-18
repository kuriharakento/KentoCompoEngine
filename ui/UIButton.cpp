#include "ui/UIButton.h"

namespace KCE
{
bool UIButton::Initialize(const UIResources& resources, const std::string& texturePath)
{
	resources_ = resources;
	return UIImage::Initialize(resources, texturePath);
}

UILabel* UIButton::SetLabel(const std::string& utf8Text, float fontSize)
{
	if (!label_)
	{
		auto label = std::make_unique<UILabel>();
		if (!label->Initialize(resources_))
		{
			return nullptr;
		}
		label->SetAlign(TextAlign::Center);
		label_ = AddChild(std::move(label));
	}
	label_->SetText(utf8Text);
	label_->SetFontSize(fontSize);
	return label_;
}

void UIButton::Activate()
{
	if (IsEnabled() && onClick_)
	{
		onClick_();
	}
}

void UIButton::OnUpdate(float deltaTime)
{
	(void)deltaTime;
	if (!IsEnabled())
	{
		SetColor(colors_.disabled);
	}
	else if (IsPressed())
	{
		SetColor(colors_.pressed);
	}
	else if (IsFocused())
	{
		SetColor(colors_.focused);
	}
	else
	{
		SetColor(colors_.normal);
	}
}
} // namespace KCE
