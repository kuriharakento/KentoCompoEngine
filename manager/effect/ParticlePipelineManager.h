#pragma once
#include <wrl.h>
#include <d3d12.h>
#include <unordered_map>
#include <string>
#include <dxcapi.h>

#include "math/BlendMode.h"

namespace KCE
{
class DirectXCommon;

/**
 * @brief パーティクル用パイプラインマネージャークラス
 * @details ブレンドモード別のパイプラインステートを管理する
 *          Alpha、Additive、Multiply等の各ブレンドモードに対応した
 *          パイプラインステートを生成・保持する
 */
class ParticlePipelineManager
{
public:
    /// パーティクル描画用ルートシグネチャのビュー定数（ParticleViewConstants）のスロット
    static constexpr UINT kRootParamViewConstants = 5;
    /// ディゾルブ設定（DissolveConstants）のスロット（PS の b1）
    static constexpr UINT kRootParamDissolveConstants = 3;
    /// ディゾルブ用ノイズテクスチャのスロット（PS の t2）
    static constexpr UINT kRootParamDissolveNoise = 6;
    /// UVスクロールとカラーランプ設定（LookConstants）のスロット（PS の b2）
    static constexpr UINT kRootParamLookConstants = 7;
    /// カラーランプ用テクスチャのスロット（PS の t3）
    static constexpr UINT kRootParamColorRamp = 8;
    /// ビュー定数（ParticleViewConstants）をピクセルシェーダーにも見せるスロット（PS の b3）
    static constexpr UINT kRootParamSceneView = 9;
    /// シーン深度のスロット（PS の t4）。Soft Particle が使う
    static constexpr UINT kRootParamSceneDepth = 10;
    /// 撮影したシーンカラーのスロット（PS の t5）。Distortion が使う
    static constexpr UINT kRootParamSceneColor = 11;
    /// Distortion の NormalMap 用テクスチャのスロット（PS の t6）
    static constexpr UINT kRootParamDistortionTexture = 12;

    ParticlePipelineManager() = default;  // コンストラクタ
    ~ParticlePipelineManager() = default; // デストラクタ

    /**
     * @brief 初期化処理
     * @param dxCommon DirectXCommonへのポインタ
     * @details ルートシグネチャと各ブレンドモードのパイプラインステートを生成する
     */
    void Initialize(DirectXCommon* dxCommon);

    /**
     * @brief パイプラインステートの取得
     * @param mode 取得したいブレンドモード
     * @return 指定されたブレンドモードのパイプラインステート
     */
	ID3D12PipelineState* GetPipelineState(BlendMode mode, bool bloomEnabled = false) const;
	void SetSelectiveBloomOutputEnabled(bool enabled) { selectiveBloomOutputEnabled_ = enabled; }
	/** @brief 画面の出力先（8bit）へ描く間だけ true。2D の Sprite パーティクルが使う PSO を切り替える */
	void SetDisplayOutputEnabled(bool enabled) { displayOutputEnabled_ = enabled; }
	bool IsDisplayOutputEnabled() const { return displayOutputEnabled_; }
	/** @return 画面の出力先へ描く用の PSO。深度は使わない */
	ID3D12PipelineState* GetDisplayPipelineState(BlendMode mode) const;

	/**
	 * @brief いま描いているビューのシーン深度のSRVを設定する
	 * @param srvIndex 深度SRVのインデックス。SrvManager::kInvalidSrvIndex でシーン深度なし
	 * @details パーティクルを描くパスが、描く直前に設定し、描いた直後に解除する。
	 *          深度は「深度テスト＋シェーダー読み取り」の状態で、リードオンリーDSVを結んでいる間だけ有効。
	 */
	void SetSceneDepthSrvIndex(uint32_t srvIndex) { sceneDepthSrvIndex_ = srvIndex; }
	bool HasSceneDepth() const { return sceneDepthSrvIndex_ != kInvalidSceneDepthSrv; }
	uint32_t GetSceneDepthSrvIndex() const { return sceneDepthSrvIndex_; }
	static constexpr uint32_t kInvalidSceneDepthSrv = 0xFFFFFFFFu;

	/**
	 * @brief いま描いているビューの、描画前に撮ったシーンカラーのSRVを設定する
	 * @param srvIndex シーンカラーSRVのインデックス。kInvalidSceneDepthSrv でなし
	 * @details 設定と解除は SetSceneDepthSrvIndex と同じ。Distortion のときだけ使う。
	 */
	void SetSceneColorSrvIndex(uint32_t srvIndex) { sceneColorSrvIndex_ = srvIndex; }
	bool HasSceneColor() const { return sceneColorSrvIndex_ != kInvalidSceneDepthSrv; }
	uint32_t GetSceneColorSrvIndex() const { return sceneColorSrvIndex_; }

