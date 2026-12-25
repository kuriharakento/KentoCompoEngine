#include "graphics/2d/GlyphAtlas.h"

#include <Windows.h>
#include <dwrite_2.h>
#include <wrl.h>
#include <algorithm>
#include <array>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "DirectXTex/d3dx12.h"
#include "base/DirectXCommon.h"
#include "base/Logger.h"
#include "base/StringUtility.h"
#include "externals/DirectXTex/DirectXTex.h"
#include "manager/graphics/TextureManager.h"

#pragma comment(lib, "dwrite.lib")

namespace KCE
{
namespace
{
constexpr uint32_t kAtlasSize = GlyphAtlas::kTextureSize;
// 隣の文字がにじんで入らないように空ける幅
constexpr uint32_t kGlyphPadding = 2;
constexpr uint32_t kBytesPerPixel = 4;
constexpr uint8_t kOpaque = 255;
constexpr DXGI_FORMAT kAtlasFormat = DXGI_FORMAT_R8G8B8A8_UNORM;
constexpr DWRITE_FONT_WEIGHT kFontWeight = DWRITE_FONT_WEIGHT_SEMI_BOLD;

// 当たるフォントの順。先頭が見た目の基準で、無い文字だけ後ろのフォントで描く
constexpr const wchar_t* kFontFaces[] = { L"Yu Gothic", L"Meiryo", L"MS Gothic", L"Segoe UI Symbol", L"Segoe UI Emoji" };

struct CharRange
{
	wchar_t first;
	wchar_t last;
};
// 起動時に先に描いておく文字。漢字は使われたときに描き足す
constexpr CharRange kPrefillRanges[] = {
	{ 0x0020, 0x007E }, // ASCII
	{ 0x3000, 0x303F }, // 句読点・括弧などの記号
	{ 0x3041, 0x3096 }, // ひらがな
	{ 0x30A0, 0x30FF }, // カタカナ
	{ 0xFF01, 0xFF5E }, // 全角の英数記号
};

constexpr size_t kRoleCount = static_cast<size_t>(GlyphRole::Count);
// どの書体にも無い文字の代わり
constexpr wchar_t kMissingGlyph = L'?';

/**
 * @brief UTF-8 から1文字取り出して、読んだ分だけ text を進める
 * @return UTF-16 で1つに収まらない文字と、壊れた並びは kMissingGlyph
 */
wchar_t PopUtf8(std::string_view& text)
{
	constexpr uint8_t kLead2 = 0xC0;
	constexpr uint8_t kLead3 = 0xE0;
	constexpr uint8_t kLead4 = 0xF0;
	constexpr uint8_t kTailMask = 0x3F;
	constexpr uint32_t kTailBits = 6;
	const uint8_t lead = static_cast<uint8_t>(text.front());
	const size_t length = lead < kLead2 ? 1 : lead < kLead3 ? 2 : lead < kLead4 ? 3 : 4;
	if (length > 3 || length > text.size())
	{
		text.remove_prefix((std::min)(length, text.size()));
		return kMissingGlyph;
	}
	// 先頭のバイトは、長さを表すビットを落とす
	uint32_t code = length == 1 ? lead : lead & (kTailMask >> (length - 1));
	for (size_t i = 1; i < length; ++i)
	{
		code = (code << kTailBits) | (static_cast<uint8_t>(text[i]) & kTailMask);
	}
	text.remove_prefix(length);
	return static_cast<wchar_t>(code);
}

uint32_t AlignUp(uint32_t value, uint32_t alignment)
{
	return (value + alignment - 1) / alignment * alignment;
}
} // namespace

struct GlyphAtlas::Impl
{
	// 所有しない
	DirectXCommon* dxCommon = nullptr;

