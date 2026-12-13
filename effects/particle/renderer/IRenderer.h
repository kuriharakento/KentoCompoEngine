#pragma once
/**
 * @file IRenderer.h
 * @brief パーティクルレンダラーインターフェース
 * 
 * すべてのパーティクルレンダラーの基底クラス。
 * 描画方式（Sprite, Ribbon, Mesh）の共通インターフェースを定義。
 */
#include "effects/particle/Particle.h"
#include "effects/particle/ParticleTypes.h"
#include "math/Vector4.h"
#include "base/GraphicsTypes.h"
#include <d3d12.h>
#include <algorithm>
#include <cmath>
#include <vector>

namespace KCE
{
class CameraManager;
class DirectXCommon;
class SrvManager;

/**
 * @brief パーティクルレンダラー基底インターフェース
 */
class IRenderer
{
public:
	virtual ~IRenderer() = default;

	/**
	 * @brief 初期化
	 * @param texturePath テクスチャファイルパス
	 */
	virtual void Initialize(const std::string& texturePath) = 0;

	/**
	 * @brief パーティクルデータを更新
	 * @param particles パーティクルリスト
	 * @param camera カメラマネージャー
	 */
	virtual void Update(const std::vector<Particle>& particles, CameraManager* camera) = 0;

	/**
	 * @brief 描画
	 * @param dxCommon DirectXCommonポインタ
	 * @param srvManager SrvManagerポインタ
	 * @param viewConstants 描画中のビューのビュー定数（ParticleViewConstants）。描く ParticleManager が用意する
	 */
	virtual void Draw(DirectXCommon* dxCommon, SrvManager* srvManager, D3D12_GPU_VIRTUAL_ADDRESS viewConstants) = 0;

	/**
	 * @brief レンダラータイプを取得
	 * @return レンダラータイプ
	 */
	virtual RendererType GetType() const = 0;

	/**
	 * @brief ビルボード有効化状態を取得
	 * @return ビルボードが有効な場合true
	 */
	virtual bool GetBillboard() const { return true; }

	/**
	 * @brief テクスチャを設定
	 * @param texturePath テクスチャファイルパス
	 */
	virtual void SetTexture(const std::string& /*texturePath*/) {}

	/**
	 * @brief テクスチャパスを取得
	 * @return テクスチャファイルパス
	 */
	virtual std::string GetTexturePath() const { return ""; }
	virtual void SetEmissiveTexture(const std::string& /*texturePath*/) {}
	virtual std::string GetEmissiveTexturePath() const { return ""; }

	/**
	 * @brief ディゾルブ用のノイズテクスチャを設定（Sprite / Mesh のみ対応）
	 * @param texturePath テクスチャファイルパス。空ならシェーダー内のプロシージャルノイズを使う
	 */
	virtual void SetDissolveNoiseTexture(const std::string& /*texturePath*/) {}
	virtual std::string GetDissolveNoiseTexturePath() const { return ""; }

	/**
	 * @brief カラーランプ用のテクスチャを設定（Sprite / Mesh のみ対応）
	 * @param texturePath テクスチャファイルパス。空や読み込み失敗ならランプは効かない
	 */
	virtual void SetColorRampTexture(const std::string& /*texturePath*/) {}
	virtual std::string GetColorRampTexturePath() const { return ""; }

	/**
	 * @brief Distortion の NormalMap モード用テクスチャを設定（Sprite / Mesh のみ対応）
	 * @param texturePath テクスチャファイルパス。空や読み込み失敗なら Radial として動く
	 */
	virtual void SetDistortionTexture(const std::string& /*texturePath*/) {}
	virtual std::string GetDistortionTexturePath() const { return ""; }

	/**
	 * @brief テクスチャシートの分割数を設定する（CPU経路でUVを作るのに使う）
	 * @param columns 列数。0 は 1 として扱う
	 * @param rows 行数。0 は 1 として扱う
	 * @details ParticleEmitter が毎フレーム TextureSheetModule から渡す。シート無しなら 1,1。
	 */
	void SetTextureSheet(uint32_t columns, uint32_t rows) {
		sheetColumns_ = columns > 0 ? columns : 1;
		sheetRows_ = rows > 0 ? rows : 1;
	}

