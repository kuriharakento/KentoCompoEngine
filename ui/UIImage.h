#pragma once
#include <memory>
#include <string>

#include "graphics/2d/Sprite.h"
#include "ui/UIElement.h"
#include "ui/UIResources.h"

namespace KCE
{
/**
 * @brief 画像を 1 枚描く部品。9 スライス（SetBorder）にすれば、伸ばせるパネルになる
 *
 * - 画像は Initialize の中で登録する（登録し忘れて、白い代替画像になるのを防ぐ）。寿命はシーンの間
 * - 長方形（UIRect）の位置と大きさに、スプライトを合わせて描く
 * - 子を足せば、子はこの部品の長方形の中に置かれる（パネルとして使う）
 */
class UIImage : public UIElement
{
public:
	/**
	 * @brief 初期化
	 * @param resources 描くために借りる物
	 * @param texturePath 画像のパス
	 * @return 作れたら真。spriteCommon が無いときは偽
	 */
	bool Initialize(const UIResources& resources, const std::string& texturePath);

	void SetColor(const Vector4& color);
	/** @brief 9 スライスの枠（ピクセル）。すべて 0 なら普通の四角 */
	void SetBorder(const SpriteBorder& border);
	/** @brief 9 スライスの中央を描くか */
	void SetFillCenter(bool fill);

	/** @brief 中のスプライト。回転や反転など、細かい設定をしたいとき用。借りるだけ */
	Sprite* GetSprite() const { return sprite_.get(); }

protected:
	void OnLayout() override;
	void OnDraw() override;

private:
	std::unique_ptr<Sprite> sprite_;
	// 動きの色（tint）を掛ける前の色。描くときに掛けて Sprite へ渡す
	Vector4 baseColor_{ 1.0f, 1.0f, 1.0f, 1.0f };
};
} // namespace KCE
