#include "sequencer/track/UITrack.h"
#include "manager/editor/EditorWidgets.h"

#include <cstdio>
#include <functional>

#include "sequencer/core/BindingContext.h"
#include "sequencer/core/CurveSerialization.h"
#include "ui/UILayoutBuilder.h"
#ifdef USE_IMGUI
#include "externals/imgui/imgui.h"
#endif

namespace KCE
{
namespace
{
constexpr size_t kNameBufferSize = 128;
} // namespace

UITrack::UITrack()
{
	SetName("UI Track");
	// 対象は名前で探すので役は使わない
	SetBindingRole("");
}

ICurveChannel* UITrack::GetChannel(size_t index)
{
	switch (index)
	{
	case 0: return &positionChannel_;
	case 1: return &scaleChannel_;
	case 2: return &rotationChannel_;
	case 3: return &colorChannel_;
	default: return nullptr;
	}
}

UIElement* UITrack::ResolveElement(const BindingContext& ctx) const
{
	UIElement* root = ctx.GetUIRoot();
	return (root && !targetName_.empty()) ? FindUIElementByName(*root, targetName_) : nullptr;
}

void UITrack::Evaluate(float time, const BindingContext& ctx)
{
	UIElement* element = ResolveElement(ctx);
	if (!element)
	{
		return;
	}
	// キーを持たないチャンネルには触れない
	UIAnimation animation = element->GetAnimation();
	if (!positionCurve_.IsEmpty())
	{
		const Vector3 position = positionCurve_.Evaluate(time);
		animation.offset = { position.x, position.y };
	}
	if (!scaleCurve_.IsEmpty())
	{
		const Vector3 scale = scaleCurve_.Evaluate(time);
		animation.scale = { scale.x, scale.y };
	}
	if (!rotationCurve_.IsEmpty()) { animation.rotation = rotationCurve_.Evaluate(time); }
	if (!colorCurve_.IsEmpty()) { animation.tint = colorCurve_.Evaluate(time); }
	element->SetAnimation(animation);
}

void UITrack::CaptureState(const BindingContext& ctx)
{
	hasCapturedState_ = false;
	const UIElement* element = ResolveElement(ctx);
	if (!element)
	{
		return;
	}
	capturedAnimation_ = element->GetAnimation();
	hasCapturedState_ = true;
}

void UITrack::RestoreState(const BindingContext& ctx)
{
	UIElement* element = ResolveElement(ctx);
	if (!hasCapturedState_ || !element)
	{
		return;
	}
	element->SetAnimation(capturedAnimation_);
}

bool UITrack::RecordKey(float time, const BindingContext& ctx)
{
	const UIElement* element = ResolveElement(ctx);
	if (!element)
	{
		return false;
	}
	const UIAnimation& animation = element->GetAnimation();
	positionChannel_.SetKey(time, { animation.offset.x, animation.offset.y, 0.0f });
	scaleChannel_.SetKey(time, { animation.scale.x, animation.scale.y, 1.0f });
	rotationChannel_.SetKey(time, animation.rotation);
	colorChannel_.SetKey(time, animation.tint);
	return true;
}

void UITrack::UpdateKeyDefaults(const BindingContext& ctx)
{
	const UIElement* element = ResolveElement(ctx);
	if (!element)
	{
		return;
	}
	const UIAnimation& animation = element->GetAnimation();
	if (positionCurve_.IsEmpty()) { positionChannel_.SetDefaultValue({ animation.offset.x, animation.offset.y, 0.0f }); }
	if (scaleCurve_.IsEmpty()) { scaleChannel_.SetDefaultValue({ animation.scale.x, animation.scale.y, 1.0f }); }
	if (rotationCurve_.IsEmpty()) { rotationChannel_.SetDefaultValue(animation.rotation); }
	if (colorCurve_.IsEmpty()) { colorChannel_.SetDefaultValue(animation.tint); }
}

nlohmann::json UITrack::Serialize() const
{
	nlohmann::json json;
	SerializeCommon(json);
	json["target"] = targetName_;
	json["position"] = SerializeCurve(positionCurve_);
	json["scale"] = SerializeCurve(scaleCurve_);
	json["rotation"] = SerializeCurve(rotationCurve_);
	json["color"] = SerializeCurve(colorCurve_);
	return json;
}

bool UITrack::Deserialize(const nlohmann::json& json)
{
	if (!json.is_object())
	{
		return false;
	}
	DeserializeCommon(json);
	if (json.contains("target") && json["target"].is_string()) { targetName_ = json["target"].get<std::string>(); }
	if (json.contains("position")) { DeserializeCurve(json["position"], positionCurve_); }
	if (json.contains("scale")) { DeserializeCurve(json["scale"], scaleCurve_); }
	if (json.contains("rotation")) { DeserializeCurve(json["rotation"], rotationCurve_); }
	if (json.contains("color")) { DeserializeCurve(json["color"], colorCurve_); }
	return true;
}

#ifdef USE_IMGUI
bool UITrack::DrawInspector()
{
	BindingContext emptyContext;
	return DrawInspector(emptyContext);
}

bool UITrack::DrawInspector(const BindingContext& ctx)
{
	bool changed = false;

	char nameBuffer[kNameBufferSize];
	std::snprintf(nameBuffer, sizeof(nameBuffer), "%s", targetName_.c_str());
	if (ImGui::InputText(KCE::EditorWidgets::Property("対象"), nameBuffer, sizeof(nameBuffer)))
	{
		targetName_ = nameBuffer;
		changed = true;
	}
	if (ImGui::IsItemHovered())
	{
		ImGui::SetTooltip("UI エディターで付けた部品の名前");
	}

	UIElement* root = ctx.GetUIRoot();
	if (root && ImGui::BeginCombo(KCE::EditorWidgets::Property("登録済み"), targetName_.empty() ? "選ぶ..." : targetName_.c_str()))
	{
		// 木の全部品を名前で並べる（名前の無い部品は選べない）
		std::function<void(const UIElement&)> listNames = [&](const UIElement& element)
		{
			const std::string& name = element.GetName();
			if (!name.empty() && ImGui::Selectable(name.c_str(), name == targetName_))
			{
				targetName_ = name;
				changed = true;
			}
			for (const auto& child : element.GetChildren())
			{
				listNames(*child);
			}
		};
		listNames(*root);
		ImGui::EndCombo();
	}
	if (!targetName_.empty() && (!root || !FindUIElementByName(*root, targetName_)))
	{
		ImGui::SameLine();
		ImGui::TextColored(ImVec4(1.0f, 0.45f, 0.25f, 1.0f), "見つからない");
	}
	return changed;
}
#endif
} // namespace KCE
