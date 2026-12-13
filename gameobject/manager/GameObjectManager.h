#pragma once
#include <vector>
#include <string>
#include <memory>
#include <unordered_set>

#include <nlohmann/json.hpp>

#include "core/Guid.h"
#include "gameobject/manager/GameObjectInstancing.h"
#include "gameobject/manager/GameObjectRenderer.h"
#include "graphics/view/RenderLayer.h"
#include "base/GraphicsTypes.h"

namespace KCE
{
class GameObject;
class CameraManager;
class Camera;
class Object3dCommon;
class Object3d;
class IRenderable3d;
class LightManager;
class GBufferPipeline;
class ShadowMapPipeline;
class SpriteCommon;
namespace GameObjectComponent { class ISpriteRenderableComponent; }

/**
 * @brief GameObjectを一括管理するマネージャークラス（シングルトン）
 * 
 * 登録されたすべてのGameObjectに対して、Update、Draw3D、DrawShadow、DrawGBuffer、Draw2Dを
 * 自動的に回します。また、名前指定での検索機能を提供します。
 */
class GameObjectManager
{
public:
	/**
	 * @brief シングルトンインスタンスの取得
	 * @return GameObjectManager* インスタンス
	 */
	static GameObjectManager* GetInstance();
	static bool HasInstance();

	/**
	 * @brief 初期化
	 */
	void Initialize();

	/**
	 * @brief 終了処理
	 */
	void Finalize();

	/** @brief Object3dCommon の設定 */
	/**
	 * @brief Unregister で外して取っておいた GameObject を壊す
	 * @details 前のフレームの GPU 完了を待ち終わった後（フレームの頭）に呼ぶ。コマンドリストがもう指していない
	 */
	void FlushPendingDestroy();

	/**
	 * @brief シーン寿命の GameObject（SetPersistent していない物）を、全部片付ける
	 * @details シーンの切り替えで、GPU の完了を待ったあとに呼ぶ。その場で壊す。素材（モデル・テクスチャ）を解放する前に呼ぶこと
	 */
	void ReleaseSceneObjects();

	/**
	 * @brief GameObject のモデルの差し替えを頼む。実際の差し替えは、次のフレームの頭（FlushPendingDestroy）で行う
	 * @details SetModel は古いモデルの複製（GPU リソースつき）をその場で壊す。エディタの操作は、このフレームの描画命令を積んだ後に走るので、
	 *          その場で差し替えると、積んだ命令が壊れたリソースを指したまま実行されてしまう
	 * @param object 対象。頼んだ後に消えていたら、何もしない（GUID で探し直す）
	 * @param modelName ModelManager に読み込み済みのモデル名
	 */
	void RequestModelChange(GameObject* object, const std::string& modelName);
	void SetObject3dCommon(Object3dCommon* object3dCommon) { cachedObject3dCommon_ = object3dCommon; }
	/** @brief LightManager の設定 */
	void SetLightManager(LightManager* lightManager) { cachedLightManager_ = lightManager; }
	/**
	 * @brief 共有リソースが空なら埋める。シーンが SetObject3dCommon / SetLightManager を呼ばなくても、
	 *        CreateGameObject で作った物がモデルを持てるようにする
	 * @details すでにあるものは上書きしない
	 */
	void EnsureSharedResources(Object3dCommon* object3dCommon, LightManager* lightManager)
	{
		if (!cachedObject3dCommon_) { cachedObject3dCommon_ = object3dCommon; }
		if (!cachedLightManager_) { cachedLightManager_ = lightManager; }
	}

	/**
	 * @brief GameObjectの登録
	 * @param gameObject 登録するオブジェクト
	 */
	void Register(GameObject* gameObject);

	/**
	 * @brief GameObjectの登録解除
	 * @param gameObject 登録解除するオブジェクト
	 */
	void Unregister(GameObject* gameObject);

	/**
	 * @brief すべてのGameObjectの更新
	 * @details MyGame が、シーンの更新の直後に毎フレーム1回呼ぶ。シーンからは呼ばない
	 */
	void Update();

