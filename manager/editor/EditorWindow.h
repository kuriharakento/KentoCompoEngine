#pragma once
#include <functional>
#include <string>
#include <vector>

namespace KCE
{
/** @brief 独立エディタの中で、パネルを最初に置く場所。 */
enum class PanelSlot { Left, Center, Right, Bottom };

/**
 * @brief 1つの窓にまとまる独立エディタの土台。
 *
 * - 窓の中に専用の DockSpace を持ち、パネルはその中でだけドッキングできる
 * - 未保存の印、Ctrl+S、閉じるときと中身を捨てるときの確認を受け持つ
 * - 開閉状態とメニューは DebugUIManager::RegisterEditor で任せる
 */
class EditorWindow
{
public:
	/**
	 * @param id レイアウトを覚える鍵。変えると置き直しになる
	 * @param title 窓の見出し
	 */
	EditorWindow(std::string id, const std::string& title);
	virtual ~EditorWindow() = default;

	/** @brief ImGui のウィンドウ名（"見出し###id"）。 */
	const std::string& GetWindowName() const { return windowName_; }

	/** @brief 未保存の印を付ける。 */
	void MarkDirty() { dirty_ = true; }
	/** @brief 保存・読み込み直後に印を消す。 */
	void ClearDirty() { dirty_ = false; }
	/** @brief 未保存の変更があるか返す。 */
	bool IsDirty() const { return dirty_; }
	/** @brief 枠かパネルを触っているか返す。Ctrl+S はこの間、土台が受ける。 */
	bool IsFocused() const { return focused_; }

	/**
	 * @brief 中身を捨てる操作（新規・読み込み）を実行する。未保存なら先に確認する。
	 * @param action 続ける場合に呼ぶ処理
	 */
	void RunWithDiscardCheck(std::function<void()> action);

#ifdef USE_IMGUI
	/**
	 * @brief 窓の枠、パネル、確認の小窓を描く。
	 * @param open 開閉状態。閉じると決まったら false にする
	 */
	void Draw(bool& open);
	/** @brief 次に描くときに、パネルを初めの配置へ戻す。 */
	void RequestLayoutReset() { resetLayout_ = true; }
#endif

protected:
	/**
	 * @brief パネルを足す。派生クラスのコンストラクタで呼ぶ。
	 * @param name パネルの見出し。エディタの中で重ならないこと
	 */
	void AddPanel(const std::string& name, PanelSlot slot, std::function<void()> draw);

	/** @brief 窓の上端。パネルより先に毎フレーム呼ぶ。 */
	virtual void DrawToolbar() {}
	/** @brief エディタ固有の小窓。 */
	virtual void DrawPopups() {}
	/** @brief 保存する。保存し終えたら true。名前の入力などで後回しになるときは false。 */
	virtual bool Save() = 0;

private:
	struct Panel
	{
		std::string name;			//!< "見出し###id/見出し"
		PanelSlot slot = PanelSlot::Center;
		std::function<void()> draw;
	};

#ifdef USE_IMGUI
	void BuildDefaultLayout(unsigned int dockId, float width, float height);
	void DrawConfirm();
#endif

	std::string id_;
	std::string windowName_;
	std::vector<Panel> panels_;
	std::function<void()> pendingDiscard_;
	bool dirty_ = false;
	bool resetLayout_ = false;
	bool focused_ = false;			//!< 前のフレームで、枠かパネルを触っていたか
	bool openDiscardConfirm_ = false;
	bool openCloseConfirm_ = false;
	bool closeAccepted_ = false;
};

/**
 * @brief パネルが1枚だけの独立エディタ。
 * @details 保存の操作を中身が自分で持っているエディタ用。save を渡すと、土台の Ctrl+S と閉じるときの確認がそれを呼ぶ
 */
class SinglePanelEditor : public EditorWindow
{
public:
	SinglePanelEditor(std::string id, const std::string& title, const std::string& panelName, std::function<void()> draw,
		std::function<bool()> save = {})
		: EditorWindow(std::move(id), title), save_(std::move(save))
	{
		AddPanel(panelName, PanelSlot::Center, std::move(draw));
	}

private:
	bool Save() override { return save_ ? save_() : true; }

	std::function<bool()> save_;	//!< 保存できたら true。無ければ何もしない
};
} // namespace KCE
