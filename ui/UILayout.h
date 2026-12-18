#pragma once
#include <filesystem>
#include <memory>
#include <string>

#include "ui/UICanvas.h"
#include "ui/UILayoutBuilder.h"
#include "ui/UIResources.h"
#include "ui/UIWidgetDesc.h"

namespace KCE
{
/**
 * @brief UI レイアウトのファイル（Resources/json/ui/名前.json）の場所
 */
std::filesystem::path GetUILayoutFilePath(const std::string& name);
/** @brief ファイルから木を読む。無い・壊れていれば偽（tree は変わらない） */
bool LoadUILayoutFile(const std::string& name, UIWidgetTree& tree);
/** @brief 木をファイルへ保存する（一時ファイルへ書いてから置き換える）。保存できたら真 */
bool SaveUILayoutFile(const std::string& name, const UIWidgetTree& tree);

/**
 * @brief ゲームで使う、読み込み済みの UI レイアウト。キャンバスと、名前で部品を探す窓口を持つ
 *
 * @code
 * UILayout layout;
 * layout.Load("title_menu", resources);
 * layout.Find<UIButton>("start")->SetOnClick([this]() { ... });
 * // 毎フレーム
 * layout.GetCanvas().Update(input, dt);
 * layout.GetCanvas().Draw();
 * @endcode
 */
class UILayout
{
public:
	/** @brief ファイルを読んで部品を組み立てる。読めなければ偽（空のまま） */
	bool Load(const std::string& name, const UIResources& resources);

	UICanvas& GetCanvas() { return canvas_; }

	/**
	 * @brief 名前で部品を探す
	 * @return 見つかって、型も合えば部品（所有は UILayout）。無い・型が違えば nullptr
	 */
	template<class T>
	T* Find(const std::string& name)
	{
		UIElement* element = FindUIElementByName(canvas_.GetRoot(), name);
		return dynamic_cast<T*>(element);
	}

private:
	UICanvas canvas_;
};
} // namespace KCE