	/**
	 * @brief 3D描画（Forward）
	 * @details 描画パス（StandardRenderPasses）が、シーンの描画のあとに呼ぶ。シーンからは呼ばない（二重に描かれる）
	 * @param camera カメラ管理クラス
	 */
	void Draw3D(CameraManager* camera);

	/** @brief 現在のビューに見える半透明を距離の降順で描く */
	void DrawTransparent(CameraManager* camera, const std::vector<Object3d*>& sceneObjects = {});

	/**
	 * @brief 2D描画
	 */
	void Draw2D();

	/**
	 * @brief 2D スプライトを持つコンポーネント（SpriteRendererComponent など）をまとめて描く
	 * @details Sprite2DPass が、スプライト用のパイプラインを設定したあとに呼ぶ。
	 *          アクティブで見える GameObject の木をたどって集め、order の小さい順（同じなら木をたどった順）に描く
	 */
	void DrawSprites2D();

	/** @brief スプライト共通部の設定。Framework が作ったあとに渡す（所有しない） */
	void SetSpriteCommon(SpriteCommon* spriteCommon) { spriteCommon_ = spriteCommon; }
	/** @return スプライト共通部。まだ無ければ nullptr */
	SpriteCommon* GetSpriteCommon() const { return spriteCommon_; }

	/**
	 * @brief シャドウマップ描画
	 * @details 描画パス（StandardRenderPasses）が、シーンの描画のあとに呼ぶ。シーンからは呼ばない（二重に描かれる）
	 * @param camera 使用するカメラ
	 */
	void DrawShadow(Camera* camera = nullptr);

	/**
	 * @brief G-Buffer描画（Deferred）
	 * @details 描画パス（StandardRenderPasses）が、シーンの描画のあとに呼ぶ。シーンからは呼ばない（二重に描かれる）
	 * @param camera カメラ管理クラス
	 */
	void DrawGBuffer(CameraManager* camera = nullptr);

	/**
	 * @brief アウトラインの殻を描く（Deferred で、outlineStrength が 0 より大きい物だけ）
	 * @details OutlineRenderer::BeginDraw の後に呼ぶ。殻は DrawGBuffer をそのまま呼んで描く。
	 *          まとめて描かれる物（インスタンシング）も、ここでは1体ずつ描く。
	 * @param camera カメラ管理クラス
	 */
	void DrawOutline(CameraManager* camera = nullptr);

	/**
	 * @brief このフレームの描画に使う行列を、登録された GameObject とその子の全員分まとめて確定させる
	 * @details 描画パイプラインの頭で1回呼ぶ（Framework::ExecuteRenderPipeline）。
	 *          これまでは Draw3D・DrawGBuffer・影・モニター・反射と、ビューを描くたびに同じ行列を計算し直していた
	 */
	void UpdateRenderTransforms();

	/**
	 * @brief 動的なGameObjectの作成
	 * @param name オブジェクト名
	 * @param tag タグ
	 * @return 生成されたオブジェクトのポインタ（マネージャーが所有）
	 */
	GameObject* CreateGameObject(const std::string& name = "GameObject", const std::string& tag = "GameObject");

	/**
	 * @brief プレハブを読み込み、まだmanagerへ登録していないツリーを返す。
	 * @param prefabPath application/Resources/json/prefab からの相対パス
	 * @return 読み込みに成功したツリー。所有権は呼び出し側へ移る
	 */
	std::unique_ptr<GameObject> LoadPrefab(const std::string& prefabPath) const;

	/**
	 * @brief 親の子として、空の GameObject を作る。名前が親の中でぶつかるときは番号を付ける。
	 * @return 作った子（親が所有）。作れなければ nullptr
	 */
	GameObject* CreateChild(GameObject* parent, const std::string& baseName);

	/** @brief 子を親から外して、次のフレームの頭で破棄する。根には使わない（Unregister を使う） */
	void DestroyChild(GameObject* child);

	/**
	 * @brief GameObject::SerializePrefab の JSON から、まだmanagerへ登録していないツリーを作る。
	 * @param json SerializePrefab が返した形
	 * @return 読み込めたツリー。形が壊れていればログを出して nullptr
	 */
	std::unique_ptr<GameObject> CreateFromPrefabJson(const nlohmann::json& json) const;