	Microsoft::WRL::ComPtr<IDWriteFactory2> factory;
	struct Face
	{
		Microsoft::WRL::ComPtr<IDWriteFontFace> face;
		float sizeScale = 1.0f;
	};
	struct RoleFont
	{
		// 当たる書体の順
		std::vector<Face> faces;
		// 小さい順
		std::vector<float> pixelSizes;
		float ascentRatio = 0.0f;
		float lineHeightRatio = 0.0f;
	};
	std::array<RoleFont, kRoleCount> roles;
	// 書体を渡されなかった役は本文を使う。同じ絵を二重に描かないように、鍵も本文にそろえる
	std::array<GlyphRole, kRoleCount> resolved{};

	// 鍵は「役 + 段 + 文字」。要素のアドレスは再ハッシュでも変わらないので、Acquire はポインタを返してよい
	std::unordered_map<uint32_t, GlyphInfo> glyphs;
	// どのフォントにも無かった文字。毎回探し直さない
	std::unordered_set<uint32_t> missing;

	// CPU 側の濃さ（1ピクセル1バイト）。GPU へは変わった矩形だけ送る
	std::vector<uint8_t> coverage;
	// 棚詰め（左から詰めて、はみ出したら次の段へ）
	uint32_t cursorX = kGlyphPadding;
	uint32_t cursorY = kGlyphPadding;
	uint32_t shelfHeight = 0;
	bool full = false;

	bool dirty = false;
	uint32_t dirtyLeft = 0;
	uint32_t dirtyTop = 0;
	uint32_t dirtyRight = 0;
	uint32_t dirtyBottom = 0;

	Microsoft::WRL::ComPtr<ID3D12Resource> texture;
	D3D12_RESOURCE_STATES state = D3D12_RESOURCE_STATE_COPY_DEST;
	// 転送に使ったバッファ。GPU が使い終わるまで持っておく
	std::vector<Microsoft::WRL::ComPtr<ID3D12Resource>> pendingUploads;

	void MarkDirty(uint32_t left, uint32_t top, uint32_t right, uint32_t bottom)
	{
		if (!dirty)
		{
			dirtyLeft = left;
			dirtyTop = top;
			dirtyRight = right;
			dirtyBottom = bottom;
			dirty = true;
			return;
		}
		dirtyLeft = (std::min)(dirtyLeft, left);
		dirtyTop = (std::min)(dirtyTop, top);
		dirtyRight = (std::max)(dirtyRight, right);
		dirtyBottom = (std::max)(dirtyBottom, bottom);
	}

	void Transition(D3D12_RESOURCE_STATES next)
	{
		if (state == next)
		{
			return;
		}
		const auto barrier = CD3DX12_RESOURCE_BARRIER::Transition(texture.Get(), state, next);
		dxCommon->GetCommandList()->ResourceBarrier(1, &barrier);
		state = next;
	}

	GlyphRole Resolve(GlyphRole role) const { return resolved[static_cast<size_t>(role)]; }
	const RoleFont& Font(GlyphRole role) const { return roles[static_cast<size_t>(Resolve(role))]; }

	static uint32_t MakeKey(GlyphRole role, size_t level, wchar_t c)
	{
		constexpr uint32_t kRoleShift = 24;
		constexpr uint32_t kLevelShift = 16;
		return static_cast<uint32_t>(role) << kRoleShift | static_cast<uint32_t>(level) << kLevelShift | static_cast<uint32_t>(c);
	}

	/** @brief 書体のファイルを直接読む。読めなければ nullptr */
	Microsoft::WRL::ComPtr<IDWriteFontFace> LoadFace(const std::filesystem::path& path);

	/**
	 * @brief 渡された書体と PC の書体から、役ごとの当たる順と大きさを決める
	 * @return 使える書体が1つも無い役があれば偽
	 */
	bool SetupRoles(const std::vector<Face>& systemFaces, uint32_t fontPixelSize, const std::vector<GlyphFontDesc>& fonts);

