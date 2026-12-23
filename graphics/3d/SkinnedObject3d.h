#pragma once
#include <wrl.h>
#include <d3d12.h>
#include <string>
#include <memory>

// base
#include "base/GraphicsTypes.h"
// graphics
#include "SkinnedModel.h"
#include "SkinningCompute.h"
#include "IRenderable3d.h"
// animation
#include "animation/Animator.h"
// light
#include "light/DirectionalLight.h"
// camera
#include "base/Camera.h"

namespace KCE
{
class Object3dCommon;
class SrvManager;
class LightManager;

/**
 * @brief スキニング3Dオブジェクトクラス
 * @details スケルタルアニメーション付きの3Dモデルを管理・描画する
 *          IRenderable3dインターフェースを実装し、GameObjectから透過的に使用可能
 */
class SkinnedObject3d : public IRenderable3d
{
public:
	~SkinnedObject3d() override;

	/**
	 * @brief 初期化（インターフェース実装）
	 * @param object3dCommon Object3dCommonへのポインタ
	 * @param camera カメラへのポインタ（省略可）
	 */
	void Initialize(Object3dCommon* object3dCommon, Camera* camera = nullptr) override;

	/**
	 * @brief 更新（インターフェース実装）
	 * @param deltaTime フレーム時間（秒）
	 * @param camera カメラへのポインタ
	 */
	void Update(float deltaTime, Camera* camera) override;

	/**
	 * @brief スキニング計算の実行
	 * @details コンピュートシェーダーによる頂点変形を行う
	 */
	void DispatchSkinning();

	/**
	 * @brief 描画
	 */
	void Draw() override;

	/**
	 * @brief シャドウマップ用描画（インターフェース実装）
	 */
	void DrawShadowOnly() override;

	/**
	 * @brief G-Buffer用描画（インターフェース実装）
	 */
	void DrawGBuffer() override;
	void DrawOutline() override;

	/**
	 * @brief G-Buffer へ描く前に、スキニング（頂点の変形）を計算する
	 * @details Forward の Draw は描く直前に DispatchSkinning を呼ぶが、DrawGBuffer は呼ばないので、
	 *          呼び出し側がまとめて先に呼ぶ。コンピュートパイプラインに切り替わるので、呼んだあとは G-Buffer のパイプラインを設定し直すこと
	 * @return 計算したら真
	 */
	bool PrepareGBufferDraw() override;

	/**
	 * @brief ワールド行列の更新（インターフェース実装）
	 */
	void UpdateWorldMatrix() override;

	/**
	 * @brief 外部ワールド行列を使用した行列の更新（インターフェース実装）
	 */
	void UpdateMatrixWithWorld(const Matrix4x4& worldMatrix, Camera* camera) override;

public: // アニメーション関連
	/**
	 * @brief アニメーションの再生
	 * @param animationIndex アニメーションインデックス
	 * @param loop ループ再生するか
	 * @param fadeSec 今の動きから何秒かけて移るか。0以下ならすぐ切り替える
	 */
	void PlayAnimation(uint32_t animationIndex, bool loop = true, float fadeSec = 0.0f);

	/**
	 * @brief アニメーション名で再生
	 * @param animationName アニメーション名
	 * @param loop ループ再生するか
	 * @param fadeSec 今の動きから何秒かけて移るか。0以下ならすぐ切り替える
	 */
	void PlayAnimation(const std::string& animationName, bool loop = true, float fadeSec = 0.0f);

	/**
	 * @brief アニメーション名で、再生中でも頭から出し直す
	 * @param animationName アニメーション名
	 * @param loop ループ再生するか
	 * @param fadeSec 今の動きから何秒かけて移るか。0以下ならすぐ切り替える
	 */
	void RestartAnimation(const std::string& animationName, bool loop = true, float fadeSec = 0.0f);

	/**
	 * @brief アニメーションの停止
	 */
	void StopAnimation();

	/**
	 * @brief アニメーションが再生中か
	 */
	bool IsAnimationPlaying() const;

	/**
	 * @brief 特定ボーンのワールド行列を取得（ボーンアタッチ用）
	 * @param boneName ボーン名
	 * @return ボーンのワールド変換行列
	 */
	Matrix4x4 GetBoneWorldMatrix(const std::string& boneName) const;

	/**
	 * @brief アニメーターへのアクセス
	 */
	Animator* GetAnimator() { return &animator_; }

public: // アクセッサ
	/**
	 * @brief モデルの設定（ムーブ）
	 * @param model スキニングモデル
	 */
	void SetModel(std::unique_ptr<SkinnedModel> model);

	/**
	 * @brief モデルの設定（ファイルパスから）
	 * @param filePath モデルのファイルパス（フォルダ名）
	 * @param modelType モデルファイルの拡張子（デフォルト: ".gltf"）
	 */
	void SetModel(const std::string& filePath, const std::string& modelType = ".gltf");

	/**
	 * @brief モデルの取得
	 */
	SkinnedModel* GetModel() const { return model_.get(); }

	/**
	 * @brief カメラの設定
	 */
	void SetCamera(Camera* camera) override { camera_ = camera; }

