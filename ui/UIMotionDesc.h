#pragma once
#include <string>

#include <nlohmann/json.hpp>

#include "math/Vector2.h"
#include "math/Vector4.h"

namespace KCE
{
/** @brief 動きの種類 */
enum class UIMotionKind
{
	Fade,	//!< 透明度を fromAlpha から toAlpha へ変える（終わった状態のまま残る）
	Slide,	//!< 位置のずれを fromOffset から toOffset へ動かす（終わった状態のまま残る）
	Pop,	//!< いったん大きくなって、元の大きさに戻る（押したときなど）
	Shake,	//!< 横に揺れて、だんだん収まる
};

/**
 * @brief 進み方のカーブ（イージング）。標準的な関数一式と、自由に曲線を描ける CubicBezier
 * @details In は「ゆっくり始まる」、Out は「ゆっくり止まる」、InOut は両方。名前は easings.net の関数に合わせてある
 */
enum class UIMotionEase
{
	Linear,
	SineIn, SineOut, SineInOut,
	QuadIn, QuadOut, QuadInOut,
	CubicIn, CubicOut, CubicInOut,
	QuartIn, QuartOut, QuartInOut,
	QuintIn, QuintOut, QuintInOut,
	ExpoIn, ExpoOut, ExpoInOut,
	CircIn, CircOut, CircInOut,
	BackIn, BackOut, BackInOut,			//!< 行き過ぎて戻る
	ElasticIn, ElasticOut, ElasticInOut,	//!< ばねのように振れる
	BounceIn, BounceOut, BounceInOut,	//!< 弾む
	CubicBezier,						//!< 制御点 2 つ（UIMotionDesc::bezier）で決める、任意の曲線
};
/** @brief UIMotionEase の数 */
constexpr int kUIMotionEaseCount = static_cast<int>(UIMotionEase::CubicBezier) + 1;

/**
 * @brief 部品 1 つに付ける、単純な動き 1 つぶんの設計図
 *
 * - 名前は、その部品の中で一意にする（ゲームは「部品の名前 + 動きの名前」で再生する）
 * - 動きをつなぐ（終わったら次を再生する）のは、ゲーム側のコードで行う。ここでは 1 つだけ持つ
 * - 種類によって使わない項目は、保存しない
 */
struct UIMotionDesc
{
	std::string name = "motion";
	UIMotionKind kind = UIMotionKind::Fade;
	//! 動く時間（秒）と、再生を始めてから動き出すまでの待ち（秒）
	float duration = 0.3f;
	float delay = 0.0f;
	UIMotionEase ease = UIMotionEase::CubicOut;
	// ease が CubicBezier のときの制御点 (x1, y1, x2, y2)。CSS の cubic-bezier() と同じ。x は 0〜1、y は行き過ぎてもよい
	Vector4 bezier{ 0.25f, 0.1f, 0.25f, 1.0f };

	// Fade
	float fromAlpha = 0.0f;
	float toAlpha = 1.0f;
	// Slide（ピクセル）
	Vector2 fromOffset{ -200.0f, 0.0f };
	Vector2 toOffset{ 0.0f, 0.0f };
	// Pop: 最大でどれだけ大きくなるか（0.2 なら 1.2 倍）
	float popScale = 0.2f;
	// Shake: 最初の揺れ幅（ピクセル）
	float shakeAmplitude = 12.0f;
};

/** @brief 種類・カーブの JSON の文字列 */
const char* UIMotionKindKey(UIMotionKind kind);
bool UIMotionKindFromKey(const std::string& key, UIMotionKind& kind);
const char* UIMotionEaseKey(UIMotionEase ease);
bool UIMotionEaseFromKey(const std::string& key, UIMotionEase& ease);

/** @brief 動き 1 つを JSON にする（使わない項目は出さない） */
nlohmann::ordered_json UIMotionToJson(const UIMotionDesc& motion);
/**
 * @brief JSON から動き 1 つを作る
 * @return 読めたら真。種類が無い・不明なら偽（motion は変わらない）。欠けた項目は既定値のまま
 */
bool UIMotionFromJson(const nlohmann::json& json, UIMotionDesc& motion);
} // namespace KCE
