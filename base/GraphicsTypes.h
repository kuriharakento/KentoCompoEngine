#pragma once
#include <string>
#include <vector>
#include <unordered_map>
#include <algorithm>
#include <cmath>

#include "math/MatrixFunc.h"
#include "math/Vector2.h"
#include "math/Vector4.h"
#include "math/Quaternion.h"

namespace KCE
{
/*==========================================================
 * スキニング用定数
 *==========================================================*/

// 1頂点あたりの最大ボーン影響数
constexpr uint32_t kMaxBoneInfluence = 4;
// モデルあたりの最大ボーン数
constexpr uint32_t kMaxBones = 256;

/**
 * @brief 頂点データ
 */
struct VertexData
{
    // 位置
    Vector4 position;
    // テクスチャ座標
    KCE::Vector2 texcoord;
    // 法線
    Vector3 normal;
};

/**
 * @brief 線の頂点データ
 */
struct LineVertex
{
    // 位置
    Vector3 position;
    // 色
    Vector4 color;
    // ワールド座標
	Vector3 worldPos;
};

/**
 * @brief マテリアル
 */
struct Material
{
    // 色
    Vector4 color;
    // ライティングの有効無効
    int32_t enableLighting;
    // アウトラインの強さ（0 で無効）。以前のパディング位置を使っているので
    // 構造体の大きさとオフセットは変わらない
    float outlineStrength;
    // パディング（アラインメント用）
    float padding[2];
    // UV変換行列
    Matrix4x4 uvTransform;
    // 反射強度
    float shininess;
    // 反射率
	float reflectivity;
    // トゥーンの効き具合（0: 従来のライティング、1: 完全なトゥーン）
    // 以前のパディング位置を使っているので、構造体の大きさとオフセットは変わらない。
    // シェーダー側（GBufferPass / Object3d / InstancedObject3d）も同じ位置を使う。
    float toonAmount;
    // リムライトの強さ（0 で無効）
    float rimStrength;
    // 発光色(rgb)と強さ(a)。選択的ブルームで使う
    // ここから先はシェーダ側の materialPadding の後ろに乗るので、既存のオフセットは動かない
    Vector4 emissiveColorIntensity = { 1.0f, 1.0f, 1.0f, 1.0f };
    // 発光の有効無効
    uint32_t emissiveEnabled = 0;
    // 発光マスクの取り方（EmissiveSource）
    uint32_t emissiveSource = 0;
    // ブルームへの寄与率
    float bloomContribution = 1.0f;
    // パディング（アラインメント用）
    float emissivePadding = 0.0f;
};
// 先頭112バイトまでは発光を読まないシェーダー（Object3d / GBufferPass など）と共通。
// 末尾の発光分はそれらが宣言しないだけなので、足してもオフセットは動かない。
static_assert(sizeof(Material) == 144, "Material のサイズがシェーダー側と一致しません");

/**
 * @brief 発光マスクの取り方
 */
enum class EmissiveSource : uint32_t
{
	// マスクを使わず一律に光らせる
	Uniform = 0,
	// ベーステクスチャの色をそのままマスクにする
	BaseTextureMask = 1,
	// 専用の発光テクスチャをマスクにする
	EmissiveTexture = 2,
};

/**
 * @brief 発光の設定値
 *
 * CPU側で持つ形。GPUへ渡すときは Material の emissive* に詰める。
 */
struct EmissiveSettings
{
	bool enabled = false;
	EmissiveSource source = EmissiveSource::Uniform;
	Vector3 color = { 1.0f, 1.0f, 1.0f };
	float intensity = 1.0f;
	float bloomContribution = 1.0f;
};

// 発光の値域。NaNや極端な値がブルームに流れるとフレーム全体が白飛びする
inline constexpr float kEmissiveMaxColor = 16.0f;
inline constexpr float kEmissiveMaxIntensity = 64.0f;

/**
 * @brief 発光設定を安全な範囲に丸める
 * @param input 入力設定
 * @param output 丸めた結果。失敗時は触らない
 * @return 値が正常なら true。NaN や不正な source なら false
 */
inline bool TryNormalizeEmissiveSettings(const EmissiveSettings& input, EmissiveSettings& output)
{
	const auto source = static_cast<uint32_t>(input.source);
	if (source > static_cast<uint32_t>(EmissiveSource::EmissiveTexture) ||
		!std::isfinite(input.color.x) || !std::isfinite(input.color.y) || !std::isfinite(input.color.z) ||
		!std::isfinite(input.intensity) || !std::isfinite(input.bloomContribution))
	{
		return false;
	}

	output = input;
	output.color = {
		(std::clamp)(input.color.x, 0.0f, kEmissiveMaxColor),
		(std::clamp)(input.color.y, 0.0f, kEmissiveMaxColor),
		(std::clamp)(input.color.z, 0.0f, kEmissiveMaxColor)
	};
	output.intensity = (std::clamp)(input.intensity, 0.0f, kEmissiveMaxIntensity);
	output.bloomContribution = (std::clamp)(input.bloomContribution, 0.0f, 1.0f);
	return true;
}

/**
 * @brief ディゾルブ（ノイズで溶けるように消える表現）の設定値
 *
 * 粒子の正規化年齢(0..1)が startAge から endAge に進む間に、ノイズの低い所から消えていく。
 * CPU側で持つ形。GPUへ渡すときは DissolveConstants に詰める。
 */
struct DissolveSettings
{
	bool enabled = false;
	float startAge = 0.5f;              ///< 溶け始める正規化年齢
	float endAge = 1.0f;                ///< 完全に消える正規化年齢
	float edgeWidth = 0.05f;            ///< 消える境目に出す縁の幅（ノイズ値の単位）
	Vector3 edgeColor = { 1.0f, 0.5f, 0.1f };
	float edgeIntensity = 2.0f;         ///< 縁の色の強さ（HDR）
	float noiseScale = 1.0f;            ///< ノイズのタイリング
	bool randomOffset = true;           ///< 粒子ごとにノイズをずらして同じ溶け方を避ける
};

// ディゾルブの値域。NaNや極端な値がシェーダーに流れないようにする
inline constexpr float kDissolveMaxEdgeColor = 16.0f;
inline constexpr float kDissolveMaxEdgeIntensity = 64.0f;
inline constexpr float kDissolveMaxEdgeWidth = 1.0f;
inline constexpr float kDissolveMinNoiseScale = 0.01f;
inline constexpr float kDissolveMaxNoiseScale = 64.0f;

/**
 * @brief ディゾルブ設定を安全な範囲に丸める
 * @param input 入力設定
 * @param output 丸めた結果。失敗時は触らない
 * @return 値が正常なら true。NaN が混じっていたら false
 */
inline bool TryNormalizeDissolveSettings(const DissolveSettings& input, DissolveSettings& output)
{
	if (!std::isfinite(input.startAge) || !std::isfinite(input.endAge) ||
		!std::isfinite(input.edgeWidth) || !std::isfinite(input.edgeIntensity) ||
		!std::isfinite(input.noiseScale) ||
		!std::isfinite(input.edgeColor.x) || !std::isfinite(input.edgeColor.y) || !std::isfinite(input.edgeColor.z))
	{
		return false;
	}

	output = input;
	output.startAge = (std::clamp)(input.startAge, 0.0f, 1.0f);
	output.endAge = (std::clamp)(input.endAge, output.startAge, 1.0f);
	output.edgeWidth = (std::clamp)(input.edgeWidth, 0.0f, kDissolveMaxEdgeWidth);
	output.edgeColor = {
		(std::clamp)(input.edgeColor.x, 0.0f, kDissolveMaxEdgeColor),
		(std::clamp)(input.edgeColor.y, 0.0f, kDissolveMaxEdgeColor),
		(std::clamp)(input.edgeColor.z, 0.0f, kDissolveMaxEdgeColor)
	};
	output.edgeIntensity = (std::clamp)(input.edgeIntensity, 0.0f, kDissolveMaxEdgeIntensity);
	output.noiseScale = (std::clamp)(input.noiseScale, kDissolveMinNoiseScale, kDissolveMaxNoiseScale);
	return true;
}

/**
 * @brief UVスクロールの設定値
 *
 * 速度は「粒子の寿命の間に何周するか」で指定する（正規化年齢基準なので、寿命が違っても見え方が揃う）。
 * テクスチャシート使用時は、スクロールは各セルの中で循環する。
 */
struct UvScrollSettings
{
	bool enabled = false;
	float speedU = 0.0f;
	float speedV = 0.0f;
};

inline constexpr float kUvScrollMaxSpeed = 32.0f;

/**
 * @brief UVスクロール設定を安全な範囲に丸める
 * @return 値が正常なら true。NaN が混じっていたら false（outputは触らない）
 */
inline bool TryNormalizeUvScrollSettings(const UvScrollSettings& input, UvScrollSettings& output)
{
	if (!std::isfinite(input.speedU) || !std::isfinite(input.speedV)) return false;
	output = input;
	output.speedU = (std::clamp)(input.speedU, -kUvScrollMaxSpeed, kUvScrollMaxSpeed);
	output.speedV = (std::clamp)(input.speedV, -kUvScrollMaxSpeed, kUvScrollMaxSpeed);
	return true;
}

/**
 * @brief Soft Particle（シーンの深度で粒子の縁をぼかす）の設定値
 *
 * 粒子が壁や床に刺さる所で、シーンの深度との差が fadeDistance に近づくほど透明にする。
 */
struct SoftParticleSettings
{
	bool enabled = false;
	float distance = 1.0f;              ///< フェードに使うビュー空間の距離（ワールド単位）
};

inline constexpr float kSoftParticleMinDistance = 0.01f;
inline constexpr float kSoftParticleMaxDistance = 100.0f;

/**
 * @brief Soft Particle設定を安全な範囲に丸める
 * @return 値が正常なら true。NaN なら false（outputは触らない）
 */
inline bool TryNormalizeSoftParticleSettings(const SoftParticleSettings& input, SoftParticleSettings& output)
{
	if (!std::isfinite(input.distance)) return false;
	output = input;
	output.distance = (std::clamp)(input.distance, kSoftParticleMinDistance, kSoftParticleMaxDistance);
	return true;
}

/**
 * @brief 歪みの向きの決め方
 */
enum class DistortionMode : uint32_t
{
	// 歪みテクスチャの RG をオフセット（0.5 が中立）として使う。テクスチャが無いときは Radial になる
	NormalMap = 0,
	// 粒子の中心から放射状にずらす。テクスチャの透明度で強さが決まるので、衝撃波や波紋に向く
	Radial = 1,
};

/**
 * @brief Distortion（背景を歪ませる）の設定値
 *
 * 粒子の位置のシーンカラーを、ずらした位置から引き直して描く。
 * 歪みが見えるのは、歪みの粒子より前に描かれたものだけ（描画前に1回だけ撮ったシーンを読むため）。
 * ブレンドは Alpha にすること。
 */
struct DistortionSettings
{
	bool enabled = false;
	DistortionMode mode = DistortionMode::Radial;
	float strength = 0.05f;             ///< 画面UV単位のずらし量。負の値で向きが逆になる
};

inline constexpr float kDistortionMaxStrength = 0.5f;

/**
 * @brief Distortion設定を安全な範囲に丸める
 * @return 値が正常なら true。NaN や不正な mode なら false（outputは触らない）
 */
inline bool TryNormalizeDistortionSettings(const DistortionSettings& input, DistortionSettings& output)
{
	if (static_cast<uint32_t>(input.mode) > static_cast<uint32_t>(DistortionMode::Radial) ||
		!std::isfinite(input.strength))
	{
		return false;
	}
	output = input;
	output.strength = (std::clamp)(input.strength, -kDistortionMaxStrength, kDistortionMaxStrength);
	return true;
}

/**
 * @brief カラーランプの合成方法
 */
enum class ColorRampMode : uint32_t
{
	// 粒子の色にランプの色を掛ける
	Multiply = 0,
	// 粒子の色をランプの色に置き換える（形と透明度はテクスチャのまま）
	Replace = 1,
};

/**
 * @brief カラーランプの設定値
 *
 * 粒子の正規化年齢(0..1)でランプテクスチャを横方向に引き、色と透明度に反映する。
 */
struct ColorRampSettings
{
	bool enabled = false;
	ColorRampMode mode = ColorRampMode::Multiply;
	float strength = 1.0f;              ///< 0 で無効、1 でランプを完全に反映
};

/**
 * @brief カラーランプ設定を安全な範囲に丸める
 * @return 値が正常なら true。NaN や不正な mode なら false（outputは触らない）
 */
inline bool TryNormalizeColorRampSettings(const ColorRampSettings& input, ColorRampSettings& output)
{
	if (static_cast<uint32_t>(input.mode) > static_cast<uint32_t>(ColorRampMode::Replace) ||
		!std::isfinite(input.strength))
	{
		return false;
	}
	output = input;
	output.strength = (std::clamp)(input.strength, 0.0f, 1.0f);
	return true;
}

/**
 * @brief UVスクロールとカラーランプ用の定数バッファ（パーティクルPSの b2。Particle.PS.hlsl と同じ並び）
 */
struct LookConstants
{
	float scrollSpeedU;
	float scrollSpeedV;
	uint32_t scrollEnabled;
	uint32_t rampEnabled;       ///< ランプテクスチャが読めていないときは 0
	uint32_t rampMode;
	float rampStrength;
	uint32_t softEnabled;       ///< Soft Particle。シーン深度が渡されていないビューでは PS 側で無効になる
	float softDistance;
	uint32_t distortionEnabled; ///< Distortion。撮影したシーンカラーが渡されていないビューでは PS 側で無効になる
	uint32_t distortionMode;
	float distortionStrength;
	uint32_t hasDistortionTexture;
};
static_assert(sizeof(LookConstants) == 48, "LookConstants のサイズがシェーダー側と一致しません");

/**
 * @brief 設定からGPU用の定数を作る
 * @param scroll 丸め済みのUVスクロール設定
 * @param ramp 丸め済みのカラーランプ設定
 * @param hasRampTexture ランプテクスチャが有効か
 * @param soft 丸め済みのSoft Particle設定
 * @param distortion 丸め済みのDistortion設定
 * @param hasDistortionTexture 歪みテクスチャが有効か
 */
inline LookConstants MakeLookConstants(const UvScrollSettings& scroll, const ColorRampSettings& ramp, bool hasRampTexture,
	const SoftParticleSettings& soft, const DistortionSettings& distortion, bool hasDistortionTexture)
{
	LookConstants constants{};
	constants.scrollSpeedU = scroll.speedU;
	constants.scrollSpeedV = scroll.speedV;
	constants.scrollEnabled = scroll.enabled ? 1u : 0u;
	constants.rampEnabled = (ramp.enabled && hasRampTexture) ? 1u : 0u;
	constants.rampMode = static_cast<uint32_t>(ramp.mode);
	constants.rampStrength = ramp.strength;
	constants.softEnabled = soft.enabled ? 1u : 0u;
	constants.softDistance = soft.distance;
	constants.distortionEnabled = distortion.enabled ? 1u : 0u;
	constants.distortionMode = static_cast<uint32_t>(distortion.mode);
	constants.distortionStrength = distortion.strength;
	constants.hasDistortionTexture = hasDistortionTexture ? 1u : 0u;
	return constants;
}

/**
 * @brief ディゾルブ用の定数バッファ（パーティクルPSの b1。Particle.PS.hlsl と同じ並び）
 */
struct DissolveConstants
{
	float startAge;
	float endAge;
	float edgeWidth;
	float noiseScale;
	Vector3 edgeColor;
	float edgeIntensity;
	uint32_t enabled;
	uint32_t hasNoiseTexture;   ///< 0 ならシェーダー内のプロシージャルノイズを使う
	uint32_t randomOffset;
	uint32_t padding;
};
static_assert(sizeof(DissolveConstants) == 48, "DissolveConstants のサイズがシェーダー側と一致しません");

/**
 * @brief 設定からGPU用の定数を作る
 * @param settings 丸め済みの設定
 * @param hasNoiseTexture 専用ノイズテクスチャが有効か
 */
inline DissolveConstants MakeDissolveConstants(const DissolveSettings& settings, bool hasNoiseTexture)
{
	DissolveConstants constants{};
	constants.startAge = settings.startAge;
	constants.endAge = settings.endAge;
	constants.edgeWidth = settings.edgeWidth;
	constants.noiseScale = settings.noiseScale;
	constants.edgeColor = settings.edgeColor;
	constants.edgeIntensity = settings.edgeIntensity;
	constants.enabled = settings.enabled ? 1u : 0u;
	constants.hasNoiseTexture = hasNoiseTexture ? 1u : 0u;
	constants.randomOffset = settings.randomOffset ? 1u : 0u;
	return constants;
}

/**
 * @brief 座標変換行列データ
 */
struct TransformationMatrix
{
    // ワールドビュープロジェクション行列
    Matrix4x4 WVP;
    // ワールド行列
    Matrix4x4 World;
    // ワールド逆転置行列
    Matrix4x4 WorldInverseTranspose;
};

/**
 * @brief まとめて描く（インスタンシング）ときの1体分のデータ
 * @details 行列に、1体ごとの色を足した物。色はマテリアルの色に掛ける（白なら変わらない）。
 *          シェーダー側（InstancedObject3d / InstancedGBufferPass / InstancedShadowMap の VS）の構造体と同じ並びにする
 */
struct InstanceData : TransformationMatrix
{
    Vector4 color = { 1.0f, 1.0f, 1.0f, 1.0f };
};

/**
 * @brief ライン用座標変換行列データ
 */
struct LineTransformationMatrix
{
    // ワールドビュープロジェクション行列
	Matrix4x4 WVP;
    // ワールド行列
	Matrix4x4 World;
};

/**
 * @brief トランスフォーム
 */
struct Transform
{
    // スケール
    Vector3 scale;
    // 回転
    Vector3 rotate;
    // 平行移動
    Vector3 translate;

