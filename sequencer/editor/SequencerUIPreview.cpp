#include "sequencer/editor/SequencerUIPreview.h"

#ifdef USE_IMGUI

#include <algorithm>
#include <filesystem>

#include "ImGui/imgui.h"
#include "base/PathManager.h"
#include "manager/editor/DebugUIManager.h"
#include "manager/editor/EditorWidgets.h"
#include "base/RenderTexture.h"
#include "graphics/2d/Sprite.h"
#include "graphics/view/ISubViewProvider.h"
#include "graphics/view/RenderView.h"
#include "sequencer/core/SequencePlayer.h"
#include "ui/UILayout.h"
#include "ui/UILayoutBuilder.h"

namespace KCE
{
namespace
{
// 壊した部品を預かるフレーム数。GPU が使い終わるのを待つ
constexpr int kRetireFrames = 8;
constexpr float kPreviewDeltaTime = 1.0f / 60.0f;
// プレビューの絵の大きさ（16:9）と背景の明るさ
constexpr uint32_t kPreviewWidth = 1280;
constexpr uint32_t kPreviewHeight = 720;
constexpr float kPreviewBackground = 0.18f;
constexpr float kHalf = 0.5f;
constexpr const char* kUILayoutSubDirectory = "json/ui";
} // namespace

void SequencerUIPreview::Initialize(const SceneContext& context, SequencePlayer& player)
{
	provider_ = context.subViewProvider;
	resources_.spriteCommon = context.spriteCommon;
	resources_.textPipeline = context.textSpritePipeline;
	resources_.glyphAtlas = context.glyphAtlas;
	player_ = &player;
	// 毎フレームの片付けは、いつも出ている Scene の重ね描きの中でやる（パネルが隠れても呼ばれる）
	DebugUIManager::GetInstance()->RegisterSceneOverlay(this, [this]() { OnFrame(); });
}

void SequencerUIPreview::Finalize()
{
	ReleaseRoot();
	ReleaseView();
	canvas_.reset();
	retired_.clear();
	player_ = nullptr;
	provider_ = nullptr;
}

void SequencerUIPreview::RefreshFileList()
{
	fileList_.clear();
	std::error_code error;
	const std::filesystem::path directory = PathManager::GetApplicationResourceRoot() / kUILayoutSubDirectory;
	for (const auto& entry : std::filesystem::directory_iterator(directory, error))
	{
		if (entry.is_regular_file() && entry.path().extension() == ".json")
		{
			fileList_.push_back(entry.path().stem().string());
		}
	}
	std::sort(fileList_.begin(), fileList_.end());
	fileListStale_ = false;
}

void SequencerUIPreview::SetLayoutName(const std::string& name)
{
	layoutName_ = name;
	if (!name.empty()) { Reload(); }
}

void SequencerUIPreview::Reload()
{
	message_.clear();
	UIWidgetTree tree;
	if (!LoadUILayoutFile(layoutName_, tree))
	{
		message_ = "読み込めません: " + layoutName_;
		return;
	}
	if (canvas_)
	{
		retired_.push_back({ std::move(canvas_), kRetireFrames });
	}
	canvas_ = std::make_unique<UICanvas>();
	BuildUICanvas(tree, resources_, *canvas_);
	++canvasVersion_;
	// 組み直した部品へ、根もつなぎ直す（次のフレームで BindRoot が行う）
	bound_ = false;
}

void SequencerUIPreview::BindRoot()
{
	if (!player_ || !canvas_)
	{
		return;
	}
	BindingContext& bindings = player_->GetBindingContext();
	UIElement* root = &canvas_->GetRoot();
	if (bindings.GetUIRoot() == root)
	{
		bound_ = true;
		return;
	}
	if (!bound_)
	{
		previousRoot_ = bindings.GetUIRoot();
	}
	bindings.SetUIRoot(root);
	bound_ = true;
}

void SequencerUIPreview::ReleaseRoot()
{
	if (bound_ && player_)
	{
		// 別の物がつなぎ直していたら、そちらを尊重する
		BindingContext& bindings = player_->GetBindingContext();
		if (canvas_ && bindings.GetUIRoot() == &canvas_->GetRoot())
		{
			bindings.SetUIRoot(previousRoot_);
		}
		else if (!canvas_ && bindings.GetUIRoot() != previousRoot_)
		{
			// 組み直しの途中（壊した部品へのつなぎが残る）は、戻す
			bindings.SetUIRoot(previousRoot_);
		}
	}
	bound_ = false;
	previousRoot_ = nullptr;
}

void SequencerUIPreview::EnsureView()
{
	if (view_ || !provider_)
	{
		return;
	}
	view_ = provider_->CreateSubView("SequencerUIPreview", kPreviewWidth, kPreviewHeight);
	if (!view_)
	{
		return;
	}
	// 3D の物は何も描かない。2D（部品）だけを専用の処理で描く
	view_->SetLayerMask(0);
	for (const RenderViewPass pass : { RenderViewPass::Outline, RenderViewPass::Fog, RenderViewPass::Beams, RenderViewPass::Text3D, RenderViewPass::DebugLines, RenderViewPass::Skybox })
	{
		view_->SetPassEnabled(pass, false);
	}
	view_->SetBackgroundColor(kPreviewBackground, kPreviewBackground, kPreviewBackground);
	view_->SetPostProcessEnabled(true);
	view_->SetSprites2DEnabled(true);
	view_->SetCustom2DDraw([this]() { DrawCanvasInView(); });
}

void SequencerUIPreview::ReleaseView()
{
	if (view_ && provider_)
	{
		provider_->DestroySubView(view_);
	}
	view_ = nullptr;
}

void SequencerUIPreview::DrawCanvasInView()
{
	if (!canvas_)
	{
		return;
	}
	// 時刻が変わった・再生中・部品を組み直した、のときだけ、シーケンスを部品へ当てる
	if (player_ && bound_)
	{
		const float time = player_->GetTime();
		if (player_->IsPlaying() || time != lastTime_ || canvasVersion_ != evaluatedVersion_)
		{
			lastTime_ = time;
			evaluatedVersion_ = canvasVersion_;
			player_->EvaluateCurrentTime();
		}
	}
	canvas_->Update(UIInput{}, kPreviewDeltaTime);
	canvas_->Draw();
}

void SequencerUIPreview::OnFrame()
{
	for (Retired& retired : retired_) { --retired.framesLeft; }
	retired_.erase(std::remove_if(retired_.begin(), retired_.end(), [](const Retired& r) { return r.framesLeft <= 0; }), retired_.end());

	if (view_)
	{
		view_->SetEnabled(drawn_);
	}
	// パネルが見えていない間は、ゲーム側へ根を返す
	if (!drawn_ && bound_)
	{
		ReleaseRoot();
	}
	drawn_ = false;
}

void SequencerUIPreview::DrawPanel()
{
	if (!EditorWidgets::BeginSection("UI プレビュー##SequencerUIPreview", true))
	{
		return;
	}
	DrawSectionBody();
	EditorWidgets::EndSection();
}

void SequencerUIPreview::DrawSectionBody()
{
	if (fileListStale_) { RefreshFileList(); }

	ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x * kHalf);
	if (ImGui::BeginCombo("##SequencerUILayout", layoutName_.empty() ? "UI レイアウトを選ぶ" : layoutName_.c_str()))
	{
		for (const std::string& name : fileList_)
		{
			if (ImGui::Selectable(name.c_str(), name == layoutName_))
			{
				layoutName_ = name;
				Reload();
			}
		}
		ImGui::EndCombo();
	}
	ImGui::SameLine();
	ImGui::BeginDisabled(layoutName_.empty());
	if (ImGui::Button("読み直し")) { Reload(); }
	ImGui::EndDisabled();
	ImGui::SetItemTooltip("UI エディタで保存した内容を、このプレビューに取り込む");
	ImGui::SameLine();
	if (ImGui::Button("一覧を更新")) { fileListStale_ = true; }
	if (!message_.empty()) { ImGui::TextDisabled("%s", message_.c_str()); }

	if (!canvas_)
	{
		ImGui::TextDisabled("UI レイアウトを選ぶと、ここに UI トラックの動きが映る");
		return;
	}
	EnsureView();
	if (!view_ || !view_->GetDisplayTexture())
	{
		ImGui::TextDisabled("プレビューを作れません（サブビューの作成元がありません）");
		return;
	}
	drawn_ = true;
	view_->SetEnabled(true);
	BindRoot();

	// 幅いっぱいに、16:9 で出す（高さは幅から決める）
	const float width = ImGui::GetContentRegionAvail().x;
	if (width < 1.0f)
	{
		return;
	}
	const ImVec2 size(width, width * Sprite::kCoordinateHeight / Sprite::kCoordinateWidth);
	ImGui::Image(static_cast<ImTextureID>(view_->GetDisplayTexture()->GetOpaqueGPUHandle().ptr), size);
}
} // namespace KCE

#else

namespace KCE
{
void SequencerUIPreview::Initialize(const SceneContext&, SequencePlayer&) {}
void SequencerUIPreview::Finalize() {}
void SequencerUIPreview::SetLayoutName(const std::string&) {}
void SequencerUIPreview::DrawPanel() {}
void SequencerUIPreview::OnFrame() {}
} // namespace KCE

#endif
