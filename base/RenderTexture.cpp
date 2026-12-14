#include "RenderTexture.h"

#include <cassert>
#include "DirectXTex/d3dx12.h"
// system
#include "DirectXCommon.h"
#include "manager/system/SrvManager.h"

namespace KCE
{
// RTV用ディスクリプタ数
constexpr UINT kRtvDescriptorCount = 1;
// ミップレベル数
constexpr UINT kMipLevels = 1;

RenderTexture::~RenderTexture()
{
	// 返さないと、サブビューを作り直すたびに番号が減っていく（シーンを行き来すると増え続ける）
	if (srvManager_ && srvIndex_ != 0)
	{
		srvManager_->Free(srvIndex_);
	}
	if (srvManager_ && opaqueSrvIndex_ != 0)
	{
		srvManager_->Free(opaqueSrvIndex_);
	}
}

void RenderTexture::Initialize(DirectXCommon* dxCommon, SrvManager* srvManager, uint32_t width, uint32_t height, DXGI_FORMAT format, const Vector4& clearColor)
{
	dxCommon_ = dxCommon;
    srvManager_ = srvManager;
    width_ = width;
    height_ = height;
    format_ = format;
    clearColor_ = clearColor;

    // リソースの設定
    D3D12_RESOURCE_DESC desc{};
    desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    desc.Width = width;
    desc.Height = height;
    desc.DepthOrArraySize = 1;
    desc.MipLevels = kMipLevels;
    desc.Format = format;
    desc.SampleDesc.Count = 1;
    desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;

    // ヒープの設定
    D3D12_HEAP_PROPERTIES heapProps{};
    heapProps.Type = D3D12_HEAP_TYPE_DEFAULT;

    // クリア値の設定
    D3D12_CLEAR_VALUE clear{};
    clear.Format = format;
    clear.Color[0] = clearColor.x;
    clear.Color[1] = clearColor.y;
    clear.Color[2] = clearColor.z;
    clear.Color[3] = clearColor.w;

    // リソースの生成
    HRESULT hr = dxCommon_->GetDevice()->CreateCommittedResource(
        &heapProps,
        D3D12_HEAP_FLAG_NONE,
        &desc,
        D3D12_RESOURCE_STATE_RENDER_TARGET,
        &clear,
        IID_PPV_ARGS(&texture_));
    assert(SUCCEEDED(hr));

    // RTV用ディスクリプタヒープの生成
    rtvHeap_ = dxCommon_->CreateDescriptorHeap(D3D12_DESCRIPTOR_HEAP_TYPE_RTV, kRtvDescriptorCount, false);
    rtvHandle_ = dxCommon_->GetCPUDescriptorHandle(rtvHeap_.Get(), dxCommon_->GetDescriptorSizeRTV(), 0);

    // RTVの生成
    dxCommon_->GetDevice()->CreateRenderTargetView(texture_.Get(), nullptr, rtvHandle_);

    // SRVの確保と生成
    if (srvIndex_ == 0)
    {
        srvIndex_ = srvManager_->Allocate();
    }
    srvManager_->CreateSRVforTexture2D(srvIndex_, texture_.Get(), format, kMipLevels);
    CreateOpaqueSrv();

    currentState_ = D3D12_RESOURCE_STATE_RENDER_TARGET;
}

void RenderTexture::BeginRender(bool clear) {
    if (currentState_ != D3D12_RESOURCE_STATE_RENDER_TARGET) {
        auto barrier = CD3DX12_RESOURCE_BARRIER::Transition(
            texture_.Get(),
            currentState_,
            D3D12_RESOURCE_STATE_RENDER_TARGET);
        dxCommon_->GetCommandList()->ResourceBarrier(1, &barrier);
        currentState_ = D3D12_RESOURCE_STATE_RENDER_TARGET;
    }

    D3D12_CPU_DESCRIPTOR_HANDLE dsvHandle = dxCommon_->GetDSVHandle();
    dxCommon_->GetCommandList()->OMSetRenderTargets(1, &rtvHandle_, FALSE, &dsvHandle);

    // ビューポートとシザー設定
    D3D12_VIEWPORT viewport{};
    viewport.TopLeftX = 0.0f;
    viewport.TopLeftY = 0.0f;
    viewport.Width = static_cast<float>(width_);
    viewport.Height = static_cast<float>(height_);
    viewport.MinDepth = 0.0f;
    viewport.MaxDepth = 1.0f;

    D3D12_RECT scissorRect{};
    scissorRect.left = 0;
    scissorRect.top = 0;
    scissorRect.right = static_cast<LONG>(width_);
    scissorRect.bottom = static_cast<LONG>(height_);

    dxCommon_->GetCommandList()->RSSetViewports(1, &viewport);
    dxCommon_->GetCommandList()->RSSetScissorRects(1, &scissorRect);

    if (clear)
    {
        float clearColor[] = { clearColor_.x, clearColor_.y, clearColor_.z, clearColor_.w };
        dxCommon_->GetCommandList()->ClearRenderTargetView(rtvHandle_, clearColor, 0, nullptr);
    }
}

void RenderTexture::PrepareAsRenderTarget() {
    if (currentState_ != D3D12_RESOURCE_STATE_RENDER_TARGET) {
        auto barrier = CD3DX12_RESOURCE_BARRIER::Transition(
            texture_.Get(),
            currentState_,
            D3D12_RESOURCE_STATE_RENDER_TARGET);
        dxCommon_->GetCommandList()->ResourceBarrier(1, &barrier);
        currentState_ = D3D12_RESOURCE_STATE_RENDER_TARGET;
    }

    float clearColor[] = { clearColor_.x, clearColor_.y, clearColor_.z, clearColor_.w };
    dxCommon_->GetCommandList()->ClearRenderTargetView(rtvHandle_, clearColor, 0, nullptr);
}

void RenderTexture::EndRender() {
    if (currentState_ != D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE) {
        auto barrier = CD3DX12_RESOURCE_BARRIER::Transition(
            texture_.Get(),
            currentState_,
            D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        dxCommon_->GetCommandList()->ResourceBarrier(1, &barrier);
        currentState_ = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
    }
}

void RenderTexture::CopyFrom(RenderTexture& source)
{
    if (!texture_ || !source.texture_ || this == &source) return;

    auto* commandList = dxCommon_->GetCommandList();
    const D3D12_RESOURCE_STATES sourceState = source.currentState_;

    // コピー元とコピー先をコピー用の状態にする
    D3D12_RESOURCE_BARRIER toCopy[2] = {};
    UINT toCopyCount = 0;
    if (sourceState != D3D12_RESOURCE_STATE_COPY_SOURCE)
    {
        toCopy[toCopyCount++] = CD3DX12_RESOURCE_BARRIER::Transition(
            source.texture_.Get(), sourceState, D3D12_RESOURCE_STATE_COPY_SOURCE);
    }
    if (currentState_ != D3D12_RESOURCE_STATE_COPY_DEST)
    {
        toCopy[toCopyCount++] = CD3DX12_RESOURCE_BARRIER::Transition(
            texture_.Get(), currentState_, D3D12_RESOURCE_STATE_COPY_DEST);
    }
    if (toCopyCount > 0) commandList->ResourceBarrier(toCopyCount, toCopy);

    commandList->CopyResource(texture_.Get(), source.texture_.Get());

    // コピー元は元の状態へ、コピー先は読める状態へ
    D3D12_RESOURCE_BARRIER fromCopy[2] = {};
    UINT fromCopyCount = 0;
    if (sourceState != D3D12_RESOURCE_STATE_COPY_SOURCE)
    {
        fromCopy[fromCopyCount++] = CD3DX12_RESOURCE_BARRIER::Transition(
            source.texture_.Get(), D3D12_RESOURCE_STATE_COPY_SOURCE, sourceState);
    }
    fromCopy[fromCopyCount++] = CD3DX12_RESOURCE_BARRIER::Transition(
        texture_.Get(), D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    commandList->ResourceBarrier(fromCopyCount, fromCopy);
    currentState_ = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
}

void RenderTexture::PreDrawForImGui()
{
    if (currentState_ != D3D12_RESOURCE_STATE_RENDER_TARGET)
    {
        auto barrier = CD3DX12_RESOURCE_BARRIER::Transition(
            texture_.Get(),
            currentState_,
            D3D12_RESOURCE_STATE_RENDER_TARGET);
        dxCommon_->GetCommandList()->ResourceBarrier(1, &barrier);
        currentState_ = D3D12_RESOURCE_STATE_RENDER_TARGET;
    }

    D3D12_CPU_DESCRIPTOR_HANDLE dsvHandle = dxCommon_->GetDSVHandle();
    dxCommon_->GetCommandList()->OMSetRenderTargets(1, &rtvHandle_, FALSE, &dsvHandle);

    // ビューポートとシザー設定
    D3D12_VIEWPORT viewport{};
    viewport.TopLeftX = 0.0f;
    viewport.TopLeftY = 0.0f;
    viewport.Width = static_cast<float>(width_);
    viewport.Height = static_cast<float>(height_);
    viewport.MinDepth = 0.0f;
    viewport.MaxDepth = 1.0f;

    D3D12_RECT scissorRect{};
    scissorRect.left = 0;
    scissorRect.top = 0;
    scissorRect.right = static_cast<LONG>(width_);
    scissorRect.bottom = static_cast<LONG>(height_);

    dxCommon_->GetCommandList()->RSSetViewports(1, &viewport);
    dxCommon_->GetCommandList()->RSSetScissorRects(1, &scissorRect);
}

void RenderTexture::PostDrawForImGui()
{
    if (currentState_ != D3D12_RESOURCE_STATE_RENDER_TARGET)
    {
        auto barrier = CD3DX12_RESOURCE_BARRIER::Transition(
            texture_.Get(),
            currentState_,
            D3D12_RESOURCE_STATE_RENDER_TARGET);
        dxCommon_->GetCommandList()->ResourceBarrier(1, &barrier);
        currentState_ = D3D12_RESOURCE_STATE_RENDER_TARGET;
    }
}

D3D12_GPU_DESCRIPTOR_HANDLE RenderTexture::GetGPUHandle() const {
    return srvManager_->GetGPUDescriptorHandle(srvIndex_);
}

D3D12_GPU_DESCRIPTOR_HANDLE RenderTexture::GetOpaqueGPUHandle() const
{
	return srvManager_->GetGPUDescriptorHandle(opaqueSrvIndex_);
}

void RenderTexture::CreateOpaqueSrv()
{
	if (opaqueSrvIndex_ == 0)
	{
		opaqueSrvIndex_ = srvManager_->Allocate();
	}

	D3D12_SHADER_RESOURCE_VIEW_DESC desc{};
	desc.Format = format_;
	desc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
	desc.Texture2D.MipLevels = kMipLevels;
	// RGB はそのまま、アルファだけ 1 にする
	desc.Shader4ComponentMapping = D3D12_ENCODE_SHADER_4_COMPONENT_MAPPING(
		D3D12_SHADER_COMPONENT_MAPPING_FROM_MEMORY_COMPONENT_0,
		D3D12_SHADER_COMPONENT_MAPPING_FROM_MEMORY_COMPONENT_1,
		D3D12_SHADER_COMPONENT_MAPPING_FROM_MEMORY_COMPONENT_2,
		D3D12_SHADER_COMPONENT_MAPPING_FORCE_VALUE_1);
	dxCommon_->GetDevice()->CreateShaderResourceView(texture_.Get(), &desc, srvManager_->GetCPUDescriptorHandle(opaqueSrvIndex_));
}

D3D12_CPU_DESCRIPTOR_HANDLE RenderTexture::GetCPUHandle() const
{
	return srvManager_->GetCPUDescriptorHandle(srvIndex_);
}

void RenderTexture::Resize(uint32_t width, uint32_t height)
{
	width_ = width;
	height_ = height;

	// テクスチャリソースを解放する
	texture_.Reset();

	// リソースの設定
	D3D12_RESOURCE_DESC desc{};
	desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
	desc.Width = width_;
	desc.Height = height_;
	desc.DepthOrArraySize = 1;
	desc.MipLevels = kMipLevels;
	desc.Format = format_;
	desc.SampleDesc.Count = 1;
	desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;

	// ヒープの設定
	D3D12_HEAP_PROPERTIES heapProps{};
	heapProps.Type = D3D12_HEAP_TYPE_DEFAULT;

	// クリア値の設定
	D3D12_CLEAR_VALUE clear{};
	clear.Format = format_;
	clear.Color[0] = clearColor_.x;
	clear.Color[1] = clearColor_.y;
	clear.Color[2] = clearColor_.z;
	clear.Color[3] = clearColor_.w;

	// リソースの生成
	HRESULT hr = dxCommon_->GetDevice()->CreateCommittedResource(
		&heapProps,
		D3D12_HEAP_FLAG_NONE,
		&desc,
		D3D12_RESOURCE_STATE_RENDER_TARGET,
		&clear,
		IID_PPV_ARGS(&texture_));
	assert(SUCCEEDED(hr));

	// RTVの再生成
	dxCommon_->GetDevice()->CreateRenderTargetView(texture_.Get(), nullptr, rtvHandle_);

	// SRVの再生成
	srvManager_->CreateSRVforTexture2D(srvIndex_, texture_.Get(), format_, kMipLevels);
	CreateOpaqueSrv();

	currentState_ = D3D12_RESOURCE_STATE_RENDER_TARGET;
}
} // namespace KCE
