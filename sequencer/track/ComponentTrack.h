#pragma once

#include <memory>
#include <string>
#include <vector>

#include "math/Vector4.h"
#include "sequencer/core/Curve.h"
#include "sequencer/core/CurveChannel.h"
#include "sequencer/core/ITrack.h"

namespace KCE
{
class GameObject;
class JsonEditableBase;
namespace GameObjectComponent { class Component; }

/**
 * @brief GameObject の1つのコンポーネントの項目と有効状態を、カーブで駆動する。
 *
 * @details 1本のトラックで、そのコンポーネントの項目を何個でも動かせる（項目ごとにカーブを持つ）。
 *          数値（float・int）、Vector3、Vector4（色）、bool を動かせる。bool は 0.5 以上なら真。
 *          タイムラインでは、項目ごとに1行ずつ並び、最後に「Enabled」の行が付く。
 */
class ComponentTrack : public ITrack
{
public:
	ComponentTrack();

	TrackType GetType() const override { return TrackType::Component; }
	const char* GetTypeName() const override { return "Component"; }
	void Evaluate(float time, const BindingContext& ctx) override;
	float GetEndTime() const override { return const_cast<ComponentTrack*>(this)->GetChannelsEndTime(); }
	void CaptureState(const BindingContext& ctx) override;
	void RestoreState(const BindingContext& ctx) override;
	nlohmann::json Serialize() const override;
	bool Deserialize(const nlohmann::json& json) override;
	size_t GetChannelCount() const override;
	ICurveChannel* GetChannel(size_t index) override;
	bool RecordKey(float time, const BindingContext& ctx) override;

#ifdef USE_IMGUI
	/** @brief プレビュー対象があれば候補、なければ文字入力で設定を描く。 */
	bool DrawInspectorForObject(GameObject* object);
#endif

private:
	enum class ValueType
	{
		None,
		Float,
		Vector3,
		Vector4,
		Bool,
	};

	/** @brief 動かす項目1つ分（カーブとタイムラインの行）。名前は変えないので、行の名前の文字列は動かない */
	struct Property
	{
		explicit Property(std::string propertyName, ValueType propertyType);

		std::string name;
		ValueType type = ValueType::None;
		// 型に合うカーブだけを使う（Bool は Float と同じカーブ）
		FloatCurve floatCurve;
		Vector3Curve vector3Curve;
		Vector4Curve vector4Curve;
		std::unique_ptr<ICurveChannel> channel;

		// 再生前の値（保存しない）
		nlohmann::json capturedValue;
		// 最後に書いた値。同じ値を毎フレーム書かないために持つ（保存しない）
		bool hasLastWritten = false;
		nlohmann::json lastWritten;

		bool HasKeys() const { return channel && !channel->IsEmpty(); }
	};

	GameObjectComponent::Component* ResolveComponent(GameObject& object, JsonEditableBase*& outEditable) const;
	const GameObjectComponent::Component* ResolveComponent(const GameObject& object, const JsonEditableBase*& outEditable) const;
	/** @brief 値から、動かせる型を決める。動かせなければ None */
	static ValueType DetectValueType(const nlohmann::json& value);
	/** @brief 項目を足す。すでにあればそれを返す。型が決まらなければ nullptr */
	Property* AddProperty(const std::string& name, ValueType type);
	Property* FindProperty(const std::string& name);
	void RemoveProperty(const std::string& name);
	void ClearWriteCache();

	std::string componentTypeName_;
	std::vector<std::unique_ptr<Property>> properties_;
	FloatCurve enabledCurve_;
	CurveChannel<float> enabledChannel_{ "Enabled", &enabledCurve_ };

	bool hasCapturedState_ = false;
	bool capturedEnabled_ = true;
	bool hasLastWrittenEnabled_ = false;
	bool lastWrittenEnabled_ = true;
};
} // namespace KCE
