#include "CommandPalette.h"

#ifdef USE_IMGUI
#include "externals/imgui/imgui.h"

#include <algorithm>
#include <cctype>
#include <sstream>

namespace KCE
{
namespace
{
constexpr char kPopupName[] = "##CommandPalette";
constexpr float kPaletteWidth = 520.0f;
constexpr float kPaletteListHeight = 320.0f;
// 画面の上からこの割合の位置に出す
constexpr float kPaletteTopRatio = 0.15f;

std::string ToLower(std::string text)
{
	std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
	return text;
}

/** @brief 空白で区切った語が、すべて含まれていれば真。大文字と小文字は区別しない。 */
bool Matches(const EditorCommand& command, const std::string& query)
{
	const std::string target = ToLower(command.category + " " + command.name);
	std::istringstream words(ToLower(query));
	for (std::string word; words >> word;)
	{
		if (target.find(word) == std::string::npos)
		{
			return false;
		}
	}
	return true;
}
} // namespace

void CommandPalette::Draw(const std::function<void(std::vector<EditorCommand>&)>& collect)
{
	if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_P, ImGuiInputFlags_RouteGlobal))
	{
		commands_.clear();
		collect(commands_);
		query_[0] = '\0';
		selected_ = 0;
		ImGui::OpenPopup(kPopupName);
	}

	const ImGuiViewport* viewport = ImGui::GetMainViewport();
	ImGui::SetNextWindowPos(ImVec2(viewport->WorkPos.x + viewport->WorkSize.x * 0.5f, viewport->WorkPos.y + viewport->WorkSize.y * kPaletteTopRatio), ImGuiCond_Appearing, ImVec2(0.5f, 0.0f));
	ImGui::SetNextWindowSize(ImVec2(kPaletteWidth, 0.0f));
	if (!ImGui::BeginPopup(kPopupName))
	{
		return;
	}

	if (ImGui::IsWindowAppearing())
	{
		ImGui::SetKeyboardFocusHere();
	}
	ImGui::SetNextItemWidth(-1.0f);
	const bool entered = ImGui::InputTextWithHint("##query", "名前を入力（↑↓で選んで Enter）", query_.data(), query_.size(), ImGuiInputTextFlags_EnterReturnsTrue);
	bool moved = false;
	if (ImGui::IsItemEdited())
	{
		selected_ = 0;
		moved = true;
	}

	std::vector<const EditorCommand*> matches;
	for (const EditorCommand& command : commands_)
	{
		if (Matches(command, query_.data()))
		{
			matches.push_back(&command);
		}
	}
	const int count = static_cast<int>(matches.size());
	if (count > 0)
	{
		if (ImGui::IsKeyPressed(ImGuiKey_DownArrow))
		{
			selected_ = (selected_ + 1) % count;
			moved = true;
		}
		if (ImGui::IsKeyPressed(ImGuiKey_UpArrow))
		{
			selected_ = (selected_ + count - 1) % count;
			moved = true;
		}
		selected_ = (std::min)(selected_, count - 1);
	}

	const EditorCommand* chosen = (entered && count > 0) ? matches[selected_] : nullptr;
	ImGui::BeginChild("##commands", ImVec2(0.0f, kPaletteListHeight));
	for (int i = 0; i < count; ++i)
	{
		ImGui::PushID(i);
		if (ImGui::Selectable("##row", i == selected_))
		{
			chosen = matches[i];
		}
		if (moved && i == selected_)
		{
			ImGui::SetScrollHereY();
		}
		ImGui::SameLine();
		ImGui::TextDisabled("%s", matches[i]->category.c_str());
		ImGui::SameLine();
		ImGui::TextUnformatted(matches[i]->name.c_str());
		ImGui::PopID();
	}
	if (count == 0)
	{
		ImGui::TextDisabled("当てはまるものがありません");
	}
	ImGui::EndChild();

	if (chosen || ImGui::IsKeyPressed(ImGuiKey_Escape))
	{
		ImGui::CloseCurrentPopup();
	}
	ImGui::EndPopup();

	// 小窓を閉じてから実行する。先に実行すると、フォーカスの移動が小窓に取り返される
	if (chosen && chosen->run)
	{
		chosen->run();
	}
}
} // namespace KCE
#endif
