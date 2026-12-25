#pragma once
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace KCE
{
class DirectXCommon;

/**
 * @brief 文字の役。役ごとに書体を変えられる
 */
enum class GlyphRole : uint8_t
{
	Body,    // 本文。何も指定しないとこれ
	Heading, // 見出し
	Number,  // 数字と英字
	Count,
};

/**
 * @brief 1つの役に使う書体。ゲーム側が決めて GlyphAtlas::Build に渡す
 */
struct GlyphFontDesc
{
	GlyphRole role = GlyphRole::Body;
	// 書体のファイル。Windows に入れずに直接読む。読めなければ PC の書体で描く
	std::filesystem::path filePath;
	// 描いておく大きさ（ピクセル）。表示より小さくない中で、いちばん近いものを使う。空なら Build の fontPixelSize
	std::vector<uint32_t> pixelSizes;
	// 見た目の大きさをそろえるための倍率
	float sizeScale = 1.0f;
	// 行の上端からベースラインまでと、行の高さ（文字の大きさに対する割合）。0 なら書体の値を使う
	float ascentRatio = 0.0f;
	float lineHeightRatio = 0.0f;
	// 起動時に先に描いておく文字（UTF-8）
	std::string prefillText;
};

/**
 * @brief アトラス内の1文字の位置と並べ方（ピクセル）
 */
struct GlyphInfo
{
	// アトラス内の絵の左上と大きさ。空白など絵の無い文字は 0
	float x = 0.0f;
	float y = 0.0f;
	float width = 0.0f;
	float height = 0.0f;
	// ベースラインの原点から絵の左上までのずれ
	float offsetX = 0.0f;
	float offsetY = 0.0f;
	// 次の文字までの幅
	float advance = 0.0f;
};

/**
 * @brief DirectWrite で文字を描いて、1枚のテクスチャに詰めて持つ（動的アトラス）
 *
 * - 起動時は ASCII・かな・記号だけ描いておき、漢字などは初めて使われたときに描き足す
 * - 役（本文・見出し・数字）ごとに書体のファイルを渡せる。渡さなければ PC の日本語フォントで描く
 * - 無い文字は、役の書体 → 本文の書体 → PC のフォントの順に当たって、見つかったもので描く
 * - 役ごとに大きさを何段か持てる。拡大でぼやけず、縮小でざらつかない段を GetLevel で選ぶ
 * - 描き足した部分は FlushUploads で GPU へ送る。描画コマンドの途中で呼んでよい
 * - テクスチャは TextureManager に kTextureKey で登録する
 */
class GlyphAtlas
{
public:
	/** @brief TextureManager に登録するときの名前 */
	static constexpr const char* kTextureKey = "runtime/glyph_atlas";
	/** @brief アトラスの一辺（ピクセル）。48px で数千文字入る */
	static constexpr uint32_t kTextureSize = 4096;
	/** @brief いちばん大きい段を指す値 */
	static constexpr size_t kLargestLevel = static_cast<size_t>(-1);

	GlyphAtlas();
	~GlyphAtlas();

	/**
	 * @brief フォントを用意して、よく使う文字を先に描いておく
	 * @details 初期化中（GPU の完了待ちより前）に呼ぶこと。
	 * @param dxCommon テクスチャの作成と転送に使う。所有しない（このインスタンスより長生きする前提）
	 * @param fontPixelSize 描くときの文字の大きさ（ピクセル）。fonts で大きさを決めた役には使わない
	 * @param fonts 役ごとの書体。空なら PC の日本語フォントだけで描く
	 * @return 用意できたら真。日本語フォントが見つからない等で失敗したら偽
	 */
	bool Build(DirectXCommon* dxCommon, uint32_t fontPixelSize, const std::vector<GlyphFontDesc>& fonts = {});

	/**
	 * @brief 文字を取り出す。まだ無ければその場で描き足す
	 * @param c UTF-16 の1文字
	 * @param role 文字の役
	 * @param level 大きさの段（GetLevel で選ぶ）
	 * @return どのフォントにも無い、またはアトラスが一杯なら nullptr。
	 *         返したポインタはこのインスタンスが生きている間ずっと有効
	 */
	const GlyphInfo* Acquire(wchar_t c, GlyphRole role = GlyphRole::Body, size_t level = kLargestLevel);

	/**
	 * @brief 表示する大きさに合う段を選ぶ
	 * @param role 文字の役
	 * @param drawSize 画面上の文字の大きさ（ピクセル）
	 */
	size_t GetLevel(GlyphRole role, float drawSize) const;

	/**
	 * @brief 1行の文字列の幅を測る。まだ無い文字は描き足す。確保はしない
	 * @param utf8 文字列（UTF-8）。改行は幅に入れない
	 * @param fontSize 画面上の文字の大きさ（ピクセル）
	 * @param role 文字の役
	 */
	float MeasureWidth(std::string_view utf8, float fontSize, GlyphRole role = GlyphRole::Body);

	/** @brief 描き足した部分を GPU へ送るコマンドを積む。何も無ければ何もしない */
	void FlushUploads();

	/**
	 * @brief フレームの頭で呼ぶ。前のフレームの転送に使ったバッファを捨てる
	 * @details フレームの終わりで GPU の完了を待っている前提。
	 */
	void BeginFrame();

	bool IsReady() const { return ready_; }
	float GetFontPixelSize(GlyphRole role = GlyphRole::Body, size_t level = kLargestLevel) const;
	float GetLineHeight(GlyphRole role = GlyphRole::Body, size_t level = kLargestLevel) const;
	// 行の上端からベースラインまで
	float GetAscent(GlyphRole role = GlyphRole::Body, size_t level = kLargestLevel) const;

private:
	struct Impl;
	std::unique_ptr<Impl> impl_;
	bool ready_ = false;
};
} // namespace KCE
