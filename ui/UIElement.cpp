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

void UIElement::Layout(const UIRectArea& parentArea, const Vector4& parentTint)
{
	// レイアウトで決めた長方形に、動きを重ねる。子はこの動き後の長方形を親にする
	area_ = ApplyUIAnimationToArea(ResolveUIRect(rect_, parentArea), animation_);
	effectiveTint_ = MultiplyColor(parentTint, animation_.tint);
	OnLayout();
	for (const auto& child : children_)
	{
		child->Layout(area_, effectiveTint_);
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
