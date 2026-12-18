#include "editor/Scene2DGizmo.h"

#include <algorithm>

namespace KCE
{
std::unique_ptr<Scene2DGizmo> Scene2DGizmo::instance_ = nullptr;

Scene2DGizmo* Scene2DGizmo::GetInstance()
{
	if (!instance_)
	{
		instance_ = std::make_unique<Scene2DGizmo>();
	}
	return instance_.get();
}

bool Scene2DGizmo::HasInstance()
{
	return instance_ != nullptr;
}

void Scene2DGizmo::RegisterTarget(void* owner, SelectionKind kind, Rect2DTarget target)
{
	entries_.push_back({ owner, kind, std::move(target) });
}

bool Scene2DGizmo::TryPick(const Vector2& point)
{
	for (const Entry& entry : entries_)
	{
		// UI エディタの部品は、自分の窓の中のプレビューで選ぶ（Scene には出ない）
		if (entry.kind == SelectionKind::UIWidget) { continue; }
		SelectionItem item;
		if (entry.target.pick && entry.target.pick(point, item))
		{
			SelectionContext::GetInstance()->Select(item);
			return true;
		}
	}
	return false;
}

void Scene2DGizmo::Unregister(void* owner)
{
	entries_.erase(std::remove_if(entries_.begin(), entries_.end(), [owner](const Entry& entry) { return entry.owner == owner; }), entries_.end());
}
} // namespace KCE

#ifdef USE_IMGUI

#include <cmath>
#include <string>

#include "ImGui/imgui.h"
#include "editor/SceneViewContext.h"
#include "editor/command/CommandHistory.h"
#include "graphics/2d/Sprite.h"
#include "manager/editor/DebugUIManager.h"

namespace KCE
{
namespace
{
// ハンドルの大きさ（画面のピクセル）。当たり判定は描く大きさと同じ半径
constexpr float kHandleRadiusPixels = 5.0f;
// 画面の線・格子に吸い寄せる距離（画面のピクセル）
constexpr float kSnapThresholdPixels = 6.0f;
// 格子の間隔（1920x1080 の座標）
constexpr float kGridStep = 8.0f;
// これより小さくならない（1920x1080 の座標）
constexpr float kMinAreaSize = 4.0f;
constexpr float kHalf = 0.5f;
constexpr ImU32 kOutlineColor = IM_COL32(80, 200, 255, 255);
constexpr ImU32 kHandleFill = IM_COL32(255, 255, 255, 255);
constexpr ImU32 kGuideColor = IM_COL32(255, 80, 200, 220);
constexpr float kOutlineThickness = 1.5f;
constexpr float kGuideThickness = 1.0f;

/**
 * @brief ドラッグ 1 回ぶんの Undo コマンド。始めの長方形と終わりの長方形を持つ
 * @details 同じドラッグ（dragId が同じ）の間は MergeWith で 1 つにまとまる。
 *          戻すときも apply で長方形を書くだけなので、対象が消えていれば何も起きない
 */
class Rect2DCommand final : public ICommand
{
public:
	Rect2DCommand(SelectionItem item, std::function<void(const SelectionItem&, const UIRectArea&)> apply, const UIRectArea& before, const UIRectArea& after, uint32_t dragId)
		: item_(std::move(item)), apply_(std::move(apply)), before_(before), after_(after), dragId_(dragId)
	{
	}

	void Execute() override { if (apply_) { apply_(item_, after_); } }
	void Undo() override { if (apply_) { apply_(item_, before_); } }
	std::string GetName() const override { return "Move/Resize 2D"; }

