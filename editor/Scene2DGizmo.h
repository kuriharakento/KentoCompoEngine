#pragma once
#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

#include "editor/SceneViewContext.h"
#include "editor/SelectionContext.h"
#include "ui/UIRectEdit.h"

namespace KCE
{
/**
 * @brief 2D 配置エディタで動かせる物1種類ぶんの窓口
 *
 * - getArea: 選んだ物の、画面（1920x1080）の上での長方形。false なら枠を出さない
 * - apply: 動かした結果の長方形を受け取る。Undo / Redo でも同じ関数で戻すので、何度呼んでも同じ結果になること
 */
struct Rect2DTarget
{
	std::function<bool(const SelectionItem& item, UIRectArea& area)> getArea;
	std::function<void(const SelectionItem& item, const UIRectArea& area)> apply;
	// 真なら、ドラッグを Scene2DGizmo が Undo の 1 回分にまとめる。持ち主が自分で履歴を持つなら偽（apply を毎フレーム呼ぶだけ）
	bool recordsHistory = true;
	// 画面の上の点にある一番手前の物を選択として返す。クリック選択用。無ければ false（省略可）
	std::function<bool(const Vector2& point, SelectionItem& item)> pick;
};

/**
 * @brief Scene 画像の上に、選んだ 2D の物の枠と 8 個のハンドルを出して、ドラッグで動かす・大きさを変える
 *
 * - 置ける物の持ち主が、選択の種類ごとに Rect2DTarget を登録する（SceneGizmo と同じ形）
 * - 中をドラッグで移動、四隅と四辺の中点で大きさを変える
 * - 修飾キー: Shift = 四隅で縦横比を保つ、Alt = 中心から広げる、Ctrl = 吸着を止める
 * - 吸着: 画面の端・中央の線に近づくと合う（ガイドの線を出す）。格子（既定 8px）にも合う
 * - 1回のドラッグ = Undo 1回（CommandHistory）
 * - 描くのは DebugUIManager の Scene 重ね描きの中。USE_IMGUI が無いときは何もしない
 * - 回転は無視する（回転しているスプライトも、回転なしの長方形として扱う）
 */
class Scene2DGizmo
{
public:
	static Scene2DGizmo* GetInstance();
	static bool HasInstance();

	/** @brief DebugUIManager に Scene 重ね描きを登録する。DebugUIManager の初期化の後に呼ぶ */
	void Initialize();
	/** @brief 登録を全部外して片付ける。DebugUIManager の終了より前に呼ぶ */
	void Finalize();

	/**
	 * @param owner 登録元。Unregister で外すときの鍵。所有しない
	 * @param kind 受け持つ選択の種類
	 */
	void RegisterTarget(void* owner, SelectionKind kind, Rect2DTarget target);
	void Unregister(void* owner);

	/**
	 * @brief 指定の画像（独立エディタの中のプレビューなど）の上に、枠とハンドルを出して操作する
	 * @param view 画像の矩形（ImGui の座標）。画像は 1920x1080 の画面全体を映している前提
	 * @param hovered 画像の上にマウスがあるか（直前の ImGui::IsItemHovered）
	 * @param kind 対象にする選択の種類。クリックでの選択・解除もこの種類だけ
	 * @details 画像を描いた直後、その窓の中から呼ぶ。Scene の重ね描きには出ない
	 */
	void DrawInView(const SceneViewRect& view, bool hovered, SelectionKind kind);

	/**
	 * @brief 画面（1920x1080）の上の点にある物を選択する。登録順に調べ、最初に見つかった物を選ぶ
	 * @return 選んだら真。無ければ偽（選択は変えない）
	 */
	bool TryPick(const Vector2& point);

	/** @brief ハンドルを掴んでドラッグしている最中か。離した瞬間を知りたい側が使う */
	bool IsDragging() const { return dragHandle_ != UIHandle::None; }

	/** @brief マウスがハンドルや枠の上にある、またはドラッグ中か。Scene のクリックで選択を外さないために使う */
	bool IsCapturingMouse() const { return capturing_; }

	~Scene2DGizmo() = default;

private:
	static std::unique_ptr<Scene2DGizmo> instance_;
	friend std::unique_ptr<Scene2DGizmo> std::make_unique<Scene2DGizmo>();

	Scene2DGizmo() = default;
	Scene2DGizmo(const Scene2DGizmo&) = delete;
	Scene2DGizmo& operator=(const Scene2DGizmo&) = delete;

	struct Entry
	{
		void* owner = nullptr;
		SelectionKind kind = SelectionKind::None;
		Rect2DTarget target;
	};

	/** @brief Scene 重ね描き */
	void Draw();
	/** @brief 枠・ハンドル・ドラッグの本体。pickOnClick が真ならクリックで選択も行う */
	void DrawForView(const SceneViewRect& view, bool hovered, bool pickOnClick, SelectionKind onlyKind);

	std::vector<Entry> entries_;
	// ドラッグ中の状態
	UIHandle dragHandle_ = UIHandle::None;
	UIRectArea dragStartArea_{};
	Vector2 dragStartMouse_{};
	uint32_t dragId_ = 0;
	// マウスがハンドルや枠の上か、ドラッグ中か（前のフレームの結果。SceneViewPicker が見る）
	bool capturing_ = false;
};
} // namespace KCE
