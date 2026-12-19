#pragma once
#include <cmath>
#include <cstdint>
#include <fstream>
#include <string>
#include <nlohmann/json.hpp>

namespace KCE
{
/**
 * @brief シェイクの強さが時間でどう減っていくか
 */
enum class ShakeFalloff
{
	Linear,      // 一定のペースで減る
	EaseOutQuad, // 最初にガクッと減って、最後はゆっくり消える（打撃向き）
	Exponential, // 指数で減る。尾を引く感じ
};

NLOHMANN_JSON_SERIALIZE_ENUM(ShakeFalloff, {
	{ ShakeFalloff::Linear, "Linear" },
	{ ShakeFalloff::EaseOutQuad, "EaseOutQuad" },
	{ ShakeFalloff::Exponential, "Exponential" },
})

/**
 * @brief カメラシェイク1回分の調整値
 *
 * - 手触りの調整はここだけ触ればいい。JSON にそのまま出し入れできる
 * - JSON に無い項目は、ここの初期値のままになる
 */
struct ShakeProfile
{
	// 位置の揺れの強さ（m）
	float positionIntensity = 0.3f;
	// 回転の揺れの強さ（度）。0 なら回転しない
	float rotationIntensity = 0.0f;
	// 継続時間（秒）
	float duration = 0.25f;
	// 揺れの細かさ（Hz）。大きいほど細かく震える
	float frequency = 25.0f;
	// 強さの減り方
	ShakeFalloff falloff = ShakeFalloff::EaseOutQuad;
	// 方向への偏り（0〜1）。0 で全軸ばらばら、1 で StartShake に渡した向きだけ揺れる
	float directionBias = 0.0f;
	// 進める時計の名前。Real ならヒットストップ中も揺れる。Game ならスローにも従う
	std::string clock = "Real";
};

NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(ShakeProfile,
	positionIntensity, rotationIntensity, duration, frequency, falloff, directionBias, clock)

namespace ShakeDetail
{
// 指数の減衰の速さ。大きいほど早く落ちる（5 でほぼ 0.7% まで落ちる）
constexpr float kExponentialRate = 5.0f;
// 整数ハッシュの係数（よく使われる混ぜ方。値そのものに意味は無い）
constexpr uint32_t kHashMulA = 0x7feb352dU;
constexpr uint32_t kHashMulB = 0x846ca68bU;
constexpr uint32_t kHashShiftA = 16;
constexpr uint32_t kHashShiftB = 15;
// 格子点ごとに seed をずらすための素数
constexpr uint32_t kLatticePrime = 0x9e3779b1U;
// ハッシュの下位24bitを使って -1〜1 にするための値
constexpr uint32_t kHashMask = 0xFFFFFFU;
constexpr float kHashHalfRange = 8388608.0f; // 2^23
} // namespace ShakeDetail

/**
 * @brief 減衰カーブの値を出す
 * @param falloff 減り方
 * @param progress 経過割合（0 が開始、1 が終了）。範囲外は 0〜1 に丸める
 * @return 強さの倍率。開始で 1、終了で 0
 */
inline float EvaluateShakeFalloff(ShakeFalloff falloff, float progress)
{
	if (progress <= 0.0f) { return 1.0f; }
	if (progress >= 1.0f) { return 0.0f; }

	const float remain = 1.0f - progress;
	switch (falloff)
	{
	case ShakeFalloff::EaseOutQuad:
		return remain * remain;
	case ShakeFalloff::Exponential:
	{
		// 終了でちょうど 0 になるように、終端の値を引いて割り戻す
		const float tail = std::exp(-ShakeDetail::kExponentialRate);
		return (std::exp(-ShakeDetail::kExponentialRate * progress) - tail) / (1.0f - tail);
	}
	case ShakeFalloff::Linear:
	default:
		return remain;
	}
}

/**
 * @brief 整数から -1〜1 の値を決定的に出す（同じ入力なら同じ値）
 */
inline float HashToSignedFloat(uint32_t x)
{
	x ^= x >> ShakeDetail::kHashShiftA;
	x *= ShakeDetail::kHashMulA;
	x ^= x >> ShakeDetail::kHashShiftB;
	x *= ShakeDetail::kHashMulB;
	x ^= x >> ShakeDetail::kHashShiftA;
	return static_cast<float>(x & ShakeDetail::kHashMask) / ShakeDetail::kHashHalfRange - 1.0f;
}

/**
 * @brief なめらかな1次元の値ノイズ（-1〜1）
 * @details 整数の位置ごとにランダムな値を決めて、間を smoothstep でつなぐ。
 *          rand() と違って決定的なので、同じ seed なら毎回同じ揺れになる。
 * @param seed 揺れの種。軸ごと・シェイクごとにずらす
 * @param x 位置。時間 × 周波数を渡す
 */
inline float ValueNoise1D(uint32_t seed, float x)
{
	const float floorX = std::floor(x);
	const float fraction = x - floorX;
	const uint32_t cell = static_cast<uint32_t>(static_cast<int32_t>(floorX));
	const float a = HashToSignedFloat(seed + cell * ShakeDetail::kLatticePrime);
	const float b = HashToSignedFloat(seed + (cell + 1) * ShakeDetail::kLatticePrime);
	// smoothstep: 3t^2 - 2t^3（数式由来）
	const float t = fraction * fraction * (3.0f - 2.0f * fraction);
	return a + (b - a) * t;
}

/**
 * @brief JSON ファイルから ShakeProfile を読む
 * @param path JSON ファイルのパス
 * @param out 読み込み先。失敗したときは変更しない
 * @return 読めたら true
 */
inline bool LoadShakeProfile(const std::string& path, ShakeProfile& out)
{
	std::ifstream file(path);
	if (!file) { return false; }
	const nlohmann::json json = nlohmann::json::parse(file, nullptr, false);
	if (json.is_discarded() || !json.is_object()) { return false; }
	out = json.get<ShakeProfile>();
	return true;
}

/**
 * @brief ShakeProfile を JSON ファイルに書く
 * @param path JSON ファイルのパス
 * @param profile 書き出す内容
 * @return 書けたら true
 */
inline bool SaveShakeProfile(const std::string& path, const ShakeProfile& profile)
{
	std::ofstream file(path);
	if (!file) { return false; }
	file << nlohmann::json(profile).dump(4);
	return true;
}
} // namespace KCE
