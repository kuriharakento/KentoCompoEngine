#pragma once
#include <memory>
#include <string>
#include <vector>
#include <wrl.h>
#include <d3d12.h>

#include "math/Vector3.h"
#include "math/Vector4.h"
#include "math/MatrixFunc.h"

#include "GBuffer.h"
#include "GBufferPipeline.h"
#include "LightPassPipeline.h"

namespace KCE
{
class DirectXCommon;
class SrvManager;
class LightManager;
class ShadowMapManager;
class CameraManager;
class Camera;
class FrameConstantAllocator;

/**
 * @brief ディファードレンダラークラス
 * @details G-Buffer、ライトパス、シャドウを統合管理
 */
class DeferredRenderer
{
public:
	// 最大ライト数
	static constexpr uint32_t kMaxSpotLights = 8;
	static constexpr uint32_t kMaxPointLights = 32;
	// 影を落とせるポイントライトの数。LightPass のキューブマップ(t17, t18)の数
	static constexpr uint32_t kMaxPointShadows = 2;

	/**
	 * @brief トゥーン（NPR）の全体設定。LightPass.PS.hlsl の cbuffer ToonSettings と一致させる
	 * @details 素材ごとの値（効き具合・リムの強さ）は Material 側に持つ。
	 *          ここは画面全体で共通の塗り分け方。
	 */
	struct ToonSettingsForGPU
	{
		// 明部と暗部の境界（NdotL）
		float threshold = 0.5f;
		// 境界のぼかし幅
		float softness = 0.05f;
		// リムの鋭さ
		float rimPower = 4.0f;
		float padding = 0.0f;
		// 暗部に乗算する色（rgb）。黒で落とすとアニメ調の絵では濁るため、少し色味を残す
		Vector4 shadowTint = { 0.55f, 0.5f, 0.65f, 1.0f };
		// リムの色（rgb）
		Vector4 rimColor = { 1.0f, 1.0f, 1.0f, 1.0f };
	};
	static_assert(sizeof(ToonSettingsForGPU) == 48, "ToonSettings のサイズがシェーダー側と一致しません");

	DeferredRenderer() = default;
	~DeferredRenderer();

	/** @brief トゥーンの全体設定を取得する（演出から動かすために公開） */
	ToonSettingsForGPU& GetToonSettings() { return toonSettings_; }

#ifdef USE_IMGUI
	/** @brief トゥーンの全体設定を調整するデバッグUIを登録する */
	void RegisterDebugUI();
	/** @brief デバッグUIを描画する */
	void DrawImGui();
#endif

	/**
	 * @brief 初期化する
	 * @details G-Buffer は所有しない。解像度ごとに必要になるため、
	 *          ビュー（RenderView）が持つ。ここが持つのは
	 *          全ビューで共有できるパイプラインステートと定数バッファだけ。
	 * @param dxCommon DirectXCommonへのポインタ
	 * @param srvManager SrvManagerへのポインタ
	 */
	void Initialize(DirectXCommon* dxCommon, SrvManager* srvManager);

	/**
	 * @brief G-Bufferパスを開始する
	 * @param gBuffer 描き込み先のG-Buffer
	 */
	void BeginGeometryPass(GBuffer* gBuffer);

	/**
	 * @brief G-Bufferパスを終了する
	 * @param gBuffer 対象のG-Buffer
	 */
	void EndGeometryPass(GBuffer* gBuffer);

	/**
	 * @brief ライトパスを実行する
	 * @param gBuffer 読み込むG-Buffer
	 * @param camera このビューを描くカメラ
	 * @param rtvHandle 出力先のRTVハンドル
	 * @param lightManager ライト管理
	 * @param shadowMapManager シャドウマップ管理
	 * @param allocator カメラ定数の書き込み先。nullptr なら共有バッファに書く（ビューが1つのときだけ正しい）
	 */
	void ExecuteLightPass(
		GBuffer* gBuffer,
		Camera* camera,
		D3D12_CPU_DESCRIPTOR_HANDLE rtvHandle,
		LightManager* lightManager,
		ShadowMapManager* shadowMapManager,
		FrameConstantAllocator* allocator = nullptr,
		bool transparentBackground = false
	);

