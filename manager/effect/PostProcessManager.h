#pragma once
#include <array>
#include <memory>
#include <wrl.h>
#include <d3d12.h>
#include <dxcapi.h>
#include <string>

// effects
#include "effects/postprocess/BloomEffect.h"
#include "effects/postprocess/CRTEffect.h"
#include "effects/postprocess/ColorGradingEffect.h"
#include "effects/postprocess/DiffusionEffect.h"
#include "effects/postprocess/GaussianBlurEffect.h"
#include "effects/postprocess/GrayscaleEffect.h"
#include "effects/postprocess/NoiseEffect.h"
#include "effects/postprocess/RadialBlurEffect.h"
#include "effects/postprocess/TonemapEffect.h"
#include "effects/postprocess/VignetteEffect.h"

namespace KCE
{
class DirectXCommon;
class SrvManager;
class RenderTexture;

/**
 * @brief ポストプロセスマネージャークラス
 * @details 各種ポストプロセスエフェクトの管理と描画を行う
 *          Bloomエフェクトのマルチパス処理（明るい部分の抽出→ブラー→合成）に対応
 *          Grayscale、Vignette、Noise、CRTエフェクトもサポート
 */
class PostProcessManager
{
public:
    /**
     * @brief コンストラクタ
     */
    PostProcessManager();

    /**
     * @brief デストラクタ
     */
    ~PostProcessManager();

    /**
     * @brief 初期化処理
     * @param dxCommon DirectXCommonへのポインタ
     * @param srvManager SRVマネージャーへのポインタ
     * @param vsPath 頂点シェーダーのパス
     * @param psPath ピクセルシェーダーのパス
     */
    void Initialize(DirectXCommon* dxCommon, SrvManager* srvManager, const std::wstring& vsPath, const std::wstring& psPath, uint32_t width, uint32_t height);

    /**
     * @brief 描画処理
     * @param inputTexture 入力テクスチャ
     * @details ブルームが有効な場合はマルチパス処理、それ以外はシングルパス処理を行う
     */
    void Draw(RenderTexture* inputTexture, RenderTexture* outputRT = nullptr, RenderTexture* selectiveBloomSource = nullptr);

    /**
     * @brief ブルームが有効か
     * @return 有効なら true
     */
    bool IsBloomEnabled() const { return bloomEffect_ && bloomEffect_->IsEnabled(); }

    /**
     * @brief 選択的ブルームが有効か
     * @return 有効なら true
     * @details 明るさで拾うのではなく、発光用のRTに書かれたものだけをぼかす。
     *          ブルーム自体が切れていれば false。
     */
    bool IsSelectiveBloomEnabled() const { return IsBloomEnabled() && selectiveBloomModeEnabled_; }

    /**
     * @brief 選択的ブルームの有効無効を切り替える
     * @param enabled 有効にするなら true
     */
    void SetSelectiveBloomModeEnabled(bool enabled) { selectiveBloomModeEnabled_ = enabled; }

    /**
     * @brief ブライトパスレンダリング
     * @param inputTexture 入力テクスチャ
     * @param outputRT 出力レンダーターゲット
     * @details 明るい部分（閾値以上）を抽出する
     */
    void RenderBrightPass(RenderTexture* inputTexture, RenderTexture* outputRT);

    /**
     * @brief ブラーパスレンダリング
     * @param inputTexture 入力テクスチャ
     * @param outputRT 出力レンダーターゲット
     * @param horizontal 水平方向ブラーの場合true、垂直方向の場合false
     */
    void RenderBlurPass(RenderTexture* inputTexture, RenderTexture* outputRT, bool horizontal);

    /**
     * @brief 最終合成レンダリング
     * @param sceneTexture シーンテクスチャ
     * @param bloomTexture ブルームテクスチャ
     * @details シーンとブルームを合成して最終出力を生成する
     */
    void RenderFinalComposite(RenderTexture* sceneTexture, RenderTexture* bloomTexture, RenderTexture* outputRT = nullptr);

