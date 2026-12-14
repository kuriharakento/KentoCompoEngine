#pragma once
#include <array>
#include <functional>
#include <string>
#include <vector>

namespace KCE
{
/** @brief コマンドパレットの1行。 */
struct EditorCommand
{
	std::string category;			//!< 行の左に出す分類（"ウィンドウ" など）
	std::string name;				//!< 名前。分類と合わせて検索の対象になる
	std::function<void()> run;		//!< 選んだときの処理
};

#ifdef USE_IMGUI
/**
 * @brief Ctrl+P で開く、名前で検索して実行する小窓。
 * @details 何を並べるかは知らない。開くときに渡された関数で一覧を集める
 */
class CommandPalette
{
public:
	/**
	 * @brief 開く操作を受け付けて、開いていれば描く。毎フレーム、どのウィンドウの中でもない所で呼ぶ。
	 * @param collect 並べる行を足す関数。開いた瞬間にだけ呼ぶ
	 */
	void Draw(const std::function<void(std::vector<EditorCommand>&)>& collect);

private:
	std::vector<EditorCommand> commands_;	//!< 開いたときに集めた行
	std::array<char, 128> query_{};			//!< 検索欄
	int selected_ = 0;						//!< 絞り込んだ中で選んでいる番号
};
#endif
} // namespace KCE
