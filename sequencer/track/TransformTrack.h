#pragma once
#include "math/Quaternion.h"
#include "math/Vector3.h"
#include "math/Vector4.h"
#include "sequencer/core/Curve.h"
#include "sequencer/core/ITrack.h"

namespace KCE
{
/**
 * @brief GameObject の位置・回転・スケール・色をカーブで駆動するトラック
 *
 * @details 役（ロール）に割り当てた GameObject を動かす。
 *          「被弾リアクション」の Target のように、同じシーケンスを
 *          別のオブジェクトに対して使い回すための基本トラック。
 *
 *          回転はクォータニオンで補間し、GameObject へはオイラー角で渡す。
 *          GameObject のオイラー角規約（X→Y→Z）は Quaternion::FromEuler / ToEuler と
 *          一致することを検証済み。
 *
 *          色は GameObject 本体の描画物（SetColor が効くもの）にだけ効く。
 *          キーの無いチャンネルには触れないので、色のキーが無ければ今までどおり色は変えない。
 */
class TransformTrack : public ITrack
{
public:
	TransformTrack();

	TrackType GetType() const override { return TrackType::Transform; }
	const char* GetTypeName() const override { return "Transform"; }

	void Evaluate(float time, const BindingContext& ctx) override;
	float GetEndTime() const override { return const_cast<TransformTrack*>(this)->GetChannelsEndTime(); }

	void CaptureState(const BindingContext& ctx) override;
	void RestoreState(const BindingContext& ctx) override;

	nlohmann::json Serialize() const override;
	bool Deserialize(const nlohmann::json& json) override;

	size_t GetChannelCount() const override { return kChannelCount; }
	ICurveChannel* GetChannel(size_t index) override;
	bool RecordKey(float time, const BindingContext& ctx) override;
	void UpdateKeyDefaults(const BindingContext& ctx) override;

	/** @brief 位置のカーブ。シーンに軌跡を描くために読む */
	const Vector3Curve& GetPositionCurve() const { return positionCurve_; }

private:
	/** @brief チャンネル数（位置・回転・スケール・色） */
	static constexpr size_t kChannelCount = 4;

	Vector3Curve positionCurve_;
	QuaternionCurve rotationCurve_;
	Vector3Curve scaleCurve_;
	Vector4Curve colorCurve_;

	CurveChannel<Vector3> positionChannel_{ "Position", &positionCurve_ };
	CurveChannel<Quaternion> rotationChannel_{ "Rotation", &rotationCurve_ };
	CurveChannel<Vector3> scaleChannel_{ "Scale", &scaleCurve_, Vector3{ 1.0f, 1.0f, 1.0f } };
	CurveChannel<Vector4> colorChannel_{ "Color", &colorCurve_, Vector4{ 1.0f, 1.0f, 1.0f, 1.0f } };

	/** @brief 最後に書いた値を忘れる。次の Evaluate で、値が同じでも必ず書き直す */
	void ClearWriteCache();

	// --- 最後に書いた値 ---
	// Evaluate は、値が前回と変わったときだけ書く。キーの最後より後ろなど、値が動かない間は書かないので、
	// 同じ持ち主に付けた Bobbing などが、位置を足しても上書きされない
	bool hasWrittenPosition_ = false;
	Vector3 writtenPosition_{};
	bool hasWrittenRotation_ = false;
	Vector3 writtenRotation_{};
	bool hasWrittenScale_ = false;
	Vector3 writtenScale_{};
	bool hasWrittenColor_ = false;
	Vector4 writtenColor_{};

	// --- 状態の退避 ---
	bool hasCapturedState_ = false;
	Vector3 capturedPosition_{};
	Vector3 capturedRotation_{};
	Vector3 capturedScale_{ 1.0f, 1.0f, 1.0f };
	Vector4 capturedColor_{ 1.0f, 1.0f, 1.0f, 1.0f };
};
} // namespace KCE