    /**
     * @brief デフォルトコンストラクタ
     */
    Transform()
        : scale({ 1.0f, 1.0f, 1.0f })
        , rotate({ 0.0f, 0.0f, 0.0f })
        , translate({ 0.0f, 0.0f, 0.0f })
    {
    }

    /**
     * @brief パラメータ付きコンストラクタ
     * @param s スケール
     * @param r 回転
     * @param t 平行移動
     */
    Transform(const Vector3& s, const Vector3& r, const Vector3& t)
        : scale(s)
        , rotate(r)
        , translate(t)
    {
	}
};

/**
 * @brief マテリアルデータ
 */
struct MaterialData
{
    // マテリアル名
    std::string name;
    // テクスチャファイルパス
    std::string textureFilePath;
    // テクスチャインデックス
    uint32_t textureIndex = 0;
};

/**
 * @brief メッシュデータ（1つのサブメッシュ）
 */
struct MeshData
{
    // 頂点データ
    std::vector<VertexData> vertices;
    // インデックスデータ
    std::vector<uint32_t> indices;
    // 使用するマテリアルのインデックス
    uint32_t materialIndex = 0;
};

/**
 * @brief ノード
 */
struct Node
{
    // ローカル変換行列
	Matrix4x4 localMatrix;
    // ノード名
	std::string name;
    // 子ノード
	std::vector<Node> children;
};

/**
 * @brief モデルデータ
 */
struct ModelData
{
    // メッシュデータ（マルチメッシュ対応）
    std::vector<MeshData> meshes;
    // マテリアルデータ（マルチマテリアル対応）
    std::vector<MaterialData> materials;
    // ルートノード
	Node rootNode;
};

/**
 * @brief GPU用カメラデータ
 */
struct CameraForGPU
{
    // ワールド座標
    Vector3 worldPos;
    // パディング（アラインメント用）
    float padding;
};

/*==========================================================
 * スキニング用データ構造
 *==========================================================*/

/**
 * @brief スキニング用頂点データ
 */
struct SkinnedVertexData
{
    // 位置
    Vector4 position;
    // テクスチャ座標
    KCE::Vector2 texcoord;
    // 法線
    Vector3 normal;
    // 影響するボーンのインデックス
    uint32_t boneIndices[kMaxBoneInfluence];
    // 各ボーンの重み
    float boneWeights[kMaxBoneInfluence];

