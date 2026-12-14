#include "EditorWindow.h"

#include <utility>

#ifdef USE_IMGUI
#include "externals/imgui/imgui.h"
#include "externals/imgui/imgui_internal.h"
#endif

namespace KCE
{
namespace
{
#ifdef USE_IMGUI
// 初めて開くときの大きさ（ピクセル）
constexpr float kInitialWidth = 1100.0f;
constexpr float kInitialHeight = 700.0f;
// 初めの配置で、左・右・下が取る割合
constexpr float kLeftRatio = 0.22f;
constexpr float kRightRatio = 0.38f;
constexpr float kBottomRatio = 0.3f;
#endif
}

EditorWindow::EditorWindow(std::string id, const std::string& title)
	: id_(std::move(id)), windowName_(title + "###" + id_)
{
}

void EditorWindow::AddPanel(const std::string& name, PanelSlot slot, std::function<void()> draw)
{
	panels_.push_back({ name + "###" + id_ + "/" + name, slot, std::move(draw) });
}

void EditorWindow::RunWithDiscardCheck(std::function<void()> action)
{
	if (!dirty_)
	{
		action();
		return;
	}
	pendingDiscard_ = std::move(action);
	openDiscardConfirm_ = true;
}

#ifdef USE_IMGUI
void EditorWindow::Draw(bool& open)
{
	const bool wasFocused = focused_;
	focused_ = false;

	ImGui::SetNextWindowSize(ImVec2(kInitialWidth, kInitialHeight), ImGuiCond_FirstUseEver);
	bool keepOpen = true;
	const bool visible = ImGui::Begin(windowName_.c_str(), &keepOpen, dirty_ ? ImGuiWindowFlags_UnsavedDocument : ImGuiWindowFlags_None);

	ImGuiWindowClass panelClass;
	panelClass.ClassId = ImHashStr(id_.c_str());
	panelClass.DockingAllowUnclassed = false;
	const ImGuiID dockId = ImGui::GetID("DockSpace");

	if (visible)
	{
		focused_ = ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);
		DrawToolbar();

		const ImVec2 size = ImGui::GetContentRegionAvail();
		if (resetLayout_ || !ImGui::DockBuilderGetNode(dockId))
		{
			BuildDefaultLayout(dockId, size.x, size.y);
			resetLayout_ = false;
		}
		ImGui::DockSpace(dockId, ImVec2(0.0f, 0.0f), ImGuiDockNodeFlags_None, &panelClass);
		DrawPopups();
		DrawConfirm();
	}
	else
	{
		// タブの裏などで見えない間も DockSpace を生かす。呼ばないとパネルが外れる
		ImGui::DockSpace(dockId, ImVec2(0.0f, 0.0f), ImGuiDockNodeFlags_KeepAliveOnly, &panelClass);
	}
	ImGui::End();

	if (visible)
	{
		for (const Panel& panel : panels_)
		{
			// SetNextWindowClass は窓の設定を丸ごと置き換える。
			// ImGuiManager が外に出した窓へ付けた合体防止の印は、引き継いで渡す
			const ImGuiWindow* existing = ImGui::FindWindowByName(panel.name.c_str());
			panelClass.ViewportFlagsOverrideSet = existing ? existing->WindowClass.ViewportFlagsOverrideSet : ImGuiViewportFlags_None;
			ImGui::SetNextWindowClass(&panelClass);
			if (ImGui::Begin(panel.name.c_str()))
			{
				focused_ = focused_ || ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);
				panel.draw();
			}
			ImGui::End();
		}
	}

	if ((wasFocused || focused_) && !ImGui::GetIO().WantTextInput && ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_S))
	{
		Save();
	}

	if (!keepOpen)
	{
		if (dirty_)
		{
			openCloseConfirm_ = true;
		}
		else
		{
			open = false;
		}
	}

	// 「保存して閉じる」「保存せず閉じる」を選んだ次のフレームで閉じる
	if (closeAccepted_)
	{
		closeAccepted_ = false;
		open = false;
	}
}

void EditorWindow::BuildDefaultLayout(unsigned int dockId, float width, float height)
{
	ImGui::DockBuilderRemoveNode(dockId);
	ImGui::DockBuilderAddNode(dockId, ImGuiDockNodeFlags_DockSpace);
	ImGui::DockBuilderSetNodeSize(dockId, ImVec2(width, height));

	const auto uses = [this](PanelSlot slot)
	{
		for (const Panel& panel : panels_)
		{
			if (panel.slot == slot) return true;
		}
		return false;
	};

	ImGuiID center = dockId;
	ImGuiID left = center;
	ImGuiID right = center;
	ImGuiID bottom = center;
	if (uses(PanelSlot::Bottom)) bottom = ImGui::DockBuilderSplitNode(center, ImGuiDir_Down, kBottomRatio, nullptr, &center);
	if (uses(PanelSlot::Left)) left = ImGui::DockBuilderSplitNode(center, ImGuiDir_Left, kLeftRatio, nullptr, &center);
	if (uses(PanelSlot::Right)) right = ImGui::DockBuilderSplitNode(center, ImGuiDir_Right, kRightRatio, nullptr, &center);

	for (const Panel& panel : panels_)
	{
		ImGuiID target = center;
		if (panel.slot == PanelSlot::Left) target = left;
		else if (panel.slot == PanelSlot::Right) target = right;
		else if (panel.slot == PanelSlot::Bottom) target = bottom;
		ImGui::DockBuilderDockWindow(panel.name.c_str(), target);
	}
	ImGui::DockBuilderFinish(dockId);
}

void EditorWindow::DrawConfirm()
{
	if (openDiscardConfirm_)
	{
		ImGui::OpenPopup("未保存の変更###Discard");
		openDiscardConfirm_ = false;
	}
	if (ImGui::BeginPopupModal("未保存の変更###Discard", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
	{
		ImGui::TextUnformatted("未保存の変更があります。");
		std::function<void()> action;
		if (ImGui::Button("保存して続ける"))
		{
			if (Save()) action = std::move(pendingDiscard_);
			pendingDiscard_ = nullptr;
			ImGui::CloseCurrentPopup();
		}
		ImGui::SameLine();
		if (ImGui::Button("変更を捨てて続ける"))
		{
			action = std::move(pendingDiscard_);
			pendingDiscard_ = nullptr;
			ImGui::CloseCurrentPopup();
		}
		ImGui::SameLine();
		if (ImGui::Button("キャンセル"))
		{
			pendingDiscard_ = nullptr;
			ImGui::CloseCurrentPopup();
		}
		ImGui::EndPopup();
		if (action) action();
	}

	if (openCloseConfirm_)
	{
		ImGui::OpenPopup("閉じる前に###Close");
		openCloseConfirm_ = false;
	}
	if (ImGui::BeginPopupModal("閉じる前に###Close", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
	{
		ImGui::TextUnformatted("未保存の変更があります。閉じても、終了するまで編集内容は残ります。");
		if (ImGui::Button("保存して閉じる"))
		{
			// 保存できないとき（名前の入力が要るなど）は開いたままにする
			closeAccepted_ = Save();
			ImGui::CloseCurrentPopup();
		}
		ImGui::SameLine();
		if (ImGui::Button("保存せず閉じる"))
		{
			closeAccepted_ = true;
			ImGui::CloseCurrentPopup();
		}
		ImGui::SameLine();
		if (ImGui::Button("キャンセル"))
		{
			ImGui::CloseCurrentPopup();
		}
		ImGui::EndPopup();
	}
}
#endif
} // namespace KCE
