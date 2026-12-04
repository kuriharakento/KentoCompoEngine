#pragma once
// camerawork
#include "camerawork/base/CameraWorkBase.h"

namespace KCE
{
/**
 * @brief エディタのプレビュー窓で使う、注視点の周りを回るカメラ
 *
 * @details 入力は ImGui から取る（DirectInput は使わない）。
 *          DirectInput のキーボードはメインのウィンドウが手前のときしか読めないが、
 *          ImGui はゲームのウィンドウの外に出した窓でもマウスとキーを拾えるため。
 *          窓ごとに1つ持たせる。デバッグカメラとは別物で、互いに干渉しない。
 *
 *          操作:
 *          - 右ドラッグ … 注視点の周りを回る
 *          - 中ドラッグ … 平行移動（注視点ごと動く）
 *          - ホイール   … 寄る・引く
 *          - F          … 注視点を決めた位置（SetHome）に戻す
 *
 *          使い方: プレビューの ImGui::Image の直後に HandleInput(ImGui::IsItemHovered()) を呼び、
 *          そのあと Update() でカメラに書き込む。
 */
class EditorOrbitCamera : public CameraWorkBase
{
public:
	/**
	 * @brief 初期化
	 * @param camera 操作するカメラ（所有しない）。このクラスより長く生きている前提
	 */
	void Initialize(Camera* camera) override;

	/**
	 * @brief ImGui の入力を読む
	 * @param hovered プレビューの画像の上にマウスがあるか。掴み始めはこの上でだけ受け付ける。
	 *                掴んでいる間は外に出ても離すまで動かせる
	 */
	void HandleInput(bool hovered);

	/**
	 * @brief 今の注視点・角度・距離からカメラの位置と向きを書き込む
	 */
	void Update() override;

	/**
	 * @brief F キーや Reset で戻る位置を決める。今の注視点もそこへ動かす
	 * @param target 注視点（エミッタの位置など）
	 * @param distance 注視点からの距離
	 */
	void SetHome(const Vector3& target, float distance);

	/** @brief SetHome で決めた注視点・距離と、初期の角度に戻す */
	void Reset();

	/** @brief 掴んでいる（右か中でドラッグ中）か。掴んでいる間は他の窓の操作を止めたいときに使う */
	bool IsDragging() const { return orbiting_ || panning_; }

	const Vector3& GetTarget() const { return target_; }
	float GetDistance() const { return distance_; }

public: // 操作の効き具合（エディタの設定から変えられるよう public）
	// 右ドラッグ1ピクセルで回る角度（ラジアン）
	float orbitSensitivity = 0.008f;
	// 中ドラッグ1ピクセルで動く量（距離に掛ける。遠いほど大きく動く）
	float panSensitivity = 0.0015f;
	// ホイール1目盛りで距離に掛ける倍率
	float zoomStep = 0.12f;

private:
	Vector3 target_ = {};
	// X が上下（下向きが正）、Y が左右。Camera::SetRotate と同じ並び
	float pitch_ = 0.0f;
	float yaw_ = 0.0f;
	float distance_ = 10.0f;

	Vector3 homeTarget_ = {};
	float homeDistance_ = 10.0f;

	bool orbiting_ = false;
	bool panning_ = false;
};
} // namespace KCE