	GBufferPipeline* GetGBufferPipeline() { return gBufferPipeline_.get(); }

private:
	void CreateCameraBuffer();
	/** @return ライトパスに渡すカメラ定数の GPU アドレス */
	D3D12_GPU_VIRTUAL_ADDRESS UpdateCameraBuffer(Camera* camera, FrameConstantAllocator* allocator, bool transparentBackground);
	void CreateLightBuffer();
	/**
	 * @brief ライトをGPUへ詰める。ポイントライトは、影のあるもの、次にカメラへ届きやすい順で最大 kMaxPointLights 個
	 * @return ライトパスに渡すライト定数の GPU アドレス
	 */
	D3D12_GPU_VIRTUAL_ADDRESS UpdateLightBuffer(LightManager* lightManager, ShadowMapManager* shadowMapManager, const Vector3& cameraPosition, FrameConstantAllocator* allocator);

private:
	DirectXCommon* dxCommon_ = nullptr;
	SrvManager* srvManager_ = nullptr;

	std::unique_ptr<GBufferPipeline> gBufferPipeline_;
	std::unique_ptr<LightPassPipeline> lightPassPipeline_;

	// カメラデータ
	Microsoft::WRL::ComPtr<ID3D12Resource> cameraBuffer_;
	struct CameraDataForGPU
	{
		Vector3 worldPos;
		// 1 なら、何も描かれていない画素を塗らない（アルファ 0 のまま残す）。シェーダーの transparentBackground と一致させる
		float transparentBackground;
		Matrix4x4 viewMatrix;
		Matrix4x4 projMatrix;
		Matrix4x4 invViewMatrix;
		Matrix4x4 invProjMatrix;
		float nearPlane;
		float farPlane;
		float padding1[2];
	};
	CameraDataForGPU* cameraData_ = nullptr;

	// スポットライトデータ（シェーダー用）
	struct SpotLightForGPU
	{
		Vector4 color;
		Vector3 position;
		float intensity;
		Vector3 direction;
		float distance;
		float decay;
		float cosAngle;
		float cosFalloffStart;
		int32_t shadowEnabled;
		float padding[4]; // 16バイトアライメント用パディング (全体サイズを16の倍数にするため)
		Matrix4x4 shadowViewProj;
	};

	// ポイントライトデータ（シェーダー用）
	struct PointLightForGPU
	{
		Vector4 color;
		Vector3 position;
		float intensity;
		float radius;
		float decay;
		int32_t shadowEnabled;
		float padding;
		Matrix4x4 shadowViewProj[6]; // 6面のキューブマップ
	};

	// ライトバッファ構造体
	struct LightBufferForGPU
	{
		int32_t numSpotLights;
		int32_t numPointLights;
		float padding[2];
		SpotLightForGPU spotLights[kMaxSpotLights];
		PointLightForGPU pointLights[kMaxPointLights];
	};

	Microsoft::WRL::ComPtr<ID3D12Resource> lightBuffer_;
	LightBufferForGPU* lightBufferData_ = nullptr;

	// ポイントライトを選ぶための作業領域。毎フレーム確保しないように最初に予約する
	struct PointLightCandidate
	{
		const std::string* name = nullptr; // LightManager の持ち物。ライトパスの間だけ使う（所有しない）
		const struct CPUPointLight* light = nullptr;
		bool hasShadow = false;
		float score = 0.0f; // カメラから光の届く範囲までの距離。小さいほど優先
	};
	std::vector<PointLightCandidate> pointLightCandidates_;

	// 確認用に全オブジェクトへ適用する値（デバッグUI）
	float previewToonAmount_ = 1.0f;
	float previewRimStrength_ = 0.3f;
	float previewOutlineStrength_ = 1.0f;

	// トゥーン（NPR）の全体設定
	ToonSettingsForGPU toonSettings_{};
	Microsoft::WRL::ComPtr<ID3D12Resource> toonBuffer_;
	ToonSettingsForGPU* toonData_ = nullptr;
};
} // namespace KCE
