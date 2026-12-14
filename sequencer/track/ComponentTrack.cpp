#include "sequencer/track/ComponentTrack.h"
#include "manager/editor/EditorWidgets.h"

#include <algorithm>
#include <cstdio>

#include "gameobject/base/GameObject.h"
#include "gameobject/component/base/Component.h"
#include "jsonEditor/JsonEditableBase.h"
#include "sequencer/core/CurveSerialization.h"

#ifdef USE_IMGUI
#include "externals/imgui/imgui.h"
#endif

namespace KCE
{
namespace
{
// 有効状態と真偽の項目を、真か偽かに分ける境目
constexpr float kBoolThreshold = 0.5f;

const char* ValueTypeToString(int type)
{
	switch (type)
	{
	case 1: return "Float";
	case 2: return "Vector3";
	case 3: return "Vector4";
	case 4: return "Bool";
	default: return "None";
	}
}

int ValueTypeFromString(const std::string& type)
{
	if (type == "Float") { return 1; }
	if (type == "Vector3") { return 2; }
	if (type == "Vector4") { return 3; }
	if (type == "Bool") { return 4; }
	return 0;
}

bool IsVectorValue(const nlohmann::json& value, size_t size)
{
	if (value.is_array()) { return value.size() == size; }
	if (!value.is_object()) { return false; }
	return value.contains("x") && value.contains("y") && value.contains("z") &&
		((size == 3 && !value.contains("w")) || (size == 4 && value.contains("w")));
}
} // namespace

ComponentTrack::Property::Property(std::string propertyName, ValueType propertyType)
	: name(std::move(propertyName)), type(propertyType)
{
	// 行の名前は項目の名前。name はこのあと変えないので、c_str() は動かない
	switch (type)
	{
	case ValueType::Float:
	case ValueType::Bool:
		channel = std::make_unique<CurveChannel<float>>(name.c_str(), &floatCurve);
		break;
	case ValueType::Vector3:
		channel = std::make_unique<CurveChannel<Vector3>>(name.c_str(), &vector3Curve);
		break;
	case ValueType::Vector4:
		channel = std::make_unique<CurveChannel<Vector4>>(name.c_str(), &vector4Curve, Vector4{ 1.0f, 1.0f, 1.0f, 1.0f });
		break;
	default:
		break;
	}
}

ComponentTrack::ComponentTrack()
{
	SetName("Component Track");
	SetBindingRole("Target");
}

GameObjectComponent::Component* ComponentTrack::ResolveComponent(GameObject& object, JsonEditableBase*& outEditable) const
{
	outEditable = nullptr;
	const auto& names = object.GetComponentTypeNames();
	const auto& components = object.GetComponents();
	for (size_t index = 0; index < names.size() && index < components.size(); ++index)
	{
		if (names[index] == componentTypeName_)
		{
			outEditable = dynamic_cast<JsonEditableBase*>(components[index].get());
			return components[index].get();
		}
	}
	return nullptr;
}

const GameObjectComponent::Component* ComponentTrack::ResolveComponent(
	const GameObject& object, const JsonEditableBase*& outEditable) const
{
	outEditable = nullptr;
	const auto& names = object.GetComponentTypeNames();
	const auto& components = object.GetComponents();
	for (size_t index = 0; index < names.size() && index < components.size(); ++index)
	{
		if (names[index] == componentTypeName_)
		{
			outEditable = dynamic_cast<const JsonEditableBase*>(components[index].get());
			return components[index].get();
		}
	}
	return nullptr;
}

ComponentTrack::ValueType ComponentTrack::DetectValueType(const nlohmann::json& value)
{
	if (value.is_boolean()) { return ValueType::Bool; }
	if (value.is_number()) { return ValueType::Float; }
	if (IsVectorValue(value, 3)) { return ValueType::Vector3; }
	if (IsVectorValue(value, 4)) { return ValueType::Vector4; }
	return ValueType::None;
}

ComponentTrack::Property* ComponentTrack::FindProperty(const std::string& name)
{
	for (const auto& property : properties_)
	{
		if (property->name == name) { return property.get(); }
	}
	return nullptr;
}

ComponentTrack::Property* ComponentTrack::AddProperty(const std::string& name, ValueType type)
{
	if (name.empty() || type == ValueType::None) { return nullptr; }
	if (Property* existing = FindProperty(name)) { return existing; }
	properties_.push_back(std::make_unique<Property>(name, type));
	return properties_.back().get();
}

void ComponentTrack::RemoveProperty(const std::string& name)
{
	properties_.erase(std::remove_if(properties_.begin(), properties_.end(),
		[&name](const std::unique_ptr<Property>& property) { return property->name == name; }), properties_.end());
}

void ComponentTrack::ClearWriteCache()
{
	for (const auto& property : properties_)
	{
		property->hasLastWritten = false;
	}
	hasLastWrittenEnabled_ = false;
}

size_t ComponentTrack::GetChannelCount() const
{
	// 項目ごとに1行、最後に Enabled
	return properties_.size() + 1;
}

ICurveChannel* ComponentTrack::GetChannel(size_t index)
{
	if (index < properties_.size()) { return properties_[index]->channel.get(); }
	if (index == properties_.size()) { return &enabledChannel_; }
	return nullptr;
}

void ComponentTrack::Evaluate(float time, const BindingContext& ctx)
{
	GameObject* object = ctx.GetGameObject(GetBindingRole());
	if (!object) { return; }
	JsonEditableBase* editable = nullptr;
	GameObjectComponent::Component* component = ResolveComponent(*object, editable);
	if (!component) { return; }

	if (editable)
	{
		for (const auto& property : properties_)
		{
			nlohmann::json value;
			bool hasValue = true;
			switch (property->type)
			{
			case ValueType::Float:
				if (!property->floatCurve.IsEmpty()) { value = property->floatCurve.Evaluate(time); } else { hasValue = false; }
				break;
			case ValueType::Bool:
				if (!property->floatCurve.IsEmpty()) { value = property->floatCurve.Evaluate(time) >= kBoolThreshold; } else { hasValue = false; }
				break;
			case ValueType::Vector3:
				if (!property->vector3Curve.IsEmpty()) { value = property->vector3Curve.Evaluate(time); } else { hasValue = false; }
				break;
			case ValueType::Vector4:
				if (!property->vector4Curve.IsEmpty()) { value = property->vector4Curve.Evaluate(time); } else { hasValue = false; }
				break;
			default:
				hasValue = false;
				break;
			}
			if (hasValue && (!property->hasLastWritten || property->lastWritten != value))
			{
				editable->SetValue(property->name, value);
				property->lastWritten = std::move(value);
				property->hasLastWritten = true;
			}
		}
	}

	if (!enabledCurve_.IsEmpty())
	{
		const bool enabled = enabledCurve_.Evaluate(time) >= kBoolThreshold;
		if (!hasLastWrittenEnabled_ || lastWrittenEnabled_ != enabled)
		{
			component->SetEnabled(enabled);
			lastWrittenEnabled_ = enabled;
			hasLastWrittenEnabled_ = true;
		}
	}
}

void ComponentTrack::CaptureState(const BindingContext& ctx)
{
	hasCapturedState_ = false;
	for (const auto& property : properties_)
	{
		property->capturedValue = nullptr;
	}
	ClearWriteCache();
	const GameObject* object = ctx.GetGameObject(GetBindingRole());
	if (!object) { return; }
	const JsonEditableBase* editable = nullptr;
	const GameObjectComponent::Component* component = ResolveComponent(*object, editable);
	if (!component) { return; }
	if (editable)
	{
		const nlohmann::json fields = editable->Serialize();
		for (const auto& property : properties_)
		{
			if (fields.contains(property->name)) { property->capturedValue = fields[property->name]; }
		}
	}
	capturedEnabled_ = component->IsEnabled();
	hasCapturedState_ = true;
}

void ComponentTrack::RestoreState(const BindingContext& ctx)
{
	if (!hasCapturedState_) { return; }
	GameObject* object = ctx.GetGameObject(GetBindingRole());
	if (!object) { return; }
	JsonEditableBase* editable = nullptr;
	GameObjectComponent::Component* component = ResolveComponent(*object, editable);
	if (!component) { return; }
	if (editable)
	{
		for (const auto& property : properties_)
		{
			if (!property->capturedValue.is_null()) { editable->SetValue(property->name, property->capturedValue); }
		}
	}
	component->SetEnabled(capturedEnabled_);
	ClearWriteCache();
}

bool ComponentTrack::RecordKey(float time, const BindingContext& ctx)
{
	const GameObject* object = ctx.GetGameObject(GetBindingRole());
	if (!object) { return false; }
	const JsonEditableBase* editable = nullptr;
	const GameObjectComponent::Component* component = ResolveComponent(*object, editable);
	if (!component) { return false; }

	bool recordedValue = false;
	if (editable)
	{
		const nlohmann::json fields = editable->Serialize();
		for (const auto& property : properties_)
		{
			const auto it = fields.find(property->name);
			if (it == fields.end() || !property->channel) { continue; }
			switch (property->type)
			{
			case ValueType::Float:
				static_cast<CurveChannel<float>*>(property->channel.get())->SetKey(time, it->get<float>());
				recordedValue = true;
				break;
			case ValueType::Bool:
			{
				// 真偽は、補間せず次のキーまで保つ
				auto* channel = static_cast<CurveChannel<float>*>(property->channel.get());
				channel->SetKey(time, it->get<bool>() ? 1.0f : 0.0f);
				const int key = channel->FindKeyAt(time, 0.001f);
				if (key >= 0) { channel->GetKeyInterp(static_cast<size_t>(key)) = InterpolationMode::Constant; }
				recordedValue = true;
				break;
			}
			case ValueType::Vector3:
				static_cast<CurveChannel<Vector3>*>(property->channel.get())->SetKey(time, it->get<Vector3>());
				recordedValue = true;
				break;
			case ValueType::Vector4:
				static_cast<CurveChannel<Vector4>*>(property->channel.get())->SetKey(time, it->get<Vector4>());
				recordedValue = true;
				break;
			default:
				break;
			}
		}
	}

	enabledChannel_.SetKey(time, component->IsEnabled() ? 1.0f : 0.0f);
	const int enabledKey = enabledChannel_.FindKeyAt(time, 0.001f);
	if (enabledKey >= 0)
	{
		enabledChannel_.GetKeyInterp(static_cast<size_t>(enabledKey)) = InterpolationMode::Constant;
	}
	return recordedValue || !enabledCurve_.IsEmpty();
}

nlohmann::json ComponentTrack::Serialize() const
{
	nlohmann::json json;
	SerializeCommon(json);
	json["componentType"] = componentTypeName_;
	nlohmann::json properties = nlohmann::json::array();
	for (const auto& property : properties_)
	{
		nlohmann::json entry;
		entry["name"] = property->name;
		entry["valueType"] = ValueTypeToString(static_cast<int>(property->type));
		switch (property->type)
		{
		case ValueType::Float:
		case ValueType::Bool:    entry["floatValue"] = SerializeCurve(property->floatCurve); break;
		case ValueType::Vector3: entry["vector3Value"] = SerializeCurve(property->vector3Curve); break;
		case ValueType::Vector4: entry["vector4Value"] = SerializeCurve(property->vector4Curve); break;
		default: break;
		}
		properties.push_back(std::move(entry));
	}
	json["properties"] = std::move(properties);
	json["enabled"] = SerializeCurve(enabledCurve_);
	return json;
}

bool ComponentTrack::Deserialize(const nlohmann::json& json)
{
	if (!json.is_object()) { return false; }
	DeserializeCommon(json);
	if (json.contains("componentType") && json["componentType"].is_string()) { componentTypeName_ = json["componentType"].get<std::string>(); }

	// 項目は作り直さず、同じ名前・同じ型の物はそのまま使い回して、カーブだけ入れ替える。
	// キーを打つたびに Undo 用の保存と読み込みが走る。そのとき項目を壊すと、タイムラインが持っている行（チャンネル）が
	// 解放済みになり、落ちる。並びは JSON の順にそろえる
	std::vector<std::unique_ptr<Property>> previous = std::move(properties_);
	properties_.clear();

	const auto loadProperty = [this, &previous](const nlohmann::json& entry, const std::string& name)
	{
		if (!entry.contains("valueType") || !entry["valueType"].is_string()) { return; }
		const ValueType type = static_cast<ValueType>(ValueTypeFromString(entry["valueType"].get<std::string>()));
		if (name.empty() || type == ValueType::None || FindProperty(name)) { return; }

		std::unique_ptr<Property> property;
		const auto found = std::find_if(previous.begin(), previous.end(),
			[&](const std::unique_ptr<Property>& candidate) { return candidate && candidate->name == name && candidate->type == type; });
		if (found != previous.end())
		{
			property = std::move(*found);
		}
		else
		{
			property = std::make_unique<Property>(name, type);
		}
		// 使い回した物も、いったんカーブを空にしてから読み込む（JSON に無いカーブを残さない）
		property->floatCurve.Clear();
		property->vector3Curve.Clear();
		property->vector4Curve.Clear();
		if (entry.contains("floatValue")) { DeserializeCurve(entry["floatValue"], property->floatCurve); }
		if (entry.contains("vector3Value")) { DeserializeCurve(entry["vector3Value"], property->vector3Curve); }
		if (entry.contains("vector4Value")) { DeserializeCurve(entry["vector4Value"], property->vector4Curve); }
		properties_.push_back(std::move(property));
	};

	if (json.contains("properties") && json["properties"].is_array())
	{
		for (const auto& entry : json["properties"])
		{
			if (entry.is_object() && entry.contains("name") && entry["name"].is_string())
			{
				loadProperty(entry, entry["name"].get<std::string>());
			}
		}
	}
	else if (json.contains("property") && json["property"].is_string())
	{
		// 項目が1つだけだった古い形式（property / valueType / floatValue ...）
		loadProperty(json, json["property"].get<std::string>());
	}

	if (json.contains("enabled")) { DeserializeCurve(json["enabled"], enabledCurve_); }
	ClearWriteCache();
	return true;
}

#ifdef USE_IMGUI
bool ComponentTrack::DrawInspectorForObject(GameObject* object)
{
	bool changed = false;
	const bool anyKeys = std::any_of(properties_.begin(), properties_.end(),
		[](const std::unique_ptr<Property>& property) { return property->HasKeys(); });

	if (!object)
	{
		// プレビュー対象が無いときは、名前を打つ
		char componentBuffer[128];
		std::snprintf(componentBuffer, sizeof(componentBuffer), "%s", componentTypeName_.c_str());
		if (ImGui::InputText(KCE::EditorWidgets::Property("Componentの種類"), componentBuffer, sizeof(componentBuffer)))
		{
			componentTypeName_ = componentBuffer;
			changed = true;
		}
		ImGui::SeparatorText("動かす項目");
		for (const auto& property : properties_)
		{
			ImGui::BulletText("%s (%s)%s", property->name.c_str(), ValueTypeToString(static_cast<int>(property->type)), property->HasKeys() ? "  キーあり" : "");
		}
		ImGui::TextDisabled("項目は、対象を割り当てると、一覧から選べます");
		return changed;
	}

	const auto& names = object->GetComponentTypeNames();
	const auto& components = object->GetComponents();
	if (ImGui::BeginCombo(KCE::EditorWidgets::Property("Componentの種類"), componentTypeName_.empty() ? "(選択)" : componentTypeName_.c_str()))
	{
		for (size_t index = 0; index < names.size() && index < components.size(); ++index)
		{
			if (ImGui::Selectable(names[index].c_str(), names[index] == componentTypeName_))
			{
				// キーがある間に切り替えると、打ったキーが消えてしまうので、切り替えない
				if (names[index] != componentTypeName_ && !anyKeys)
				{
					componentTypeName_ = names[index];
					properties_.clear();
					changed = true;
				}
			}
		}
		ImGui::EndCombo();
	}
	if (anyKeys && ImGui::IsItemHovered())
	{
		ImGui::SetTooltip("キーがある間は、コンポーネントを切り替えられません。キーを消してから切り替えてください");
	}

	JsonEditableBase* editable = nullptr;
	ResolveComponent(*object, editable);
	if (!editable)
	{
		return changed;
	}

	// コンポーネントの項目を並べて、動かしたいものにチェックを付ける。1本のトラックで、いくつでも動かせる
	ImGui::SeparatorText("動かす項目");
	const nlohmann::json fields = editable->Serialize();
	if (ImGui::SmallButton("すべて追加"))
	{
		for (auto it = fields.begin(); it != fields.end(); ++it)
		{
			if (AddProperty(it.key(), DetectValueType(it.value()))) { changed = true; }
		}
	}
	ImGui::SameLine();
	if (ImGui::SmallButton("キーの無い項目を外す"))
	{
		std::vector<std::string> removable;
		for (const auto& property : properties_)
		{
			if (!property->HasKeys()) { removable.push_back(property->name); }
		}
		for (const std::string& name : removable) { RemoveProperty(name); changed = true; }
	}
	for (auto it = fields.begin(); it != fields.end(); ++it)
	{
		const ValueType type = DetectValueType(it.value());
		if (type == ValueType::None) { continue; }
		Property* property = FindProperty(it.key());
		bool checked = property != nullptr;
		const std::string label = it.key() + "  (" + ValueTypeToString(static_cast<int>(type)) + ")";
		if (ImGui::Checkbox(label.c_str(), &checked))
		{
			if (checked)
			{
				AddProperty(it.key(), type);
				changed = true;
			}
			else if (property && !property->HasKeys())
			{
				RemoveProperty(it.key());
				changed = true;
			}
		}
		if (property && property->HasKeys() && ImGui::IsItemHovered())
		{
			ImGui::SetTooltip("キーがあるので外せません。キーを消してから外してください");
		}
	}
	return changed;
}
#endif
} // namespace KCE