    /**
     * @brief ポストプロセスをリサイズする。
     * @param width 新しい幅
     * @param height 新しい高さ
     */
    /**
     * @brief 最後の合成の出力先の大きさを、メインの画面と別にする（カメラプレビューなどの小さい出力先へ描くとき）
     * @details Draw の前に呼び、Draw の後に ClearOutputSizeOverride で戻す。ブルームの途中の画像はメインの大きさのまま
     */
    void SetOutputSizeOverride(uint32_t width, uint32_t height);
    void ClearOutputSizeOverride() { useOutputOverride_ = false; }

    /**
     * @brief エフェクトをすべて省いて、素のシーンを出す（トーンマップだけは、HDR を画面に出すために残す）
     * @details エディタで、カメラを動かすときにエフェクトが気を散らさないようにするためのもの。
     *          定数バッファは1つなので、同じフレームの、ほかのビューのポストエフェクトも省かれる
     */
    void SetEffectsBypass(bool bypass) { effectsBypass_ = bypass; }
    bool IsEffectsBypass() const { return effectsBypass_; }

    void Resize(uint32_t width, uint32_t height);

    /**
     * @brief シェーダーを再コンパイルしてパイプラインを作り直す
     *
     * @details ホットリロードから呼ばれる。コンパイルに失敗した場合は
     *          既存のパイプラインを一切触らずに偽を返す。
     *          作りかけの状態で差し替えると絵が消えてしまう。
     *
     * @param outError 失敗理由の出力先
     * @return 全てのシェーダーのコンパイルに成功したら真
     */
    bool ReloadShaders(std::string& outError);

    /**
     * @brief 保存した設定（editor_settings.json）を、この項目へ戻す登録をする
     * @details ImGui の有無に関わらず呼ぶこと。Release でも、保存した値を読み込む
     */
    void RegisterSettings();

#ifdef USE_IMGUI
    /**
     * @brief デバッグUIを登録する
     * @details トーンマップの露出やブルームの閾値は、実際の絵を見ながらでないと
     *          決められないため、調整用のUIを用意する。
     */
    void RegisterDebugUI();

    /**
     * @brief デバッグUIを描画する
     */
    void DrawImGui();
#endif

    std::unique_ptr<GrayscaleEffect> grayscaleEffect_; // グレースケールエフェクト
    std::unique_ptr<VignetteEffect> vignetteEffect_;   // ビネットエフェクト
    std::unique_ptr<NoiseEffect> noiseEffect_;         // ノイズエフェクト
    std::unique_ptr<CRTEffect> crtEffect_;             // CRTエフェクト
    std::unique_ptr<BloomEffect> bloomEffect_;         // ブルームエフェクト
    std::unique_ptr<TonemapEffect> tonemapEffect_;     // トーンマップ（HDR→LDR）
	std::unique_ptr<GaussianBlurEffect> gaussianBlurEffect_;
	std::unique_ptr<DiffusionEffect> diffusionEffect_;
	std::unique_ptr<RadialBlurEffect> radialBlurEffect_;
	std::unique_ptr<ColorGradingEffect> colorGradingEffect_;

    /** @brief ブルームの縮小で、最初の段にだけ掛ける処理。BloomDownsample.PS.hlsl の prefilter と揃える */
    static constexpr int kBloomPrefilterNone = 0;
    static constexpr int kBloomPrefilterAverage = 1;
    static constexpr int kBloomPrefilterThreshold = 2;
    /** @brief ブルームのミップ段数。1段目は画面の半分 */
    static constexpr size_t kBloomMipCount = 6;

    /** @brief ブルームの各パスへ渡すルート定数 */
    struct BloomPassParams
    {
        Vector2 texelSize;   // 読む側の1テクセル
        float threshold;
        float knee;
        float scatter;       // 拡大で小さい画像を混ぜる割合
        int prefilter;
    };

