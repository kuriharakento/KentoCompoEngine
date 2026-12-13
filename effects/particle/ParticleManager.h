#pragma once
/**
 * @file ParticleManager.h
 * @brief パーティクルマネージャー
 * 
 * エミッターとエフェクトの一元管理。
 * Play() APIでエフェクトを簡単に再生可能。
 */
#include <memory>
#include <vector>
#include <string>
#include <unordered_map>
#include "ParticleEmitter.h"
#include "effects/particle/diagnostics/ParticleDiagnostics.h"

namespace KCE
{
class DirectXCommon;
class SrvManager;
class CameraManager;
class ParticlePipelineManager;
class ParticleEffect;
class GPUSimulator;
class Camera;
class FrameConstantAllocator;
class LightManager;

/**
 * @brief パーティクルマネージャー
 * 
 * エミッターとエフェクトの両方を管理する
 *
 * @details ゲームで使うのは GetInstance() のグローバルな1つ。
 *          パーティクルエディタのように、ゲームと混ぜずに別に再生したい所は new で別に作れる。
 *          別に作ったものは、パイプライン（PSO）をグローバルの方から借り、
 *          デバッグ窓の登録と診断の毎フレームの集計はしない（グローバルの方だけが行う）。
 *          借りるため、グローバルの方より先に Finalize すること。
 */
class ParticleManager
{
public:
	/** @brief ゲームで使うグローバルな1つを返す */
	static ParticleManager* GetInstance();

	ParticleManager();
	~ParticleManager();
	ParticleManager(const ParticleManager&) = delete;
	ParticleManager& operator=(const ParticleManager&) = delete;

	/**
	 * @brief 初期化
	 * @details グローバルの方はパイプラインを作る。別に作った方はグローバルの方のものを借りるので、
	 *          グローバルの方を先に Initialize しておくこと
	 */
	void Initialize(DirectXCommon* dxCommon, SrvManager* srvManager);
	void Finalize();
	void Update(CameraManager* camera);

	/**
	 * @brief 時間を外から渡して更新する（エディタのプレビューなど、ゲームの時間と別に進めたいとき）
	 * @param camera カメラ（トレイルの向きなどに使う）
	 * @param deltaTime 進める秒数。エフェクトの時間の種類（DeltaTime / RealDeltaTime）に関係なくこれで進める
	 */
	void Update(CameraManager* camera, float deltaTime);

	/**
	 * @brief 描画（ビューごとに呼ばれる）
	 * @param camera 描画するビューのカメラ。ビルボードとViewProjectionはこのカメラで合成される
	 * @param allocator ビュー定数を確保するフレーム定数アロケータ
	 */
	void Draw(const Camera* camera, FrameConstantAllocator* allocator);

	/**
	 * @brief 画面座標の Sprite パーティクルを描画。Draw はこれを描かない
	 * @param allocator ビュー定数を確保するフレーム定数アロケータ
	 */
	void DrawScreen(FrameConstantAllocator* allocator);

	/**
	 * @brief 描画先の中で、2D の画面（1920x1080）を縦横比を保って置く範囲
	 * @return x, y が左上、z, w が幅と高さ。描画先の大きさを 1 とした割合
	 */
	static Vector4 ComputeScreenRect(float width, float height);

	/**
	 * @brief Distortion を使うエミッターがあるか
	 * @details あるときだけ、パスが描画前にシーンカラーを撮る（全画面コピーなので、使わなければ省く）
	 */
	bool UsesSceneColor() const;

	/**
	 * @brief ImGuiでデバッグ情報を表示
	 */
	void DrawImGui();

	//===== エフェクトのロード（推奨API）=====//

	/**
	 * @brief エフェクトをJSONからロードして登録（非アクティブ状態）
	 * 
	 * ロード後にエフェクトを取得して設定変更し、Play()で再生できる。
	 * @param name エフェクト名（GetEffectで取得に使用）
	 * @param jsonPath JSONファイルパス
	 * @return ロードしたエフェクト。失敗時nullptr
	 */
	ParticleEffect* Load(const std::string& name, const std::string& jsonPath);

