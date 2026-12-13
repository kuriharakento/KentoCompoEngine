#pragma once

#include "base/GraphicsTypes.h"
#include "light/DirectionalLight.h"
#include "math/AABB.h"

namespace KCE
{
class Object3dCommon;
class Camera;
class LightManager;

/**
 * @brief レンダリングタイプ
 */
enum class RenderingType {
	Deferred, // ディファードレンダリング（G-Bufferパス）
	Forward,  // フォワードレンダリング（Forwardパス）
};

/** @brief 半透明は不透明と分けて奥から描くための描画キュー */
enum class RenderQueue
{
	Opaque,      //!< 不透明。深度書き込みON
	Transparent, //!< 半透明。深度書き込みOFF
};

/**
 * @brief 3D描画オブジェクトの共通インターフェース
 * @details Object3dとSkinnedObject3dの共通操作を定義する。
 *          GameObjectはこのインターフェース経由で描画オブジェクトを操作する。
 */
class IRenderable3d
{
public:
	virtual ~IRenderable3d() = default;

	// ======================================
	// ライフサイクル
	// ======================================

	/**
	 * @brief 初期化
	 * @param object3dCommon Object3dCommonへのポインタ
	 * @param camera カメラへのポインタ
	 */
	virtual void Initialize(Object3dCommon* object3dCommon, Camera* camera) = 0;

	/**
	 * @brief 更新
	 * @param deltaTime フレーム時間（秒）
	 * @param camera カメラへのポインタ
	 */
	virtual void Update(float deltaTime, Camera* camera) = 0;

	// ======================================
	// 描画
	// ======================================

	/**
	 * @brief 描画
	 */
	virtual void Draw() = 0;

	/**
	 * @brief シャドウマップ用描画
	 */
	virtual void DrawShadowOnly() = 0;

	/**
	 * @brief G-Buffer用描画
	 */
	virtual void DrawGBuffer() = 0;

	/**
	 * @brief アウトラインの殻用描画
	 * @details OutlineRenderer::BeginDraw の後に呼ぶ。既定は何も描かない（線の出ない描画物）
	 */
	virtual void DrawOutline() {}

	/**
	 * @brief G-Buffer へ描く前に必要な GPU 計算（スキニングなど）を行う
	 * @details コンピュートパイプラインを使うので、使ったときは、呼んだあとに G-Buffer のグラフィックスパイプラインを設定し直す必要がある。
	 *          Forward の Draw は描く直前に自分で計算するので、これは G-Buffer 用だけ。
	 * @return コンピュートを使ったら真（既定は何もしないので偽）
	 */
	virtual bool PrepareGBufferDraw() { return false; }

	// ======================================
	// Transform操作
	// ======================================

	/**
	 * @brief スケールの設定
	 */
	virtual void SetScale(const Vector3& scale) = 0;

	/**
	 * @brief 回転の設定
	 */
	virtual void SetRotate(const Vector3& rotate) = 0;

	/**
	 * @brief 位置の設定
	 */
	virtual void SetTranslate(const Vector3& translate) = 0;

	/**
	 * @brief スケールの取得
	 */
	virtual const Vector3& GetScale() const = 0;

	/**
	 * @brief 回転の取得
	 */
	virtual const Vector3& GetRotate() const = 0;

	/**
	 * @brief 位置の取得
	 */
	virtual const Vector3& GetTranslate() const = 0;

	/**
	 * @brief ワールド行列の取得
	 */
	virtual Matrix4x4 GetWorldMatrix() const = 0;

	/**
	 * @brief ワールド行列の更新
	 */
	virtual void UpdateWorldMatrix() = 0;

	/**
	 * @brief 外部ワールド行列を使用した行列の更新
	 */
	virtual void UpdateMatrixWithWorld(const Matrix4x4& worldMatrix, Camera* camera) = 0;

	// ======================================
	// ライト/カメラ設定
	// ======================================

	/**
	 * @brief カメラの設定
	 */
	virtual void SetCamera(Camera* camera) = 0;

	/**
	 * @brief ライトマネージャーの設定
	 */
	virtual void SetLightManager(LightManager* lightManager) = 0;

	/**
	 * @brief ディレクショナルライトの設定
	 */
	virtual void SetDirectionalLight(const DirectionalLight& light) = 0;

	// ======================================
	// マテリアル操作
	// ======================================

	/**
	 * @brief 色の設定
	 */
	virtual void SetColor(const Vector4& color) = 0;

	/**
	 * @brief 色の取得
	 */
	virtual Vector4 GetColor() const = 0;

	/**
	 * @brief ライティングの有効/無効の設定
	 */
	virtual void SetEnableLighting(bool enable) = 0;

	/**
	 * @brief ライティングの有効/無効の取得
	 */
	virtual bool IsEnableLighting() const = 0;

	// ======================================
	// レンダリングタイプ操作
	// ======================================

	/**
	 * @brief レンダリングタイプの取得
	 */
	/**
	 * @brief トゥーンの効き具合を設定する
	 * @details NPR シェーディング（SEQUENCER_PLAN 7.1）。0 で従来のライティング、1 で完全なトゥーン。
	 * @param amount 効き具合（0〜1）
	 */
	virtual void SetToonAmount(float amount) { (void)amount; }

	/**
	 * @brief リムライトの強さを設定する
	 * @param strength 強さ（0 で無効）
	 */
	virtual void SetRimStrength(float strength) { (void)strength; }

	/**
	 * @brief アウトラインの強さを設定する
	 * @details ディファードで描くオブジェクトにだけ効く。
	 * @param strength 強さ（0 で無効）
	 */
	virtual void SetOutlineStrength(float strength) { (void)strength; }

	/**
	 * @brief アウトラインの強さの取得（最初のマテリアル）
	 */
	virtual float GetOutlineStrength() const { return 0.0f; }

	virtual RenderQueue GetRenderQueue() const = 0;
	virtual void SetRenderQueue(RenderQueue queue) = 0;

	virtual RenderingType GetRenderingType() const = 0;

	/**
	 * @brief モデルのローカルの境界箱（視錐台カリング用）
	 * @param outBounds 受け取り先
	 * @return 持っていれば真。偽なら省かずに必ず描く
	 */
	virtual bool TryGetLocalBounds(AABB& outBounds) const { (void)outBounds; return false; }

	/**
	 * @brief レンダリングタイプの設定
	 */
	virtual void SetRenderingType(RenderingType type) = 0;
};
} // namespace KCE