	/**
	 * @brief 1文字を描いてアトラスへ詰める
	 * @param font 使う書体
	 * @param pixelSize 描く大きさ（書体ごとの倍率を掛ける前）
	 * @return 描けたら真（空白のように絵の無い文字も真）
	 */
	bool Rasterize(wchar_t c, const RoleFont& font, float pixelSize, GlyphInfo& out);
};

Microsoft::WRL::ComPtr<IDWriteFontFace> GlyphAtlas::Impl::LoadFace(const std::filesystem::path& path)
{
	std::error_code error;
	const std::filesystem::path fullPath = std::filesystem::absolute(path, error);
	Microsoft::WRL::ComPtr<IDWriteFontFile> file;
	BOOL supported = FALSE;
	DWRITE_FONT_FILE_TYPE fileType = DWRITE_FONT_FILE_TYPE_UNKNOWN;
	DWRITE_FONT_FACE_TYPE faceType = DWRITE_FONT_FACE_TYPE_UNKNOWN;
	UINT32 faceCount = 0;
	if (error
		|| FAILED(factory->CreateFontFileReference(fullPath.c_str(), nullptr, &file))
		|| FAILED(file->Analyze(&supported, &fileType, &faceType, &faceCount))
		|| !supported || faceCount == 0)
	{
		return nullptr;
	}
	Microsoft::WRL::ComPtr<IDWriteFontFace> face;
	IDWriteFontFile* files[] = { file.Get() };
	if (FAILED(factory->CreateFontFace(faceType, 1, files, 0, DWRITE_FONT_SIMULATIONS_NONE, &face)))
	{
		return nullptr;
	}
	return face;
}

bool GlyphAtlas::Impl::SetupRoles(const std::vector<Face>& systemFaces, uint32_t fontPixelSize, const std::vector<GlyphFontDesc>& fonts)
{
	std::array<Face, kRoleCount> ownFaces;
	std::array<const GlyphFontDesc*, kRoleCount> descs{};
	for (const GlyphFontDesc& desc : fonts)
	{
		const size_t index = static_cast<size_t>(desc.role);
		if (index >= kRoleCount)
		{
			continue;
		}
		descs[index] = &desc;
		ownFaces[index] = { LoadFace(desc.filePath), desc.sizeScale };
		if (!ownFaces[index].face)
		{
			Logger::Log("GlyphAtlas: 書体を読めなかったので、代わりの書体で描く: " + StringUtility::ConvertString(desc.filePath.wstring()) + "\n", Logger::LogLevel::Warning);
		}
	}

	constexpr size_t kBody = static_cast<size_t>(GlyphRole::Body);
	for (size_t i = 0; i < kRoleCount; ++i)
	{
		resolved[i] = descs[i] ? static_cast<GlyphRole>(i) : GlyphRole::Body;
		if (!descs[i] && i != kBody)
		{
			continue;
		}
		RoleFont& font = roles[i];
		if (ownFaces[i].face)
		{
			font.faces.push_back(ownFaces[i]);
		}
		if (i != kBody && ownFaces[kBody].face)
		{
			font.faces.push_back(ownFaces[kBody]);
		}
		font.faces.insert(font.faces.end(), systemFaces.begin(), systemFaces.end());
		if (font.faces.empty())
		{
			return false;
		}

		if (descs[i])
		{
			for (const uint32_t size : descs[i]->pixelSizes)
			{
				font.pixelSizes.push_back(static_cast<float>(size));
			}
			std::sort(font.pixelSizes.begin(), font.pixelSizes.end());
		}
		if (font.pixelSizes.empty())
		{
			font.pixelSizes.push_back(static_cast<float>(fontPixelSize));
		}

		// 行の高さとベースラインは、指定が無ければ先頭のフォントに合わせる
		const Face& primary = font.faces.front();
		DWRITE_FONT_METRICS metrics{};
		primary.face->GetMetrics(&metrics);
		const float designToRatio = primary.sizeScale / static_cast<float>(metrics.designUnitsPerEm);
		font.ascentRatio = static_cast<float>(metrics.ascent) * designToRatio;
		font.lineHeightRatio = static_cast<float>(metrics.ascent + metrics.descent + metrics.lineGap) * designToRatio;
		if (descs[i] && descs[i]->ascentRatio > 0.0f)
		{
			font.ascentRatio = descs[i]->ascentRatio;
		}
		if (descs[i] && descs[i]->lineHeightRatio > 0.0f)
		{
			font.lineHeightRatio = descs[i]->lineHeightRatio;
		}
	}
	return true;
}

bool GlyphAtlas::Impl::Rasterize(wchar_t c, const RoleFont& font, float pixelSize, GlyphInfo& out)
{
	const UINT32 codePoint = static_cast<UINT32>(c);
	IDWriteFontFace* face = nullptr;
	UINT16 glyphIndex = 0;
	float emSize = pixelSize;
	for (const Face& candidate : font.faces)
	{
		UINT16 index = 0;
		// 0 はそのフォントに無い（豆腐の）グリフ
		if (SUCCEEDED(candidate.face->GetGlyphIndices(&codePoint, 1, &index)) && index != 0)
		{
			face = candidate.face.Get();
			emSize = pixelSize * candidate.sizeScale;
			glyphIndex = index;
			break;
		}
	}
	if (!face)
	{
		return false;
	}

	DWRITE_FONT_METRICS fontMetrics{};
	face->GetMetrics(&fontMetrics);
	DWRITE_GLYPH_METRICS glyphMetrics{};
	if (FAILED(face->GetDesignGlyphMetrics(&glyphIndex, 1, &glyphMetrics, FALSE)))
	{
		return false;
	}
	const float designToPixel = emSize / static_cast<float>(fontMetrics.designUnitsPerEm);
	float advance = static_cast<float>(glyphMetrics.advanceWidth) * designToPixel;

	DWRITE_GLYPH_OFFSET offset{};
	DWRITE_GLYPH_RUN run{};
	run.fontFace = face;
	run.fontEmSize = emSize;
	run.glyphCount = 1;
	run.glyphIndices = &glyphIndex;
	run.glyphAdvances = &advance;
	run.glyphOffsets = &offset;

	// グレースケールのアンチエイリアス。ALIASED_1x1 で1ピクセル1バイトの濃さが取れる
	Microsoft::WRL::ComPtr<IDWriteGlyphRunAnalysis> analysis;
	if (FAILED(factory->CreateGlyphRunAnalysis(&run, nullptr, DWRITE_RENDERING_MODE_NATURAL_SYMMETRIC, DWRITE_MEASURING_MODE_NATURAL,
		DWRITE_GRID_FIT_MODE_DEFAULT, DWRITE_TEXT_ANTIALIAS_MODE_GRAYSCALE, 0.0f, 0.0f, &analysis)))
	{
		return false;
	}
	RECT bounds{};
	if (FAILED(analysis->GetAlphaTextureBounds(DWRITE_TEXTURE_ALIASED_1x1, &bounds)))
	{
		return false;
	}

	out = GlyphInfo{};
	out.advance = advance;
	const uint32_t width = static_cast<uint32_t>((std::max)(0L, bounds.right - bounds.left));
	const uint32_t height = static_cast<uint32_t>((std::max)(0L, bounds.bottom - bounds.top));
	if (width == 0 || height == 0)
	{
		// 空白など。送り幅だけ持つ
		return true;
	}

	if (cursorX + width + kGlyphPadding > kAtlasSize)
	{
		cursorX = kGlyphPadding;
		cursorY += shelfHeight + kGlyphPadding;
		shelfHeight = 0;
	}
	if (cursorY + height + kGlyphPadding > kAtlasSize)
	{
		full = true;
		return false;
	}

	// 新しい文字を描くときだけの小さな確保
	std::vector<uint8_t> bitmap(static_cast<size_t>(width) * height);
	if (FAILED(analysis->CreateAlphaTexture(DWRITE_TEXTURE_ALIASED_1x1, &bounds, bitmap.data(), static_cast<UINT32>(bitmap.size()))))
	{
		return false;
	}
	for (uint32_t row = 0; row < height; ++row)
	{
		std::copy_n(bitmap.data() + static_cast<size_t>(row) * width, width,
			coverage.data() + static_cast<size_t>(cursorY + row) * kAtlasSize + cursorX);
	}

	out.x = static_cast<float>(cursorX);
	out.y = static_cast<float>(cursorY);
	out.width = static_cast<float>(width);
	out.height = static_cast<float>(height);
	out.offsetX = static_cast<float>(bounds.left);
	out.offsetY = static_cast<float>(bounds.top);
	MarkDirty(cursorX, cursorY, cursorX + width, cursorY + height);

	cursorX += width + kGlyphPadding;
	shelfHeight = (std::max)(shelfHeight, height);
	return true;
}

GlyphAtlas::GlyphAtlas() = default;
GlyphAtlas::~GlyphAtlas() = default;

bool GlyphAtlas::Build(DirectXCommon* dxCommon, uint32_t fontPixelSize, const std::vector<GlyphFontDesc>& fonts)
{
	ready_ = false;
	impl_ = std::make_unique<Impl>();
	Impl& atlas = *impl_;
	atlas.dxCommon = dxCommon;

	if (!dxCommon || FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory2), reinterpret_cast<IUnknown**>(atlas.factory.GetAddressOf()))))
	{
		Logger::Log("GlyphAtlas: DirectWrite を用意できなかった。ゲーム内の文字は出ない\n", Logger::LogLevel::Error);
		return false;
	}

	Microsoft::WRL::ComPtr<IDWriteFontCollection> systemFonts;
	if (FAILED(atlas.factory->GetSystemFontCollection(&systemFonts)))
	{
		return false;
	}
	std::vector<Impl::Face> systemFaces;
	std::wstring primaryName;
	for (const wchar_t* name : kFontFaces)
	{
		UINT32 familyIndex = 0;
		BOOL exists = FALSE;
		if (FAILED(systemFonts->FindFamilyName(name, &familyIndex, &exists)) || !exists)
		{
			continue;
		}
		Microsoft::WRL::ComPtr<IDWriteFontFamily> family;
		Microsoft::WRL::ComPtr<IDWriteFont> font;
		Microsoft::WRL::ComPtr<IDWriteFontFace> face;
		if (SUCCEEDED(systemFonts->GetFontFamily(familyIndex, &family))
			&& SUCCEEDED(family->GetFirstMatchingFont(kFontWeight, DWRITE_FONT_STRETCH_NORMAL, DWRITE_FONT_STYLE_NORMAL, &font))
			&& SUCCEEDED(font->CreateFontFace(&face)))
		{
			if (systemFaces.empty())
			{
				primaryName = name;
			}
			systemFaces.push_back({ face });
		}
	}
	if (!atlas.SetupRoles(systemFaces, fontPixelSize, fonts))
	{
		Logger::Log("GlyphAtlas: 日本語フォントが見つからなかった。ゲーム内の文字は出ない\n", Logger::LogLevel::Error);
		return false;
	}

	atlas.coverage.assign(static_cast<size_t>(kAtlasSize) * kAtlasSize, 0);
	DirectX::TexMetadata metadata{};
	metadata.width = kAtlasSize;
	metadata.height = kAtlasSize;
	metadata.depth = 1;
	metadata.arraySize = 1;
	metadata.mipLevels = 1;
	metadata.format = kAtlasFormat;
	metadata.dimension = DirectX::TEX_DIMENSION_TEXTURE2D;
	// 作りたてはコピー先の状態で、中身は 0（透明）
	atlas.texture = dxCommon->CreateTextureResource(metadata);
	atlas.state = D3D12_RESOURCE_STATE_COPY_DEST;
	TextureManager::GetInstance()->RegisterTexture(kTextureKey, atlas.texture, metadata);
	ready_ = true;

	size_t prefilled = 0;
	// 代わりの '?' は真っ先に描く。アトラスが一杯になっても、どの役でも必ず出せるようにしておく
	for (size_t role = 0; role < kRoleCount; ++role)
	{
		for (size_t level = 0; level < atlas.Font(static_cast<GlyphRole>(role)).pixelSizes.size(); ++level)
		{
			Acquire(kMissingGlyph, static_cast<GlyphRole>(role), level);
		}
	}
	for (size_t level = 0; level < atlas.Font(GlyphRole::Body).pixelSizes.size(); ++level)
	{
		for (const CharRange& range : kPrefillRanges)
		{
			for (wchar_t c = range.first; c <= range.last; ++c)
			{
				prefilled += Acquire(c, GlyphRole::Body, level) ? 1 : 0;
			}
		}
	}
	for (const GlyphFontDesc& desc : fonts)
	{
		for (size_t level = 0; level < atlas.Font(desc.role).pixelSizes.size(); ++level)
		{
			for (std::string_view rest = desc.prefillText; !rest.empty();)
			{
				prefilled += Acquire(PopUtf8(rest), desc.role, level) ? 1 : 0;
			}
		}
	}
	FlushUploads();
	// 何も描けなかった場合も、読める状態にしておく
	atlas.Transition(D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);

	constexpr uint32_t kPercent = 100;
	const uint32_t usedPercent = (atlas.cursorY + atlas.shelfHeight) * kPercent / kAtlasSize;
	Logger::Log("GlyphAtlas: DirectWrite（書体ファイル " + std::to_string(fonts.size()) + " 個、代わりは " + StringUtility::ConvertString(primaryName) + "）で " + std::to_string(prefilled)
		+ " 文字を先に描いた。アトラスの " + std::to_string(usedPercent) + "% を使った。残りは使われたときに描き足す\n");
	return true;
}

