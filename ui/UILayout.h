#pragma once
#include <filesystem>
#include <memory>
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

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
	 * @brief 部品に付けた動きを、名前で再生する
	 * @param widgetName 部品の名前（エディタで付けた名前）
	 * @param motionName その部品に付けた動きの名前
	 * @param onFinished 終わったときに呼ぶ。この中で次の動きを再生すれば、つなげられる。不要なら空
	 * @return 再生を始めたら真。部品か動きの名前が無ければ偽
	 * @details 動きの進行は GetCanvas().Update が行う
	 */
	bool Play(const std::string& widgetName, const std::string& motionName, std::function<void()> onFinished = {});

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
	// 部品の名前 → その部品の動き。Load で設計図から集める
	std::unordered_map<std::string, std::vector<UIMotionDesc>> motions_;
};
} // namespace KCE