	/**
	 * @brief GPU描画モードを設定
	 * @param enable GPU描画モード有効化フラグ
	 * @param srvIndex GPUパーティクルバッファのSRVインデックス
	 * @param count GPUパーティクル数
	 */
	virtual void SetGPUMode(bool enable, uint32_t srvIndex, uint32_t count, ID3D12Resource* drawArguments = nullptr) { (void)enable; (void)srvIndex; (void)count; (void)drawArguments; }
	virtual void SetGPURibbonMode(bool enable, ID3D12Resource* vertexBuffer, ID3D12Resource* drawArguments, uint32_t maxVertices)
	{ (void)enable; (void)vertexBuffer; (void)drawArguments; (void)maxVertices; }

	/**
	 * @brief レンダラーの状態をリセット（プール再利用時など）
	 */
	virtual void Reset() {}

	/**
	 * @brief ブレンドモードを設定
	 * @param mode ブレンドモード
	 */
	virtual void SetBlendMode(BlendMode mode) { if (IsValidBlendMode(mode)) blendMode_ = mode; }

	/**
	 * @brief ブレンドモードを取得
	 * @return ブレンドモード
	 */
	BlendMode GetBlendMode() const { return blendMode_; }

	/**
	 * @brief ティントカラーを設定
	 * @param color ティントカラー（RGBA）
	 */
	virtual void SetTintColor(const Vector4& /*color*/) {}

	/**
	 * @brief ティントカラーを取得
	 * @return ティントカラー（RGBA）
	 */
	virtual Vector4 GetTintColor() const { return { 1.0f, 1.0f, 1.0f, 1.0f }; }

	void SetEmissiveEnabled(bool enabled) { emissiveSettings_.enabled = enabled; }
	void SetEmissiveSource(EmissiveSource source) {
		if (static_cast<uint32_t>(source) <= static_cast<uint32_t>(EmissiveSource::EmissiveTexture)) emissiveSettings_.source = source;
	}
	void SetEmissiveColor(const Vector3& color) {
		if (!std::isfinite(color.x) || !std::isfinite(color.y) || !std::isfinite(color.z)) return;
		emissiveSettings_.color = {
			(std::clamp)(color.x, 0.0f, 16.0f),
			(std::clamp)(color.y, 0.0f, 16.0f),
			(std::clamp)(color.z, 0.0f, 16.0f)
		};
	}
	void SetEmissiveIntensity(float intensity) { if (std::isfinite(intensity)) emissiveSettings_.intensity = (std::clamp)(intensity, 0.0f, 64.0f); }
	void SetBloomContribution(float contribution) { if (std::isfinite(contribution)) emissiveSettings_.bloomContribution = (std::clamp)(contribution, 0.0f, 1.0f); }
	void SetEmissiveSettings(const EmissiveSettings& settings) {
		EmissiveSettings normalized;
		if (TryNormalizeEmissiveSettings(settings, normalized)) emissiveSettings_ = normalized;
	}
	const EmissiveSettings& GetEmissiveSettings() const { return emissiveSettings_; }

	/**
	 * @brief ディゾルブ設定を丸めて反映する（NaN が混じる設定は無視）
	 * @note Ribbon レンダラーは対応していないので、設定しても描画には効かない
	 */
	void SetDissolveSettings(const DissolveSettings& settings) {
		DissolveSettings normalized;
		if (TryNormalizeDissolveSettings(settings, normalized)) dissolveSettings_ = normalized;
	}
	const DissolveSettings& GetDissolveSettings() const { return dissolveSettings_; }

	/** @brief UVスクロール設定を丸めて反映する（NaN が混じる設定は無視） */
	void SetUvScrollSettings(const UvScrollSettings& settings) {
		UvScrollSettings normalized;
		if (TryNormalizeUvScrollSettings(settings, normalized)) uvScrollSettings_ = normalized;
	}
	const UvScrollSettings& GetUvScrollSettings() const { return uvScrollSettings_; }

	/** @brief カラーランプ設定を丸めて反映する（NaN や不正な mode は無視） */
	void SetColorRampSettings(const ColorRampSettings& settings) {
		ColorRampSettings normalized;
		if (TryNormalizeColorRampSettings(settings, normalized)) colorRampSettings_ = normalized;
	}
	const ColorRampSettings& GetColorRampSettings() const { return colorRampSettings_; }

