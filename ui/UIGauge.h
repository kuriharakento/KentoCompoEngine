#pragma once
#include <memory>
#include <string>

#include "graphics/2d/Sprite.h"
#include "ui/UIElement.h"
#include "ui/UIResources.h"

namespace KCE
{
/**
 * @brief 割合（0〜1）を、左から埋まる帯で見せる部品（体力ゲージ、時間、進み具合など）
 *
 * - 背景の画像の上に、中身の画像を重ねる。中身の幅 = (長方形の幅 - 余白 × 2) × 割合
 * - どちらも 9 スライスにできる。割合が小さくて枠より細くなっても、枠は比を保って縮むので崩れない
 * - 割合が 0 のときは、中身を描かない
 */
class UIGauge : public UIElement
{
public:
	/**
	 * @brief 初期化
	 * @param backTexturePath 背景の画像
	 * @param fillTexturePath 中身の画像
	 */
	bool Initialize(const UIResources& resources, const std::string& backTexturePath, const std::string& fillTexturePath);

	/** @brief 割合。0〜1 に収める */
	void SetRatio(float ratio);
	float GetRatio() const { return ratio_; }
	/** @brief 背景の縁から、中身までの余白（ピクセル） */
	void SetPadding(float padding) { padding_ = padding; }

	void SetBackColor(const Vector4& color);
	void SetFillColor(const Vector4& color);
	void SetBackBorder(const SpriteBorder& border);
	void SetFillBorder(const SpriteBorder& border);

protected:
	void OnLayout() override;
	void OnDraw() override;

private:
	std::unique_ptr<Sprite> back_;
	std::unique_ptr<Sprite> fill_;
	// 動きの色（tint）を掛ける前の色。描くときに掛ける
	Vector4 backColor_{ 1.0f, 1.0f, 1.0f, 1.0f };
	Vector4 fillColor_{ 1.0f, 1.0f, 1.0f, 1.0f };
	float ratio_ = 1.0f;
	float padding_ = 0.0f;
	// 中身の長方形。OnLayout で決める
	UIRectArea fillArea_;
};
} // namespace KCE
