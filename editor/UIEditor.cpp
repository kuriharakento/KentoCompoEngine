#include "editor/UIEditor.h"

#include "graphics/2d/Sprite.h"
#include "base/RenderTexture.h"
#include "graphics/view/ISubViewProvider.h"
#include "graphics/view/RenderView.h"
#include "ui/UILayout.h"
#include "ui/UILayoutBuilder.h"

#ifdef USE_IMGUI
#include "ImGui/imgui.h"
#endif

namespace KCE
{
std::unique_ptr<UIEditor> UIEditor::instance_ = nullptr;

/** @brief UI エディタの窓。パネルの中身は UIEditor が描く */
class UIEditor::Window : public EditorWindow
{
public:
	explicit Window(UIEditor& editor)
		: EditorWindow("UIEditorWindow", "UIエディター"), editor_(editor)
	{
#ifdef USE_IMGUI
		AddPanel("アウトライナー", PanelSlot::Left, [this]() { editor_.DrawOutliner(); });
		AddPanel("プレビュー", PanelSlot::Center, [this]()
		{
			editor_.DrawPreviewPanel();
		});
		AddPanel("詳細", PanelSlot::Right, [this]() { editor_.DrawDetails(); });
#endif
	}

private:
	void DrawToolbar() override
	{
#ifdef USE_IMGUI
		editor_.DrawFileBar();
#endif
	}
	bool Save() override { return editor_.SaveCurrent(); }

	UIEditor& editor_;
};

UIEditor::UIEditor() : window_(std::make_unique<Window>(*this)) {}

UIEditor::~UIEditor() = default;

UIEditor* UIEditor::GetInstance()
{
	if (!instance_)
	{
		instance_ = std::make_unique<UIEditor>();
	}
	return instance_.get();
}

bool UIEditor::HasInstance()
{
	return instance_ != nullptr;
}
} // namespace KCE

#ifdef USE_IMGUI

#include <algorithm>
#include <filesystem>

#include "ImGui/imgui.h"
#include "base/PathManager.h"
#include "ui/UIMotion.h"
#include "editor/Scene2DGizmo.h"
#include "editor/SelectionContext.h"
#include "editor/command/CommandHistory.h"
#include "manager/editor/DebugUIManager.h"
#include "manager/editor/EditorWidgets.h"
#include "manager/graphics/TextureManager.h"
#include "ui/UIRectEdit.h"

namespace KCE
{
namespace
{
// 壊した部品を預かるフレーム数。GPU が使い終わるのを待つ（スワップチェーンの枚数より多く）
constexpr int kRetireFrames = 8;
constexpr float kPreviewDeltaTime = 1.0f / 60.0f;
/** @brief シーケンスが空で長さが 0 のときに、時刻バーが使う最低の長さ（秒） */
// プレビューの絵の大きさ（16:9）と背景の明るさ
constexpr uint32_t kPreviewWidth = 1280;
constexpr uint32_t kPreviewHeight = 720;
constexpr float kPreviewBackground = 0.18f;
// 矢印キーで動かす量（ピクセル）
constexpr float kNudgeSmall = 1.0f;
constexpr float kNudgeLarge = 10.0f;
constexpr const char* kDragPayload = "UI_WIDGET";
constexpr const char* kUILayoutSubDirectory = "json/ui";
constexpr float kPreviewImageSize = 96.0f;
constexpr float kHalf = 0.5f;

// 種類ごとの既定の大きさ
constexpr float kDefaultImageSize = 256.0f;
constexpr float kDefaultButtonWidth = 400.0f;
constexpr float kDefaultButtonHeight = 64.0f;
constexpr float kDefaultLabelWidth = 400.0f;
constexpr float kDefaultLabelHeight = 48.0f;
constexpr float kDefaultGaugeWidth = 400.0f;
constexpr float kDefaultGaugeHeight = 32.0f;
constexpr float kDefaultGaugeRatio = 0.5f;
constexpr float kMinFontSize = 4.0f;
constexpr float kMaxFontSize = 512.0f;
constexpr float kMaxBorder = 4096.0f;
// 動きの編集欄の上限・刻み
constexpr float kMaxMotionSeconds = 10.0f;
constexpr float kMotionSecondsSpeed = 0.01f;
constexpr float kMaxMotionOffset = 4096.0f;
constexpr float kMaxPopScale = 2.0f;
constexpr float kMaxShakeAmplitude = 512.0f;
constexpr size_t kMotionNameSize = 64;
// ベジェの制御点の y の範囲と、ドラッグの刻み
constexpr float kMaxBezierY = 3.0f;
constexpr float kBezierSpeed = 0.01f;

const char* KindLabel(UIWidgetKind kind)
{
	switch (kind)
	{
	case UIWidgetKind::Group: return "グループ";
	case UIWidgetKind::Image: return "画像";
	case UIWidgetKind::Button: return "ボタン";
	case UIWidgetKind::Label: return "文字";
	case UIWidgetKind::Gauge: return "ゲージ";
	}
	return "";
}

const UIRectArea kScreenArea{ 0.0f, 0.0f, Sprite::kCoordinateWidth, Sprite::kCoordinateHeight };

/** @brief 設計図全体の JSON を、操作 1 回ぶんの前後で持つ Undo コマンド */
class UISnapshotCommand final : public ICommand
{
public:
	UISnapshotCommand(uint32_t generation, nlohmann::ordered_json before, nlohmann::ordered_json after)
		: generation_(generation), before_(std::move(before)), after_(std::move(after))
	{
	}

	void Execute() override { Apply(after_); }
	void Undo() override { Apply(before_); }
	std::string GetName() const override { return "Edit UI Layout"; }

private:
	void Apply(const nlohmann::ordered_json& snapshot)
	{
		if (UIEditor::HasInstance())
		{
			UIEditor::GetInstance()->RestoreSnapshot(snapshot, generation_);
		}
	}