	/**
	 * @brief 空のエフェクトを作成して登録（非アクティブ状態）
	 * @param name エフェクト名
	 * @return 作成したエフェクト
	 */
	ParticleEffect* CreateEmpty(const std::string& name);

	/**
	 * @brief エフェクトが登録済みかチェック
	 * @param name エフェクト名
	 * @return 登録済みならtrue
	 */
	bool HasEffect(const std::string& name) const;

	/**
	 * @brief Play() で新しく出せる定義（JSON パス）が登録済みかチェック
	 * @details CreateEmpty() で作っただけのエフェクトは HasEffect() は真でも、定義が無いので Play() では出ない。
	 * @param name エフェクト名
	 * @return 定義が登録済みならtrue
	 */
	bool HasEffectDefinition(const std::string& name) const { return effectDefinitions_.count(name) > 0; }

	//===== エフェクト定義の管理（後方互換）=====//

	/**
	 * @brief エフェクト定義を事前読み込み（非推奨：Load()を使用）
	 * @param name エフェクト名（Play時に使用）
	 * @param jsonPath JSONファイルパス
	 */
	void LoadEffectDefinition(const std::string& name, const std::string& jsonPath);

	//===== 再生API =====//

	/**
	 * @brief エフェクトを再生（メインAPI）
	 * 
	 * 既存のエフェクトがあればそれを再生、なければ定義からロードして再生。
	 * @param effectName 登録済みエフェクト名
	 * @param position 再生位置
	 * @return 再生中のエフェクト（制御用）。登録がなければnullptr
	 */
	ParticleEffect* Play(const std::string& effectName, const Vector3& position = {});

	/**
	 * @brief エフェクトを再生（追従ターゲット付き）
	 * @param effectName 登録済みエフェクト名
	 * @param followTarget 追従対象
	 * @return 再生中のエフェクト。登録がなければnullptr
	 */
	ParticleEffect* Play(const std::string& effectName, Transform* followTarget);

	/**
	 * @brief エフェクトの事前生成（プールウォームアップ）
	 * @param effectName ロード済みエフェクト名
	 * @param count 事前生成数
	 */
	void Warmup(const std::string& effectName, size_t count);

	//===== 手動管理API =====//

	/**
	 * @brief エフェクトを手動で追加
	 */
	void AddEffect(std::unique_ptr<ParticleEffect> effect);

	/**
	 * @brief 名前でエフェクトを取得
	 */
	ParticleEffect* GetEffect(const std::string& name);

	/**
	 * @brief エミッターを直接追加（後方互換用）
	 */
	void AddEmitter(std::unique_ptr<ParticleEmitter> emitter);

	/**
	 * @brief エミッターを取得
	 */
	ParticleEmitter* GetEmitter(const std::string& name);

	/**
	 * @brief 全エフェクト停止
	 */
	void StopAll();

	/**
	 * @brief 全てクリア
	 */
	void Clear();

	/**
	 * @brief エフェクトを手動で削除
	 */
	void RemoveEffect(ParticleEffect* effect);

	/** プール中のEffectをGPU fence完了後に実破棄する。 */
	void PurgeEffectPools();
	size_t GetPooledEffectCount() const;

	/**
	 * @brief レンダラーを遅延破棄キュー（ゴミ箱）に追加
	 * @param renderer 破棄するレンダラー
	 */
	void AddRendererToTrashBin(std::unique_ptr<IRenderer> renderer);

	/** GPUが旧bufferを参照している間、Simulatorの破棄を次フレームまで遅延する。 */
	void AddSimulatorToTrashBin(std::unique_ptr<GPUSimulator> simulator);

	//===== アクセサ =====//

	DirectXCommon* GetDxCommon() const { return dxCommon_; }
	SrvManager* GetSrvManager() const { return srvManager_; }
	ParticlePipelineManager* GetPipelineManager() const { return pipeline_; }

