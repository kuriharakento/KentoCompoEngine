#pragma once
#include <string>

#include "math/Vector3.h"
#include "math/Vector4.h"
#include "sequencer/core/Curve.h"
#include "sequencer/core/ITrack.h"
#include "ui/UIElement.h"

namespace KCE
{
/**
 * @brief UI 部品（名前で探す）を動かすトラック
 *
 * @details 対象は BindingContext の UI 根（SetUIRoot）の下から、部品の名前で探す（役は使わない）。
 *          部品のレイアウト（アンカーとオフセット）は書き換えず、UIAnimation（上乗せ値）を書く。
 *          - Position: 位置のずれ（x, y。ピクセル。z は使わない）
 *          - Scale: 中心を基準にした拡大率（x, y。z は使わない）
 *          - Rotation: 回転（ラジアン。画像だけに効く）
 *          - Color: 色の乗算（アルファで出入りさせる）。子にも効く
 */
class UITrack : public ITrack
{
public:
	UITrack();

	TrackType GetType() const override { return TrackType::UI; }
	const char* GetTypeName() const override { return "UI"; }

	void Evaluate(float time, const BindingContext& ctx) override;
	float GetEndTime() const override { return const_cast<UITrack*>(this)->GetChannelsEndTime(); }

	void CaptureState(const BindingContext& ctx) override;
	void RestoreState(const BindingContext& ctx) override;

	nlohmann::json Serialize() const override;
	bool Deserialize(const nlohmann::json& json) override;

	size_t GetChannelCount() const override { return 4; }
	ICurveChannel* GetChannel(size_t index) override;
	bool RecordKey(float time, const BindingContext& ctx) override;
	void UpdateKeyDefaults(const BindingContext& ctx) override;

	const std::string& GetTargetName() const { return targetName_; }
	void SetTargetName(const std::string& name) { targetName_ = name; }

#ifdef USE_IMGUI
	bool DrawInspector() override;
	bool DrawInspector(const BindingContext& ctx) override;
#endif

private:
	/** @return 見つからなければ nullptr（所有しない。UI 根の持ち主が持つ） */
	UIElement* ResolveElement(const BindingContext& ctx) const;

	std::string targetName_;

	Vector3Curve positionCurve_;
	Vector3Curve scaleCurve_;
	FloatCurve rotationCurve_;
	Vector4Curve colorCurve_;
	CurveChannel<Vector3> positionChannel_{ "Position", &positionCurve_ };
	CurveChannel<Vector3> scaleChannel_{ "Scale", &scaleCurve_, Vector3{ 1.0f, 1.0f, 1.0f } };
	CurveChannel<float> rotationChannel_{ "Rotation", &rotationCurve_ };
	CurveChannel<Vector4> colorChannel_{ "Color", &colorCurve_, Vector4{ 1.0f, 1.0f, 1.0f, 1.0f } };

	// --- 状態の退避 ---
	bool hasCapturedState_ = false;
	UIAnimation capturedAnimation_;
};
} // namespace KCE