const GlyphInfo* GlyphAtlas::Acquire(wchar_t c, GlyphRole role, size_t level)
{
	if (!ready_)
	{
		return nullptr;
	}
	Impl& atlas = *impl_;
	const Impl::RoleFont& font = atlas.Font(role);
	level = (std::min)(level, font.pixelSizes.size() - 1);
	const uint32_t key = Impl::MakeKey(atlas.Resolve(role), level, c);
	const auto found = atlas.glyphs.find(key);
	if (found != atlas.glyphs.end())
	{
		return &found->second;
	}
	if (atlas.full || atlas.missing.count(key) != 0)
	{
		return nullptr;
	}

	GlyphInfo info;
	if (!atlas.Rasterize(c, font, font.pixelSizes[level], info))
	{
		atlas.missing.insert(key);
		if (atlas.full)
		{
			Logger::Log("GlyphAtlas: アトラスが一杯になった。これ以降の新しい文字は '?' で出る\n", Logger::LogLevel::Warning);
		}
		return nullptr;
	}
	return &atlas.glyphs.emplace(key, info).first->second;
}

size_t GlyphAtlas::GetLevel(GlyphRole role, float drawSize) const
{
	if (!ready_)
	{
		return kLargestLevel;
	}
	const std::vector<float>& sizes = impl_->Font(role).pixelSizes;
	const auto found = std::lower_bound(sizes.begin(), sizes.end(), drawSize);
	return found == sizes.end() ? sizes.size() - 1 : static_cast<size_t>(found - sizes.begin());
}