	uint32_t generation_ = 0;
	nlohmann::ordered_json before_;
	nlohmann::ordered_json after_;
};

bool PickInElement(const UIElement& element, const UIWidgetTree& tree, const Vector2& point, bool parentVisible, std::string& best)
{
	const bool visible = parentVisible && element.IsVisible();
	bool found = false;
	const UIWidgetDesc* desc = element.GetName().empty() ? nullptr : tree.Find(element.GetName());
	if (visible && desc && desc->kind != UIWidgetKind::Group)
	{
		const UIRectArea& area = element.GetArea();
		if (point.x >= area.x && point.x <= area.x + area.width && point.y >= area.y && point.y <= area.y + area.height)
		{
			best = element.GetName();
			found = true;
		}
	}
	// あとに描く物（子・あとの兄弟）が手前なので、見つかったら上書きする
	for (const auto& child : element.GetChildren())
	{
		if (PickInElement(*child, tree, point, visible, best)) { found = true; }
	}
	return found;
}
} // namespace

void UIEditor::Initialize(const SceneContext& context)
{
	context_ = context;
	provider_ = context.subViewProvider;
	resources_.spriteCommon = context.spriteCommon;
	resources_.textPipeline = context.textSpritePipeline;
	resources_.glyphAtlas = context.glyphAtlas;

	DebugUIManager* debugUI = DebugUIManager::GetInstance();
	// 最初は閉じておく。「表示」メニューから開く
	debugUI->RegisterEditor(this, *window_);
	// 操作が終わったかの判定は、いつも出ている Scene の重ね描きの中でやる（窓を閉じていても、Scene 上のドラッグは終わりを見たい）
	debugUI->RegisterSceneOverlay(this, [this]() { OnFrame(); });

	Rect2DTarget target;
	target.recordsHistory = false;
	target.getArea = [this](const SelectionItem& item, UIRectArea& area)
	{
		if (!canvas_ || item.kind != SelectionKind::UIWidget) { return false; }
		const UIElement* element = FindUIElementByName(canvas_->GetRoot(), item.name);
		if (!element) { return false; }
		area = element->GetArea();
		return true;
	};
	target.apply = [this](const SelectionItem& item, const UIRectArea& area)
	{
		UIWidgetDesc* desc = tree_.Find(item.name);
		UIElement* element = canvas_ ? FindUIElementByName(canvas_->GetRoot(), item.name) : nullptr;
		if (!desc || !element) { return; }
		const UIRectArea parentArea = element->GetParent() ? element->GetParent()->GetArea() : kScreenArea;
		desc->rect = RectFromArea(desc->rect, parentArea, area);
		element->SetRect(desc->rect);
		touched_ = true;
	};
	target.pick = [this](const Vector2& point, SelectionItem& item)
	{
		std::string name;
		if (!PickAt(point, name)) { return false; }
		item.kind = SelectionKind::UIWidget;
		item.name = name;
		return true;
	};
	Scene2DGizmo::GetInstance()->RegisterTarget(this, SelectionKind::UIWidget, std::move(target));
}

void UIEditor::Finalize()
{
	ReleasePreviewView();
	if (DebugUIManager::HasInstance())
	{
		DebugUIManager::GetInstance()->Unregister(this);
	}
	if (Scene2DGizmo::HasInstance())
	{
		Scene2DGizmo::GetInstance()->Unregister(this);
	}
	canvas_.reset();
	retired_.clear();
	instance_.reset();
}

void UIEditor::OnFrame()
{
	// 預かった部品を、GPU が使い終わったころに捨てる
	for (Retired& retired : retired_) { --retired.framesLeft; }
	retired_.erase(std::remove_if(retired_.begin(), retired_.end(), [](const Retired& r) { return r.framesLeft <= 0; }), retired_.end());

	// プレビューのパネルを描いていないフレームは、ビューを止める（見えない絵を描かない）
	if (view_)
	{
		view_->SetEnabled(previewDrawn_);
	}
	previewDrawn_ = false;

	CommitIfChanged();
}

void UIEditor::DrawPreviewCanvas()
{
	if (!canvas_)
	{
		return;
	}
	// 入力は渡さない（見た目と配置だけ。押したときの色などは出ない）
	canvas_->Update(UIInput{}, kPreviewDeltaTime);
	canvas_->Draw();
}

void UIEditor::EnsurePreviewView()
{
	if (view_ || !provider_)
	{
		return;
	}
	view_ = provider_->CreateSubView("UIEditorPreview", kPreviewWidth, kPreviewHeight);
	if (!view_)
	{
		return;
	}
	// 3D の物は何も描かない。2D（部品）だけをこのビューの専用の処理で描く
	view_->SetLayerMask(0);
	for (const RenderViewPass pass : { RenderViewPass::Outline, RenderViewPass::Fog, RenderViewPass::Beams, RenderViewPass::Text3D, RenderViewPass::DebugLines, RenderViewPass::Skybox })
	{
		view_->SetPassEnabled(pass, false);
	}
	view_->SetBackgroundColor(kPreviewBackground, kPreviewBackground, kPreviewBackground);
	// 2D を重ねるには、ポストプロセスを通した出力（8bit）が要る
	view_->SetPostProcessEnabled(true);
	view_->SetSprites2DEnabled(true);
	view_->SetCustom2DDraw([this]() { DrawPreviewCanvas(); });
}

void UIEditor::ReleasePreviewView()
{
	if (view_ && provider_)
	{
		provider_->DestroySubView(view_);
	}
	view_ = nullptr;
}

void UIEditor::DrawPreviewPanel()
{
	if (layoutName_.empty())
	{
		ImGui::TextDisabled("レイアウトを開くと、ここに見た目が出る");
		return;
	}
	EnsurePreviewView();
	if (!view_ || !view_->GetDisplayTexture())
	{
		ImGui::TextDisabled("プレビューを作れません（サブビューの作成元がありません）");
		return;
	}
	previewDrawn_ = true;
	view_->SetEnabled(true);

	// 画面の縦横比（16:9）を保ったまま、パネルに収まる一番大きい大きさで、真ん中に出す
	const ImVec2 available = ImGui::GetContentRegionAvail();
	if (available.x < 1.0f || available.y < 1.0f)
	{
		return;
	}
	const float aspect = Sprite::kCoordinateWidth / Sprite::kCoordinateHeight;
	ImVec2 size = available;
	if (available.x / available.y > aspect) { size.x = available.y * aspect; }
	else { size.y = available.x / aspect; }
	const ImVec2 cursor = ImGui::GetCursorPos();
	ImGui::SetCursorPos(ImVec2(cursor.x + (available.x - size.x) * kHalf, cursor.y + (available.y - size.y) * kHalf));
	ImGui::Image(static_cast<ImTextureID>(view_->GetDisplayTexture()->GetOpaqueGPUHandle().ptr), size);
	const ImVec2 imagePos = ImGui::GetItemRectMin();
	const ImVec2 imageSize = ImGui::GetItemRectSize();

	SceneViewRect rect;
	rect.x = imagePos.x;
	rect.y = imagePos.y;
	rect.width = imageSize.x;
	rect.height = imageSize.y;
	const bool hovered = ImGui::IsItemHovered();
	Scene2DGizmo::GetInstance()->DrawInView(rect, hovered, SelectionKind::UIWidget);

	// 右クリック。クリックした点の部品を選んで、メニューを出す（追加は、その部品の子として、点を中心に置く）
	if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Right))
	{
		const float scaleX = rect.width / Sprite::kCoordinateWidth;
		const float scaleY = rect.height / Sprite::kCoordinateHeight;
		const ImVec2 mouse = ImGui::GetIO().MousePos;
		contextPoint_ = { (mouse.x - rect.x) / scaleX, (mouse.y - rect.y) / scaleY };
		std::string picked;
		SelectionItem item;
		item.kind = SelectionKind::UIWidget;
		item.name = PickAt(contextPoint_, picked) ? picked : tree_.GetRoot().name;
		SelectionContext::GetInstance()->Select(item);
		ImGui::OpenPopup("UIPreviewContextMenu");
	}
	if (ImGui::BeginPopup("UIPreviewContextMenu"))
	{
		const SelectionItem& primary = SelectionContext::GetInstance()->GetPrimary();
		DrawContextItems(primary.kind == SelectionKind::UIWidget && tree_.Find(primary.name) ? primary.name : tree_.GetRoot().name, &contextPoint_);
		ImGui::EndPopup();
	}

	// キー操作。Delete で削除、Ctrl+D で複製、矢印で 1px（Shift で 10px）動かす
	if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows))
	{
		HandleShortcuts();
		const SelectionItem& primary = SelectionContext::GetInstance()->GetPrimary();
		UIWidgetDesc* selected = (primary.kind == SelectionKind::UIWidget && primary.name != tree_.GetRoot().name) ? tree_.Find(primary.name) : nullptr;
		if (selected && !ImGui::GetIO().WantTextInput)
		{
			const float step = ImGui::GetIO().KeyShift ? kNudgeLarge : kNudgeSmall;
			float dx = 0.0f;
			float dy = 0.0f;
			if (ImGui::IsKeyPressed(ImGuiKey_LeftArrow)) { dx = -step; }
			if (ImGui::IsKeyPressed(ImGuiKey_RightArrow)) { dx = step; }
			if (ImGui::IsKeyPressed(ImGuiKey_UpArrow)) { dy = -step; }
			if (ImGui::IsKeyPressed(ImGuiKey_DownArrow)) { dy = step; }
			if (dx != 0.0f || dy != 0.0f)
			{
				UIRectArea area = ResolveAreaOf(selected->name);
				area.x += dx;
				area.y += dy;
				ApplyAreaTo(*selected, area);
			}
		}
	}
	ApplyPending();
}