	/**
	 * @brief ライトマネージャーの設定
	 */
	void SetLightManager(LightManager* lightManager) override { lightManager_ = lightManager; }

	/**
	 * @brief スケールの設定
	 */
	void SetScale(const Vector3& scale) override { transform_.scale = scale; }

	/**
	 * @brief 回転の設定
	 */
	void SetRotate(const Vector3& rotate) override { transform_.rotate = rotate; }

	/**
	 * @brief 位置の設定
	 */
	void SetTranslate(const Vector3& translate) override { transform_.translate = translate; }

	/**
	 * @brief スケールの取得
	 */
	const Vector3& GetScale() const override { return transform_.scale; }

	/**
	 * @brief 回転の取得
	 */
	const Vector3& GetRotate() const override { return transform_.rotate; }

	/**
	 * @brief 位置の取得
	 */
	const Vector3& GetTranslate() const override { return transform_.translate; }

	/**
	 * @brief ワールド行列の取得
	 */
	Matrix4x4 GetWorldMatrix() const override { return worldMatrix_; }

	/**
	 * @brief 色の設定
	 */
	void SetColor(const Vector4& color) override;

	/**
	 * @brief 色の取得
	 */
	Vector4 GetColor() const override;

	/**
	 * @brief ライティングの有効/無効の設定
	 */
	void SetEnableLighting(bool enable) override;
	void SetToonAmount(float amount) override { if (model_) model_->SetToonAmount(amount); }
	void SetRimStrength(float strength) override { if (model_) model_->SetRimStrength(strength); }
	void SetOutlineStrength(float strength) override { if (model_) model_->SetOutlineStrength(strength); }
	float GetOutlineStrength() const override { return model_ ? model_->GetOutlineStrength() : 0.0f; }

	/**
	 * @brief ライティングの有効/無効の取得
	 */
	bool IsEnableLighting() const override;

	/**
	 * @brief レンダリングタイプの取得
	 */
	RenderQueue GetRenderQueue() const override { return renderQueue_; }
	void SetRenderQueue(RenderQueue queue) override { renderQueue_ = queue; }

	RenderingType GetRenderingType() const override { return renderingType_; }

	// TryGetLocalBounds は上書きしない（常に描く）。スキンメッシュはボーンの行列で拡大・移動されることがあり、
	// バインドポーズの頂点の範囲では実際に描かれる位置を囲めず、見えているキャラを消してしまうため

	/**
	 * @brief レンダリングタイプの設定
	 */
	void SetRenderingType(RenderingType type) override { renderingType_ = type; }

	/**
	 * @brief 反射強度の設定
	 */
	void SetShininess(float shininess);

	/**
	 * @brief ディレクショナルライト全体の設定
	 */
	void SetDirectionalLight(const DirectionalLight& light) override { directionalLight_ = light; }

	/**
	 * @brief ディレクショナルライトの色を設定
	 */
	void SetDirectionalLightColor(const Vector4& color) { directionalLight_.color = color; }

	/**
	 * @brief ディレクショナルライトの向きを設定
	 */
	void SetDirectionalLightDirection(const Vector3& direction) { directionalLight_.direction = direction; }

	/**
	 * @brief ディレクショナルライトの強度を設定
	 */
	void SetDirectionalLightIntensity(float intensity) { directionalLight_.intensity = intensity; }

private:
	bool AllocateViewConstants(D3D12_GPU_VIRTUAL_ADDRESS& transformAddress, D3D12_GPU_VIRTUAL_ADDRESS* cameraAddress);
	/**
	 * @brief 座標変換行列の更新
	 */
	void UpdateTransform();

	/**
	 * @brief 描画リソースの作成
	 */
	void CreateDrawResources();

private:
	// Object3dCommonへのポインタ
	Object3dCommon* object3dCommon_ = nullptr;

	// スキニングモデル
	std::unique_ptr<SkinnedModel> model_;

	// アニメーター
	Animator animator_;

	// スキニング計算用
	std::unique_ptr<SkinningCompute> skinningCompute_;

	// トランスフォーム
	Transform transform_;

	// ワールド行列
	Matrix4x4 worldMatrix_;

	// カメラ
	Camera* camera_ = nullptr;

	// WVP行列リソース
	Microsoft::WRL::ComPtr<ID3D12Resource> wvpResource_;
	TransformationMatrix* wvpData_ = nullptr;

	// カメラ情報リソース
	Microsoft::WRL::ComPtr<ID3D12Resource> cameraResource_;
	CameraForGPU* cameraData_ = nullptr;

	// ディレクショナルライト
	DirectionalLight directionalLight_;
	Microsoft::WRL::ComPtr<ID3D12Resource> directionalLightResource_;
	DirectionalLight* directionalLightData_ = nullptr;

	// ライトマネージャー
	LightManager* lightManager_ = nullptr;

	// レンダリングタイプ
	RenderQueue renderQueue_ = RenderQueue::Opaque;
	RenderingType renderingType_ = RenderingType::Deferred;
};
} // namespace KCE
