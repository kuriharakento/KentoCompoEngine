#pragma once
#ifdef USE_IMGUI
#include "externals/imgui/imgui.h"

namespace KCE
{
namespace GameObjectComponent
{
/** @brief 描画方式の行。保存する値は「Deferred かどうか」の真偽 */
inline void DrawRenderingTypeRow(bool& deferred)
{
	ImGui::TableNextRow();
	ImGui::TableSetColumnIndex(0);
	ImGui::Text("描画方式");
	ImGui::TableSetColumnIndex(1);
	ImGui::PushItemWidth(-FLT_MIN);
	ImGui::PushID("deferred");
	int index = deferred ? 0 : 1;
	const char* const kLabels[] = { "Deferred", "Forward" };
	if (ImGui::Combo("##value", &index, kLabels, IM_ARRAYSIZE(kLabels)))
	{
		deferred = (index == 0);
	}
	if (ImGui::IsItemHovered())
	{
		ImGui::SetTooltip("映らないときは Forward にする。Deferred は G-Buffer を描くシーンでだけ映る");
	}
	ImGui::PopID();
	ImGui::PopItemWidth();
}

/** @brief アウトラインの強さの行 */
inline void DrawOutlineStrengthRow(float& strength)
{
	ImGui::TableNextRow();
	ImGui::TableSetColumnIndex(0);
	ImGui::Text("アウトライン");
	ImGui::TableSetColumnIndex(1);
	ImGui::PushItemWidth(-FLT_MIN);
	ImGui::PushID("outlineStrength");
	ImGui::SliderFloat("##value", &strength, 0.0f, 1.0f, "%.2f");
	if (ImGui::IsItemHovered())
	{
		ImGui::SetTooltip("0 で線なし。描画方式が Deferred のときだけ出る");
	}
	ImGui::PopID();
	ImGui::PopItemWidth();
}
} // namespace GameObjectComponent
} // namespace KCE
#endif