    /**
     * @brief ルートシグネチャの取得
     * @return ルートシグネチャへのポインタ
     */
    ID3D12RootSignature* GetRootSignature() const { return rootSignature_.Get(); }

    //===== リボン用パイプライン =====//

    /**
     * @brief リボン用パイプラインステートの取得
     * @param mode ブレンドモード
     * @return リボン用パイプラインステート
     */
    ID3D12PipelineState* GetRibbonPipelineState(BlendMode mode, bool bloomEnabled = false) const;

    /**
     * @brief リボン用ルートシグネチャの取得
     * @return リボン用ルートシグネチャ
     */
    ID3D12RootSignature* GetRibbonRootSignature() const { return ribbonRootSignature_.Get(); }
	double GetPrewarmMilliseconds() const { return prewarmMilliseconds_; }
	uint32_t GetPsoCreationCount() const { return psoCreationCount_; }

private:
    /**
     * @brief ルートシグネチャの生成
     */
    void CreateRootSignature();

    /**
     * @brief グラフィックスパイプラインステートの生成
     * @param mode 生成するブレンドモード
     */
	void CreateGraphicsPipelineState(BlendMode mode, bool bloomEnabled, bool bloomTargetEnabled, bool displayOutput = false);

    /**
     * @brief リボン用ルートシグネチャの生成
     */
    void CreateRibbonRootSignature();

    /**
     * @brief リボン用パイプラインステートの生成
     * @param mode ブレンドモード
     */
	void CreateRibbonPipelineState(BlendMode mode, bool bloomEnabled, bool bloomTargetEnabled);

    Microsoft::WRL::ComPtr<ID3D12RootSignature> rootSignature_; // ルートシグネチャ
    std::unordered_map<BlendMode, Microsoft::WRL::ComPtr<ID3D12PipelineState>> pipelines_; // ブレンドモード別パイプラインステート
    std::unordered_map<BlendMode, Microsoft::WRL::ComPtr<ID3D12PipelineState>> bloomPipelines_;
	std::unordered_map<BlendMode, Microsoft::WRL::ComPtr<ID3D12PipelineState>> singleTargetPipelines_;
	std::unordered_map<BlendMode, Microsoft::WRL::ComPtr<ID3D12PipelineState>> displayPipelines_;
	bool displayOutputEnabled_ = false;

    // リボン用パイプライン
    Microsoft::WRL::ComPtr<ID3D12RootSignature> ribbonRootSignature_;
    std::unordered_map<BlendMode, Microsoft::WRL::ComPtr<ID3D12PipelineState>> ribbonPipelines_;
    std::unordered_map<BlendMode, Microsoft::WRL::ComPtr<ID3D12PipelineState>> ribbonBloomPipelines_;
	std::unordered_map<BlendMode, Microsoft::WRL::ComPtr<ID3D12PipelineState>> ribbonSingleTargetPipelines_;

	DirectXCommon* dxCommon_ = nullptr; // DirectXCommonへのポインタ
	Microsoft::WRL::ComPtr<IDxcBlob> particleVertexShader_;
	Microsoft::WRL::ComPtr<IDxcBlob> particlePixelShader_;
	Microsoft::WRL::ComPtr<IDxcBlob> particleSingleTargetPixelShader_;
	Microsoft::WRL::ComPtr<IDxcBlob> ribbonVertexShader_;
	Microsoft::WRL::ComPtr<IDxcBlob> ribbonPixelShader_;
	Microsoft::WRL::ComPtr<IDxcBlob> ribbonSingleTargetPixelShader_;
	double prewarmMilliseconds_ = 0.0;
	// 既定は単一RT。選択的ブルームでMRTを張る側が明示的に有効化する
	bool selectiveBloomOutputEnabled_ = false;
	uint32_t sceneDepthSrvIndex_ = kInvalidSceneDepthSrv; ///< 描画中ビューのシーン深度SRV（無いときは無効値）
	uint32_t sceneColorSrvIndex_ = kInvalidSceneDepthSrv; ///< 描画中ビューの撮影したシーンカラーSRV（無いときは無効値）
	uint32_t psoCreationCount_ = 0;
};
} // namespace KCE