void UIEditor::Rebuild()
{
	if (canvas_)
	{
		retired_.push_back({ std::move(canvas_), kRetireFrames });
	}
	canvas_ = std::make_unique<UICanvas>();
	BuildUICanvas(tree_, resources_, *canvas_);
}

void UIEditor::ApplyRect(const std::string& name)
{
	const UIWidgetDesc* desc = tree_.Find(name);
	UIElement* element = canvas_ ? FindUIElementByName(canvas_->GetRoot(), name) : nullptr;
	if (desc && element)
	{
		element->SetRect(desc->rect);
	}
}

void UIEditor::OpenLayout(const std::string& name)
{
	// 空の木に戻してから、ファイルがあれば読む（無ければ新規）
	UIWidgetTree empty;
	tree_.FromJson(empty.ToJson());
	message_.clear();
	if (std::filesystem::exists(GetUILayoutFilePath(name)))
	{
		if (!LoadUILayoutFile(name, tree_))
		{
			message_ = "読み込めませんでした: " + name;
			return;
		}
	}
	else
	{
		message_ = "新しいレイアウト: " + name;
	}
	layoutName_ = name;
	++generation_;
	lastSnapshot_ = tree_.ToJson();
	savedSnapshot_ = std::filesystem::exists(GetUILayoutFilePath(name)) ? lastSnapshot_ : nlohmann::ordered_json();
	touched_ = false;
	Rebuild();
	ClearSelectionIfMissing();
	fileListStale_ = true;
	UpdateDirtyMark();
}

void UIEditor::RestoreSnapshot(const nlohmann::json& snapshot, uint32_t generation)
{
	if (generation != generation_ || snapshot == lastSnapshot_)
	{
		return;
	}
	if (tree_.FromJson(snapshot))
	{
		lastSnapshot_ = snapshot;
		touched_ = false;
		Rebuild();
		ClearSelectionIfMissing();
		UpdateDirtyMark();
	}
}

void UIEditor::CommitIfChanged()
{
	if (!touched_ || ImGui::IsAnyItemActive() || (Scene2DGizmo::HasInstance() && Scene2DGizmo::GetInstance()->IsDragging()))
	{
		return;
	}
	touched_ = false;
	nlohmann::ordered_json snapshot = tree_.ToJson();
	if (snapshot == lastSnapshot_)
	{
		return;
	}
	nlohmann::ordered_json before = std::move(lastSnapshot_);
	// 先に更新する（Execute が RestoreSnapshot を呼ぶが、同じ状態なので何もしない）
	lastSnapshot_ = snapshot;
	UpdateDirtyMark();
	CommandHistory::GetInstance()->Execute(std::make_unique<UISnapshotCommand>(generation_, std::move(before), std::move(snapshot)));
}

void UIEditor::ClearSelectionIfMissing()
{
	const SelectionItem& primary = SelectionContext::GetInstance()->GetPrimary();
	if (primary.kind == SelectionKind::UIWidget && !tree_.Find(primary.name))
	{
		SelectionContext::GetInstance()->ClearSelection();
	}
}

bool UIEditor::PickAt(const Vector2& point, std::string& name) const
{
	if (!canvas_)
	{
		return false;
	}
	return PickInElement(canvas_->GetRoot(), tree_, point, true, name);
}

std::unique_ptr<UIWidgetDesc> UIEditor::MakeDefaultWidget(UIWidgetKind kind)
{
	auto widget = std::make_unique<UIWidgetDesc>();
	widget->kind = kind;
	widget->name = UIWidgetKindKey(kind);
	const Vector2 center{ kHalf, kHalf };
	switch (kind)
	{
	case UIWidgetKind::Image:
		widget->rect = UIRect::Anchored(center, center, { 0.0f, 0.0f }, { kDefaultImageSize, kDefaultImageSize });
		break;
	case UIWidgetKind::Button:
		widget->rect = UIRect::Anchored(center, center, { 0.0f, 0.0f }, { kDefaultButtonWidth, kDefaultButtonHeight });
		widget->text = "ボタン";
		widget->color = { 0.75f, 0.85f, 1.0f, 1.0f };
		break;
	case UIWidgetKind::Label:
		widget->rect = UIRect::Anchored(center, center, { 0.0f, 0.0f }, { kDefaultLabelWidth, kDefaultLabelHeight });
		widget->text = "ラベル";
		widget->textColor = { 1.0f, 1.0f, 1.0f, 1.0f };
		break;
	case UIWidgetKind::Gauge:
		widget->rect = UIRect::Anchored(center, center, { 0.0f, 0.0f }, { kDefaultGaugeWidth, kDefaultGaugeHeight });
		widget->color = { 0.2f, 0.2f, 0.2f, 1.0f };
		widget->ratio = kDefaultGaugeRatio;
		break;
	default:
		break;
	}
	return widget;
}

UIWidgetDesc* UIEditor::AddCopy(const std::string& parentName, const UIWidgetDesc& source)
{
	// 子孫を除いて写し、名前を付け直して足す。子は同じ手順で続ける
	auto copy = std::make_unique<UIWidgetDesc>();
	copy->kind = source.kind;
	copy->name = source.name;
	copy->rect = source.rect;
	copy->visible = source.visible;
	copy->enabled = source.enabled;
	copy->texture = source.texture;
	copy->border = source.border;
	copy->fillCenter = source.fillCenter;
	copy->color = source.color;
	copy->text = source.text;
	copy->fontSize = source.fontSize;
	copy->textColor = source.textColor;
	copy->align = source.align;
	copy->fillTexture = source.fillTexture;
	copy->fillBorder = source.fillBorder;
	copy->fillColor = source.fillColor;
	copy->ratio = source.ratio;
	copy->padding = source.padding;
	UIWidgetDesc* added = tree_.Add(parentName, std::move(copy));
	if (added)
	{
		const std::string addedName = added->name;
		for (const auto& child : source.children)
		{
			AddCopy(addedName, *child);
		}
		return tree_.Find(addedName);
	}
	return nullptr;
}

UIRectArea UIEditor::ResolveAreaOf(const std::string& name)
{
	const UIWidgetDesc* widget = tree_.Find(name);
	if (!widget || name == tree_.GetRoot().name)
	{
		return kScreenArea;
	}
	// 親をたどって、上から順に解決する（親の長方形が、子の基準になる）
	std::vector<const UIWidgetDesc*> chain;
	const UIWidgetDesc* current = widget;
	while (current && current != &tree_.GetRoot())
	{
		chain.push_back(current);
		current = tree_.FindParent(current->name);
	}
	UIRectArea area = kScreenArea;
	for (auto it = chain.rbegin(); it != chain.rend(); ++it)
	{
		area = ResolveUIRect((*it)->rect, area);
	}
	return area;
}

