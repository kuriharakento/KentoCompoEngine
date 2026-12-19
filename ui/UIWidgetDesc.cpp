#include "ui/UIWidgetDesc.h"

#include <algorithm>
#include <functional>

namespace KCE
{
namespace
{
constexpr const char* kRootName = "root";
constexpr int kFormatVersion = 1;
// 木を再帰でたどる深さの上限（壊れた JSON で止まらなくなるのを防ぐ）
constexpr int kMaxDepth = 64;

constexpr const char* kKindKeys[] = { "group", "image", "button", "label", "gauge" };
constexpr const char* kAlignKeys[] = { "left", "center", "right" };
constexpr const char* kMotionKindKeys[] = { "fade", "slide", "pop", "shake" };
constexpr const char* kMotionEaseKeys[] = { "linear", "sineIn", "sineOut", "sineInOut", "quadIn", "quadOut", "quadInOut", "cubicIn", "cubicOut", "cubicInOut", "quartIn", "quartOut", "quartInOut", "quintIn", "quintOut", "quintInOut", "expoIn", "expoOut", "expoInOut", "circIn", "circOut", "circInOut", "backIn", "backOut", "backInOut", "elasticIn", "elasticOut", "elasticInOut", "bounceIn", "bounceOut", "bounceInOut", "cubicBezier" };
static_assert(sizeof(kMotionEaseKeys) / sizeof(kMotionEaseKeys[0]) == kUIMotionEaseCount, "UIMotionEase と文字列の数が合わない");

nlohmann::ordered_json Vec2(const Vector2& v) { return { v.x, v.y }; }
nlohmann::ordered_json Vec4(const Vector4& v) { return { v.x, v.y, v.z, v.w }; }

bool ReadVec2(const nlohmann::json& json, const char* key, Vector2& out)
{
	if (!json.contains(key) || !json[key].is_array() || json[key].size() != 2) { return false; }
	for (size_t i = 0; i < 2; ++i) { if (!json[key][i].is_number()) { return false; } }
	out = { json[key][0].get<float>(), json[key][1].get<float>() };
	return true;
}

bool ReadVec4(const nlohmann::json& json, const char* key, Vector4& out)
{
	if (!json.contains(key) || !json[key].is_array() || json[key].size() != 4) { return false; }
	for (size_t i = 0; i < 4; ++i) { if (!json[key][i].is_number()) { return false; } }
	out = { json[key][0].get<float>(), json[key][1].get<float>(), json[key][2].get<float>(), json[key][3].get<float>() };
	return true;
}

bool IsZero(const Vector4& v) { return v.x == 0.0f && v.y == 0.0f && v.z == 0.0f && v.w == 0.0f; }

std::unique_ptr<UIWidgetDesc> FromJsonDepth(const nlohmann::json& json, int depth)
{
	if (depth > kMaxDepth || !json.is_object() || !json.contains("kind") || !json["kind"].is_string())
	{
		return nullptr;
	}
	auto widget = std::make_unique<UIWidgetDesc>();
	if (!UIWidgetKindFromKey(json["kind"].get<std::string>(), widget->kind))
	{
		return nullptr;
	}
	if (json.contains("name") && json["name"].is_string()) { widget->name = json["name"].get<std::string>(); }
	if (json.contains("rect") && json["rect"].is_object())
	{
		const nlohmann::json& r = json["rect"];
		ReadVec2(r, "anchorMin", widget->rect.anchorMin);
		ReadVec2(r, "anchorMax", widget->rect.anchorMax);
		ReadVec2(r, "offsetMin", widget->rect.offsetMin);
		ReadVec2(r, "offsetMax", widget->rect.offsetMax);
	}
	if (json.contains("visible") && json["visible"].is_boolean()) { widget->visible = json["visible"].get<bool>(); }
	if (json.contains("enabled") && json["enabled"].is_boolean()) { widget->enabled = json["enabled"].get<bool>(); }
	if (json.contains("texture") && json["texture"].is_string()) { widget->texture = json["texture"].get<std::string>(); }
	ReadVec4(json, "border", widget->border);
	if (json.contains("fillCenter") && json["fillCenter"].is_boolean()) { widget->fillCenter = json["fillCenter"].get<bool>(); }
	ReadVec4(json, "color", widget->color);
	if (json.contains("text") && json["text"].is_string()) { widget->text = json["text"].get<std::string>(); }
	if (json.contains("fontSize") && json["fontSize"].is_number()) { widget->fontSize = json["fontSize"].get<float>(); }
	ReadVec4(json, "textColor", widget->textColor);
	if (json.contains("align") && json["align"].is_string())
	{
		const std::string align = json["align"].get<std::string>();
		for (size_t i = 0; i < 3; ++i)
		{
			if (align == kAlignKeys[i]) { widget->align = static_cast<UIWidgetAlign>(i); }
		}
	}
	if (json.contains("fillTexture") && json["fillTexture"].is_string()) { widget->fillTexture = json["fillTexture"].get<std::string>(); }
	ReadVec4(json, "fillBorder", widget->fillBorder);
	ReadVec4(json, "fillColor", widget->fillColor);
	if (json.contains("ratio") && json["ratio"].is_number()) { widget->ratio = json["ratio"].get<float>(); }
	if (json.contains("padding") && json["padding"].is_number()) { widget->padding = json["padding"].get<float>(); }
	if (json.contains("motions") && json["motions"].is_array())
	{
		for (const auto& motionJson : json["motions"])
		{
			UIMotionDesc motion;
			if (UIMotionFromJson(motionJson, motion)) { widget->motions.push_back(std::move(motion)); }
		}
	}
	if (json.contains("children") && json["children"].is_array())
	{
		for (const auto& childJson : json["children"])
		{
			if (auto child = FromJsonDepth(childJson, depth + 1)) { widget->children.push_back(std::move(child)); }
		}
	}
	return widget;
}

UIWidgetDesc* FindIn(UIWidgetDesc& widget, const std::string& name)
{
	if (widget.name == name) { return &widget; }
	for (auto& child : widget.children)
	{
		if (UIWidgetDesc* found = FindIn(*child, name)) { return found; }
	}
	return nullptr;
}

UIWidgetDesc* FindParentIn(UIWidgetDesc& widget, const std::string& name)
{
	for (auto& child : widget.children)
	{
		if (child->name == name) { return &widget; }
		if (UIWidgetDesc* found = FindParentIn(*child, name)) { return found; }
	}
	return nullptr;
}

// 名前が空・重複の部品に、名前を付ける（読み込み時の後始末）
void FixNames(UIWidgetDesc& widget, const UIWidgetTree& tree, std::vector<std::string>& used)
{
	(void)tree;
	if (widget.name.empty() || std::find(used.begin(), used.end(), widget.name) != used.end())
	{
		const std::string base = widget.name.empty() ? std::string(UIWidgetKindKey(widget.kind)) : widget.name;
		std::string candidate = base;
		for (int i = 2; std::find(used.begin(), used.end(), candidate) != used.end(); ++i)
		{
			candidate = base + "_" + std::to_string(i);
		}
		widget.name = candidate;
	}
	used.push_back(widget.name);
	for (auto& child : widget.children) { FixNames(*child, tree, used); }
}

bool Contains(const UIWidgetDesc& widget, const UIWidgetDesc* target)
{
	if (&widget == target) { return true; }
	for (const auto& child : widget.children)
	{
		if (Contains(*child, target)) { return true; }
	}
	return false;
}
} // namespace

const char* UIWidgetKindKey(UIWidgetKind kind)
{
	return kKindKeys[static_cast<size_t>(kind)];
}

bool UIWidgetKindFromKey(const std::string& key, UIWidgetKind& kind)
{
	for (size_t i = 0; i < sizeof(kKindKeys) / sizeof(kKindKeys[0]); ++i)
	{
		if (key == kKindKeys[i])
		{
			kind = static_cast<UIWidgetKind>(i);
			return true;
		}
	}
	return false;
}

const char* UIMotionKindKey(UIMotionKind kind)
{
	return kMotionKindKeys[static_cast<size_t>(kind)];
}

bool UIMotionKindFromKey(const std::string& key, UIMotionKind& kind)
{
	for (size_t i = 0; i < sizeof(kMotionKindKeys) / sizeof(kMotionKindKeys[0]); ++i)
	{
		if (key == kMotionKindKeys[i])
		{
			kind = static_cast<UIMotionKind>(i);
			return true;
		}
	}
	return false;
}

const char* UIMotionEaseKey(UIMotionEase ease)
{
	return kMotionEaseKeys[static_cast<size_t>(ease)];
}

bool UIMotionEaseFromKey(const std::string& key, UIMotionEase& ease)
{
	for (size_t i = 0; i < sizeof(kMotionEaseKeys) / sizeof(kMotionEaseKeys[0]); ++i)
	{
		if (key == kMotionEaseKeys[i])
		{
			ease = static_cast<UIMotionEase>(i);
			return true;
		}
	}
	return false;
}

nlohmann::ordered_json UIMotionToJson(const UIMotionDesc& motion)
{
	nlohmann::ordered_json json;
	json["name"] = motion.name;
	json["kind"] = UIMotionKindKey(motion.kind);
	json["duration"] = motion.duration;
	if (motion.delay != 0.0f) { json["delay"] = motion.delay; }
	json["ease"] = UIMotionEaseKey(motion.ease);
	if (motion.ease == UIMotionEase::CubicBezier) { json["bezier"] = Vec4(motion.bezier); }
	switch (motion.kind)
	{
	case UIMotionKind::Fade:
		json["fromAlpha"] = motion.fromAlpha;
		json["toAlpha"] = motion.toAlpha;
		break;
	case UIMotionKind::Slide:
		json["fromOffset"] = Vec2(motion.fromOffset);
		json["toOffset"] = Vec2(motion.toOffset);
		break;
	case UIMotionKind::Pop:
		json["popScale"] = motion.popScale;
		break;
	case UIMotionKind::Shake:
		json["shakeAmplitude"] = motion.shakeAmplitude;
		break;
	}
	return json;
}

bool UIMotionFromJson(const nlohmann::json& json, UIMotionDesc& motion)
{
	UIMotionDesc result;
	if (!json.is_object() || !json.contains("kind") || !json["kind"].is_string()
		|| !UIMotionKindFromKey(json["kind"].get<std::string>(), result.kind))
	{
		return false;
	}
	if (json.contains("name") && json["name"].is_string()) { result.name = json["name"].get<std::string>(); }
	if (json.contains("duration") && json["duration"].is_number()) { result.duration = json["duration"].get<float>(); }
	if (json.contains("delay") && json["delay"].is_number()) { result.delay = json["delay"].get<float>(); }
	if (json.contains("ease") && json["ease"].is_string()) { UIMotionEaseFromKey(json["ease"].get<std::string>(), result.ease); }
	if (json.contains("fromAlpha") && json["fromAlpha"].is_number()) { result.fromAlpha = json["fromAlpha"].get<float>(); }
	if (json.contains("toAlpha") && json["toAlpha"].is_number()) { result.toAlpha = json["toAlpha"].get<float>(); }
	ReadVec4(json, "bezier", result.bezier);
	ReadVec2(json, "fromOffset", result.fromOffset);
	ReadVec2(json, "toOffset", result.toOffset);
	if (json.contains("popScale") && json["popScale"].is_number()) { result.popScale = json["popScale"].get<float>(); }
	if (json.contains("shakeAmplitude") && json["shakeAmplitude"].is_number()) { result.shakeAmplitude = json["shakeAmplitude"].get<float>(); }
	motion = std::move(result);
	return true;
}

nlohmann::ordered_json UIWidgetToJson(const UIWidgetDesc& widget)
{
	nlohmann::ordered_json json;
	json["kind"] = UIWidgetKindKey(widget.kind);
	json["name"] = widget.name;
	nlohmann::ordered_json rect;
	rect["anchorMin"] = Vec2(widget.rect.anchorMin);
	rect["anchorMax"] = Vec2(widget.rect.anchorMax);
	rect["offsetMin"] = Vec2(widget.rect.offsetMin);
	rect["offsetMax"] = Vec2(widget.rect.offsetMax);
	json["rect"] = rect;
	if (!widget.visible) { json["visible"] = false; }
	if (!widget.enabled) { json["enabled"] = false; }

	const bool hasImage = widget.kind == UIWidgetKind::Image || widget.kind == UIWidgetKind::Button || widget.kind == UIWidgetKind::Gauge;
	if (hasImage)
	{
		json["texture"] = widget.texture;
		if (!IsZero(widget.border))
		{
			json["border"] = Vec4(widget.border);
			json["fillCenter"] = widget.fillCenter;
		}
		json["color"] = Vec4(widget.color);
	}
	if (widget.kind == UIWidgetKind::Button || widget.kind == UIWidgetKind::Label)
	{
		json["text"] = widget.text;
		json["fontSize"] = widget.fontSize;
		json["textColor"] = Vec4(widget.textColor);
		json["align"] = kAlignKeys[static_cast<size_t>(widget.align)];
	}
	if (widget.kind == UIWidgetKind::Gauge)
	{
		json["fillTexture"] = widget.fillTexture;
		if (!IsZero(widget.fillBorder)) { json["fillBorder"] = Vec4(widget.fillBorder); }
		json["fillColor"] = Vec4(widget.fillColor);
		json["ratio"] = widget.ratio;
		json["padding"] = widget.padding;
	}
	if (!widget.motions.empty())
	{
		nlohmann::ordered_json motions = nlohmann::ordered_json::array();
		for (const UIMotionDesc& motion : widget.motions) { motions.push_back(UIMotionToJson(motion)); }
		json["motions"] = motions;
	}
	if (!widget.children.empty())
	{
		nlohmann::ordered_json children = nlohmann::ordered_json::array();
		for (const auto& child : widget.children) { children.push_back(UIWidgetToJson(*child)); }
		json["children"] = children;
	}
	return json;
}

std::unique_ptr<UIWidgetDesc> UIWidgetFromJson(const nlohmann::json& json)
{
	return FromJsonDepth(json, 0);
}

UIWidgetTree::UIWidgetTree()
	: root_(std::make_unique<UIWidgetDesc>())
{
	root_->name = kRootName;
}

UIWidgetDesc* UIWidgetTree::Find(const std::string& name)
{
	return FindIn(*root_, name);
}

const UIWidgetDesc* UIWidgetTree::Find(const std::string& name) const
{
	return FindIn(*root_, name);
}

UIWidgetDesc* UIWidgetTree::FindParent(const std::string& name)
{
	return FindParentIn(*root_, name);
}

std::string UIWidgetTree::MakeUniqueName(const std::string& baseName) const
{
	const std::string base = baseName.empty() ? "widget" : baseName;
	std::string candidate = base;
	for (int i = 2; Find(candidate); ++i)
	{
		candidate = base + "_" + std::to_string(i);
	}
	return candidate;
}

UIWidgetDesc* UIWidgetTree::Add(const std::string& parentName, std::unique_ptr<UIWidgetDesc> widget)
{
	UIWidgetDesc* parent = Find(parentName);
	if (!parent || !widget)
	{
		return nullptr;
	}
	widget->name = MakeUniqueName(widget->name.empty() ? std::string(UIWidgetKindKey(widget->kind)) : widget->name);
	parent->children.push_back(std::move(widget));
	return parent->children.back().get();
}

bool UIWidgetTree::Remove(const std::string& name)
{
	UIWidgetDesc* parent = FindParent(name);
	if (!parent)
	{
		return false;
	}
	auto& siblings = parent->children;
	siblings.erase(std::remove_if(siblings.begin(), siblings.end(), [&name](const std::unique_ptr<UIWidgetDesc>& child) { return child->name == name; }), siblings.end());
	return true;
}

bool UIWidgetTree::Reparent(const std::string& name, const std::string& newParentName)
{
	UIWidgetDesc* parent = FindParent(name);
	UIWidgetDesc* widget = Find(name);
	UIWidgetDesc* newParent = Find(newParentName);
	// 自分の子孫の下へは移せない（木が切れて循環する）
	if (!parent || !widget || !newParent || Contains(*widget, newParent))
	{
		return false;
	}
	auto& siblings = parent->children;
	const auto it = std::find_if(siblings.begin(), siblings.end(), [widget](const std::unique_ptr<UIWidgetDesc>& child) { return child.get() == widget; });
	std::unique_ptr<UIWidgetDesc> owned = std::move(*it);
	siblings.erase(it);
	newParent->children.push_back(std::move(owned));
	return true;
}

bool UIWidgetTree::MoveInSiblings(const std::string& name, int delta)
{
	UIWidgetDesc* parent = FindParent(name);
	if (!parent)
	{
		return false;
	}
	auto& siblings = parent->children;
	const auto it = std::find_if(siblings.begin(), siblings.end(), [&name](const std::unique_ptr<UIWidgetDesc>& child) { return child->name == name; });
	const int index = static_cast<int>(it - siblings.begin());
	const int target = index + delta;
	if (target < 0 || target >= static_cast<int>(siblings.size()) || delta == 0)
	{
		return false;
	}
	std::swap(siblings[index], siblings[target]);
	return true;
}

bool UIWidgetTree::Rename(const std::string& oldName, const std::string& newName)
{
	if (newName.empty() || oldName == kRootName || Find(newName))
	{
		return false;
	}
	UIWidgetDesc* widget = Find(oldName);
	if (!widget)
	{
		return false;
	}
	widget->name = newName;
	return true;
}

nlohmann::ordered_json UIWidgetTree::ToJson() const
{
	nlohmann::ordered_json json;
	json["version"] = kFormatVersion;
	json["root"] = UIWidgetToJson(*root_);
	return json;
}

bool UIWidgetTree::FromJson(const nlohmann::json& json)
{
	if (!json.is_object() || !json.contains("root"))
	{
		return false;
	}
	std::unique_ptr<UIWidgetDesc> root = UIWidgetFromJson(json["root"]);
	if (!root)
	{
		return false;
	}
	root->name = kRootName;
	root->kind = UIWidgetKind::Group;
	root_ = std::move(root);
	std::vector<std::string> used;
	FixNames(*root_, *this, used);
	return true;
}
} // namespace KCE
