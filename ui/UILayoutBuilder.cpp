#include "ui/UILayoutBuilder.h"

#include "graphics/2d/Sprite.h"
#include "graphics/2d/TextSprite.h"
#include "ui/UIButton.h"
#include "ui/UICanvas.h"
#include "ui/UIGauge.h"
#include "ui/UIImage.h"
#include "ui/UILabel.h"

namespace KCE
{
namespace
{
SpriteBorder ToBorder(const Vector4& v)
{
	SpriteBorder border;
	border.left = v.x;
	border.top = v.y;
	border.right = v.z;
	border.bottom = v.w;
	return border;
}

TextAlign ToTextAlign(UIWidgetAlign align)
{
	switch (align)
	{
	case UIWidgetAlign::Left: return TextAlign::Left;
	case UIWidgetAlign::Right: return TextAlign::Right;
	default: return TextAlign::Center;
	}
}

// 種類ごとの部品を作る。失敗したら nullptr
std::unique_ptr<UIElement> MakeBody(const UIWidgetDesc& desc, const UIResources& resources)
{
	switch (desc.kind)
	{
	case UIWidgetKind::Image:
	{
		auto image = std::make_unique<UIImage>();
		if (!image->Initialize(resources, desc.texture)) { return nullptr; }
		image->SetBorder(ToBorder(desc.border));
		image->SetFillCenter(desc.fillCenter);
		image->SetColor(desc.color);
		return image;
	}
	case UIWidgetKind::Button:
	{
		auto button = std::make_unique<UIButton>();
		if (!button->Initialize(resources, desc.texture)) { return nullptr; }
		button->SetBorder(ToBorder(desc.border));
		button->SetFillCenter(desc.fillCenter);
		UIButtonColors colors;
		colors.normal = desc.color;
		button->SetColors(colors);
		button->SetColor(desc.color);
		if (UILabel* label = button->SetLabel(desc.text, desc.fontSize))
		{
			label->SetColor(desc.textColor);
			label->SetAlign(ToTextAlign(desc.align));
		}
		return button;
	}
	case UIWidgetKind::Label:
	{
		auto label = std::make_unique<UILabel>();
		if (!label->Initialize(resources)) { return nullptr; }
		label->SetText(desc.text);
		label->SetFontSize(desc.fontSize);
		label->SetColor(desc.textColor);
		label->SetAlign(ToTextAlign(desc.align));
		return label;
	}
	case UIWidgetKind::Gauge:
	{
		auto gauge = std::make_unique<UIGauge>();
		if (!gauge->Initialize(resources, desc.texture, desc.fillTexture)) { return nullptr; }
		gauge->SetBackBorder(ToBorder(desc.border));
		gauge->SetFillBorder(ToBorder(desc.fillBorder));
		gauge->SetBackColor(desc.color);
		gauge->SetFillColor(desc.fillColor);
		gauge->SetPadding(desc.padding);
		gauge->SetRatio(desc.ratio);
		return gauge;
	}
	default:
		return nullptr;
	}
}
} // namespace

std::unique_ptr<UIElement> BuildUIElement(const UIWidgetDesc& desc, const UIResources& resources)
{
	std::unique_ptr<UIElement> element = MakeBody(desc, resources);
	if (!element)
	{
		element = std::make_unique<UIElement>();
	}
	element->SetName(desc.name);
	element->SetRect(desc.rect);
	element->SetVisible(desc.visible);
	element->SetEnabled(desc.enabled);
	for (const auto& child : desc.children)
	{
		element->AddChild(BuildUIElement(*child, resources));
	}
	return element;
}

UIElement* FindUIElementByName(UIElement& root, const std::string& name)
{
	if (root.GetName() == name)
	{
		return &root;
	}
	for (const auto& child : root.GetChildren())
	{
		if (UIElement* found = FindUIElementByName(*child, name)) { return found; }
	}
	return nullptr;
}

void BuildUICanvas(const UIWidgetTree& tree, const UIResources& resources, UICanvas& canvas)
{
	for (const auto& child : tree.GetRoot().children)
	{
		canvas.GetRoot().AddChild(BuildUIElement(*child, resources));
	}
}
} // namespace KCE