void UIEditor::ApplyAreaTo(UIWidgetDesc& widget, const UIRectArea& area)
{
	const UIWidgetDesc* parent = tree_.FindParent(widget.name);
	const UIRectArea parentArea = parent ? ResolveAreaOf(parent->name) : kScreenArea;
	widget.rect = RectFromArea(widget.rect, parentArea, area);
	ApplyRect(widget.name);
	touched_ = true;
}

UIWidgetDesc* UIEditor::AddWidgetUnder(const std::string& parentName, UIWidgetKind kind, const Vector2* point)
{
	UIWidgetDesc* added = tree_.Add(tree_.Find(parentName) ? parentName : tree_.GetRoot().name, MakeDefaultWidget(kind));
	if (!added)
	{
		return nullptr;
	}
	if (point)
	{
		// 点が中心になるように置く（大きさはそのまま）
		const UIRectArea current = ResolveAreaOf(added->name);
		ApplyAreaTo(*added, { point->x - current.width * kHalf, point->y - current.height * kHalf, current.width, current.height });
	}
	SelectionItem item;
	item.kind = SelectionKind::UIWidget;
	item.name = added->name;
	SelectionContext::GetInstance()->Select(item);
	touched_ = true;
	Rebuild();
	return added;
}

void UIEditor::DuplicateWidget(const std::string& name)
{
	const UIWidgetDesc* source = tree_.Find(name);
	const UIWidgetDesc* parent = tree_.FindParent(name);
	if (!source || !parent)
	{
		return;
	}
	if (UIWidgetDesc* copy = AddCopy(parent->name, *source))
	{
		SelectionItem item;
		item.kind = SelectionKind::UIWidget;
		item.name = copy->name;
		SelectionContext::GetInstance()->Select(item);
		touched_ = true;
		Rebuild();
	}
}

void UIEditor::DeleteWidget(const std::string& name)
{
	if (tree_.Remove(name))
	{
		ClearSelectionIfMissing();
		touched_ = true;
		Rebuild();
	}
}

void UIEditor::MoveWidget(const std::string& name, int delta)
{
	if (tree_.MoveInSiblings(name, delta))
	{
		touched_ = true;
		Rebuild();
	}
}

bool UIEditor::SaveCurrent()
{
	if (layoutName_.empty())
	{
		// 開いていなければ、保存するものが無い
		return true;
	}
	// 保存の前に、操作の途中の変更を取り込む
	lastSnapshot_ = tree_.ToJson();
	if (!SaveUILayoutFile(layoutName_, tree_))
	{
		message_ = "保存できませんでした";
		return false;
	}
	savedSnapshot_ = lastSnapshot_;
	message_ = "保存しました: " + layoutName_;
	fileListStale_ = true;
	UpdateDirtyMark();
	return true;
}

void UIEditor::UpdateDirtyMark()
{
	if (lastSnapshot_ != savedSnapshot_) { window_->MarkDirty(); }
	else { window_->ClearDirty(); }
}

void UIEditor::RefreshFileList()
{
	fileList_.clear();
	std::error_code error;
	const std::filesystem::path directory = PathManager::GetApplicationResourceRoot() / kUILayoutSubDirectory;
	for (const auto& entry : std::filesystem::directory_iterator(directory, error))
	{
		if (entry.is_regular_file() && entry.path().extension() == ".json")
		{
			fileList_.push_back(entry.path().stem().string());
		}
	}
	std::sort(fileList_.begin(), fileList_.end());
	fileListStale_ = false;
}

void UIEditor::DrawOutliner()
{
	if (layoutName_.empty())
	{
		ImGui::TextDisabled("レイアウトを開くか、新しい名前で作る");
		return;
	}
	DrawTreeToolbar();
	ImGui::Separator();
	// 木の外側（空いている所）の右クリックは、根への追加
	DrawTreeNode(tree_.GetRoot());
	const ImVec2 rest = ImGui::GetContentRegionAvail();
	if (rest.y > 0.0f)
	{
		ImGui::InvisibleButton("##UIOutlinerEmpty", ImVec2(rest.x, rest.y));
		if (ImGui::BeginPopupContextItem("UIOutlinerEmptyMenu", ImGuiPopupFlags_MouseButtonRight))
		{
			DrawContextItems(tree_.GetRoot().name, nullptr);
			ImGui::EndPopup();
		}
	}
	if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows)) { HandleShortcuts(); }
	// たどり終えてから、ドラッグで決まった親の付け替えと、メニューで頼まれた操作を適用する
	if (!pendingMoveName_.empty())
	{
		if (tree_.Reparent(pendingMoveName_, pendingMoveParent_))
		{
			touched_ = true;
			Rebuild();
		}
		pendingMoveName_.clear();
		pendingMoveParent_.clear();
	}
	ApplyPending();
}

void UIEditor::DrawContextItems(const std::string& target, const Vector2* point)
{
	const bool isRoot = target == tree_.GetRoot().name;
	if (ImGui::BeginMenu(isRoot ? "追加" : "子を追加"))
	{
		for (const UIWidgetKind kind : { UIWidgetKind::Group, UIWidgetKind::Image, UIWidgetKind::Button, UIWidgetKind::Label, UIWidgetKind::Gauge })
		{
			if (ImGui::MenuItem(KindLabel(kind)))
			{
				pendingOp_ = PendingOp::Add;
				pendingTarget_ = target;
				pendingKind_ = kind;
				pendingHasPoint_ = point != nullptr;
				if (point) { pendingPoint_ = *point; }
			}
		}
		ImGui::EndMenu();
	}
	if (isRoot)
	{
		return;
	}
	ImGui::Separator();
	if (ImGui::MenuItem("複製", "Ctrl+D")) { pendingOp_ = PendingOp::Duplicate; pendingTarget_ = target; }
	if (ImGui::MenuItem("上へ")) { pendingOp_ = PendingOp::MoveUp; pendingTarget_ = target; }
	if (ImGui::MenuItem("下へ")) { pendingOp_ = PendingOp::MoveDown; pendingTarget_ = target; }
	ImGui::Separator();
	if (ImGui::MenuItem("削除", "Delete")) { pendingOp_ = PendingOp::Delete; pendingTarget_ = target; }
}

void UIEditor::HandleShortcuts()
{
	if (ImGui::GetIO().WantTextInput)
	{
		return;
	}
	const SelectionItem& primary = SelectionContext::GetInstance()->GetPrimary();
	if (primary.kind != SelectionKind::UIWidget || primary.name == tree_.GetRoot().name || !tree_.Find(primary.name))
	{
		return;
	}
	if (ImGui::IsKeyPressed(ImGuiKey_Delete, false)) { pendingOp_ = PendingOp::Delete; pendingTarget_ = primary.name; }
	else if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_D)) { pendingOp_ = PendingOp::Duplicate; pendingTarget_ = primary.name; }
}

void UIEditor::ApplyPending()
{
	const PendingOp op = pendingOp_;
	pendingOp_ = PendingOp::None;
	if (op == PendingOp::None)
	{
		return;
	}
	const std::string target = pendingTarget_;
	switch (op)
	{
	case PendingOp::Add:
	{
		const Vector2 point = pendingPoint_;
		AddWidgetUnder(target, pendingKind_, pendingHasPoint_ ? &point : nullptr);
		break;
	}
	case PendingOp::Duplicate: DuplicateWidget(target); break;
	case PendingOp::Delete: DeleteWidget(target); break;
	case PendingOp::MoveUp: MoveWidget(target, -1); break;
	case PendingOp::MoveDown: MoveWidget(target, 1); break;
	default: break;
	}
}

