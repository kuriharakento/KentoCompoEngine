#include "FontSprite.h"
#include "manager/editor/EditorWidgets.h"
#include <algorithm>
#include <fstream>
#include <cassert>
#include <iostream>
#include "externals/nlohmann/json.hpp"
#ifdef USE_IMGUI
#include "ImGui/imgui.h"
#include "editor/SelectionContext.h"
#include "manager/editor/DebugUIManager.h"

#endif // USE_IMGUI

#include "base/PathManager.h"
#include "base/Logger.h"

namespace KCE
{

using json = nlohmann::json;

#ifdef USE_IMGUI
std::vector<FontSprite*> FontSprite::instances_;
uint64_t FontSprite::nextDebugId_ = 0;
#endif

void FontSprite::Initialize(SpriteCommon* spriteCommon, const std::string& fontName)
{
    assert(spriteCommon);
    spriteCommon_ = spriteCommon;

    std::filesystem::path fontDir = PathManager::GetApplicationResourceRoot() / "fonts";
    std::filesystem::path atlasFile = fontDir / (fontName + "_atlas.png");
    std::filesystem::path metricsFile = fontDir / (fontName + "_metrics.json");

    if (!std::filesystem::exists(atlasFile))
    {
        atlasFile = PathManager::ResolveApplicationResource("fonts/" + fontName + "_atlas.png");
    }
    if (!std::filesystem::exists(metricsFile))
    {
        metricsFile = PathManager::ResolveApplicationResource("fonts/" + fontName + "_metrics.json");
    }

    atlasTexturePath_ = atlasFile.string();
    const std::string jsonPath = metricsFile.string();

    // JSONからフォントメトリクスを読み込む
    if (!LoadFontMetrics(jsonPath))
    {
        // メトリクスがない状態ではスプライトを作らず、文字の描画を止める。
        isVisible_ = false;
    }

#ifdef USE_IMGUI
	debugName_ = fontName + " (" + std::to_string(++nextDebugId_) + ")";
	instances_.push_back(this);
	if (instances_.size() == 1)
	{
		DebugUIManager::GetInstance()->RegisterHierarchySection(&instances_, "フォントスプライト", []() { DrawHierarchyImGui(); });
		DebugUIManager::GetInstance()->RegisterInspector(&instances_, SelectionKind::FontSprite,
			[](const SelectionItem& item) { DrawInspectorImGui(item); });
	}
#endif
}

FontSprite::~FontSprite()
{
#ifdef USE_IMGUI
	instances_.erase(std::remove(instances_.begin(), instances_.end(), this), instances_.end());
    if (instances_.empty() && DebugUIManager::HasInstance())
    {
		DebugUIManager::GetInstance()->Unregister(&instances_);
    }
#endif
}

bool FontSprite::LoadFontMetrics(const std::string& jsonPath)
{
    std::ifstream file(jsonPath);
    if (!file.is_open())
    {
        Logger::Log("フォントメトリクスを開けませんでした: " + jsonPath + "\n", Logger::LogLevel::Error);
        return false;
    }

    try
    {
        json jsonData;
        file >> jsonData;
        std::unordered_map<char, CharInfo> loadedMetrics;

        // JSON形式: { "A": { "x": 0, "y": 0, "w": 64, "h": 64, "u": 0.0, "v": 0.0, "uw": 0.0625, "vh": 0.0625 }, ... }
        for (auto& [key, value] : jsonData.items())
        {
            if (key.length() == 1)
            {
                char ch = key[0];
                CharInfo info;
                info.x = value.at("x");
                info.y = value.at("y");
                info.w = value.at("w");
                info.h = value.at("h");
                info.u = value.at("u");
                info.v = value.at("v");
                info.uw = value.at("uw");
                info.vh = value.at("vh");
                loadedMetrics[ch] = info;
            }
        }

        if (loadedMetrics.empty())
        {
            Logger::Log("フォントメトリクスに文字情報がありません: " + jsonPath + "\n", Logger::LogLevel::Error);
            return false;
        }

        charMetrics_ = std::move(loadedMetrics);
        cellSize_ = static_cast<float>(charMetrics_.begin()->second.w);
        return true;
    }
    catch (const std::exception& error)
    {
        Logger::Log("フォントメトリクスを読み取れませんでした: " + jsonPath + " (" + error.what() + ")\n", Logger::LogLevel::Error);
        charMetrics_.clear();
        return false;
    }
}

std::unique_ptr<Sprite> FontSprite::CreateSpriteForChar(char c)
{
    // メトリクス情報が存在しない文字は nullptr を返す
    auto it = charMetrics_.find(c);
    if (it == charMetrics_.end())
    {
        return nullptr;
    }

    // 新規スプライト作成
    auto sprite = std::make_unique<Sprite>();
    sprite->Initialize(spriteCommon_, atlasTexturePath_);
    sprite->SetAnchorPoint({ 0.5f, 0.5f }); // 中心をアンカーポイントに設定

    const CharInfo& info = it->second;

    // テクスチャ座標を設定
    sprite->SetTextureLeftTop({ static_cast<float>(info.x), static_cast<float>(info.y) });
    sprite->SetTextureSize({ static_cast<float>(info.w), static_cast<float>(info.h) });
    sprite->SetSize({ static_cast<float>(info.w), static_cast<float>(info.h) });

    return sprite;
}

void FontSprite::EnsureSpritesForText(const std::string& text)
{
    // 必要サイズまで拡張（既存は再利用）
    if (indexSprites_.size() < text.size())
    {
        indexSprites_.resize(text.size());
    }

    for (size_t i = 0; i < text.size(); ++i)
    {
        char ch = text[i];

        // スペースは sprite を保持しない（nullptr のまま）
        if (ch == ' ')
        {
            indexSprites_[i].reset();
            continue;
        }

        // 既に index ごとの sprite があれば、そのまま再利用
        if (indexSprites_[i])
        {
            // 必要であればここでメトリクス一致チェックを行い、異なれば差し替える
            continue;
        }

        // まだ無ければ生成して格納
        indexSprites_[i] = CreateSpriteForChar(ch);
    }

    // もし現在の indexSprites_ が text より長ければ余分分を解放しておく（メモリ節約）
    if (indexSprites_.size() > text.size())
    {
        for (size_t i = text.size(); i < indexSprites_.size(); ++i)
        {
            indexSprites_[i].reset();
        }
        indexSprites_.resize(text.size());
    }
}

void FontSprite::SetText(const std::string& text)
{
    text_ = text;
    // 変更されたタイミングでスプライトを確保（または再利用）
    EnsureSpritesForText(text_);
}

void FontSprite::Update()
{
    // 表示する文字列に含まれる文字のスプライトのみ更新
    for (size_t i = 0; i < text_.size() && i < indexSprites_.size(); ++i)
    {
        char ch = text_[i];
        if (ch == ' ') continue; // スペースはスキップ

        Sprite* sprite = indexSprites_[i].get();
        if (sprite)
        {
            sprite->Update();
        }
    }
}

void FontSprite::Draw()
{
    // 非表示なら描画しない
    if (!isVisible_) return;

	// アライメントに基づいた位置オフセットを計算
	Vector2 drawPos = position_;
	if (alignment_ != FontAlignment::Left)
	{
		float totalWidth = GetTextWidth();
		if (alignment_ == FontAlignment::Center)
		{
			drawPos.x -= totalWidth / 2.0f;
		}
		else if (alignment_ == FontAlignment::Right)
		{
			drawPos.x -= totalWidth;
		}
	}

    // 内部実装を呼び出し
    DrawTextInternal(text_, drawPos, scale_, spacing_);
}

void FontSprite::DrawChar(char character, const Vector2& position, float scale)
{
    // 一時スプライトで描画（キャッシュを使わない）
    auto tmp = CreateSpriteForChar(character);
    if (!tmp) return;

    Sprite* sprite = tmp.get();

    // 設定を適用
    sprite->SetPosition(position);
    sprite->SetSize({ cellSize_ * scale, cellSize_ * scale });
    sprite->SetColor(color_);
    sprite->SetRotation(rotation_);

    sprite->Update();
    sprite->Draw();
}

void FontSprite::DrawText(const std::string& text, const Vector2& position, float scale, float spacing)
{
    // 即座に描画（引数で指定された値を使用）
    // Ensure してから描画（text_ は変更しない）
    EnsureSpritesForText(text);
    DrawTextInternal(text, position, scale, spacing);
}

void FontSprite::DrawTextInternal(const std::string& text, const Vector2& position, float scale, float spacing)
{
    Vector2 currentPos = position;
    float charWidth = cellSize_ * scale + spacing;

    for (size_t i = 0; i < text.size(); ++i)
    {
        char ch = text[i];

        // 改行文字の処理
        if (ch == '\n')
        {
            currentPos.x = position.x;
            currentPos.y += cellSize_ * scale + lineSpacing_;
            continue;
        }

        // スペースは描画せずに位置だけ進める
        if (ch == ' ')
        {
            currentPos.x += charWidth;
            continue;
        }

        // indexSprites_ の該当スプライトを使う（Ensure済みであることが前提）
        if (i >= indexSprites_.size()) continue;
        Sprite* sprite = indexSprites_[i].get();
        if (sprite)
        {
            auto it = charMetrics_.find(ch);
            if (it != charMetrics_.end())
            {
                const CharInfo& info = it->second;
                sprite->SetTextureLeftTop({ static_cast<float>(info.x), static_cast<float>(info.y) });
                sprite->SetTextureSize({ static_cast<float>(info.w), static_cast<float>(info.h) });
                sprite->SetSize({ static_cast<float>(info.w), static_cast<float>(info.h) });
            }

            // 設定を適用
            sprite->SetPosition(currentPos);
            sprite->SetSize({ cellSize_ * scale, cellSize_ * scale });
            sprite->SetColor(color_);
            sprite->SetRotation(rotation_);

            sprite->Update();
            sprite->Draw();
        }

        currentPos.x += charWidth;
    }
}

float FontSprite::GetTextWidth() const
{
	if (text_.empty()) return 0.0f;

	float charWidth = cellSize_ * scale_ + spacing_;
	// 1文字目から最後の文字までの中心間距離を返す
	return static_cast<float>(text_.size() - 1) * charWidth;
}

#ifdef USE_IMGUI
void FontSprite::DrawHierarchyImGui()
{
	const SelectionItem& primary = SelectionContext::GetInstance()->GetPrimary();
	for (const FontSprite* instance : instances_)
	{
		const bool isSelected = primary.kind == SelectionKind::FontSprite && primary.name == instance->debugName_;
		if (ImGui::Selectable(instance->debugName_.c_str(), isSelected))
		{
			SelectionItem item;
			item.kind = SelectionKind::FontSprite;
			item.name = instance->debugName_;
			SelectionContext::GetInstance()->Select(item);
		}
	}
}

void FontSprite::DrawInspectorImGui(const SelectionItem& item)
{
	const auto found = std::find_if(instances_.begin(), instances_.end(), [&item](const FontSprite* instance)
	{
		return instance->debugName_ == item.name;
	});
	if (found == instances_.end())
	{
		ImGui::TextDisabled("FontSprite が見つからない。");
		return;
	}
	(*found)->DrawImGui();
}

void FontSprite::DrawImGui()
{
	ImGui::PushID(this); // FontSprite インスタンスごとにIDを分ける

    // Text 入力（簡易実装：内部バッファを用いる）
	char textBuf[512];
	strncpy_s(textBuf, text_.c_str(), sizeof(textBuf));
	textBuf[sizeof(textBuf) - 1] = '\0';
    if (ImGui::InputText(KCE::EditorWidgets::Property("文字"), textBuf, sizeof(textBuf)))
    {
        text_ = std::string(textBuf);
        // ImGui 経由で文字列が変わったらスプライトを Ensure する
        EnsureSpritesForText(text_);
    }

    // 位置 / スケール / スペーシング / 回転
    ImGui::DragFloat2(KCE::EditorWidgets::Property("位置"), &position_.x, 1.0f);
    ImGui::DragFloat(KCE::EditorWidgets::Property("拡大率"), &scale_, 0.01f, 0.01f, 10.0f);
    ImGui::DragFloat(KCE::EditorWidgets::Property("文字間隔"), &spacing_, 0.1f, -200.0f, 200.0f);
    ImGui::DragFloat(KCE::EditorWidgets::Property("回転 (rad)"), &rotation_, 0.01f, -3.14159f, 3.14159f);

    // 色（RGBA）
    ImGui::ColorEdit4(KCE::EditorWidgets::Property("色"), &color_.x);

    // 表示フラグ
    ImGui::Checkbox(KCE::EditorWidgets::Property("表示"), &isVisible_);

    // アトラスパス表示（読み取り専用）
    ImGui::TextWrapped("Atlas: %s", atlasTexturePath_.c_str());

    // キャッシュクリア（スプライト再生成用）
    if (ImGui::Button("文字スプライトのキャッシュを消す"))
    {
        indexSprites_.clear();
    }
	ImGui::PopID();
}
#endif
} // namespace KCE