	/**
	 * @brief Soft Particle設定を丸めて反映する（NaN が混じる設定は無視）
	 * @note シーン深度を渡せないビュー（ビューの深度が無い描画先）では、設定してあっても効かない
	 */
	void SetSoftParticleSettings(const SoftParticleSettings& settings) {
		SoftParticleSettings normalized;
		if (TryNormalizeSoftParticleSettings(settings, normalized)) softParticleSettings_ = normalized;
	}
	const SoftParticleSettings& GetSoftParticleSettings() const { return softParticleSettings_; }

	/**
	 * @brief Distortion設定を丸めて反映する（NaN や不正な mode は無視）
	 * @note 撮影したシーンカラーを渡せないビューでは、設定してあっても効かない。Ribbon は未対応
	 */
	void SetDistortionSettings(const DistortionSettings& settings) {
		DistortionSettings normalized;
		if (TryNormalizeDistortionSettings(settings, normalized)) distortionSettings_ = normalized;
	}
	const DistortionSettings& GetDistortionSettings() const { return distortionSettings_; }

	/**
	 * @brief 粒子をカメラから遠い順（奥→手前）に描くか
	 * @details 半透明が重なったときの描画順を正す。CPUシミュレーション時の Sprite / Mesh のみ有効。
	 *          GPUシミュレーション（Pure GPU）では並べ替えない。加算系のブレンドは順序に依存しないので不要。
	 */
	void SetSortByDistance(bool enabled) { sortByDistance_ = enabled; }
	bool GetSortByDistance() const { return sortByDistance_; }
#ifdef _DEBUG
	/** GPU shaderの異常値防御を検証するためだけの非正規入力。製品APIでは使用禁止。 */
	void DebugInjectRawEmissiveSettings(const EmissiveSettings& settings) { emissiveSettings_ = settings; }
#endif

protected:
	/** @brief 距離ソートの1要素。深度と、元の粒子リストでの位置 */
	struct SortKey
	{
		float depth;
		uint32_t index;
	};

	/**
	 * @brief 生存粒子をカメラの前方向の距離で奥→手前に並べる
	 * @param particles 粒子リスト
	 * @param cameraPosition カメラ位置
	 * @param cameraForward カメラの前方向（正規化されている前提）
	 * @return 並べ替えた添字。次の呼び出しまで有効。内部バッファは再利用する（毎フレームの確保を避ける）
	 */
	const std::vector<SortKey>& BuildBackToFrontOrder(const std::vector<Particle>& particles,
		const Vector3& cameraPosition, const Vector3& cameraForward)
	{
		sortKeys_.clear();
		for (uint32_t i = 0; i < static_cast<uint32_t>(particles.size()); ++i)
		{
			if (!particles[i].IsAlive()) continue;
			const Vector3 offset = { particles[i].position.x - cameraPosition.x,
				particles[i].position.y - cameraPosition.y, particles[i].position.z - cameraPosition.z };
			const float depth = offset.x * cameraForward.x + offset.y * cameraForward.y + offset.z * cameraForward.z;
			sortKeys_.push_back({ depth, i });
		}
		// 同じ深度でも順序が揺れないよう、添字で決着させる
		std::sort(sortKeys_.begin(), sortKeys_.end(), [](const SortKey& a, const SortKey& b)
		{
			return a.depth != b.depth ? a.depth > b.depth : a.index < b.index;
		});
		return sortKeys_;
	}

	BlendMode blendMode_ = BlendMode::Alpha;
	EmissiveSettings emissiveSettings_{};
	DissolveSettings dissolveSettings_{};
	UvScrollSettings uvScrollSettings_{};
	ColorRampSettings colorRampSettings_{};
	SoftParticleSettings softParticleSettings_{};
	DistortionSettings distortionSettings_{};
	uint32_t sheetColumns_ = 1;     ///< テクスチャシートの列数（1,1 でシート無し）
	uint32_t sheetRows_ = 1;
	bool sortByDistance_ = false;   ///< 奥→手前の順に描くか
	std::vector<SortKey> sortKeys_; ///< 距離ソートの作業バッファ（再利用）
};
} // namespace KCE