void UIEditor::DrawFileBar()
{
	if (fileListStale_) { RefreshFileList(); }
	ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x * 0.5f);
	if (ImGui::BeginCombo("##UILayoutFile", layoutName_.empty() ? "（レイアウトを選ぶ）" : layoutName_.c_str()))
	{
		for (const std::string& name : fileList_)
		{
			if (ImGui::Selectable(name.c_str(), name == layoutName_))
			{
				window_->RunWithDiscardCheck([this, name]() { OpenLayout(name); });
			}
		}
		ImGui::EndCombo();
	}
	ImGui::SameLine();
	ImGui::BeginDisabled(layoutName_.empty());
	if (ImGui::Button("保存")) { SaveCurrent(); }
	ImGui::EndDisabled();

	// 新しいレイアウト。同じ名前のファイルがあれば、それを開く
	ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x * 0.5f);
	ImGui::InputTextWithHint("##NewUILayout", "新しいレイアウト名", newNameBuffer_.data(), newNameBuffer_.size());
	ImGui::SameLine();
	if (ImGui::Button("作成 / 開く"))
	{
		const std::string name = newNameBuffer_.data();
		const bool valid = !name.empty() && name.find_first_of("\\/:*?\"<>|.") == std::string::npos;
		if (valid)
		{
			window_->RunWithDiscardCheck([this, name]() { OpenLayout(name); });
			newNameBuffer_.fill('\0');
		}
		else
		{
			message_ = "名前が空か、使えない文字が入っています";
		}
	}
	if (!message_.empty())
	{
		ImGui::TextDisabled("%s", message_.c_str());
	}
}

void UIEditor::DrawTreeToolbar()
{
	const SelectionItem& primary = SelectionContext::GetInstance()->GetPrimary();
	const bool hasSelection = primary.kind == SelectionKind::UIWidget && tree_.Find(primary.name) && primary.name != tree_.GetRoot().name;

	if (ImGui::Button("+ 追加"))
	{
		ImGui::OpenPopup("UIAddWidget");
	}
	if (ImGui::BeginPopup("UIAddWidget"))
	{
		// 選んでいる部品の子として足す。何も選んでいなければ根の下
		const std::string parent = (primary.kind == SelectionKind::UIWidget && tree_.Find(primary.name)) ? primary.name : tree_.GetRoot().name;
		for (const UIWidgetKind kind : { UIWidgetKind::Group, UIWidgetKind::Image, UIWidgetKind::Button, UIWidgetKind::Label, UIWidgetKind::Gauge })
		{
			if (ImGui::MenuItem(KindLabel(kind)))
			{
				AddWidgetUnder(parent, kind, nullptr);
			}
		}
		ImGui::EndPopup();
	}
	ImGui::SameLine();
	ImGui::BeginDisabled(!hasSelection);
	if (ImGui::Button("複製")) { DuplicateWidget(primary.name); }
	ImGui::SameLine();
	if (ImGui::Button("上へ")) { MoveWidget(primary.name, -1); }
	ImGui::SameLine();
	if (ImGui::Button("下へ")) { MoveWidget(primary.name, 1); }
	ImGui::SameLine();
	if (ImGui::Button("削除")) { DeleteWidget(primary.name); }
	ImGui::EndDisabled();
	if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) { ImGui::SetTooltip("子も一緒に消える（Ctrl+Z で戻せる）"); }
	ImGui::TextDisabled("右クリックで追加・複製・削除。ドラッグで親を替える");
}

void UIEditor::DrawTreeNode(UIWidgetDesc& widget)
{
	const SelectionItem& primary = SelectionContext::GetInstance()->GetPrimary();
	const bool isSelected = primary.kind == SelectionKind::UIWidget && primary.name == widget.name;
	ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_SpanAvailWidth | ImGuiTreeNodeFlags_DefaultOpen;
	if (widget.children.empty()) { flags |= ImGuiTreeNodeFlags_Leaf; }
	if (isSelected) { flags |= ImGuiTreeNodeFlags_Selected; }

	const bool open = ImGui::TreeNodeEx(&widget, flags, "%s  [%s]", widget.name.c_str(), KindLabel(widget.kind));
	if (ImGui::IsItemClicked() && !ImGui::IsItemToggledOpen())
	{
		SelectionItem item;
		item.kind = SelectionKind::UIWidget;
		item.name = widget.name;
		SelectionContext::GetInstance()->Select(item);
	}
	// 右クリック。その部品を選んで、メニューを出す
	if (ImGui::IsItemClicked(ImGuiMouseButton_Right))
	{
		SelectionItem item;
		item.kind = SelectionKind::UIWidget;
		item.name = widget.name;
		SelectionContext::GetInstance()->Select(item);
	}
	if (ImGui::BeginPopupContextItem("UIWidgetContextMenu"))
	{
		DrawContextItems(widget.name, nullptr);
		ImGui::EndPopup();
	}
	// ドラッグして別の部品の上に落とすと、その子になる
	if (&widget != &tree_.GetRoot() && ImGui::BeginDragDropSource())
	{
		ImGui::SetDragDropPayload(kDragPayload, widget.name.c_str(), widget.name.size() + 1);
		ImGui::TextUnformatted(widget.name.c_str());
		ImGui::EndDragDropSource();
	}
	if (ImGui::BeginDragDropTarget())
	{
		if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload(kDragPayload))
		{
			pendingMoveName_ = static_cast<const char*>(payload->Data);
			pendingMoveParent_ = widget.name;
		}
		ImGui::EndDragDropTarget();
	}
	if (open)
	{
		for (const auto& child : widget.children)
		{
			DrawTreeNode(*child);
		}
		ImGui::TreePop();
	}
}

bool UIEditor::DrawTexturePicker(const char* label, std::string& path)
{
	bool changed = false;
	const auto textures = TextureManager::GetInstance()->GetLoadedTextures();
	if (ImGui::BeginCombo(EditorWidgets::Property(label), path.c_str()))
	{
		for (const auto& texture : textures)
		{
			if (!texture.previewable) { continue; }
			if (ImGui::Selectable(texture.path.c_str(), texture.path == path))
			{
				path = texture.path;
				changed = true;
			}
			if (ImGui::IsItemHovered() && texture.gpuHandle != 0 && texture.width > 0 && texture.height > 0)
			{
				const float scale = (std::min)(kPreviewImageSize / static_cast<float>(texture.width), kPreviewImageSize / static_cast<float>(texture.height));
				ImGui::BeginTooltip();
				ImGui::Image(static_cast<ImTextureID>(texture.gpuHandle), ImVec2(static_cast<float>(texture.width) * scale, static_cast<float>(texture.height) * scale));
				ImGui::EndTooltip();
			}
		}
		ImGui::EndCombo();
	}
	// まだ読み込んでいない画像は、パスを打って Enter で指定する
	const std::string id = std::string(label) + "##path";
	if (pathFor_ != id)
	{
		pathFor_ = id;
		std::snprintf(pathBuffer_.data(), pathBuffer_.size(), "%s", path.c_str());
	}
	if (ImGui::InputText(EditorWidgets::Property((std::string("　パス##") + label).c_str()), pathBuffer_.data(), pathBuffer_.size(), ImGuiInputTextFlags_EnterReturnsTrue))
	{
		path = pathBuffer_.data();
		changed = true;
	}
	return changed;
}