    /** @brief ブルームの描画先（ミップ）を作る。すでにあれば大きさを作り直す */
    void CreateBloomMips(uint32_t width, uint32_t height);
    /** @brief source を読んで target へ1パス描く */
    void RenderBloomPass(RenderTexture* source, RenderTexture* target, ID3D12PipelineState* pso, BloomPassParams params, bool clearTarget);
    /** @brief ブルーム用のパイプラインを作る。blend なら描画先とアルファで混ぜる */
    bool CreateBloomPipelineState(IDxcBlob* vs, IDxcBlob* ps, bool blend, Microsoft::WRL::ComPtr<ID3D12PipelineState>& outPSO);

private:
    /**
     * @brief 定数バッファの作成
     */
    void CreateConstantBuffer();

    /**
     * @brief 定数バッファの更新
     */
    void UpdateConstantBuffer();

    /**
     * @brief パイプラインのセットアップ
     * @param vsPath 頂点シェーダーのパス
     * @param psPath ピクセルシェーダーのパス
     */
    void SetupPipeline(const std::wstring& vsPath, const std::wstring& psPath);

    /**
     * @brief ブルーム用パイプラインの作成
     */
    void CreateBloomPipelines();

    /**
     * @brief シングルパスレンダリング
     * @param inputTexture 入力テクスチャ
     */
    void RenderSinglePass(RenderTexture* inputTexture, RenderTexture* outputRT = nullptr);

    /**
     * @brief ブルーム付きレンダリング
     * @param inputTexture 入力テクスチャ
     */
    void RenderWithBloom(RenderTexture* inputTexture, RenderTexture* outputRT = nullptr, RenderTexture* selectiveBloomSource = nullptr);

private:
    DirectXCommon* dxCommon_ = nullptr;  // DirectXCommonへのポインタ
    SrvManager* srvManager_ = nullptr;   // SRVマネージャーへのポインタ

    // ビューポートとシザー矩形の設定
    // 最後の合成の出力先が、メインの画面と違う大きさのとき（カメラプレビューなど）の、ビューポート。0 なら使わない
    D3D12_VIEWPORT outputViewportOverride_ = {};
    D3D12_RECT outputScissorOverride_ = {};
    bool useOutputOverride_ = false;
    bool effectsBypass_ = false;
    /** @brief effectsBypass_ のとき、トーンマップ以外のエフェクトを params_ から外す */
    void ApplyEffectsBypass();
    D3D12_VIEWPORT viewport_ = {};
	D3D12_RECT scissorRect_ = {};

    // パイプライン関連
    Microsoft::WRL::ComPtr<ID3D12RootSignature> rootSignature_;      // ルートシグネチャ
    Microsoft::WRL::ComPtr<ID3D12PipelineState> pipelineState_;      // パイプラインステート
    Microsoft::WRL::ComPtr<ID3D12RootSignature> singlePassRootSignature_; // シングルパス用ルートシグネチャ
    Microsoft::WRL::ComPtr<ID3D12PipelineState> singlePassPSO_;      // シングルパス用パイプラインステート
    Microsoft::WRL::ComPtr<ID3D12Resource> constantBuffer_;          // 定数バッファ
	Microsoft::WRL::ComPtr<ID3D12RootSignature> bloomRootSignature_; // ブルーム用ルートシグネチャ
    Microsoft::WRL::ComPtr<ID3D12PipelineState> downsamplePSO_;      // ブルームの縮小
    Microsoft::WRL::ComPtr<ID3D12PipelineState> upsamplePSO_;        // ブルームの拡大
    std::array<std::unique_ptr<RenderTexture>, kBloomMipCount> bloomMips_; // [0] が最も大きく、合成に使う

    std::wstring vsPath_;  // 最終合成の頂点シェーダーのパス（ホットリロード用）
    std::wstring psPath_;  // 最終合成のピクセルシェーダーのパス（ホットリロード用）

    // 選択的ブルームを使うか。既定はOFF。ONにすると明るさで拾う通常のブルームは
    // 効かなくなり、発光を有効にしたものだけが光る
    bool selectiveBloomModeEnabled_ = false;

    PostEffectParams params_;    // 現在のエフェクトパラメータ
    PostEffectParams preParams_; // 前フレームのエフェクトパラメータ

    
};
} // namespace KCE
