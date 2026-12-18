#pragma once
#include <functional>
#include <string>

#include "ui/UIImage.h"
#include "ui/UILabel.h"

namespace KCE
{
/**
 * @brief ボタンの状態ごとの色（背景の画像に掛ける）
 */
struct UIButtonColors
{
	Vector4 normal{ 1.0f, 1.0f, 1.0f, 1.0f };
	//! フォーカス中（マウスが乗った・方向キーで選んだ）
	Vector4 focused{ 1.0f, 0.95f, 0.65f, 1.0f };
	//! 押している最中
	Vector4 pressed{ 0.7f, 0.7f, 0.7f, 1.0f };
	//! 無効
	Vector4 disabled{ 0.45f, 0.45f, 0.45f, 0.7f };
};

/**
 * @brief 押せるボタン。背景の画像（9 スライスにできる）と、文字（任意）を持つ
 *
 * - 決定されると（クリック、または決定ボタン）、SetOnClick で渡した関数が呼ばれる
 * - 状態は、無効 → 押している最中 → フォーカス中 → 通常、の順で見た目に出る
 * - 文字は SetLabel で足す。長方形いっぱいに、中央揃えで置かれる
 * - コールバックは、更新の途中（UICanvas::Update の中）で呼ばれる。その中で、このボタンを含む部品を壊さないこと
 */
class UIButton : public UIImage
{
public:
	using ClickCallback = std::function<void()>;

	/**
	 * @brief 初期化
	 * @param resources 描くために借りる物。文字を付けるなら、文字用の 2 つも要る。コピーして持つ（指す先は所有しない）
	 * @param texturePath 背景の画像
	 */
	bool Initialize(const UIResources& resources, const std::string& texturePath);

	void SetOnClick(ClickCallback callback) { onClick_ = std::move(callback); }
	void SetColors(const UIButtonColors& colors) { colors_ = colors; }

	/**
	 * @brief ボタンの中に文字を出す（初めて呼ぶと、文字の部品を子に足す）
	 * @param utf8Text 文字列（UTF-8）
	 * @param fontSize 文字の大きさ（ピクセル）
	 * @return 文字の部品。色や揃えを変えたいとき用。借りるだけ。文字用の物が無くて作れなければ nullptr
	 */
	UILabel* SetLabel(const std::string& utf8Text, float fontSize);
	UILabel* GetLabel() const { return label_; }

	bool IsInteractive() const override { return true; }
	void Activate() override;

protected:
	void OnUpdate(float deltaTime) override;

private:
	UIResources resources_;
	UIButtonColors colors_;
	ClickCallback onClick_;
	// 子として足した文字。所有は子の一覧（このボタン）で、ここは借りているだけ
	UILabel* label_ = nullptr;
};
} // namespace KCE