    SkinnedVertexData()
        : position{ 0, 0, 0, 1 }
        , texcoord{ 0, 0 }
        , normal{ 0, 1, 0 }
    {
        for (uint32_t i = 0; i < kMaxBoneInfluence; ++i)
        {
            boneIndices[i] = 0;
            boneWeights[i] = 0.0f;
        }
    }
};

// HLSLシェーダーとのサイズ一致を確認
static_assert(sizeof(SkinnedVertexData) == 68, "SkinnedVertexData size must be 68 bytes to match HLSL shader");

/**
 * @brief ボーン情報
 */
struct BoneInfo
{
    // ボーン名
    std::string name;
    // 親ボーンのインデックス（-1でルート）
    int32_t parentIndex = -1;
    // オフセット行列（逆バインドポーズ行列）
    Matrix4x4 offsetMatrix;
    // デフォルトローカル変換（バインドポーズ）
    Matrix4x4 defaultLocalTransform;
    
    BoneInfo() : offsetMatrix(MakeIdentity4x4()), defaultLocalTransform(MakeIdentity4x4()) {}
};

/**
 * @brief スケルトン（ボーン階層）
 */
struct Skeleton
{
    // 全ボーン情報
    std::vector<BoneInfo> bones;
    // ボーン名からインデックスへのマップ
    std::unordered_map<std::string, uint32_t> boneNameToIndex;
    // Armatureノードのトランスフォーム行列（スケルトンルートの変換）
    Matrix4x4 armatureTransform = MakeIdentity4x4();

