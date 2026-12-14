#pragma once
#include <cstdint>
#include <memory>

#include "camerawork/editor/EditorOrbitCamera.h"
#include "math/Vector3.h"

namespace KCE
{
class Camera;
class CameraManager;
class DirectXCommon;
class ISubViewProvider;
class LineManager;
class ParticleManager;
class RenderView;
class SrvManager;

/**
 * @brief パーティクルエディタのプレビュー
 *
 * @details ゲームのパーティクル（グローバルの ParticleManager）とは別の ParticleManager を持ち、
 *          その中身だけを、背景色の上に専用のカメラで描いて ImGui の窓に出す。
 *          ゲームのシーンは映らない（周りと合わせた見え方は、ゲームシーンに置いて確かめる）。
 *
 *          - カメラは EditorOrbitCamera（右ドラッグで回る・中ドラッグで平行移動・ホイールで寄る・F で戻る）
 *          - 時間は Editor の時計で進める。ゲームの一時停止やスローの影響を受けない
 *          - 窓は持たない。パーティクルエディタがパネルの1つとして DrawImGui を呼ぶ
 *
 *          グローバルの ParticleManager より先に Finalize すること（パイプラインを借りているため）。
 */
class ParticlePreview
{
public:
	ParticlePreview();
	~ParticlePreview();

	/**
	 * @brief 初期化
	 * @param dxCommon DirectXCommon
	 * @param srvManager SrvManager
	 * @param provider サブビューの作成元。Finalize まで生きている前提
	 */
	void Initialize(DirectXCommon* dxCommon, SrvManager* srvManager, ISubViewProvider* provider);

	/** @brief 後片付け。ビューを返し、エフェクトはグローバルの方のゴミ箱へ移す（GPU の完了を待って壊れる） */
	void Finalize();

	/** @brief 毎フレーム呼ぶ。Editor の時計でパーティクルを進める */
	void Update();

	/** @brief このプレビューのパーティクルの置き場。エディタはここにエフェクトを入れる */
	ParticleManager* GetParticleManager() const { return particles_.get(); }

	/** @brief カメラ（注視点・距離の設定などに使う） */
	EditorOrbitCamera& GetOrbitCamera() { return orbit_; }

	/** @brief このプレビューにだけ映るライン（エミッタの向きなど）。毎フレーム Update で空になる */
	LineManager* GetLineManager() const { return lines_.get(); }

	/** @brief ビューの描画を止める。エディタを閉じている間は Update が呼ばれないので、閉じたときに呼ぶ */
	void Hide();

	/** @brief パネルの中身（画像と操作） */
	void DrawImGui();

	/** @brief 2D（画面座標）のエフェクトを見るときは true。枠を出して、左ドラッグで位置を動かせるようにする */
	void SetScreenMode(bool enabled) { screenMode_ = enabled; }

	/** @return 前回呼んでから左ドラッグした量（画面のピクセル） */
	Vector3 ConsumeScreenDrag();

	/** @brief 背景色 */
	void SetBackgroundColor(float r, float g, float b);

private:
	/** @brief ビューを指定の大きさで作り直す */
	void RecreateView(uint32_t width, uint32_t height);
	void ReleaseView();

private:
	std::unique_ptr<ParticleManager> particles_;
	// トレイルなどがカメラを CameraManager から引くので、プレビュー専用のものを持つ（デバッグ窓には登録しない）
	std::unique_ptr<CameraManager> cameraManager_;
	// プレビュー専用のライン。シーンのライン（LineManager のグローバル）とは別に、このビューにだけ描く
	std::unique_ptr<LineManager> lines_;
	bool showGrid_ = true;
	Camera* camera_ = nullptr;
	EditorOrbitCamera orbit_;

	ISubViewProvider* provider_ = nullptr;
	RenderView* view_ = nullptr;
	uint32_t viewWidth_ = 0;
	uint32_t viewHeight_ = 0;
	// 窓の大きさが落ち着いてから作り直すための記録（ドラッグ中に毎フレーム作り直さない）
	uint32_t wantedWidth_ = 0;
	uint32_t wantedHeight_ = 0;
	int stableFrames_ = 0;

	float backgroundColor_[3] = { 0.12f, 0.12f, 0.14f };
	// 窓が見えているか（見えていない間は描かない）
	bool visible_ = false;
	bool screenMode_ = false;
	Vector3 screenDrag_ = {};
};
} // namespace KCE
