#include "level/LightElement.h"

#include "base/Logger.h"
#include "manager/graphics/ShadowMapManager.h"
#include "manager/scene/LightManager.h"
#include "scene/SceneContext.h"
#ifdef USE_IMGUI
#include "editor/SelectionContext.h"
#include "externals/imgui/imgui.h"
#endif

namespace KCE
{
namespace
{
constexpr const char* kTypePoint = "point";
constexpr const char* kTypeSpot = "spot";

bool ReadFloats(const nlohmann::json& json, size_t count, float* out)
{
	if (!json.is_array() || json.size() != count) { return false; }
	for (size_t i = 0; i < count; ++i)
	{
		if (!json[i].is_number()) { return false; }
		out[i] = json[i].get<float>();
	}
	return true;
}

// 数字のときだけ読む。型が違う値を get すると例外で落ちるため
bool ReadFloat(const nlohmann::json& entry, const char* key, float& out)
{
	if (!entry.contains(key) || !entry[key].is_number()) { return false; }
	out = entry[key].get<float>();
	return true;
}

bool HasLight(const LightManager& manager, LightElement::Kind kind, const std::string& name)
{
	return kind == LightElement::Kind::Point ? manager.GetPointLights().contains(name) : manager.GetSpotLights().contains(name);
}

std::unique_ptr<ILevelElement> CreateFromJson(const nlohmann::json& entry, const SceneContext& context)
{
	if (!entry.is_object() || !entry.contains("name") || !entry["name"].is_string() || !context.lightManager)
	{
		return nullptr;
	}
	const std::string name = entry["name"].get<std::string>();
	const bool isSpot = entry.contains("type") && entry["type"].is_string() && entry["type"].get<std::string>() == kTypeSpot;
	const LightElement::Kind kind = isSpot ? LightElement::Kind::Spot : LightElement::Kind::Point;
	auto element = LightElement::Create(name, kind, context.lightManager, context.shadowMapManager);
	if (!element)
	{
		return nullptr;
	}

	// 無い項目は、LightManager が作った初期値のまま
	LightManager* manager = context.lightManager;
	Vector3 position{};
	Vector4 color{};
	float value = 0.0f;
	bool shadow = true;
	if (entry.contains("shadow") && entry["shadow"].is_boolean()) { shadow = entry["shadow"].get<bool>(); }
	if (kind == LightElement::Kind::Point)
	{
		if (entry.contains("position") && ReadFloats(entry["position"], 3, &position.x)) { manager->SetPointLightPosition(name, position); }
		if (entry.contains("color") && ReadFloats(entry["color"], 4, &color.x)) { manager->SetPointLightColor(name, color); }
		if (ReadFloat(entry, "intensity", value)) { manager->SetPointLightIntensity(name, value); }
		if (ReadFloat(entry, "range", value)) { manager->SetPointLightRadius(name, value); }
		if (ReadFloat(entry, "decay", value)) { manager->SetPointLightDecay(name, value); }
		manager->SetPointLightShadowEnabled(name, shadow);
	}
	else
	{
		Vector3 direction{};
		if (entry.contains("position") && ReadFloats(entry["position"], 3, &position.x)) { manager->SetSpotLightPosition(name, position); }
		if (entry.contains("direction") && ReadFloats(entry["direction"], 3, &direction.x)) { manager->SetSpotLightDirection(name, direction); }
		if (entry.contains("color") && ReadFloats(entry["color"], 4, &color.x)) { manager->SetSpotLightColor(name, color); }
		if (ReadFloat(entry, "intensity", value)) { manager->SetSpotLightIntensity(name, value); }
		if (ReadFloat(entry, "range", value)) { manager->SetSpotLightDistance(name, value); }
		if (ReadFloat(entry, "decay", value)) { manager->SetSpotLightDecay(name, value); }
		if (ReadFloat(entry, "cosAngle", value)) { manager->SetSpotLightCosAngle(name, value); }
		if (ReadFloat(entry, "cosFalloffStart", value)) { manager->SetSpotLightCosFalloffStart(name, value); }
		manager->SetSpotLightShadowEnabled(name, shadow);
	}
	return element;
}

std::unique_ptr<ILevelElement> CreateDefaultPoint(const std::string& name, const SceneContext& context)
{
	return LightElement::Create(name, LightElement::Kind::Point, context.lightManager, context.shadowMapManager);
}

std::unique_ptr<ILevelElement> CreateDefaultSpot(const std::string& name, const SceneContext& context)
{
	return LightElement::Create(name, LightElement::Kind::Spot, context.lightManager, context.shadowMapManager);
}
} // namespace

LightElement::LightElement(std::string name, Kind kind, LightManager* lightManager, ShadowMapManager* shadowMapManager)
	: ILevelElement(std::move(name)), kind_(kind), lightManager_(lightManager), shadowMapManager_(shadowMapManager)
{
	// 持ち主はこの要素。LightManager 側の一覧と「全部消す」から外れる
	if (lightManager_)
	{
		lightManager_->SetLevelManaged(GetName(), kind_ == Kind::Spot, true);
	}
}

LightElement::~LightElement()
{
	if (!lightManager_)
	{
		return;
	}
	// 影のマップは ShadowMapManager が GPU の完了を待ってから解放する（預かってくれる）
	if (kind_ == Kind::Point)
	{
		lightManager_->RemovePointLight(GetName());
		if (shadowMapManager_) { shadowMapManager_->RemovePointLightShadowMap(GetName()); }
	}
	else
	{
		lightManager_->RemoveSpotLight(GetName());
		if (shadowMapManager_) { shadowMapManager_->RemoveSpotLightShadowMap(GetName()); }
	}
}

LevelElementType LightElement::MakeType()
{
	LevelElementType type;
	type.key = "lights";
	type.displayName = "ポイントライト";
	type.defaultName = "PointLight";
	type.create = &CreateFromJson;
	type.createDefault = &CreateDefaultPoint;
	type.addVariants.push_back({ "スポットライト", "SpotLight", &CreateDefaultSpot });
	return type;
}

std::unique_ptr<LightElement> LightElement::Create(const std::string& name, Kind kind, LightManager* lightManager, ShadowMapManager* shadowMapManager)
{
	if (name.empty() || !lightManager || HasLight(*lightManager, kind, name))
	{
		return nullptr;
	}
	if (kind == Kind::Point)
	{
		lightManager->AddPointLight(name);
	}
	else
	{
		lightManager->AddSpotLight(name);
	}
	// 最大数に達していると追加されないので、できたかを確かめる
	if (!HasLight(*lightManager, kind, name))
	{
		Logger::Log("LightElement: ライトを作れませんでした: " + name + "\n", Logger::LogLevel::Warning);
		return nullptr;
	}
	return std::unique_ptr<LightElement>(new LightElement(name, kind, lightManager, shadowMapManager));
}

std::unique_ptr<LightElement> LightElement::Adopt(const std::string& name, Kind kind, LightManager* lightManager, ShadowMapManager* shadowMapManager)
{
	if (name.empty() || !lightManager || !HasLight(*lightManager, kind, name))
	{
		return nullptr;
	}
	return std::unique_ptr<LightElement>(new LightElement(name, kind, lightManager, shadowMapManager));
}

bool LightElement::OnRename(const std::string& newName)
{
	if (!lightManager_)
	{
		return false;
	}
	const std::string oldName = GetName();
	const bool renamed = kind_ == Kind::Point ? lightManager_->RenamePointLight(oldName, newName) : lightManager_->RenameSpotLight(oldName, newName);
	// 影のマップは名前で引くので、古い名前の分は外す（新しい名前では必要になったときに作られる）
	if (renamed && shadowMapManager_)
	{
		if (kind_ == Kind::Point) { shadowMapManager_->RemovePointLightShadowMap(oldName); }
		else { shadowMapManager_->RemoveSpotLightShadowMap(oldName); }
	}
	return renamed;
}

nlohmann::ordered_json LightElement::Serialize() const
{
	const std::string& name = GetName();
	nlohmann::ordered_json json;
	json["name"] = name;
	if (!lightManager_ || !HasLight(*lightManager_, kind_, name))
	{
		return json;
	}
	if (kind_ == Kind::Point)
	{
		const Vector3& p = lightManager_->GetPointLightPosition(name);
		const Vector4& c = lightManager_->GetPointLightColor(name);
		json["type"] = kTypePoint;
		json["position"] = { p.x, p.y, p.z };
		json["color"] = { c.x, c.y, c.z, c.w };
		json["intensity"] = lightManager_->GetPointLightIntensity(name);
		json["range"] = lightManager_->GetPointLightRadius(name);
		json["decay"] = lightManager_->GetPointLightDecay(name);
		json["shadow"] = lightManager_->IsPointLightShadowEnabled(name);
	}
	else
	{
		const Vector3& p = lightManager_->GetSpotLightPosition(name);
		const Vector3& d = lightManager_->GetSpotLightDirection(name);
		const Vector4& c = lightManager_->GetSpotLightColor(name);
		json["type"] = kTypeSpot;
		json["position"] = { p.x, p.y, p.z };
		json["direction"] = { d.x, d.y, d.z };
		json["color"] = { c.x, c.y, c.z, c.w };
		json["intensity"] = lightManager_->GetSpotLightIntensity(name);
		json["range"] = lightManager_->GetSpotLightDistance(name);
		json["decay"] = lightManager_->GetSpotLightDecay(name);
		json["cosAngle"] = lightManager_->GetSpotLightCosAngle(name);
		json["cosFalloffStart"] = lightManager_->GetSpotLightCosFalloffStart(name);
		json["shadow"] = lightManager_->IsSpotLightShadowEnabled(name);
	}
	return json;
}

#ifdef USE_IMGUI
void LightElement::DrawHierarchyRow()
{
	const SelectionLightType type = kind_ == Kind::Point ? SelectionLightType::Point : SelectionLightType::Spot;
	const SelectionItem& primary = SelectionContext::GetInstance()->GetPrimary();
	const bool isSelected = primary.kind == SelectionKind::Light && primary.lightType == type && primary.name == GetName();
	ImGui::PushID(this);
	const std::string label = GetName() + (kind_ == Kind::Point ? "  (ポイント)" : "  (スポット)");
	if (ImGui::Selectable(label.c_str(), isSelected))
	{
		SelectionItem item;
		item.kind = SelectionKind::Light;
		item.lightType = type;
		item.name = GetName();
		SelectionContext::GetInstance()->Select(item);
	}
	ImGui::PopID();
}
#endif
} // namespace KCE