void UIEditor::DrawRectFields(UIWidgetDesc& widget)
{
	struct AnchorPreset { const char* label; Vector2 min; Vector2 max; const char* tip; };
	static constexpr AnchorPreset kPresets[] =
	{
		{ "左上", { 0.0f, 0.0f }, { 0.0f, 0.0f }, "親の左上の角を基準にする（見た目は変わらない）" },
		{ "右上", { 1.0f, 0.0f }, { 1.0f, 0.0f }, "親の右上の角を基準にする（見た目は変わらない）" },
		{ "左下", { 0.0f, 1.0f }, { 0.0f, 1.0f }, "親の左下の角を基準にする（見た目は変わらない）" },
		{ "右下", { 1.0f, 1.0f }, { 1.0f, 1.0f }, "親の右下の角を基準にする（見た目は変わらない）" },
		{ "中央", { 0.5f, 0.5f }, { 0.5f, 0.5f }, "親の真ん中を基準にする（見た目は変わらない）" },
		{ "横いっぱい", { 0.0f, 0.0f }, { 1.0f, 0.0f }, "親の幅いっぱいに広げる（左右の余白は 0）" },
		{ "縦いっぱい", { 0.0f, 0.0f }, { 0.0f, 1.0f }, "親の高さいっぱいに広げる（上下の余白は 0）" },
		{ "全体", { 0.0f, 0.0f }, { 1.0f, 1.0f }, "親いっぱいに広げる（余白は 0）。親が伸び縮みすると、一緒に伸び縮みする" },
	};
	const UIRectArea area = ResolveAreaOf(widget.name);

	// 位置と大きさ（画面の座標）。アンカーに関係なく、見たままの値で動かせる
	float position[2] = { area.x, area.y };
	float size[2] = { area.width, area.height };
	bool areaChanged = false;
	areaChanged |= ImGui::DragFloat2(EditorWidgets::Property("位置"), position, 1.0f);
	if (ImGui::IsItemHovered()) { ImGui::SetTooltip("画面（1920x1080）の上での左上の位置"); }
	areaChanged |= ImGui::DragFloat2(EditorWidgets::Property("大きさ"), size, 1.0f, 1.0f, 8192.0f);
	if (areaChanged)
	{
		ApplyAreaTo(widget, { position[0], position[1], (std::max)(size[0], 1.0f), (std::max)(size[1], 1.0f) });
	}

	// アンカーの早見表。広げる向きは、その向きの余白を 0 にして親にぴったり合わせる
	ImGui::TextDisabled("アンカー（親のどこを基準にするか）");
	for (size_t i = 0; i < sizeof(kPresets) / sizeof(kPresets[0]); ++i)
	{
		ImGui::PushID(static_cast<int>(i));
		if (i != 0) { ImGui::SameLine(); }
		if (ImGui::SmallButton(kPresets[i].label))
		{
			const UIWidgetDesc* parent = tree_.FindParent(widget.name);
			const UIRectArea parentArea = parent ? ResolveAreaOf(parent->name) : kScreenArea;
			widget.rect.anchorMin = kPresets[i].min;
			widget.rect.anchorMax = kPresets[i].max;
			widget.rect = RectFromArea(widget.rect, parentArea, area);
			if (kPresets[i].min.x != kPresets[i].max.x) { widget.rect.offsetMin.x = 0.0f; widget.rect.offsetMax.x = 0.0f; }
			if (kPresets[i].min.y != kPresets[i].max.y) { widget.rect.offsetMin.y = 0.0f; widget.rect.offsetMax.y = 0.0f; }
			ApplyRect(widget.name);
			touched_ = true;
		}
		if (ImGui::IsItemHovered()) { ImGui::SetTooltip("%s", kPresets[i].tip); }
		ImGui::PopID();
	}

	// 細かい数値。ふだんは触らなくてよい
	if (EditorWidgets::BeginSection("アンカーとオフセットの数値##UIAnchorRaw", false))
	{
		bool changed = false;
		changed |= ImGui::DragFloat2(EditorWidgets::Property("アンカー最小"), &widget.rect.anchorMin.x, 0.01f, 0.0f, 1.0f);
		changed |= ImGui::DragFloat2(EditorWidgets::Property("アンカー最大"), &widget.rect.anchorMax.x, 0.01f, 0.0f, 1.0f);
		changed |= ImGui::DragFloat2(EditorWidgets::Property("オフセット最小"), &widget.rect.offsetMin.x, 1.0f);
		if (ImGui::IsItemHovered()) { ImGui::SetTooltip("アンカーの点から、左上の角までのずれ（ピクセル）"); }
		changed |= ImGui::DragFloat2(EditorWidgets::Property("オフセット最大"), &widget.rect.offsetMax.x, 1.0f);
		if (ImGui::IsItemHovered()) { ImGui::SetTooltip("アンカーの点から、右下の角までのずれ（ピクセル）。右・下が正"); }
		if (changed)
		{
			ApplyRect(widget.name);
			touched_ = true;
		}
		EditorWidgets::EndSection();
	}
}

void UIEditor::DrawKindFields(UIWidgetDesc& widget, bool& rebuild)
{
	const bool hasImage = widget.kind == UIWidgetKind::Image || widget.kind == UIWidgetKind::Button || widget.kind == UIWidgetKind::Gauge;
	const bool hasText = widget.kind == UIWidgetKind::Button || widget.kind == UIWidgetKind::Label;
	if (hasImage)
	{
		rebuild |= DrawTexturePicker(widget.kind == UIWidgetKind::Gauge ? "背景の画像" : "画像", widget.texture);
		rebuild |= ImGui::DragFloat4(EditorWidgets::Property("9スライス枠"), &widget.border.x, 0.5f, 0.0f, kMaxBorder);
		if (ImGui::IsItemHovered()) { ImGui::SetTooltip("左・上・右・下の太さ（ピクセル）。すべて 0 なら普通の四角"); }
		if (widget.border.x != 0.0f || widget.border.y != 0.0f || widget.border.z != 0.0f || widget.border.w != 0.0f)
		{
			rebuild |= ImGui::Checkbox(EditorWidgets::Property("中央を描く"), &widget.fillCenter);
		}
		rebuild |= ImGui::ColorEdit4(EditorWidgets::Property(widget.kind == UIWidgetKind::Gauge ? "背景の色" : "色"), &widget.color.x);
	}
	if (hasText)
	{
		if (textFor_ != widget.name)
		{
			textFor_ = widget.name;
			std::snprintf(textBuffer_.data(), textBuffer_.size(), "%s", widget.text.c_str());
		}
		if (ImGui::InputText(EditorWidgets::Property("文字"), textBuffer_.data(), textBuffer_.size()))
		{
			widget.text = textBuffer_.data();
			rebuild = true;
		}
		rebuild |= ImGui::DragFloat(EditorWidgets::Property("文字の大きさ"), &widget.fontSize, 0.5f, kMinFontSize, kMaxFontSize);
		rebuild |= ImGui::ColorEdit4(EditorWidgets::Property("文字の色"), &widget.textColor.x);
		int align = static_cast<int>(widget.align);
		if (ImGui::Combo(EditorWidgets::Property("揃え"), &align, "左\0中央\0右\0"))
		{
			widget.align = static_cast<UIWidgetAlign>(align);
			rebuild = true;
		}
	}
	if (widget.kind == UIWidgetKind::Gauge)
	{
		rebuild |= DrawTexturePicker("中身の画像", widget.fillTexture);
		rebuild |= ImGui::DragFloat4(EditorWidgets::Property("中身の枠"), &widget.fillBorder.x, 0.5f, 0.0f, kMaxBorder);
		rebuild |= ImGui::ColorEdit4(EditorWidgets::Property("中身の色"), &widget.fillColor.x);
		rebuild |= ImGui::SliderFloat(EditorWidgets::Property("割合"), &widget.ratio, 0.0f, 1.0f);
		rebuild |= ImGui::DragFloat(EditorWidgets::Property("余白"), &widget.padding, 0.5f, 0.0f, kMaxBorder);
	}
}

