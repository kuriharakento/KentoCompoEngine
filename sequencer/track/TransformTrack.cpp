#include "sequencer/track/TransformTrack.h"

#include "gameobject/base/GameObject.h"
#include "sequencer/core/CurveSerialization.h"

namespace KCE
{
namespace
{
/** @brief 2つのベクトルが、完全に同じ値か。前回書いた値と同じなら、書き直さないために使う */
bool SameVector(const Vector3& a, const Vector3& b)
{
	return a.x == b.x && a.y == b.y && a.z == b.z;
}
} // namespace

TransformTrack::TransformTrack()
{
	SetName("Transform Track");
	SetBindingRole("Target");
}

ICurveChannel* TransformTrack::GetChannel(size_t index)
{
	switch (index)
	{
	case 0:  return &positionChannel_;
	case 1:  return &rotationChannel_;
	case 2:  return &scaleChannel_;
	case 3:  return &colorChannel_;
	default: return nullptr;
	}
}

void TransformTrack::Evaluate(float time, const BindingContext& ctx)
{
	GameObject* object = ctx.GetGameObject(GetBindingRole());
	if (!object)
	{
		return;
	}

	// キーを持たないチャンネルには触れない（位置だけ動かすトラックでスケールを壊さないため）
	// 原点が設定されていれば（カットシーンを現在地で再生する場合）、その位置と向きへ移す。
	// 値が前回と変わったときだけ書く。毎フレーム書くと、キーの最後より後ろでも、同じ持ち主に付けた
	// Bobbing などの動きを、毎フレーム上書きして消してしまう
	if (!positionCurve_.IsEmpty())
	{
		const Vector3 position = ctx.ApplyOriginToPoint(positionCurve_.Evaluate(time));
		if (!hasWrittenPosition_ || !SameVector(position, writtenPosition_))
		{
			object->SetPosition(position);
			writtenPosition_ = position;
			hasWrittenPosition_ = true;
		}
	}
	if (!rotationCurve_.IsEmpty())
	{
		const Vector3 rotation = ctx.ApplyOriginToRotation(rotationCurve_.Evaluate(time).Normalized()).ToEuler();
		if (!hasWrittenRotation_ || !SameVector(rotation, writtenRotation_))
		{
			object->SetRotation(rotation);
			writtenRotation_ = rotation;
			hasWrittenRotation_ = true;
		}
	}
	if (!scaleCurve_.IsEmpty())
	{
		const Vector3 scale = scaleCurve_.Evaluate(time);
		if (!hasWrittenScale_ || !SameVector(scale, writtenScale_))
		{
			object->SetScale(scale);
			writtenScale_ = scale;
			hasWrittenScale_ = true;
		}
	}
	if (!colorCurve_.IsEmpty())
	{
		const Vector4 color = colorCurve_.Evaluate(time);
		if (!hasWrittenColor_ || color.x != writtenColor_.x || color.y != writtenColor_.y || color.z != writtenColor_.z || color.w != writtenColor_.w)
		{
			object->SetColor(color);
			writtenColor_ = color;
			hasWrittenColor_ = true;
		}
	}
}

void TransformTrack::ClearWriteCache()
{
	hasWrittenPosition_ = false;
	hasWrittenRotation_ = false;
	hasWrittenScale_ = false;
	hasWrittenColor_ = false;
}

void TransformTrack::CaptureState(const BindingContext& ctx)
{
	ClearWriteCache();
	const GameObject* object = ctx.GetGameObject(GetBindingRole());
	if (!object)
	{
		hasCapturedState_ = false;
		return;
	}

	capturedPosition_ = object->GetPosition();
	capturedRotation_ = object->GetRotation();
	capturedScale_ = object->GetScale();
	capturedColor_ = object->GetColor();
	hasCapturedState_ = true;
}

void TransformTrack::RestoreState(const BindingContext& ctx)
{
	ClearWriteCache();
	if (!hasCapturedState_)
	{
		return;
	}

	GameObject* object = ctx.GetGameObject(GetBindingRole());
	if (!object)
	{
		return;
	}

	object->SetPosition(capturedPosition_);
	object->SetRotation(capturedRotation_);
	object->SetScale(capturedScale_);
	// 色のキーを持つときだけ戻す。描画物の無い物には SetColor は何もしない
	if (!colorCurve_.IsEmpty())
	{
		object->SetColor(capturedColor_);
	}
}

void TransformTrack::UpdateKeyDefaults(const BindingContext& ctx)
{
	const GameObject* object = ctx.GetGameObject(GetBindingRole());
	if (!object)
	{
		return;
	}
	if (positionCurve_.IsEmpty()) { positionChannel_.SetDefaultValue(object->GetPosition()); }
	if (rotationCurve_.IsEmpty()) { rotationChannel_.SetDefaultValue(Quaternion::FromEuler(object->GetRotation())); }
	if (scaleCurve_.IsEmpty()) { scaleChannel_.SetDefaultValue(object->GetScale()); }
	// 描画物を持たない物の色は、白のまま
	if (colorCurve_.IsEmpty() && object->GetRenderable3d()) { colorChannel_.SetDefaultValue(object->GetColor()); }
}

bool TransformTrack::RecordKey(float time, const BindingContext& ctx)
{
	const GameObject* object = ctx.GetGameObject(GetBindingRole());
	if (!object)
	{
		return false;
	}

	positionChannel_.SetKey(time, object->GetPosition());
	rotationChannel_.SetKey(time, Quaternion::FromEuler(object->GetRotation()));
	scaleChannel_.SetKey(time, object->GetScale());
	// 描画物を持たない物は色を持たない。白のキーを打って色を上書きしないよう、持つ物だけ打つ
	if (object->GetRenderable3d())
	{
		colorChannel_.SetKey(time, object->GetColor());
	}
	return true;
}

nlohmann::json TransformTrack::Serialize() const
{
	nlohmann::json json;
	SerializeCommon(json);
	json["position"] = SerializeCurve(positionCurve_);
	json["rotation"] = SerializeCurve(rotationCurve_);
	json["scale"] = SerializeCurve(scaleCurve_);
	json["color"] = SerializeCurve(colorCurve_);
	return json;
}

bool TransformTrack::Deserialize(const nlohmann::json& json)
{
	ClearWriteCache();
	if (!json.is_object())
	{
		return false;
	}

	DeserializeCommon(json);
	if (json.contains("position")) { DeserializeCurve(json["position"], positionCurve_); }
	if (json.contains("rotation")) { DeserializeCurve(json["rotation"], rotationCurve_); }
	if (json.contains("scale")) { DeserializeCurve(json["scale"], scaleCurve_); }
	if (json.contains("color")) { DeserializeCurve(json["color"], colorCurve_); }
	return true;
}
} // namespace KCE