	/**
	 * @brief 作ったツリーの所有をmanagerへ渡して登録する
	 * @details Unregister したあとの破棄は次のフレームの頭になるので、描画中に外しても GPU リソースが先に壊れない
	 * @param object 渡すツリー。nullptr なら何もしない
	 * @return 登録した GameObject。所有はmanager。object が nullptr なら nullptr
	 */
	GameObject* Adopt(std::unique_ptr<GameObject> object);

	/**
	 * @brief プレハブを生成してmanager所有にする。
	 * @param prefabPath application/Resources/json/prefab からの相対パス
	 * @param transform 生成するrootへ適用するローカルtransform
	 * @return 生成したroot。所有権はmanagerが持つ。失敗時はnullptr
	 */
	GameObject* Instantiate(const std::string& prefabPath, const Transform& transform = Transform());

	/**
	 * @brief 名前でGameObjectを検索
	 * @param name 検索する名前
	 * @return 最初に見つかったGameObject。無ければnullptr
	 */
	GameObject* Find(const std::string& name) const;

	/**
	 * @brief GUIDでGameObjectを検索
	 * @details 演出データからの参照はこちらを使う。名前引きと違い、改名や
	 *          同名オブジェクトの追加で参照が壊れることがない。
	 * @param guid 検索するGUID
	 * @return 見つかったGameObject。無ければnullptr
	 */
	GameObject* FindByGuid(const Guid& guid) const;

	/**
	 * @brief 指定した名前のGameObjectをすべて検索
	 * @param name 検索する名前
	 * @return 見つかったGameObjectのリスト
	 */
	std::vector<GameObject*> FindAll(const std::string& name) const;

	/**
	 * @brief タグでGameObjectを検索
	 * @param tag 検索するタグ
	 * @return 最初に見つかったGameObject。無ければnullptr
	 */
	GameObject* FindWithTag(const std::string& tag) const;

	/**
	 * @brief シーケンサの役の名前で GameObject を探す
	 * @details "根/子/孫" のように「/」で区切って、子孫も指せる。先頭は、根の名前（Level の要素は
	 *          "Level_ファイル名_要素名" の要素名でもよい）、なければタグで探す。2番目からは、子の名前で降りる
	 * @return 見つからなければ nullptr
	 */
	GameObject* FindByRole(const std::string& role) const;

	/**
	 * @brief 根と、その子孫を、深さ優先で並べて返す（子は名前順）
	 * @details シーケンサの対象の選択など、子も候補に出したいときに使う
	 */
	std::vector<GameObject*> GetAllObjectsWithDescendants() const;

	/**
	 * @brief 指定したタグのGameObjectをすべて検索
	 * @param tag 検索するタグ
	 * @return 見つかったGameObjectのリスト
	 */
	std::vector<GameObject*> FindAllWithTag(const std::string& tag) const;

	/**
	 * @brief 管理中の全GameObjectを取得
	 */
	const std::vector<GameObject*>& GetGameObjects() const { return gameObjects_; }

	/**
	 * @brief これから描くビューのレイヤーマスクを設定する
	 *
	 * @details Draw3D / DrawGBuffer は、このマスクに合致するオブジェクトだけを描く。
	 *          描画経路は SceneManager からアプリのシーンを経由するため、
	 *          引数で引き回すにはアプリ側のシーンを全て書き換える必要がある。
	 *          ビューの描画は必ずパイプラインが順番に行うので、
	 *          描画の直前に設定して直後に戻す運用にしている。
	 *
	 * @param mask 描画対象のレイヤー集合
	 */
	void SetRenderLayerMask(RenderLayerMask mask) { renderLayerMask_ = mask; }

	/**
	 * @brief 現在の描画対象レイヤーマスク
	 * @return レイヤーマスク
	 */
	RenderLayerMask GetRenderLayerMask() const { return renderLayerMask_; }