// 曲線の形を描く。editable なら、ベジェの制御点 2 つ（丸）をドラッグして動かせる
static bool DrawEaseCurve(UIMotionEase ease, Vector4& bezier, bool editable)
{
	constexpr float kCurveWidth = 180.0f;
	constexpr float kCurveHeight = 140.0f;
	// 縦軸が表す範囲。行き過ぎるカーブ（back・elastic・ベジェ）も収まる
	constexpr float kYMin = -0.5f;
	constexpr float kYMax = 1.5f;
	constexpr int kSegments = 48;
	constexpr float kHandleRadius = 5.0f;
	constexpr float kGrabRadius = 14.0f;
	constexpr float kCurveThickness = 2.0f;

	const ImVec2 size(kCurveWidth, kCurveHeight);
	ImGui::InvisibleButton("##EaseCurve", size);
	const ImVec2 min = ImGui::GetItemRectMin();
	const ImVec2 max = ImGui::GetItemRectMax();
	const auto toScreen = [&](float x, float y)
	{
		return ImVec2(min.x + x * size.x, min.y + (kYMax - y) / (kYMax - kYMin) * size.y);
	};

	bool changed = false;
	if (editable)
	{
		// つかんだ瞬間に、近い方の制御点を決める。離すまでそれを動かす
		ImGuiStorage* storage = ImGui::GetStateStorage();
		const ImGuiID id = ImGui::GetItemID();
		const ImVec2 mouse = ImGui::GetIO().MousePos;
		if (ImGui::IsItemActivated())
		{
			const ImVec2 first = toScreen(bezier.x, bezier.y);
			const ImVec2 second = toScreen(bezier.z, bezier.w);
			const float distanceFirst = std::hypot(mouse.x - first.x, mouse.y - first.y);
			const float distanceSecond = std::hypot(mouse.x - second.x, mouse.y - second.y);
			int handle = -1;
			if (distanceFirst <= kGrabRadius || distanceSecond <= kGrabRadius) { handle = distanceFirst <= distanceSecond ? 0 : 1; }
			storage->SetInt(id, handle);
		}
		if (ImGui::IsItemActive())
		{
			const int handle = storage->GetInt(id, -1);
			if (handle >= 0)
			{
				const float x = std::clamp((mouse.x - min.x) / size.x, 0.0f, 1.0f);
				const float y = std::clamp(kYMax - (mouse.y - min.y) / size.y * (kYMax - kYMin), kYMin, kYMax);
				if (handle == 0) { bezier.x = x; bezier.y = y; }
				else { bezier.z = x; bezier.w = y; }
				changed = true;
			}
		}
	}

	ImDrawList* drawList = ImGui::GetWindowDrawList();
	drawList->AddRectFilled(min, max, IM_COL32(24, 24, 28, 255));
	// 0 と 1 の線。曲線がここを出たら、行き過ぎている
	drawList->AddLine(toScreen(0.0f, 0.0f), toScreen(1.0f, 0.0f), IM_COL32(90, 90, 100, 255));
	drawList->AddLine(toScreen(0.0f, 1.0f), toScreen(1.0f, 1.0f), IM_COL32(90, 90, 100, 255));
	if (editable)
	{
		drawList->AddLine(toScreen(0.0f, 0.0f), toScreen(bezier.x, bezier.y), IM_COL32(120, 150, 220, 200));
		drawList->AddLine(toScreen(1.0f, 1.0f), toScreen(bezier.z, bezier.w), IM_COL32(120, 150, 220, 200));
	}
	ImVec2 previous = toScreen(0.0f, 0.0f);
	for (int i = 1; i <= kSegments; ++i)
	{
		const float t = static_cast<float>(i) / static_cast<float>(kSegments);
		const ImVec2 point = toScreen(t, ApplyUIMotionEase(ease, t, bezier));
		drawList->AddLine(previous, point, IM_COL32(255, 200, 80, 255), kCurveThickness);
		previous = point;
	}
	if (editable)
	{
		drawList->AddCircleFilled(toScreen(bezier.x, bezier.y), kHandleRadius, IM_COL32(120, 170, 255, 255));
		drawList->AddCircleFilled(toScreen(bezier.z, bezier.w), kHandleRadius, IM_COL32(120, 170, 255, 255));
	}
	return changed;
}

void UIEditor::PlayMotionPreview(const std::string& widgetName, const UIMotionDesc& motion)
{
	UIElement* element = canvas_ ? FindUIElementByName(canvas_->GetRoot(), widgetName) : nullptr;
	if (element)
	{
		canvas_->GetMotions().Play(*element, motion);
	}
}

