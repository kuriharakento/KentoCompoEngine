#include "EditorWidgets.h"

#include "externals/imgui/imgui.h"

#include <algorithm>
#include <cfloat>
#include <cstdio>
#include <cstring>

namespace KCE::EditorWidgets
{
namespace
{
// 直前に開いた区画が終わったフレーム番号を、窓ごとに覚える鍵
constexpr ImGuiID kSectionEndedKey = 0x5EC7E4D0;
// 入力欄の列が窓の幅に占める割合。区画の段差があっても縦の線が揃うように、右端から測る
constexpr float kValueRatio = 0.55f;
// 表の中などの狭い所でも、項目名が潰れきらないようにする上限
constexpr float kMaxValueRatio = 0.7f;
}

bool BeginSection(const char* label, bool defaultOpen)
{
	ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_SpanAvailWidth;
	if (defaultOpen)
	{
		flags |= ImGuiTreeNodeFlags_DefaultOpen;
	}
	// 段差だけだと区切りが弱いので線を引く。閉じた見出しが並ぶ所には要らないので、
	// 開いている区画の上と、開いた区画の中身の直後だけ。入れ子では線も一段下がる
	ImGuiStorage* storage = ImGui::GetStateStorage();
	const bool isOpen = storage->GetInt(ImGui::GetID(label), defaultOpen ? 1 : 0) != 0;
	const bool afterContent = storage->GetInt(kSectionEndedKey, -1) == ImGui::GetFrameCount();
	storage->SetInt(kSectionEndedKey, -1);
	if (isOpen || afterContent)
	{
		ImGui::Separator();
	}
	return ImGui::TreeNodeEx(label, flags);
}

void EndSection()
{
	ImGui::TreePop();
	// 次の見出しと詰まらないように、少し空ける
	ImGui::Spacing();
	ImGui::GetStateStorage()->SetInt(kSectionEndedKey, ImGui::GetFrameCount());
}

const char* Property(const char* label)
{
	const ImVec2 start = ImGui::GetCursorScreenPos();
	const float available = ImGui::GetContentRegionAvail().x;
	const float valueWidth = (std::min)(ImGui::GetWindowWidth() * kValueRatio, available * kMaxValueRatio);
	const float valueX = start.x + available - valueWidth;
	const float labelRight = valueX - ImGui::GetStyle().ItemSpacing.x;
	const char* labelEnd = std::strstr(label, "##");

	// 長い項目名は入力欄の手前で切り、乗せると全部読めるようにする
	ImGui::AlignTextToFramePadding();
	ImGui::PushClipRect(start, ImVec2(labelRight, start.y + ImGui::GetFrameHeight()), true);
	ImGui::TextUnformatted(label, labelEnd);
	ImGui::PopClipRect();
	if (ImGui::CalcTextSize(label, labelEnd).x > labelRight - start.x && ImGui::IsItemHovered())
	{
		ImGui::SetTooltip("%.*s", static_cast<int>(labelEnd ? labelEnd - label : std::strlen(label)), label);
	}
	ImGui::SameLine();
	ImGui::SetCursorScreenPos(ImVec2(valueX, ImGui::GetCursorScreenPos().y));
	ImGui::SetNextItemWidth(-FLT_MIN);

	static char hiddenId[256];
	std::snprintf(hiddenId, sizeof(hiddenId), "##%s", label);
	return hiddenId;
}

void BeginListDetail(const char* id, const char* const* items, int count, int& selected)
{
	float listWidth = 0.0f;
	for (int i = 0; i < count; ++i)
	{
		listWidth = (std::max)(listWidth, ImGui::CalcTextSize(items[i]).x);
	}
	listWidth += ImGui::GetStyle().WindowPadding.x * 2.0f + ImGui::GetStyle().ScrollbarSize;

	ImGui::PushID(id);
	ImGui::BeginChild("list", ImVec2(listWidth, 0.0f), ImGuiChildFlags_Borders);
	for (int i = 0; i < count; ++i)
	{
		if (ImGui::Selectable(items[i], selected == i))
		{
			selected = i;
		}
	}
	ImGui::EndChild();
	ImGui::SameLine();
	ImGui::BeginChild("detail", ImVec2(0.0f, 0.0f), ImGuiChildFlags_Borders);
}

void EndListDetail()
{
	ImGui::EndChild();
	ImGui::PopID();
}
} // namespace KCE::EditorWidgets