	/**
	 * @brief 影を描く間だけ、視錐台カリングに使うライトのビュー×プロジェクション行列を設定する
	 * @details 影は SceneManager からアプリのシーンを経由して描くので、レイヤーマスクと同じく
	 *          描く直前に設定して直後に nullptr へ戻す。nullptr の間は影を省かない（ポイントライトなど）
	 * @param viewProjection ライトの行列。描き終わるまで生きていること（所有しない）
	 */
	void SetShadowCullingViewProjection(const Matrix4x4* viewProjection) { shadowCullingViewProjection_ = viewProjection; }

	/**
	 * @brief 今描いているビュー（または影）で、この描画物が見えるか
	 * @details モデルの AABB をワールドへ移し、8つの角を行列でクリップ空間へ送って、全部が同じ面の外なら見えないとする。
	 *          AABB を持たない描画物、判定する行列が無いとき、カリングを切っているときは常に真。
	 *          見えた数・省いた数はフレームごとに数えて、描画の計測ページに出す
	 * @param renderable 描画物。ワールド行列はこのビュー用に確定している前提
	 * @return 描くなら真
	 */
	bool IsRenderableVisible(const IRenderable3d* renderable);

	/**
	 * @brief G-Buffer を描く間の描画設定を持っているパイプラインを教える
	 * @details まとめて描く分は自前のパイプラインへ切り替えるので、続けて1体ずつ描く分のために戻す必要がある。
	 *          DeferredRenderer::BeginGeometryPass が毎回設定する（所有しない）
	 */
	void SetGBufferPipeline(GBufferPipeline* pipeline) { gBufferPipeline_ = pipeline; }

	/**
	 * @brief 影を描く間の描画設定を持っているパイプラインを教える
	 * @details G-Buffer と同じ理由で、まとめて描いた後に1体ずつ描く分のために戻す必要がある。
	 *          ShadowMapPass が毎フレーム設定する（所有しない）
	 */
	void SetShadowMapPipeline(ShadowMapPipeline* pipeline) { shadowMapPipeline_ = pipeline; }

	/**
	 * @brief まとめて描く物へ、影の管理を渡す
	 * @details GameObject の Object3d は影の管理を持たないので、描画パスから渡す。ShadowMapPass が毎フレーム設定する（所有しない）
	 */
	void SetShadowMapManager(ShadowMapManager* shadowMapManager) { instancing_.SetShadowMapManager(shadowMapManager); }

	/** @brief 同じモデルをまとめて1回で描くのを使うか（比べるときに切る） */
	void SetInstancingEnabled(bool enabled) { instancing_.SetEnabled(enabled); }
	bool IsInstancingEnabled() const { return instancing_.IsEnabled(); }
	/** @brief 前のフレームでまとめて描いた物の数と、まとまりの数 */
	uint32_t GetLastFrameInstancedCount() const { return lastFrameInstancedCount_; }
	uint32_t GetLastFrameInstancedGroupCount() const { return lastFrameInstancedGroupCount_; }

	/** @brief 視錐台カリングを使うか（比べるときに切る） */
	void SetCullingEnabled(bool enabled) { renderer_.SetCullingEnabled(enabled); }
	bool IsCullingEnabled() const { return renderer_.IsCullingEnabled(); }

	/** @brief 前のフレームで GameObject を描いた数（全ビューと影の合計） */
	uint32_t GetLastFrameDrawnCount() const { return renderer_.GetLastFrameDrawnCount(); }
	/** @brief 前のフレームで視錐台の外として省いた数（全ビューと影の合計） */
	uint32_t GetLastFrameCulledCount() const { return renderer_.GetLastFrameCulledCount(); }

public:
	~GameObjectManager() = default;

private:
	friend std::unique_ptr<GameObjectManager> std::make_unique<GameObjectManager>();
	GameObjectManager() = default;
	GameObjectManager(const GameObjectManager&) = delete;
	GameObjectManager& operator=(const GameObjectManager&) = delete;

	/**
	 * @brief 破棄保留中のオブジェクトを安全に解放・登録解除する
	 */
	void ClearPendingDestroyObjects();