void UIEditor::DrawMotionFields(UIWidgetDesc& widget)
{
	bool changed = false;
	int removeIndex = -1;
	for (size_t i = 0; i < widget.motions.size(); ++i)
	{
		UIMotionDesc& motion = widget.motions[i];
		ImGui::PushID(static_cast<int>(i));
		ImGui::SeparatorText(motion.name.c_str());

		char nameBuffer[kMotionNameSize];
		std::snprintf(nameBuffer, sizeof(nameBuffer), "%s", motion.name.c_str());
		if (ImGui::InputText(EditorWidgets::Property("名前"), nameBuffer, sizeof(nameBuffer)))
		{
			motion.name = nameBuffer;
			changed = true;
		}
		const bool duplicated = std::any_of(widget.motions.begin(), widget.motions.end(),
			[&motion](const UIMotionDesc& other) { return &other != &motion && other.name == motion.name; });
		if (duplicated || motion.name.empty())
		{
			ImGui::TextColored(ImVec4(1.0f, 0.5f, 0.4f, 1.0f), motion.name.empty() ? "名前が空です" : "同じ名前の動きがあります（再生は最初の 1 つだけ）");
		}

		int kind = static_cast<int>(motion.kind);
		if (ImGui::Combo(EditorWidgets::Property("種類"), &kind, "フェード\0スライド\0ポップ\0揺れ\0"))
		{
			motion.kind = static_cast<UIMotionKind>(kind);
			changed = true;
		}
		changed |= ImGui::DragFloat(EditorWidgets::Property("時間"), &motion.duration, kMotionSecondsSpeed, 0.0f, kMaxMotionSeconds, "%.2f 秒");
		changed |= ImGui::DragFloat(EditorWidgets::Property("待ち"), &motion.delay, kMotionSecondsSpeed, 0.0f, kMaxMotionSeconds, "%.2f 秒");
		if (ImGui::IsItemHovered()) { ImGui::SetTooltip("再生を始めてから、動き出すまでの待ち"); }
		if (ImGui::BeginCombo(EditorWidgets::Property("カーブ"), UIMotionEaseKey(motion.ease)))
		{
			for (int k = 0; k < kUIMotionEaseCount; ++k)
			{
				const UIMotionEase candidate = static_cast<UIMotionEase>(k);
				if (ImGui::Selectable(UIMotionEaseKey(candidate), candidate == motion.ease))
				{
					motion.ease = candidate;
					changed = true;
				}
			}
			ImGui::EndCombo();
		}
		if (ImGui::IsItemHovered()) { ImGui::SetTooltip("In: ゆっくり始まる / Out: ゆっくり止まる。cubicBezier は曲線を自由に描ける"); }
		const bool isBezier = motion.ease == UIMotionEase::CubicBezier;
		if (isBezier)
		{
			changed |= ImGui::DragFloat4(EditorWidgets::Property("制御点"), &motion.bezier.x, kBezierSpeed, -kMaxBezierY, kMaxBezierY);
			// x（時間）は 0〜1 の外に置けない
			motion.bezier.x = std::clamp(motion.bezier.x, 0.0f, 1.0f);
			motion.bezier.z = std::clamp(motion.bezier.z, 0.0f, 1.0f);
		}
		changed |= DrawEaseCurve(motion.ease, motion.bezier, isBezier);

		switch (motion.kind)
		{
		case UIMotionKind::Fade:
			changed |= ImGui::SliderFloat(EditorWidgets::Property("最初の透明度"), &motion.fromAlpha, 0.0f, 1.0f);
			changed |= ImGui::SliderFloat(EditorWidgets::Property("最後の透明度"), &motion.toAlpha, 0.0f, 1.0f);
			break;
		case UIMotionKind::Slide:
			changed |= ImGui::DragFloat2(EditorWidgets::Property("最初のずれ"), &motion.fromOffset.x, 1.0f, -kMaxMotionOffset, kMaxMotionOffset);
			if (ImGui::IsItemHovered()) { ImGui::SetTooltip("今の配置からのずれ（ピクセル）。出てくる動きなら、画面の外に置く"); }
			changed |= ImGui::DragFloat2(EditorWidgets::Property("最後のずれ"), &motion.toOffset.x, 1.0f, -kMaxMotionOffset, kMaxMotionOffset);
			break;
		case UIMotionKind::Pop:
			changed |= ImGui::SliderFloat(EditorWidgets::Property("大きくする量"), &motion.popScale, 0.0f, kMaxPopScale);
			if (ImGui::IsItemHovered()) { ImGui::SetTooltip("0.2 なら、いちばん大きいときに 1.2 倍"); }
			break;
		case UIMotionKind::Shake:
			changed |= ImGui::DragFloat(EditorWidgets::Property("揺れ幅"), &motion.shakeAmplitude, 0.5f, 0.0f, kMaxShakeAmplitude, "%.1f px");
			break;
		}

		if (ImGui::Button("再生")) { PlayMotionPreview(widget.name, motion); }
		ImGui::SetItemTooltip("プレビューで、この動きだけを再生する");
		ImGui::SameLine();
		if (ImGui::Button("削除")) { removeIndex = static_cast<int>(i); }
		ImGui::PopID();
	}
	if (removeIndex >= 0)
	{
		widget.motions.erase(widget.motions.begin() + removeIndex);
		changed = true;
	}

	ImGui::Separator();
	if (ImGui::Button("＋ 動きを追加"))
	{
		UIMotionDesc added;
		// 名前は、その部品の中で重ならないようにする
		for (int number = static_cast<int>(widget.motions.size()) + 1;; ++number)
		{
			const std::string candidate = "motion_" + std::to_string(number);
			const bool used = std::any_of(widget.motions.begin(), widget.motions.end(),
				[&candidate](const UIMotionDesc& other) { return other.name == candidate; });
			if (!used) { added.name = candidate; break; }
		}
		widget.motions.push_back(added);
		changed = true;
	}
	ImGui::SameLine();
	if (ImGui::Button("最初の状態に戻す"))
	{
		// 再生で動かした分（残った透明度やずれ）を戻す
		Rebuild();
	}
	ImGui::SetItemTooltip("プレビューの部品を組み直して、動かす前の見た目に戻す");

	if (changed) { touched_ = true; }
}

void UIEditor::DrawDetails()
{
	const SelectionItem& item = SelectionContext::GetInstance()->GetPrimary();
	UIWidgetDesc* widget = (!layoutName_.empty() && item.kind == SelectionKind::UIWidget) ? tree_.Find(item.name) : nullptr;
	if (!widget)
	{
		ImGui::TextDisabled("部品を選ぶと、ここにパラメータが出る");
		return;
	}
	ImGui::PushID(widget);
	ImGui::SeparatorText(widget->name.c_str());
	if (widget == &tree_.GetRoot())
	{
		ImGui::TextDisabled("根（画面全体）。子を足して使う");
		ImGui::PopID();
		return;
	}

	// 名前。Enter で確定（ゲームは、この名前で部品を探す）
	if (renameFor_ != widget->name)
	{
		renameFor_ = widget->name;
		std::snprintf(renameBuffer_.data(), renameBuffer_.size(), "%s", widget->name.c_str());
	}
	if (ImGui::InputText(EditorWidgets::Property("名前"), renameBuffer_.data(), renameBuffer_.size(), ImGuiInputTextFlags_EnterReturnsTrue))
	{
		const std::string oldName = widget->name;
		if (tree_.Rename(oldName, renameBuffer_.data()))
		{
			SelectionItem renamed;
			renamed.kind = SelectionKind::UIWidget;
			renamed.name = renameBuffer_.data();
			SelectionContext::GetInstance()->Select(renamed);
			touched_ = true;
			Rebuild();
		}
		else
		{
			std::snprintf(renameBuffer_.data(), renameBuffer_.size(), "%s", oldName.c_str());
		}
	}
	ImGui::Text("種類: %s", KindLabel(widget->kind));

	bool rebuild = false;
	rebuild |= ImGui::Checkbox(EditorWidgets::Property("表示"), &widget->visible);
	rebuild |= ImGui::Checkbox(EditorWidgets::Property("有効"), &widget->enabled);
	if (EditorWidgets::BeginSection("配置"))
	{
		DrawRectFields(*widget);
		EditorWidgets::EndSection();
	}
	if (widget->kind != UIWidgetKind::Group && EditorWidgets::BeginSection("見た目"))
	{
		DrawKindFields(*widget, rebuild);
		EditorWidgets::EndSection();
	}
	// 動き。ふだんは使わないので、閉じておく。ゲームは「部品の名前 + 動きの名前」で再生する
	if (EditorWidgets::BeginSection("動き##UIMotions", false))
	{
		DrawMotionFields(*widget);
		EditorWidgets::EndSection();
	}
	if (rebuild)
	{
		touched_ = true;
		Rebuild();
	}
	ImGui::PopID();
}
} // namespace KCE

#else

namespace KCE
{
void UIEditor::Initialize(const SceneContext&) {}

void UIEditor::Finalize()
{
	instance_.reset();
}

void UIEditor::RestoreSnapshot(const nlohmann::json&, uint32_t) {}

// Window::Save から呼ばれるので、ImGui が無いビルドでも定義が要る
bool UIEditor::SaveCurrent() { return false; }
} // namespace KCE

#endif