	/**
	 * @brief エミッターのライト出力に使う LightManager を設定する
	 * @param lightManager 所有しない。Framework が持ち、ParticleManager::Finalize の後まで生きる
	 */
	void SetLightManager(LightManager* lightManager) { lightManager_ = lightManager; }
	LightManager* GetLightManager() const { return lightManager_; }

	/** @brief GetInstance() のグローバルな1つか */
	bool IsGlobal() const { return this == GetInstance(); }

	/**
	 * @brief 登録エフェクト数を取得
	 */
	size_t GetEffectCount() const { return effects_.size(); }

	/**
	 * @brief インデックスでエフェクトを取得
	 * @param index エフェクトインデックス
	 * @return エフェクト。範囲外ならnullptr
	 */
	ParticleEffect* GetEffect(size_t index);
	const ParticleEffect* GetEffect(size_t index) const;

	/**
	 * @brief 名前でエフェクトを削除
	 * @param name エフェクト名
	 * @return 削除したらtrue
	 */
	bool RemoveEffect(const std::string& name);

private:
	void RemoveFinishedEffects();
	/**
	 * @brief エフェクトを持ち主として受け取る
	 * @details 更新中（サブエミッタが子を出したときなど）は effects_ を回している最中なので、
	 *          すぐには足さず、更新が終わってからまとめて足す。回している配列に足すと、配列が伸びたときに壊れるため
	 */
	void AdoptEffect(std::unique_ptr<ParticleEffect> effect);
	/**
	 * @brief 持っているエフェクトと遅延破棄待ちを、グローバルの方のゴミ箱へ移す（別に作った方の Finalize 用）
	 * @details このフレームの GPU がまだ使っているかもしれないので、すぐには壊さずフェンスを待たせる
	 */
	void HandOverToGlobal();
	void UpdateImpl(CameraManager* camera, float deltaTime, float unscaledDeltaTime);

private:
	// エフェクト定義（名前 → JSONパス）
	std::unordered_map<std::string, std::string> effectDefinitions_;

	// アクティブなエフェクト
	std::vector<std::unique_ptr<ParticleEffect>> effects_;
	// 更新中に足されたエフェクト。更新の終わりに effects_ へ移す
	std::vector<std::unique_ptr<ParticleEffect>> pendingEffects_;
	// effects_ を回して更新している最中か
	bool isUpdatingEffects_ = false;

	// 非アクティブなエフェクトプール（名前 → プールリスト）
	std::unordered_map<std::string, std::vector<std::unique_ptr<ParticleEffect>>> effectPools_;

	// 遅延破棄するレンダラーリスト（GPU使用中のリソース安全破棄用）
	struct RetiredRenderer { uint64_t fenceValue; std::unique_ptr<IRenderer> resource; };
	struct RetiredSimulator { uint64_t fenceValue; std::unique_ptr<GPUSimulator> resource; };
	struct RetiredEffect { uint64_t fenceValue; std::unique_ptr<ParticleEffect> resource; };
	std::vector<RetiredRenderer> rendererTrashBin_;
	std::vector<RetiredSimulator> simulatorTrashBin_;
	std::vector<RetiredEffect> effectTrashBin_;

	// 直接追加されたエミッター（後方互換用）
	std::vector<std::unique_ptr<ParticleEmitter>> emitters_;

	// グローバルの方だけが持つ。別に作った方は空
	std::unique_ptr<ParticlePipelineManager> pipelineManager_;
	// 使うパイプライン。グローバルの方は自分の pipelineManager_、別に作った方はグローバルの方のもの（所有しない）
	ParticlePipelineManager* pipeline_ = nullptr;
	LightManager* lightManager_ = nullptr; // エミッターのライト出力用。所有しない（Framework が持つ）
	DirectXCommon* dxCommon_ = nullptr;
	SrvManager* srvManager_ = nullptr;
};
} // namespace KCE
