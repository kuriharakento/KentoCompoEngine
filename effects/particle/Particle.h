#pragma once
#include "math/Vector3.h"
#include "math/Vector4.h"
#include "math/Quaternion.h"
#include "math/MatrixFunc.h"
#include <cstdint>
#include <cstddef>
#include <type_traits>

namespace KCE
{
/**
 * @brief パーティクルデータ構造（CPU/GPU統一レイアウト）
 * 
 * 個々のパーティクルの状態を保持する構造体。
 * CPU/GPUシミュレーション両対応。16バイトアライメント。
 */
struct alignas(16) Particle
{
	//===== Transform (48 bytes) =====//
	Vector3 position = {};       // 位置 (12 bytes)
	float pad0 = 0.0f;           // アライメント (4 bytes)
	
	Vector3 velocity = {};       // 速度 (12 bytes)
	float pad1 = 0.0f;           // アライメント (4 bytes)
	
	Vector3 scale = { 1, 1, 1 }; // スケール (12 bytes)
	float pad2 = 0.0f;           // アライメント (4 bytes)

	//===== Rotation (16 bytes) =====//
	Vector3 rotation = {};       // オイラー角 (XYZ) (12 bytes)
	float customData0 = 0.0f;    // カスタムデータX（回転の4要素目の空きを使う）。InitialCustomData が書く (4 bytes)

	//===== Appearance (16 bytes) =====//
	Vector4 color = { 1, 1, 1, 1 }; // カラー (RGBA)
	
	//===== Initial Color (16 bytes) =====//
	Vector4 initialColor = { 1, 1, 1, 1 }; // InitialColorModuleで設定された初期カラー

	//===== Lifetime (16 bytes) =====//
	float age = 0.0f;            // 経過時間
	float lifetime = 1.0f;       // 寿命
	float ribbonWidth = 1.0f;    // リボン幅
	uint32_t flags = 0;          // ビットフラグ (bit0: alive, bit1: ribbonHead)

	//===== IDs (16 bytes) =====//
	uint32_t id = 0;             // パーティクルID
	uint32_t ribbonId = 0;       // リボングループID
	uint32_t spriteIndex = 0;    // テクスチャシートのフレーム番号
	float customData1 = 0.0f;    // カスタムデータY。InitialCustomData が書く

	//===== Flags =====//
	static constexpr uint32_t FLAG_ALIVE = 1 << 0;
	static constexpr uint32_t FLAG_RIBBON_HEAD = 1 << 1;

	bool IsAlive() const { return (flags & FLAG_ALIVE) != 0; }
	void SetAlive(bool alive) { 
		if (alive) flags |= FLAG_ALIVE; 
		else flags &= ~FLAG_ALIVE; 
	}
	
	bool IsRibbonHead() const { return (flags & FLAG_RIBBON_HEAD) != 0; }
	void SetRibbonHead(bool head) {
		if (head) flags |= FLAG_RIBBON_HEAD;
		else flags &= ~FLAG_RIBBON_HEAD;
	}

