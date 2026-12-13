#pragma once
#include <cstdint>
#include <string>
#include <wrl.h>
#include <d3d12.h>

#include "math/Vector2.h"
#include "math/Vector3.h"

namespace KCE
{
class DirectXCommon;
class FrameConstantAllocator;

/**
 * @brief アニメ調の輪郭線（外側のシルエット）を描くクラス
 *
 * @details 背面法（inverted hull）。メッシュを法線方向へ膨らませ、裏面だけを輪郭色で塗る。
 *          輪郭がジオメトリに沿うので、画面空間の検出より線が安定する。
 *          膨らませる量は画面上のピクセルで決めるため、距離に関係なく線の太さが一定になる。
 *
 *          頂点バッファとルートシグネチャは G-Buffer パスの描画と同じ形にしてあり、
 *          各オブジェクトの DrawGBuffer をそのまま呼んで殻を描く（描画経路ごとの追加実装が要らない）。
 *
 *          線を引くかどうかは素材ごとの outlineStrength で決める。0 の素材は描かない。既定は 0。
 *
 *          @b 制限: 外側のシルエットだけ（内側の折れ目は出ない）。
 *          G-Buffer を通らないフォワード描画のオブジェクトには線が出ない。
 */
class OutlineRenderer
{
public:
	/**
	 * @brief 全体の設定
	 */
	struct Settings
	{
		bool enabled = true;
		// 線の太さ（ピクセル。輪郭の外側へ伸びる幅）
		float width = 2.0f;
		// 線の色。真っ黒より、少し色味を残した暗色のほうがアニメ調の絵になじむ
		Vector3 color = { 0.12f, 0.09f, 0.14f };
	};

	/**
	 * @brief GPU へ渡す定数。OutlineHull.VS.hlsl / OutlineHull.PS.hlsl の cbuffer OutlineConstants と一致させること
	 */
	struct ConstantsForGPU
	{
		Vector2 screenSize;
		float width;
		float pad0;
		Vector3 color;
		float pad1;
	};
	static_assert(sizeof(ConstantsForGPU) == 32, "OutlineConstants のサイズがシェーダー側と一致しません");

	~OutlineRenderer();

	void Initialize(DirectXCommon* dxCommon);

	/**
	 * @brief 殻を描く準備をする
	 * @details 呼んだ後に、各オブジェクトの DrawGBuffer を呼ぶと殻が描かれる。
	 *          深度は書き込み可能な状態（フォワード描画の後）で、読むだけにする。
	 * @param screenWidth 描画先の幅（ピクセル）
	 * @param screenHeight 描画先の高さ（ピクセル）
	 * @param sceneColorRtv 描画先（シーンカラー）
	 * @param dsv 深度（G-Buffer と同じもの）
	 * @param allocator 定数の割り当て器
	 * @return 描ける状態なら真。無効・失敗なら偽（描かないこと）
	 */
	bool BeginDraw(uint32_t screenWidth, uint32_t screenHeight, D3D12_CPU_DESCRIPTOR_HANDLE sceneColorRtv,
		D3D12_CPU_DESCRIPTOR_HANDLE dsv, FrameConstantAllocator* allocator);

	/** @brief シェーダーを再コンパイルしてパイプラインを作り直す（ホットリロード用） */
	bool ReloadShaders(std::string& outError);

	Settings& GetSettings() { return settings_; }

	/** @brief 設定の保存（SettingsStore）へ登録する */
	void RegisterSettings();

#ifdef USE_IMGUI
	void RegisterDebugUI();
	void DrawImGui();
#endif

private:
	bool CreateRootSignature(std::string& outError);
	bool CreatePipeline(std::string& outError);

	// 所有しない。Framework が先に消えない前提
	DirectXCommon* dxCommon_ = nullptr;
	Microsoft::WRL::ComPtr<ID3D12RootSignature> rootSignature_;
	Microsoft::WRL::ComPtr<ID3D12PipelineState> pipelineState_;
	Settings settings_;
};
} // namespace KCE