    /**
     * @brief ボーン名からインデックスを取得
     * @param name ボーン名
     * @return ボーンインデックス（見つからない場合は-1）
     */
    int32_t GetBoneIndex(const std::string& name) const
    {
        auto it = boneNameToIndex.find(name);
        if (it != boneNameToIndex.end())
        {
            return static_cast<int32_t>(it->second);
        }
        return -1;
    }
};

/**
 * @brief アニメーションキーフレーム
 */
template <typename T>
struct AnimationKey
{
    float time;
    T value;
};

/**
 * @brief アニメーションチャンネル（1つのボーンのアニメーション）
 */
struct AnimationChannel
{
    // ボーン名
    std::string boneName;
    // ボーンインデックス（ランタイムで設定）
    int32_t boneIndex = -1;
    // 位置キーフレーム
    std::vector<AnimationKey<Vector3>> positionKeys;
    // 回転キーフレーム
    std::vector<AnimationKey<Quaternion>> rotationKeys;
    // スケールキーフレーム
    std::vector<AnimationKey<Vector3>> scaleKeys;
};

/**
 * @brief アニメーションクリップ
 */
struct AnimationClip
{
    // アニメーション名
    std::string name;
    // アニメーションの長さ（秒）
    float duration = 0.0f;
    // ティック/秒
    float ticksPerSecond = 25.0f;
    // 各ボーンのアニメーションチャンネル
    std::vector<AnimationChannel> channels;
};

/**
 * @brief スキニング用メッシュデータ
 */
struct SkinnedMeshData
{
    // スキニング用頂点データ
    std::vector<SkinnedVertexData> vertices;
    // インデックスデータ
    std::vector<uint32_t> indices;
    // 使用するマテリアルのインデックス
    uint32_t materialIndex = 0;
};

/**
 * @brief スキニング用モデルデータ
 */
struct SkinnedModelData
{
    // スキニング用メッシュデータ
    std::vector<SkinnedMeshData> meshes;
    // マテリアルデータ
    std::vector<MaterialData> materials;
    // スケルトン
    Skeleton skeleton;
    // アニメーションクリップ
    std::vector<AnimationClip> animations;
    // ルートノード
    Node rootNode;
};
} // namespace KCE
