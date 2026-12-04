#include "EditorOrbitCamera.h"

#include <algorithm>
#include <cmath>

#ifdef USE_IMGUI
#include "externals/imgui/imgui.h"
#endif

namespace KCE
{
namespace
{
// 開いたときの角度。少し上から見下ろす
constexpr float kDefaultPitch = 0.35f;
constexpr float kDefaultYaw = 0.0f;
// 真上・真下まで回すと左右の向きが決まらなくなるので、手前で止める
constexpr float kPitchLimit = 1.55f;
// 寄りすぎ・引きすぎで操作できなくならないように
constexpr float kMinDistance = 0.05f;
constexpr float kMaxDistance = 5000.0f;
}

void EditorOrbitCamera::Initialize(Camera* camera)
{
	camera_ = camera;
	Reset();
}

void EditorOrbitCamera::HandleInput([[maybe_unused]] bool hovered)
{
#ifdef USE_IMGUI
	const ImGuiIO& io = ImGui::GetIO();

	// 掴み始めは画像の上だけ。掴んだ後は外に出ても離すまで続ける
	if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) orbiting_ = true;
	if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Middle)) panning_ = true;
	if (!ImGui::IsMouseDown(ImGuiMouseButton_Right)) orbiting_ = false;
	if (!ImGui::IsMouseDown(ImGuiMouseButton_Middle)) panning_ = false;

	if (orbiting_)
	{
		yaw_ += io.MouseDelta.x * orbitSensitivity;
		pitch_ += io.MouseDelta.y * orbitSensitivity;
		pitch_ = std::clamp(pitch_, -kPitchLimit, kPitchLimit);
	}

	if (panning_)
	{
		// 画面の右・上の向きに沿って注視点を動かす。掴んだ所が手に付いてくるよう、右へ引いたら注視点は左へ
		const float sp = std::sin(pitch_), cp = std::cos(pitch_);
		const float sy = std::sin(yaw_), cy = std::cos(yaw_);
		const Vector3 right = { cy, 0.0f, -sy };
		const Vector3 up = { sy * sp, cp, cy * sp };
		const float scale = panSensitivity * distance_;
		target_ = target_ - right * (io.MouseDelta.x * scale) + up * (io.MouseDelta.y * scale);
	}

	if (hovered && io.MouseWheel != 0.0f)
	{
		// 掛け算で寄せると、近くでも遠くでも同じ手応えになる
		distance_ *= std::pow(1.0f - zoomStep, io.MouseWheel);
		distance_ = std::clamp(distance_, kMinDistance, kMaxDistance);
	}

	if (hovered && ImGui::IsKeyPressed(ImGuiKey_F, false))
	{
		Reset();
	}
#endif
}

void EditorOrbitCamera::Update()
{
	if (!camera_) return;

	// 回転 (pitch, yaw) のカメラが向く前方。pitch が正だと下を向く
	const float sp = std::sin(pitch_), cp = std::cos(pitch_);
	const float sy = std::sin(yaw_), cy = std::cos(yaw_);
	const Vector3 forward = { sy * cp, -sp, cy * cp };

	camera_->SetTranslate(target_ - forward * distance_);
	camera_->SetRotate({ pitch_, yaw_, 0.0f });
}

void EditorOrbitCamera::SetHome(const Vector3& target, float distance)
{
	homeTarget_ = target;
	homeDistance_ = std::clamp(distance, kMinDistance, kMaxDistance);
	target_ = homeTarget_;
	distance_ = homeDistance_;
}

void EditorOrbitCamera::Reset()
{
	target_ = homeTarget_;
	distance_ = homeDistance_;
	pitch_ = kDefaultPitch;
	yaw_ = kDefaultYaw;
	orbiting_ = false;
	panning_ = false;
}
} // namespace KCE
