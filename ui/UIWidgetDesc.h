#pragma once
#include <memory>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "math/Vector4.h"
#include "ui/UIMotionDesc.h"
#include "ui/UIRect.h"

namespace KCE
{
/** @brief UI レイアウトに置ける部品の種類 */
enum class UIWidgetKind
{
	Group,	//!< 見た目の無い入れ物（子をまとめて動かす）
	Image,	//!< 画像（9 スライスにすればパネル）
	Button,	//!< 押せるボタン（画像 + 文字）
	Label,	//!< 文字
	Gauge,	//!< 左から埋まる帯
};

/** @brief 文字の揃え。TextAlign に対応する（GPU の物を含めずに、データだけで持つため別に定義） */
enum class UIWidgetAlign
{
	Left,
	Center,
	Right,
};

/**
 * @brief UI 部品 1 つぶんの「設計図」。UICanvas の部品を作る元のデータで、JSON に保存・読み込みする
 *
 * - GPU の物を持たない。エディタはこれを編集して、実行時は UILayoutBuilder が部品に組み立てる
 * - 名前は、レイアウトの中で一意にする（ゲームは名前で部品を探してクリックなどをつなぐ）
 * - 種類によって使わない項目は、保存しない
 */
struct UIWidgetDesc
{
	UIWidgetKind kind = UIWidgetKind::Group;
	std::string name;
	UIRect rect = UIRect::Stretch(0.0f, 0.0f, 0.0f, 0.0f);
	bool visible = true;
	bool enabled = true;

	// Image / Button / Gauge の見た目
	std::string texture = "textures/white1x1.png";
	//! 9 スライスの枠（左・上・右・下のピクセル）。x=左, y=上, z=右, w=下。すべて 0 なら使わない
	Vector4 border{ 0.0f, 0.0f, 0.0f, 0.0f };
	bool fillCenter = true;
	Vector4 color{ 1.0f, 1.0f, 1.0f, 1.0f };

	// Button / Label の文字
	std::string text;
	float fontSize = 32.0f;
	Vector4 textColor{ 0.1f, 0.15f, 0.3f, 1.0f };
	UIWidgetAlign align = UIWidgetAlign::Center;

	// Gauge の中身
	std::string fillTexture = "textures/white1x1.png";
	Vector4 fillBorder{ 0.0f, 0.0f, 0.0f, 0.0f };
	Vector4 fillColor{ 0.3f, 0.9f, 0.4f, 1.0f };
	float ratio = 1.0f;
	float padding = 0.0f;

	// この部品に付けた動き。名前は、この部品の中で一意にする
	std::vector<UIMotionDesc> motions;

	std::vector<std::unique_ptr<UIWidgetDesc>> children;
};

/** @brief 種類の表示名と JSON の文字列 */
const char* UIWidgetKindKey(UIWidgetKind kind);
bool UIWidgetKindFromKey(const std::string& key, UIWidgetKind& kind);

/** @brief 部品（と子孫）を JSON にする */
nlohmann::ordered_json UIWidgetToJson(const UIWidgetDesc& widget);
/**
 * @brief JSON から部品（と子孫）を作る
 * @return 作れたら部品。不正（種類が無い・不明）なら nullptr
 * @details 欠けている項目は、既定値のまま。名前が空の部品は、読み込み側が名前を付け直す
 */
std::unique_ptr<UIWidgetDesc> UIWidgetFromJson(const nlohmann::json& json);

/**
 * @brief レイアウト全体（根になる Group 1 つ）
 * @details 根の名前は "root" 固定。根の rect は画面いっぱい
 */
class UIWidgetTree
{
public:
	UIWidgetTree();
	UIWidgetTree(const UIWidgetTree&) = delete;
	UIWidgetTree& operator=(const UIWidgetTree&) = delete;

	UIWidgetDesc& GetRoot() { return *root_; }
	const UIWidgetDesc& GetRoot() const { return *root_; }

	/** @brief 名前で探す（根も含む）。無ければ nullptr */
	UIWidgetDesc* Find(const std::string& name);
	const UIWidgetDesc* Find(const std::string& name) const;
	/** @brief 親を探す。根や、無い名前なら nullptr */
	UIWidgetDesc* FindParent(const std::string& name);

	/** @brief baseName が重ならない名前を返す。重なるなら _2, _3 … を付ける */
	std::string MakeUniqueName(const std::string& baseName) const;

	/**
	 * @brief 部品を親の子の末尾へ足す。名前が重なれば付け直す
	 * @return 足した部品（所有は木）。親が無ければ nullptr
	 */
	UIWidgetDesc* Add(const std::string& parentName, std::unique_ptr<UIWidgetDesc> widget);
	/** @brief 部品を子孫ごと消す。根は消せない。消せたら真 */
	bool Remove(const std::string& name);
	/**
	 * @brief 部品を別の親の子の末尾へ移す
	 * @return 移せたら真。根・自分の子孫への移動・無い名前は偽
	 */
	bool Reparent(const std::string& name, const std::string& newParentName);
	/** @brief 兄弟の中での順を動かす（delta=-1 で 1 つ前、+1 で 1 つ後ろ）。動けたら真 */
	bool MoveInSiblings(const std::string& name, int delta);
	/** @brief 名前を変える。空・重複なら偽 */
	bool Rename(const std::string& oldName, const std::string& newName);

	nlohmann::ordered_json ToJson() const;
	/** @brief JSON から入れ替える。不正なら何も変えずに偽 */
	bool FromJson(const nlohmann::json& json);

private:
	std::unique_ptr<UIWidgetDesc> root_;
};
} // namespace KCE