	float NormalizedAge() const { return lifetime > 0.0f ? age / lifetime : 1.0f; }
};
// Total: 128 bytes (16バイトの倍数) - initialColorフィールド追加

static_assert(std::is_standard_layout_v<Particle>, "Particle must be standard layout");
static_assert(sizeof(Particle) == 128, "Particle size must be 128 bytes");
static_assert(alignof(Particle) == 16, "Particle alignment must be 16");

static_assert(offsetof(Particle, position) == 0, "offsetof position must be 0");
static_assert(offsetof(Particle, velocity) == 16, "offsetof velocity must be 16");
static_assert(offsetof(Particle, scale) == 32, "offsetof scale must be 32");
static_assert(offsetof(Particle, rotation) == 48, "offsetof rotation must be 48");
static_assert(offsetof(Particle, color) == 64, "offsetof color must be 64");
static_assert(offsetof(Particle, initialColor) == 80, "offsetof initialColor must be 80");
static_assert(offsetof(Particle, age) == 96, "offsetof age must be 96");
static_assert(offsetof(Particle, lifetime) == 100, "offsetof lifetime must be 100");
static_assert(offsetof(Particle, ribbonWidth) == 104, "offsetof ribbonWidth must be 104");
static_assert(offsetof(Particle, flags) == 108, "offsetof flags must be 108");
static_assert(offsetof(Particle, id) == 112, "offsetof id must be 112");
static_assert(offsetof(Particle, ribbonId) == 116, "offsetof ribbonId must be 116");
static_assert(offsetof(Particle, spriteIndex) == 120, "offsetof spriteIndex must be 120");
static_assert(offsetof(Particle, customData1) == 124, "offsetof customData1 must be 124");
static_assert(offsetof(Particle, customData0) == 60, "offsetof customData0 must be 60");

/**
 * @brief GPU転送用パーティクルインスタンスデータ
 *
 * カメラに依存する値（ビルボード回転・ViewProjection）は持たない。
 * 描画するビューのカメラで頂点シェーダーが合成するため、サブビューや
 * 複数カメラのプレビューでも同じインスタンスデータを使い回せる。
 */
struct ParticleGPU
{
	Matrix4x4 world;        // billboard != 0 のとき上3x3はビルボード前のローカル回転・スケール
	Vector4 color;
	Vector4 uvOffsetScale;  // テクスチャシート用 (offsetX, offsetY, scaleX, scaleY)
	uint32_t billboard = 0; // 0: worldをそのまま使う / 1: カメラ方向へビルボード
	float age01 = 0.0f;     // 正規化年齢(0..1)。ディゾルブの進行度に使う
	float seed = 0.0f;      // 粒子ごとの乱数(0..1)。ディゾルブのノイズ位置をずらす
	float customData0 = 0.0f; // 粒子ごとのカスタムデータX。ディゾルブの進行度に加える
	float customData1 = 0.0f; // 粒子ごとのカスタムデータY。UVスクロール速度の倍率に (1+Y) として掛ける
};
static_assert(sizeof(ParticleGPU) == 116, "ParticleGPU must match ParticleForGPU in Particle.hlsli");

/**
 * @brief テクスチャシートのフレーム番号から uvOffsetScale を作る
 * @param spriteIndex フレーム番号（列×行を超えたら折り返す）
 * @param columns 列数。1 以下かつ行も 1 以下ならシート無効
 * @param rows 行数
 * @return (offsetX, offsetY, scaleX, scaleY)
 */
inline Vector4 MakeSheetUvOffsetScale(uint32_t spriteIndex, uint32_t columns, uint32_t rows)
{
	columns = columns > 0 ? columns : 1;
	rows = rows > 0 ? rows : 1;
	if (columns == 1 && rows == 1) return { 0.0f, 0.0f, 1.0f, 1.0f };

	const uint32_t frame = spriteIndex % (columns * rows);
	const float scaleX = 1.0f / static_cast<float>(columns);
	const float scaleY = 1.0f / static_cast<float>(rows);
	return { static_cast<float>(frame % columns) * scaleX, static_cast<float>(frame / columns) * scaleY, scaleX, scaleY };
}

/**
 * @brief 粒子IDから 0..1 の乱数を作る（PCGハッシュ。ParticleConvert.CS.hlsl と同じ式）
 * @param id パーティクルID
 */
inline float ParticleSeed01(uint32_t id)
{
	// PCGハッシュの定数
	uint32_t hash = id * 747796405u + 2891336453u;
	hash = ((hash >> ((hash >> 28u) + 4u)) ^ hash) * 277803737u;
	hash = (hash >> 22u) ^ hash;
	return static_cast<float>(hash & 0xFFFFFFu) / 16777216.0f;
}

/**
 * @brief パーティクル描画時のビュー定数（描画するカメラごとに確保する）
 */
struct ParticleViewConstants
{
	Matrix4x4 viewProjection;
	Matrix4x4 billboard; // カメラの回転（背面向き補正込み）。平行移動なし
	// ここから下はピクセルシェーダー（Particle.PS.hlsl の b3）だけが読む。頂点シェーダーは先頭の2つだけ宣言している
	Matrix4x4 invProjection;     // Soft Particle でシーン深度をビュー空間の深度に戻すのに使う
	uint32_t hasSceneDepth = 0;  // 1 のとき、シーン深度のSRVが結ばれている
	uint32_t hasSceneColor = 0;  // 1 のとき、撮影したシーンカラーのSRVが結ばれている（Distortion 用）
	uint32_t padding[2] = {};
};
static_assert(sizeof(ParticleViewConstants) == 208, "ParticleViewConstants must match the cbuffers in Particle.VS/PS.hlsl");
} // namespace KCE
