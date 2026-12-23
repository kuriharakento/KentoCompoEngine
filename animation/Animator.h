#pragma once
#include <array>
#include <vector>
#include <string>

#include "animation/AnimationPoseCache.h"
#include "base/GraphicsTypes.h"

namespace KCE
{
/**
 * @brief アニメーター
 * @details スケルタルアニメーションの再生を管理する。
 *          キーフレーム補間とボーン行列の計算を行う。
 */
class Animator
{
public:
	Animator() = default;

	/**
	 * @brief 初期化
	 * @param skeleton スケルトンへの参照
	 */
	void Initialize(const Skeleton* skeleton);

	/**
	 * @brief 更新
	 * @param deltaTime フレーム時間（秒）
	 */
	void Update(float deltaTime);

	/**
	 * @brief アニメーションの再生
	 * @param clip 再生するアニメーションクリップ
	 * @param loop ループ再生するか
	 * @param fadeSec 今の動きから何秒かけて移るか。0以下ならすぐ切り替える
	 * @details 同じアニメーションを再生中なら何もしない。頭から出し直すときは RestartAnimation を使う。
	 */
	void PlayAnimation(const AnimationClip* clip, bool loop = true, float fadeSec = 0.0f);

	/**
	 * @brief 同じアニメーションの再生中でも、頭から出し直す
	 * @param clip 再生するアニメーションクリップ
	 * @param loop ループ再生するか
	 * @param fadeSec 今の動きから何秒かけて移るか。0以下ならすぐ切り替える
	 */
	void RestartAnimation(const AnimationClip* clip, bool loop = true, float fadeSec = 0.0f);

	/** @brief 前の動きから移っている途中か */
	bool IsFading() const { return fadingLayerCount_ > 0; }

	/**
	 * @brief アニメーションの停止
	 */
	void StopAnimation();

	/**
	 * @brief アニメーションが再生中か
	 */
	bool IsPlaying() const { return isPlaying_; }

	/**
	 * @brief 現在の再生時間を取得
	 */
	float GetCurrentTime() const { return currentTime_; }

	/**
	 * @brief 現在の再生時間を設定
	 */
	void SetCurrentTime(float time) { currentTime_ = time; }

	/**
	 * @brief 指定した時刻のポーズへ即座に移る（プレビューのスクラブ用）
	 * @details 時刻はクリップの長さに収める。再生中かどうかは変えない。クリップが無ければ何もしない。
	 *          前の動きから移っている途中なら、そこで打ち切る。
	 */
	void Seek(float time);

	/** @return 今のクリップ。無ければ nullptr */
	const AnimationClip* GetCurrentClip() const { return currentClip_; }

	/**
	 * @brief 再生速度を設定
	 */
	void SetPlaybackSpeed(float speed) { playbackSpeed_ = speed; }

	/** @brief 同じポーズの共有を使うか設定する（既定は有効） */
	void SetPoseSharingEnabled(bool enabled);
	/** @brief 同じポーズの共有を使うか */
	bool IsPoseSharingEnabled() const { return poseSharingEnabled_; }

	/**
	 * @brief 共有ポーズの時刻をまとめる幅を設定する。
	 * @param intervalSeconds 秒単位の幅。0以下なら丸めず、完全に同じ時刻だけ共有する。
	 */
	void SetPoseQuantizationInterval(float intervalSeconds);
	/** @brief 共有ポーズの時刻をまとめる幅を取得する */
	float GetPoseQuantizationInterval() const { return poseQuantizationInterval_; }

	/**
	 * @brief 最終ボーン行列の取得（GPU用）
	 * @details 共有中の参照は、この Animator を同じフレームで更新してから描画する間だけ有効。
	 */
	const std::vector<Matrix4x4>& GetFinalBoneMatrices() const;

	/**
	 * @brief 特定ボーンのワールド行列を取得（ボーンアタッチ用）
	 * @param boneName ボーン名
	 * @return ボーンのワールド変換行列
	 */
	Matrix4x4 GetBoneWorldMatrix(const std::string& boneName) const;

	/**
	 * @brief 特定ボーンのワールド行列を取得（インデックス指定）
	 * @param boneIndex ボーンインデックス
	 * @return ボーンのワールド変換行列
	 */
	Matrix4x4 GetBoneWorldMatrix(uint32_t boneIndex) const;

	/**
	 * @brief ルートのワールド行列を設定
	 * @param worldMatrix ワールド変換行列
	 */
	void SetWorldMatrix(const Matrix4x4& worldMatrix) { worldMatrix_ = worldMatrix; }

private:
	/** @brief 薄れていく途中の、前の動き */
	struct FadingLayer
	{
		// SkinnedModel が所有するクリップ。モデルを差し替えると Initialize で消える
		const AnimationClip* clip = nullptr;
		float time = 0.0f;
		float playbackSpeed = 1.0f;
		bool isLooping = false;
		// 移り始めたときの重み。全レイヤーの合計が1になるように保つ
		float startWeight = 0.0f;
	};

	// 今の動きの分を1枚空けておく
	static constexpr uint32_t kMaxFadingLayers = kMaxAnimationPoseLayers - 1;

	/** @brief 今の動きを薄れる側へ回して、切り替えの時間を測り始める */
	void BeginFade(float fadeSec);

	/** @brief 薄れていく動きを進める。移り終わったら捨てる */
	void UpdateFade(float deltaTime);

	/** @brief 切り替えを打ち切って、今の動きだけにする */
	void ClearFade();

	/** @return 今の動きの重み（0〜1） */
	float GetFadeRatio() const;

	/**
	 * @brief ボーン行列の計算
	 */
	void CalculateBoneTransforms(bool allowSharing);

	/** @brief 現在のクリップと描画用時刻から共有鍵を作る */
	AnimationPoseKey MakePoseKey(bool quantizeTime) const;

	/** @brief 現在参照しているポーズ */
	const AnimationPose& GetActivePose() const;

private:
	// スケルトンへのポインタ
	const Skeleton* skeleton_ = nullptr;

	// 現在再生中のアニメーションクリップ
	const AnimationClip* currentClip_ = nullptr;

	// 現在の再生時間
	float currentTime_ = 0.0f;

	// 再生中フラグ
	bool isPlaying_ = false;

	// ループ再生フラグ
	bool isLooping_ = false;

	// 再生速度
	float playbackSpeed_ = 1.0f;

	// 薄れていく前の動き。先頭から fadingLayerCount_ 枚が有効
	std::array<FadingLayer, kMaxFadingLayers> fadingLayers_{};
	uint32_t fadingLayerCount_ = 0;
	// 切り替えの長さと、始めてからの経過秒
	float fadeDuration_ = 0.0f;
	float fadeElapsed_ = 0.0f;

	// 共有しない場合と、停止中のポーズを保持する領域
	mutable AnimationPose localPose_;
	// キャッシュが所有するポーズ。次のフレームまでの非所有参照
	mutable const AnimationPose* sharedPose_ = nullptr;
	// sharedPose_ を受け取ったフレーム。次のフレームには枠が使い回されている前提で扱う
	mutable uint64_t sharedPoseFrame_ = 0;

	bool poseSharingEnabled_ = true;
	// 既定は30fps相当。再生時刻そのものは丸めない
	float poseQuantizationInterval_ = 1.0f / 30.0f;

	// ルートのワールド行列
	Matrix4x4 worldMatrix_;
};
} // namespace KCE