float GlyphAtlas::MeasureWidth(std::string_view utf8, float fontSize, GlyphRole role)
{
	const size_t level = GetLevel(role, fontSize);
	const float pixelSize = GetFontPixelSize(role, level);
	if (pixelSize <= 0.0f)
	{
		return 0.0f;
	}
	float width = 0.0f;
	while (!utf8.empty())
	{
		const wchar_t c = PopUtf8(utf8);
		if (c == L'\n')
		{
			continue;
		}
		const GlyphInfo* glyph = Acquire(c, role, level);
		if (!glyph)
		{
			glyph = Acquire(kMissingGlyph, role, level);
		}
		width += glyph ? glyph->advance : 0.0f;
	}
	return width * fontSize / pixelSize;
}

float GlyphAtlas::GetFontPixelSize(GlyphRole role, size_t level) const
{
	if (!ready_)
	{
		return 0.0f;
	}
	const std::vector<float>& sizes = impl_->Font(role).pixelSizes;
	return sizes[(std::min)(level, sizes.size() - 1)];
}

float GlyphAtlas::GetLineHeight(GlyphRole role, size_t level) const
{
	return ready_ ? impl_->Font(role).lineHeightRatio * GetFontPixelSize(role, level) : 0.0f;
}

float GlyphAtlas::GetAscent(GlyphRole role, size_t level) const
{
	return ready_ ? impl_->Font(role).ascentRatio * GetFontPixelSize(role, level) : 0.0f;
}

