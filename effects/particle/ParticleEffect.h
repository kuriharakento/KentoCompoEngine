#pragma once
/**
 * @file ParticleEffect.h
 * @brief パーティクルエフェクト
 * 
 * 複数のエミッターを1つのエフェクトとしてグループ化。
 * JSONファイルからの読み込み・保存に対応。
 */
#include <algorithm>
#include <memory>
#include <vector>
#include <string>
#include <d3d12.h>
#include "math/Vector3.h"
#include "time/Timer.h"

namespace KCE
{
class ParticleEmitter;
class CameraManager;
class DirectXCommon;
class SrvManager;
class ParticleManager;
struct Transform;

/**
 * @brief パーティクルエフェクト
 * 
 * 複数のエミッターを1つのエフェクトとしてグループ化し、一括管理する。
 * エディタで作成したJSONファイルから読み込み可能。
 */
class ParticleEffect
{
public:
	ParticleEffect();
	~ParticleEffect();

	// ムーブのみ許可（コピー禁止）
	ParticleEffect(ParticleEffect&&) noexcept;
	ParticleEffect& operator=(ParticleEffect&&) noexcept;
	ParticleEffect(const ParticleEffect&) = delete;
	ParticleEffect& operator=(const ParticleEffect&) = delete;

	/**
	 * @brief JSONファイルからエフェクトを読み込み
	 * @param jsonPath JSONファイルパス
	 * @return 読み込んだエフェクト
	 */
	static std::unique_ptr<ParticleEffect> LoadFromFile(const std::string& jsonPath);

	/**
	 * @brief 初期化
	 * @param name エフェクト名
	 */
	void Initialize(const std::string& name);

	/**
	 * @brief 更新
	 */
	void Update(float deltaTime, CameraManager* camera);

	/**
	 * @brief 描画
	 * @param viewConstants 描画中のビューのビュー定数。持ち主の ParticleManager::Draw が用意する
	 */
	void Draw(DirectXCommon* dxCommon, SrvManager* srvManager, D3D12_GPU_VIRTUAL_ADDRESS viewConstants, bool screenSpace);

	//===== エミッター管理 =====//
	
	/**
	 * @brief エミッターを追加
	 */
	void AddEmitter(std::unique_ptr<ParticleEmitter> emitter);

	/**
	 * @brief 持ち主の ParticleManager を決める。今のエミッタと、後から足すエミッタの全部に伝える
	 * @param owner 持ち主（所有しない）。ParticleManager に入れたときに自動で設定される
	 */
	void SetOwner(ParticleManager* owner);

	/**
	 * @brief エミッターを削除
	 */
	void RemoveEmitter(size_t index);

	/**
	 * @brief 名前でエミッターを取得
	 */
	ParticleEmitter* GetEmitter(const std::string& name);

	/**
	 * @brief インデックスでエミッターを取得
	 */
	ParticleEmitter* GetEmitter(size_t index);
	const ParticleEmitter* GetEmitter(size_t index) const;

	/**
	 * @brief エミッター数を取得
	 */
	size_t GetEmitterCount() const { return emitters_.size(); }

	//===== 一括制御 =====//

	/**
	 * @brief 全エミッターの位置を設定
	 */
	void SetPosition(const Vector3& position);

	/**
	 * @brief 全エミッターの追従ターゲットを設定
	 */
	void SetFollowTarget(Transform* target);

	/**
	 * @brief エフェクトを再生
	 */
	void Play();

	/**
	 * @brief エフェクトを停止
	 */
	void Stop();

	/**
	 * @brief エフェクトをリセット
	 */
	void Reset();

	/**
	 * @brief プール再利用向けに完全に初期化
	 */
	void ResetForPool();

	/**
	 * @brief 再生中か
	 */
	bool IsPlaying() const { return isPlaying_; }

	/**
	 * @brief 終了したか（全エミッターのパーティクルが消滅）
	 */
	bool IsFinished() const;

	/**
	 * @brief 自動削除フラグを設定
	 */
	void SetAutoRemove(bool autoRemove) { isAutoRemove_ = autoRemove; }
	bool IsAutoRemove() const { return isAutoRemove_; }

	/**
	 * @brief タイムスケールを無視して実時間を使うか設定
	 */
	void SetDeltaTimeType(DeltaTimeType type) { deltaTimeType_ = type; }
	DeltaTimeType GetDeltaTimeType() const { return deltaTimeType_; }

	/**
	 * @brief 再生速度（deltaTimeへの倍率。0以上、1 = 等速）
	 */
	void SetPlaybackSpeed(float speed) { playbackSpeed_ = (std::max)(0.0f, speed); }
	float GetPlaybackSpeed() const { return playbackSpeed_; }

	/**
	 * @brief 一時停止（パーティクルをその場で凍結する）
	 */
	void SetPaused(bool paused) { isPaused_ = paused; }
	bool IsPaused() const { return isPaused_; }

	/**
	 * @brief 一時停止中に指定秒数だけ進める（コマ送り）。次のUpdateで消費される
	 */
	void StepFrame(float seconds) { pendingStepTime_ += (std::max)(0.0f, seconds); }

	//===== プロパティ =====//

	const std::string& GetName() const { return name_; }
	void SetName(const std::string& name) { name_ = name; }
	const Vector3& GetPosition() const { return position_; }

	/**
	 * @brief JSONファイルに保存
	 */
	bool SaveToFile(const std::string& jsonPath);

	//===== マルチソース管理API（バッチング用） =====//

	/**
	 * @brief 追従対象のTransformを登録
	 * @param transform 追従対象
	 * @return sourceId（解除時に使用）
	 */
	uint32_t RegisterSource(Transform* transform);

	/**
	 * @brief 手動更新用のソースを登録
	 * @return sourceId（更新・解除時に使用）
	 */
	uint32_t RegisterSourceManual();

	/**
	 * @brief 手動ソースの座標を更新
	 * @param sourceId 登録時のID
	 * @param position 新しい座標
	 */
	void UpdateSourcePosition(uint32_t sourceId, const Vector3& position);

	/**
	 * @brief ソースを解除
	 * @param sourceId 登録時のID
	 */
	void UnregisterSource(uint32_t sourceId);

private:
	std::string name_;
	std::vector<std::unique_ptr<ParticleEmitter>> emitters_;
	// 持ち主（所有しない）。nullptr ならエミッタはグローバルの方を使う
	ParticleManager* owner_ = nullptr;
	Vector3 position_ = {};
	bool isPlaying_ = false;
	bool isAutoRemove_ = true;
	DeltaTimeType deltaTimeType_ = DeltaTimeType::DeltaTime;
	float playbackSpeed_ = 1.0f;
	bool isPaused_ = false;
	float pendingStepTime_ = 0.0f;
};
} // namespace KCE