	/**
	 * @brief 見えている物をまとめて描ける分と1体ずつ描く分に分ける
	 * @param visible そのビューで見えている物
	 * @param camera そのビューのカメラ。nullptr なら全部1体ずつになる
	 */
	void PrepareInstancing(const std::vector<const GameObjectRenderer::Entry*>& visible, Camera* camera);

	/**
	 * @brief 影のパス用にまとめ分けする
	 * @param visible そのライトで見えている物
	 */
	void PrepareShadowInstancing(const std::vector<const GameObjectRenderer::Entry*>& visible);

	/** @brief まとめて描いた数をこのフレームに足す */
	void CountInstanced();

private:
	static std::unique_ptr<GameObjectManager> instance_;

	// 管理しているGameObjectのリスト（非所有ポインタ）
	std::vector<GameObject*> gameObjects_;
	// 更新開始時の登録一覧。更新中の追加・削除で反復が壊れないよう、確保領域を使い回す
	std::vector<GameObject*> updateObjects_;
	// 登録解除で本体が破棄されても、ポインタを逆参照せず登録中か判定する
	std::unordered_set<GameObject*> registeredObjects_;

	// 現在描いているビューの描画対象レイヤー
	RenderLayerMask renderLayerMask_ = kRenderLayerAll;

	// 今描いているビューのビュー×プロジェクション。GameObject を直接描く経路の判定だけに使う（カメラが持つ行列。所有しない）
	const Matrix4x4* viewCullingViewProjection_ = nullptr;
	// 影を描いている間のライトの行列。ShadowMapPass が設定して戻す（LightManager が持つ行列。所有しない）
	const Matrix4x4* shadowCullingViewProjection_ = nullptr;
	// スプライト共通部。Framework が持つ（所有しない）
	SpriteCommon* spriteCommon_ = nullptr;
	// 2D スプライトを描く順の作業用。毎フレーム確保しないよう使い回す
	struct SpriteDrawItem
	{
		GameObjectComponent::ISpriteRenderableComponent* renderer = nullptr;
		int order = 0;
	};
	std::vector<SpriteDrawItem> spriteDrawList_;
	// 描く物の一覧と、ビューごとの見えている物のリスト
	GameObjectRenderer renderer_;
	// 同じモデルをまとめて1回で描く分
	GameObjectInstancing instancing_;
	// G-Buffer パスの描画設定。DeferredRenderer が持つ（所有しない）
	GBufferPipeline* gBufferPipeline_ = nullptr;
	// 影のパスの描画設定。ShadowSystem が持つ（所有しない）
	ShadowMapPipeline* shadowMapPipeline_ = nullptr;
	// 前のフレームにまとめて描いた数（全ビューの合計）
	uint32_t lastFrameInstancedCount_ = 0;
	uint32_t lastFrameInstancedGroupCount_ = 0;
	uint32_t instancedCount_ = 0;
	uint32_t instancedGroupCount_ = 0;
	uint64_t instancedCountedFrame_ = 0;
	// 半透明を距離で並べるときの作業用。毎フレーム確保しないよう使い回す
	struct TransparentEntry
	{
		IRenderable3d* object = nullptr;
		float distanceSquared = 0.0f;
	};
	std::vector<TransparentEntry> transparentEntries_;

	// 動的に作成され、マネージャーが所有するGameObjectのリスト
	std::vector<std::unique_ptr<GameObject>> dynamicGameObjects_;
	// Unregister で外した動的な GameObject。描画の途中で外されると、今のフレームのコマンドリストが
	// まだその GPU リソースを指しているので、すぐには壊さず次のフレームの頭で壊す
	std::vector<std::unique_ptr<GameObject>> pendingDestroyObjects_;

	/** @brief 次のフレームの頭で行うモデルの差し替え1件 */
	struct PendingModelChange
	{
		Guid guid;
		std::string modelName;
	};
	std::vector<PendingModelChange> pendingModelChanges_;

	// 初期化用にキャッシュされた共有システムポインタ
	Object3dCommon* cachedObject3dCommon_ = nullptr;
	LightManager* cachedLightManager_ = nullptr;
};
} // namespace KCE