	bool MergeWith(const ICommand* next) override
	{
		const auto* other = dynamic_cast<const Rect2DCommand*>(next);
		if (!other || other->dragId_ != dragId_ || other->item_ != item_)
		{
			return false;
		}
		after_ = other->after_;
		return true;
	}

private:
	SelectionItem item_;
	std::function<void(const SelectionItem&, const UIRectArea&)> apply_;
	UIRectArea before_;
	UIRectArea after_;
	uint32_t dragId_ = 0;
};

ImVec2 ToScreen(const SceneViewRect& view, float scaleX, float scaleY, float x, float y)
{
	return ImVec2(view.x + x * scaleX, view.y + y * scaleY);
}
} // namespace

void Scene2DGizmo::Initialize()
{
	DebugUIManager::GetInstance()->RegisterSceneOverlay(this, [this]() { Draw(); });
}

void Scene2DGizmo::Finalize()
{
	if (DebugUIManager::HasInstance())
	{
		DebugUIManager::GetInstance()->Unregister(this);
	}
	entries_.clear();
	instance_.reset();
}

void Scene2DGizmo::Draw()
{
	capturing_ = false;
	if (!SceneViewContext::HasInstance())
	{
		return;
	}
	const SceneViewRect& view = SceneViewContext::GetInstance()->GetViewportRect();
	if (!view.IsValid())
	{
		return;
	}
	// UI エディタの部品は、自分の窓の中のプレビューに出す
	if (SelectionContext::GetInstance()->GetPrimary().kind == SelectionKind::UIWidget)
	{
		return;
	}
	DrawForView(view, SceneViewContext::GetInstance()->IsHovered(), false, SelectionKind::None);
}

void Scene2DGizmo::DrawInView(const SceneViewRect& view, bool hovered, SelectionKind kind)
{
	if (view.IsValid())
	{
		DrawForView(view, hovered, true, kind);
	}
}

void Scene2DGizmo::DrawForView(const SceneViewRect& view, bool hovered, bool pickOnClick, SelectionKind onlyKind)
{
	// 縦横は別々に換算する（画像の縦横比が 16:9 でなくても合うように）
	const float scaleX = view.width / Sprite::kCoordinateWidth;
	const float scaleY = view.height / Sprite::kCoordinateHeight;
	const float scale = (scaleX + scaleY) * kHalf;
	const ImGuiIO& io = ImGui::GetIO();
	const Vector2 mouse = { (io.MousePos.x - view.x) / scaleX, (io.MousePos.y - view.y) / scaleY };
	const float handleRadius = kHandleRadiusPixels / scale;

	// 選んでいる物の登録を探す
	const SelectionItem& primary = SelectionContext::GetInstance()->GetPrimary();
	const Entry* found = nullptr;
	UIRectArea area{};
	if (onlyKind == SelectionKind::None || primary.kind == onlyKind)
	{
		for (const Entry& entry : entries_)
		{
			if (entry.kind == primary.kind && entry.target.getArea && entry.target.getArea(primary, area))
			{
				found = &entry;
				break;
			}
		}
	}

	// クリックで選ぶ。ハンドルや選んでいる物の中でなければ、その点の物を選び、無ければ選択を外す
	const bool clicked = pickOnClick && hovered && !io.KeyAlt && ImGui::IsMouseClicked(ImGuiMouseButton_Left);
	const bool grabsHandle = found && dragHandle_ == UIHandle::None && HitTestUIHandle(area, mouse, handleRadius) != UIHandle::None;
	if (clicked && !grabsHandle)
	{
		bool picked = false;
		for (const Entry& entry : entries_)
		{
			SelectionItem item;
			if (entry.kind == onlyKind && entry.target.pick && entry.target.pick(mouse, item))
			{
				SelectionContext::GetInstance()->Select(item);
				picked = true;
				break;
			}
		}
		if (!picked && primary.kind == onlyKind)
		{
			SelectionContext::GetInstance()->ClearSelection();
		}
		dragHandle_ = UIHandle::None;
		return;
	}
	if (!found)
	{
		dragHandle_ = UIHandle::None;
		return;
	}

	// 掴む。Alt はカメラ操作なので避ける
	if (dragHandle_ == UIHandle::None && hovered && !io.KeyAlt && ImGui::IsMouseClicked(ImGuiMouseButton_Left))
	{
		const UIHandle hit = HitTestUIHandle(area, mouse, handleRadius);
		if (hit != UIHandle::None)
		{
			dragHandle_ = hit;
			dragStartArea_ = area;
			dragStartMouse_ = mouse;
			++dragId_;
		}
	}

	// 吸着の線。画面の端と中央（ガイドとして出す）
	const float linesX[3] = { 0.0f, Sprite::kCoordinateWidth * kHalf, Sprite::kCoordinateWidth };
	const float linesY[3] = { 0.0f, Sprite::kCoordinateHeight * kHalf, Sprite::kCoordinateHeight };
	bool guideX = false;
	bool guideY = false;
	float guideXPos = 0.0f;
	float guideYPos = 0.0f;

	if (dragHandle_ != UIHandle::None)
	{
		if (!ImGui::IsMouseDown(ImGuiMouseButton_Left))
		{
			dragHandle_ = UIHandle::None;
		}
		else
		{
			UIDragOptions options;
			options.keepAspect = io.KeyShift;
			options.fromCenter = io.KeyAlt;
			options.minSize = kMinAreaSize;
			const Vector2 delta = { mouse.x - dragStartMouse_.x, mouse.y - dragStartMouse_.y };
			UIRectArea next = ApplyUIHandleDrag(dragHandle_, dragStartArea_, delta, options);

			// 吸着（Ctrl で止める）
			if (!io.KeyCtrl)
			{
				const float threshold = kSnapThresholdPixels / scale;
				if (dragHandle_ == UIHandle::Move)
				{
					float offset = 0.0f;
					float line = 0.0f;
					if (SnapSpanToLines(next.x, next.x + next.width, linesX, 3, threshold, offset, line))
					{
						next.x += offset;
						guideX = true;
						guideXPos = line;
					}
					else
					{
						next.x = SnapToGrid(next.x, kGridStep);
					}
					if (SnapSpanToLines(next.y, next.y + next.height, linesY, 3, threshold, offset, line))
					{
						next.y += offset;
						guideY = true;
						guideYPos = line;
					}
					else
					{
						next.y = SnapToGrid(next.y, kGridStep);
					}
				}
				else if (!options.keepAspect && !options.fromCenter)
				{
					// 動かしている辺だけを、線・格子へ合わせる（反対側の辺は動かさない）
					const bool left = dragHandle_ == UIHandle::TopLeft || dragHandle_ == UIHandle::Left || dragHandle_ == UIHandle::BottomLeft;
					const bool right = dragHandle_ == UIHandle::TopRight || dragHandle_ == UIHandle::Right || dragHandle_ == UIHandle::BottomRight;
					const bool top = dragHandle_ == UIHandle::TopLeft || dragHandle_ == UIHandle::Top || dragHandle_ == UIHandle::TopRight;
					const bool bottom = dragHandle_ == UIHandle::BottomLeft || dragHandle_ == UIHandle::Bottom || dragHandle_ == UIHandle::BottomRight;
					const auto snapEdge = [&](float edge, const float* lines, bool& guide, float& guidePos)
					{
						float snapped = 0.0f;
						if (SnapValueToLines(edge, lines, 3, threshold, snapped))
						{
							guide = true;
							guidePos = snapped;
							return snapped;
						}
						return SnapToGrid(edge, kGridStep);
					};
					float l = next.x;
					float r = next.x + next.width;
					float t = next.y;
					float b = next.y + next.height;
					if (left) { l = snapEdge(l, linesX, guideX, guideXPos); }
					if (right) { r = snapEdge(r, linesX, guideX, guideXPos); }
					if (top) { t = snapEdge(t, linesY, guideY, guideYPos); }
					if (bottom) { b = snapEdge(b, linesY, guideY, guideYPos); }
					// 最小の大きさは割らない
					if (r - l >= kMinAreaSize && b - t >= kMinAreaSize)
					{
						next = { l, t, r - l, b - t };
					}
				}
			}

			if (found->target.apply)
			{
				if (found->target.recordsHistory)
				{
					CommandHistory::GetInstance()->Execute(std::make_unique<Rect2DCommand>(primary, found->target.apply, area, next, dragId_));
				}
				else
				{
					found->target.apply(primary, next);
				}
			}
			area = next;
		}
	}
	if (!pickOnClick)
	{
		capturing_ = dragHandle_ != UIHandle::None || (hovered && HitTestUIHandle(area, mouse, handleRadius) != UIHandle::None);
	}

	// 枠・ハンドル・ガイドを描く
	ImDrawList* drawList = ImGui::GetWindowDrawList();
	drawList->PushClipRect(ImVec2(view.x, view.y), ImVec2(view.x + view.width, view.y + view.height), true);
	const ImVec2 topLeft = ToScreen(view, scaleX, scaleY, area.x, area.y);
	const ImVec2 bottomRight = ToScreen(view, scaleX, scaleY, area.x + area.width, area.y + area.height);
	drawList->AddRect(topLeft, bottomRight, kOutlineColor, 0.0f, 0, kOutlineThickness);
	const float centerX = (topLeft.x + bottomRight.x) * kHalf;
	const float centerY = (topLeft.y + bottomRight.y) * kHalf;
	const ImVec2 handles[8] = {
		topLeft, ImVec2(centerX, topLeft.y), ImVec2(bottomRight.x, topLeft.y), ImVec2(bottomRight.x, centerY),
		bottomRight, ImVec2(centerX, bottomRight.y), ImVec2(topLeft.x, bottomRight.y), ImVec2(topLeft.x, centerY) };
	for (const ImVec2& handle : handles)
	{
		const ImVec2 a(handle.x - kHandleRadiusPixels, handle.y - kHandleRadiusPixels);
		const ImVec2 b(handle.x + kHandleRadiusPixels, handle.y + kHandleRadiusPixels);
		drawList->AddRectFilled(a, b, kHandleFill);
		drawList->AddRect(a, b, kOutlineColor);
	}
	if (guideX)
	{
		const float x = view.x + guideXPos * scaleX;
		drawList->AddLine(ImVec2(x, view.y), ImVec2(x, view.y + view.height), kGuideColor, kGuideThickness);
	}
	if (guideY)
	{
		const float y = view.y + guideYPos * scaleY;
		drawList->AddLine(ImVec2(view.x, y), ImVec2(view.x + view.width, y), kGuideColor, kGuideThickness);
	}
	drawList->PopClipRect();
}
} // namespace KCE

#else

namespace KCE
{
void Scene2DGizmo::Initialize() {}

void Scene2DGizmo::Finalize()
{
	instance_.reset();
}
} // namespace KCE

#endif
