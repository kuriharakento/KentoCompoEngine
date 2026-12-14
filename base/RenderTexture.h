#pragma once  

#include <wrl.h>
#include <d3d12.h>  
#include <cstdint>
#include "math/Vector4.h"

namespace KCE
{
class DirectXCommon;
class SrvManager;

/**
 * @brief レンダーテクスチャクラス
 */
class RenderTexture  
{  
public:
    RenderTexture() = default;
    /** @brief SRV の番号を SrvManager に返す。SrvManager はこれより長く生きる前提 */
    ~RenderTexture();
    // 番号を二重に返さないよう、コピーはしない
    RenderTexture(const RenderTexture&) = delete;
    RenderTexture& operator=(const RenderTexture&) = delete;

    /**
     * @brief 初期化
     * @param dxCommon DirectXCommonへのポインタ
     * @param srvManager SrvManagerへのポインタ
     * @param width テクスチャの幅
     * @param height テクスチャの高さ
     * @param format テクスチャフォーマット
     * @param clearColor クリアカラー
     */
    void Initialize(DirectXCommon* dxCommon, SrvManager* srvManager, uint32_t width, uint32_t height, DXGI_FORMAT format, const Vector4& clearColor);

    /**
     * @brief レンダーテクスチャをリサイズする。
     * @param width 新しい幅
     * @param height 新しい高さ
     */
    void Resize(uint32_t width, uint32_t height);

    /**
     * @brief レンダリング開始
     * @param clear false なら前の中身を残す（重ねて描くとき）
     */
    void BeginRender(bool clear = true);

    /**
     * @brief 描画先として使える状態にしてクリアだけする
     * @details BeginRender と違ってレンダーターゲットのバインドはしない。
     *          MRT の2枚目のように、呼ぶ側がまとめてバインドしたい場合に使う。
     */
    void PrepareAsRenderTarget();

    /**
     * @brief レンダリング終了
     */
    void EndRender();

    /**
     * @brief 別のレンダーテクスチャの中身をコピーして、シェーダーで読める状態にする
     * @param source コピー元。コピー後は元の状態に戻す。大きさと形式は同じであること
     * @details Distortion のように、描画中のシーンカラーを読みたいときの撮影用。
     *          コピー先は PIXEL_SHADER_RESOURCE になる。
     */
    void CopyFrom(RenderTexture& source);

    /**
     * @brief ImGui用の描画前処理
     */
	void PreDrawForImGui();

    /**
     * @brief ImGui用の描画後処理
     */
	void PostDrawForImGui();


public:
    /**
     * @brief リソースを取得
     * @return テクスチャリソースへのポインタ
     */
    ID3D12Resource* GetResource() const { return texture_.Get(); }

    /**
     * @brief GPUディスクリプタハンドルを取得
     * @return GPUディスクリプタハンドル
     */
    D3D12_GPU_DESCRIPTOR_HANDLE GetGPUHandle() const;

    /**
     * @brief アルファを 1 として読む GPU ディスクリプタハンドルを取得
     * @details ImGui::Image は透明度で下の窓と混ぜて描くので、ゲームの絵を貼るときはこちらを使う。
     *          使わないと、エディタの背景色で絵の明るさが変わる
     */
    D3D12_GPU_DESCRIPTOR_HANDLE GetOpaqueGPUHandle() const;

    /**
     * @brief CPUディスクリプタハンドルを取得
     * @return CPUディスクリプタハンドル
     */
    D3D12_CPU_DESCRIPTOR_HANDLE GetCPUHandle() const;

    /**
     * @brief RTVハンドルを取得
     * @return RTVハンドル
     */
    D3D12_CPU_DESCRIPTOR_HANDLE GetRTVHandle() const { return rtvHandle_; }

    /**
     * @brief SRVインデックスを取得

     * @return SRVインデックス
     */
    uint32_t GetSRVIndex() const { return srvIndex_; }

private:
    // DirectXCommonへのポインタ
    DirectXCommon* dxCommon_ = nullptr;
    // SrvManagerへのポインタ
    SrvManager* srvManager_ = nullptr;
    // テクスチャリソース
    Microsoft::WRL::ComPtr<ID3D12Resource> texture_;
    // RTV用ディスクリプタヒープ
    Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> rtvHeap_;
    // RTVハンドル
    D3D12_CPU_DESCRIPTOR_HANDLE rtvHandle_{};
    // SRVインデックス
    uint32_t srvIndex_ = 0;
    // アルファを 1 として読む SRV の番号。貼る側が使う
    uint32_t opaqueSrvIndex_ = 0;
    // opaqueSrvIndex_ の SRV を、今のリソースに合わせて作る
    void CreateOpaqueSrv();
    // テクスチャフォーマット
    DXGI_FORMAT format_ = DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
    // クリアカラー
    Vector4 clearColor_ = { 0, 0, 0, 1 };
    // テクスチャの幅
    uint32_t width_ = 0;
    // テクスチャの高さ
    uint32_t height_ = 0;
    // 現在のリソース状態
    D3D12_RESOURCE_STATES currentState_ = D3D12_RESOURCE_STATE_RENDER_TARGET;

};
} // namespace KCE
