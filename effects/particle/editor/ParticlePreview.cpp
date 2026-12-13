#include "ParticlePreview.h"

#include <algorithm>
#include <cmath>

#include "base/Camera.h"
#include "base/RenderTexture.h"
#include "effects/particle/ParticleManager.h"
#include "graphics/2d/Sprite.h"
#include "graphics/view/ISubViewProvider.h"
#include "graphics/view/RenderView.h"
#include "manager/editor/DebugUIManager.h"
#include "manager/graphics/LineManager.h"
#include "manager/scene/CameraManager.h"
#include "time/TimeManager.h"

#ifdef USE_IMGUI
#include "externals/imgui/imgui.h"
#endif

namespace KCE
{
namespace
{
constexpr const char* kWindowTitle = "パーティクルプレビュー###Particle Preview";
constexpr const char* kCameraName = "ParticlePreview";
// ビューの大きさ。ドラッグ中の細かい変化で作り直さないよう、この刻みに丸める
constexpr uint32_t kSizeStep = 16;
constexpr uint32_t kMinSize = 64;
constexpr uint32_t kMaxSize = 4096;
constexpr uint32_t kInitialWidth = 640;
constexpr uint32_t kInitialHeight = 360;
// 窓の大きさがこのフレーム数変わらなかったら、その大きさでビューを作り直す
constexpr int kStableFramesToResize = 20;
// 最初に見る位置。原点のエフェクトを少し離れて見る
constexpr float kDefaultDistance = 12.0f;

[[maybe_unused]] uint32_t RoundToStep(float value)
{
	const float clamped = (std::clamp)(value, static_cast<float>(kMinSize), static_cast<float>(kMaxSize));
	return static_cast<uint32_t>(std::lround(clamped / kSizeStep)) * kSizeStep;
}
}

ParticlePreview::ParticlePreview() = default;

ParticlePreview::~ParticlePreview()
{
	Finalize();
}

void ParticlePreview::Initialize(DirectXCommon* dxCommon, SrvManager* srvManager, ISubViewProvider* provider)
{
	provider_ = provider;

	particles_ = std::make_unique<ParticleManager>();
	particles_->Initialize(dxCommon, srvManager);

	// Initialize は呼ばない（呼ぶと Hierarchy や Inspector にプレビューのカメラが出てしまう）
	cameraManager_ = std::make_unique<CameraManager>();
	cameraManager_->AddCamera(kCameraName);
	cameraManager_->SetActiveCamera(kCameraName);
	camera_ = cameraManager_->GetCamera(kCameraName);

	orbit_.Initialize(camera_);
	orbit_.SetHome({ 0.0f, 0.0f, 0.0f }, kDefaultDistance);
	orbit_.Update();

	lines_ = std::make_unique<LineManager>();
	lines_->Initialize(dxCommon, cameraManager_.get());

#ifdef USE_IMGUI
	// 最初は閉じておく。エディタを開いたときに一緒に開く
	DebugUIManager::GetInstance()->RegisterWindow(this, kWindowTitle, [this]() { this->DrawImGui(); }, EditorDock::Floating, false);
#endif
}

void ParticlePreview::Finalize()
{
#ifdef USE_IMGUI
	if (DebugUIManager::HasInstance())
	{
		DebugUIManager::GetInstance()->Unregister(this);
	}
#endif
	ReleaseView();
	if (particles_)
	{
		particles_->Finalize();
		particles_.reset();
	}
	if (lines_)
	{
		lines_->Finalize();
		lines_.reset();
	}
	cameraManager_.reset();
	camera_ = nullptr;
	provider_ = nullptr;
}

void ParticlePreview::Update()
{
	if (!particles_)
	{
		return;
	}

	// 窓が見えていなかったフレームの次は描かない（見えている間は DrawImGui が毎フレーム有効にする）
	if (view_ && !visible_)
	{
		view_->SetEnabled(false);
	}
	visible_ = false;

	orbit_.Update();
	cameraManager_->Update();

	// ラインは描いたときに空になるが、窓が閉じていて描かれなかった分も溜めないよう、ここで毎回空にする
	lines_->Clear();
	// 2D では 3D のグリッドは目安にならないので出さない
	if (showGrid_ && !screenMode_)
	{
		lines_->DrawGrid(20.0f, 1.0f, { 0.35f, 0.35f, 0.38f, 1.0f });
	}

	// ゲームの一時停止・スローとは別に、エディタの時計で進める
	TimeManager& time = TimeManager::GetInstance();
	particles_->Update(cameraManager_.get(), time.GetRealDeltaTime(time.EditorClock()));
}

void ParticlePreview::SetVisible(bool visible)
{
	DebugUIManager::GetInstance()->SetWindowVisible(kWindowTitle, visible);

	// 閉じるときはビューの描画も止める。エディタが閉じている間は Update が呼ばれず、
	// 止めないと最後の絵を毎フレーム描き続けてしまう
	if (!visible && view_)
	{
		view_->SetEnabled(false);
	}
}

void ParticlePreview::SetBackgroundColor(float r, float g, float b)
{
	backgroundColor_[0] = r;
	backgroundColor_[1] = g;
	backgroundColor_[2] = b;
	if (view_)
	{
		view_->SetBackgroundColor(r, g, b);
	}
}

void ParticlePreview::DrawImGui()
{
#ifdef USE_IMGUI
	if (!provider_ || !camera_)
	{
		ImGui::TextDisabled("プレビューを作れません（サブビューの作成元がありません）");
		return;
	}

	// 背景色と操作の説明
	if (ImGui::ColorEdit3("背景", backgroundColor_, ImGuiColorEditFlags_NoInputs))
	{
		SetBackgroundColor(backgroundColor_[0], backgroundColor_[1], backgroundColor_[2]);
	}
	ImGui::SameLine();
	ImGui::Checkbox("グリッド", &showGrid_);
	ImGui::SameLine();
	ImGui::TextDisabled(screenMode_ ? "左ドラッグ: エフェクトを動かす（枠はゲームの画面 1920x1080）" : "右ドラッグ: 回る / 中ドラッグ: 移動 / ホイール: 寄る / F: 戻す");

	ImVec2 imageSize = ImGui::GetContentRegionAvail();
	imageSize.x = (std::max)(imageSize.x, 1.0f);
	imageSize.y = (std::max)(imageSize.y, 1.0f);

	// --- 解像度：窓の大きさが落ち着いてからビューを作り直す ---
	const uint32_t wantedWidth = RoundToStep(imageSize.x);
	const uint32_t wantedHeight = RoundToStep(imageSize.y);
	if (!view_)
	{
		RecreateView(kInitialWidth, kInitialHeight);
		wantedWidth_ = wantedWidth;
		wantedHeight_ = wantedHeight;
		stableFrames_ = 0;
	}
	else if (wantedWidth != wantedWidth_ || wantedHeight != wantedHeight_)
	{
		wantedWidth_ = wantedWidth;
		wantedHeight_ = wantedHeight;
		stableFrames_ = 0;
	}
	else if (stableFrames_ < kStableFramesToResize)
	{
		++stableFrames_;
	}
	else if (wantedWidth != viewWidth_ || wantedHeight != viewHeight_)
	{
		RecreateView(wantedWidth, wantedHeight);
	}
	if (!view_ || !view_->GetSceneColor())
	{
		return;
	}

	// 絵は窓いっぱいに出すので、カメラの縦横比は窓に合わせる（ビューの解像度が追いつくまでは少し粗いだけ）
	camera_->SetAspectRatio(imageSize.x / imageSize.y);
	view_->SetEnabled(true);
	visible_ = true;

	ImGui::Image(static_cast<ImTextureID>(view_->GetDisplayTexture()->GetGPUHandle().ptr), imageSize);
	if (!screenMode_)
	{
		orbit_.HandleInput(ImGui::IsItemHovered());
	}
	else
	{
		// 描く側と同じ範囲（ビューの大きさから求めた割合）に枠と中心を出す
		const Vector4 rect = ParticleManager::ComputeScreenRect(static_cast<float>(viewWidth_), static_cast<float>(viewHeight_));
		const ImVec2 origin = ImGui::GetItemRectMin();
		const ImVec2 frameMin(origin.x + rect.x * imageSize.x, origin.y + rect.y * imageSize.y);
		const ImVec2 size(rect.z * imageSize.x, rect.w * imageSize.y);
		const ImVec2 center(frameMin.x + size.x * 0.5f, frameMin.y + size.y * 0.5f);
		constexpr ImU32 kFrameColor = IM_COL32(255, 255, 255, 90);
		constexpr float kCenterMarkSize = 8.0f;
		ImDrawList* drawList = ImGui::GetWindowDrawList();
		drawList->AddRect(frameMin, ImVec2(frameMin.x + size.x, frameMin.y + size.y), kFrameColor);
		drawList->AddLine(ImVec2(center.x - kCenterMarkSize, center.y), ImVec2(center.x + kCenterMarkSize, center.y), kFrameColor);
		drawList->AddLine(ImVec2(center.x, center.y - kCenterMarkSize), ImVec2(center.x, center.y + kCenterMarkSize), kFrameColor);

		// 画像の上で掴んだドラッグだけを拾う。窓ごと動かないように、透明なボタンを重ねる
		ImGui::SetCursorScreenPos(origin);
		ImGui::InvisibleButton("##ScreenDrag", imageSize);
		if (ImGui::IsItemActive() && size.x > 0.0f)
		{
			const float pixelsPerPoint = Sprite::kCoordinateWidth / size.x;
			screenDrag_.x += ImGui::GetIO().MouseDelta.x * pixelsPerPoint;
			screenDrag_.y += ImGui::GetIO().MouseDelta.y * pixelsPerPoint;
		}
	}
#endif
}

Vector3 ParticlePreview::ConsumeScreenDrag()
{
	const Vector3 drag = screenDrag_;
	screenDrag_ = {};
	return drag;
}

void ParticlePreview::RecreateView(uint32_t width, uint32_t height)
{
	// 破棄は provider が次のフレームの頭まで遅らせるので、GPU の完了待ちは要らない
	ReleaseView();
	view_ = provider_->CreateSubView("ParticlePreview", width, height);
	if (!view_)
	{
		return;
	}
	view_->SetCamera(camera_);
	view_->SetParticleSource(particles_.get());
	view_->SetDebugLineSource(lines_.get());
	view_->SetBackgroundColor(backgroundColor_[0], backgroundColor_[1], backgroundColor_[2]);
	viewWidth_ = width;
	viewHeight_ = height;
}

void ParticlePreview::ReleaseView()
{
	if (view_ && provider_)
	{
		provider_->DestroySubView(view_);
	}
	view_ = nullptr;
	viewWidth_ = 0;
	viewHeight_ = 0;
}
} // namespace KCE
