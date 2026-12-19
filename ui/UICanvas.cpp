#include "ui/UICanvas.h"

#include <algorithm>

namespace KCE
{
namespace
{
// 操作できる部品の数の目安。最初に確保しておく
constexpr size_t kReservedInteractiveCount = 32;
} // namespace

UICanvas::UICanvas()
{
	interactives_.reserve(kReservedInteractiveCount);
	candidates_.reserve(kReservedInteractiveCount);
}

bool UICanvas::Contains(const UIRectArea& area, const Vector2& point)
{
	return point.x >= area.x && point.x < area.x + area.width && point.y >= area.y && point.y < area.y + area.height;
}

void UICanvas::CollectInteractive(UIElement& element, bool parentActive)
{
	const bool active = parentActive && element.IsVisible() && element.IsEnabled();
	if (element.IsInteractive())
	{
		if (active)
		{
			interactives_.push_back(&element);
		}
		else
		{
			// 隠れた・無効になった部品に、押下やフォーカスを残さない
			element.SetFocused(false);
			element.SetPressed(false);
		}
	}
	for (const auto& child : element.GetChildren())
	{
		CollectInteractive(*child, active);
	}
}

void UICanvas::Update(const UIInput& input, float deltaTime)
{
	// 0. 動きを進める。部品の動き（UIAnimation）を先に更新して、下の長方形の決め直しに反映する
	motions_.Update(root_, deltaTime);

	// 1. 長方形を決め直す（親が動いていれば、子も動く）
	root_.Layout(screenArea_);

	// 2. 操作できる部品を、描く順に集める。木から消えた部品へのポインタは、ここで外す
	interactives_.clear();
	CollectInteractive(root_, true);
	const auto isListed = [this](const UIElement* element)
	{
		return element && std::find(interactives_.begin(), interactives_.end(), element) != interactives_.end();
	};
	if (!isListed(focused_)) { focused_ = nullptr; }
	if (!isListed(pressed_)) { pressed_ = nullptr; }

	// 3. マウスが乗っている部品。重なっていれば、あとに描く（上の）部品が優先
	hovered_ = nullptr;
	if (input.pointerVisible)
	{
		for (auto it = interactives_.rbegin(); it != interactives_.rend(); ++it)
		{
			if (Contains((*it)->GetArea(), input.pointer))
			{
				hovered_ = *it;
				break;
			}
		}
	}

	// 4. マウスが動いたときだけ、乗った部品へフォーカスを移す（動かさずに方向キーで選んでいるとき、乗ったままの部品に奪われない）
	const bool pointerMoved = input.pointerVisible
		&& (!lastPointerVisible_ || input.pointer.x != lastPointer_.x || input.pointer.y != lastPointer_.y);
	if (pointerMoved && hovered_)
	{
		focused_ = hovered_;
	}
	lastPointer_ = input.pointer;
	lastPointerVisible_ = input.pointerVisible;

	// 5. 方向キー。決定だけ押して、まだフォーカスが無いときも、最初の部品が選ばれる（このときは選ぶだけで、決定はしない）
	UIElement* const focusBeforeNavigation = focused_;
	if (input.navigation != UINavigation::None || (input.submit && !focused_))
	{
		candidates_.clear();
		int current = -1;
		for (size_t i = 0; i < interactives_.size(); ++i)
		{
			candidates_.push_back({ interactives_[i]->GetArea(), true });
			if (interactives_[i] == focused_)
			{
				current = static_cast<int>(i);
			}
		}
		const int next = FindNextFocus(candidates_.data(), candidates_.size(), current, input.navigation);
		if (next >= 0)
		{
			focused_ = interactives_[static_cast<size_t>(next)];
		}
	}

	// 6. 押す・離す。押した部品の上で離したときだけ決定する
	if (input.pointerPressed && hovered_)
	{
		pressed_ = hovered_;
		focused_ = hovered_;
	}
	if (input.pointerReleased)
	{
		if (pressed_ && pressed_ == hovered_)
		{
			pressed_->Activate();
		}
		pressed_ = nullptr;
	}
	// 決定ボタン。フォーカス中の部品を決定する（その場で、押して離したことにする）
	if (input.submit && focusBeforeNavigation && focused_)
	{
		focused_->Activate();
	}

	// 7. 部品へ状態を伝える。押下の見た目は、マウスが押した部品の上にある間だけ
	for (UIElement* element : interactives_)
	{
		element->SetFocused(element == focused_);
		element->SetPressed(element == pressed_ && element == hovered_);
	}

	// 8. 部品の更新（見た目を、いまの状態に合わせる）
	root_.UpdateTree(deltaTime);
}

void UICanvas::Draw()
{
	root_.DrawTree();
}
} // namespace KCE