void GlyphAtlas::FlushUploads()
{
	if (!impl_ || !impl_->dirty || !impl_->texture)
	{
		return;
	}
	Impl& atlas = *impl_;
	const uint32_t width = atlas.dirtyRight - atlas.dirtyLeft;
	const uint32_t height = atlas.dirtyBottom - atlas.dirtyTop;
	const uint32_t rowPitch = AlignUp(width * kBytesPerPixel, D3D12_TEXTURE_DATA_PITCH_ALIGNMENT);

	Microsoft::WRL::ComPtr<ID3D12Resource> upload = atlas.dxCommon->CreateBufferResource(static_cast<size_t>(rowPitch) * height);
	uint8_t* mapped = nullptr;
	if (!upload || FAILED(upload->Map(0, nullptr, reinterpret_cast<void**>(&mapped))))
	{
		return;
	}
	// 白にして、濃さを透明度に入れる（色は Sprite の色で付ける）
	for (uint32_t row = 0; row < height; ++row)
	{
		const uint8_t* source = atlas.coverage.data() + static_cast<size_t>(atlas.dirtyTop + row) * kAtlasSize + atlas.dirtyLeft;
		uint8_t* destination = mapped + static_cast<size_t>(row) * rowPitch;
		for (uint32_t column = 0; column < width; ++column)
		{
			uint8_t* pixel = destination + static_cast<size_t>(column) * kBytesPerPixel;
			pixel[0] = kOpaque;
			pixel[1] = kOpaque;
			pixel[2] = kOpaque;
			pixel[3] = source[column];
		}
	}
	upload->Unmap(0, nullptr);

	atlas.Transition(D3D12_RESOURCE_STATE_COPY_DEST);
	D3D12_TEXTURE_COPY_LOCATION destinationLocation{};
	destinationLocation.pResource = atlas.texture.Get();
	destinationLocation.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
	destinationLocation.SubresourceIndex = 0;
	D3D12_TEXTURE_COPY_LOCATION sourceLocation{};
	sourceLocation.pResource = upload.Get();
	sourceLocation.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
	sourceLocation.PlacedFootprint.Offset = 0;
	sourceLocation.PlacedFootprint.Footprint = { kAtlasFormat, width, height, 1, rowPitch };
	atlas.dxCommon->GetCommandList()->CopyTextureRegion(&destinationLocation, atlas.dirtyLeft, atlas.dirtyTop, 0, &sourceLocation, nullptr);
	atlas.Transition(D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);

	atlas.pendingUploads.push_back(upload);
	atlas.dirty = false;
}

void GlyphAtlas::BeginFrame()
{
	if (impl_)
	{
		impl_->pendingUploads.clear();
	}
}
} // namespace KCE
