#pragma once
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "scene/SceneContext.h"
#include "ui/UICanvas.h"
#include "ui/UIResources.h"
#include "ui/UIWidgetDesc.h"

namespace KCE
{
class ISubViewProvider;
class RenderView;
class SequencePlayer;
class UIElement;

/**
 * @brief シーケンサの窓に出す、UI の確認用プレビュー。
 *
 * - UI レイアウト（UI エディタで作ったもの）を 1 つ選んで読み込み、専用のビューに描く
 * - 見えている間だけ、シーケンサの UI の根（BindingContext）をこのプレビューの部品にする。
 *   これで UI トラックの「対象」が見つかり、再生・時刻の移動・キーの編集が、ここに映る
 * - ゲーム側の部品には触らない。閉じたら根を元に戻す
 */
class SequencerUIPreview
{
public:
	/** @brief 描画に使う資源を受け取る。context が揃ってから呼ぶ */
	void Initialize(const SceneContext& context, SequencePlayer& player);
	/** @brief ビューを返し、根を元に戻す */
	void Finalize();
	/** @brief 選んでいるレイアウトの名前（無ければ空） */
	const std::string& GetLayoutName() const { return layoutName_; }
	/** @brief レイアウトを名前で選んで読み込む。読めなければ、メッセージを出す */
	void SetLayoutName(const std::string& name);
	/** @brief UI プレビューの区画（詳細パネルの上に出す） */
	void DrawPanel();
	/** @brief 毎フレーム 1 回。見えていなければビューを止めて根を戻す、預かった部品を捨てる */
	void OnFrame();

private:
	void DrawSectionBody();
	void Reload();
	void RefreshFileList();
	void EnsureView();
	void ReleaseView();
	void DrawCanvasInView();
	void BindRoot();
	void ReleaseRoot();

	UIResources resources_{};
	ISubViewProvider* provider_ = nullptr;
	// シーケンサの再生。所有しない（SequencerEditor が先に消えない前提。Finalize で外す）
	SequencePlayer* player_ = nullptr;
	RenderView* view_ = nullptr;

	std::string layoutName_;
	std::vector<std::string> fileList_;
	bool fileListStale_ = true;
	std::string message_;
	std::unique_ptr<UICanvas> canvas_;
	// 壊した部品。GPU が使い終わるまで預かる
	struct Retired
	{
		std::unique_ptr<UICanvas> canvas;
		int framesLeft = 0;
	};
	std::vector<Retired> retired_;

	// このフレームにパネルを描いたか
	bool drawn_ = false;
	// 根をこのプレビューにつないでいるか。つなぐ前の根は、戻すために覚えておく（所有しない）
	bool bound_ = false;
	UIElement* previousRoot_ = nullptr;
	// 最後にシーケンスを映したときの時刻と、部品を組み直した回数（変わったときだけ映し直す）
	float lastTime_ = -1.0f;
	uint32_t canvasVersion_ = 0;
	uint32_t evaluatedVersion_ = 0;
};
} // namespace KCE
