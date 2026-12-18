#include "ui/UIElement.h"

namespace KCE
{
void UIElement::AttachChild(std::unique_ptr<UIElement> child)
{
	if (!child)
	{
		return;
	}
	child->parent_ = this;
	children_.push_back(std::move(child));
}

void UIElement::Layout(const UIRectArea& parentArea)
{
	area_ = ResolveUIRect(rect_, parentArea);
	OnLayout();
	for (const auto& child : children_)
	{
		child->Layout(area_);
	}
}

void UIElement::UpdateTree(float deltaTime)
{
	if (!visible_)
	{
		return;
	}
	OnUpdate(deltaTime);
	for (const auto& child : children_)
	{
		child->UpdateTree(deltaTime);
	}
}

void UIElement::DrawTree()
{
	if (!visible_)
	{
		return;
	}
	OnDraw();
	for (const auto& child : children_)
	{
		child->DrawTree();
	}
}
} // namespace KCE
