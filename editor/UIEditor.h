#pragma once
#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "editor/SelectionContext.h"
#include "scene/SceneContext.h"
#include "ui/UICanvas.h"
#include "ui/UIResources.h"
#include "ui/UIWidgetDesc.h"
#include "manager/editor/EditorWindow.h"

namespace KCE
{
class ISubViewProvider;
class RenderView;

/**
 * @brief UI レイアウトを作る専用のエディタ。Level とは別のデータ（Resources/json/ui/名前.json）を編集する
 *
 * - 独立エディタ（EditorWindow）。「アウトライナー」に部品の木（追加・削除・複製・並べ替え・ドラッグで親を替える）、「詳細」に選んだ部品の UIRect・画像・文字などのパラメータを出す
 * - 窓の上端でレイアウトの選択・新規・保存。未保存の印、Ctrl+S、閉じる・切り替え前の確認は EditorWindow が受け持つ
 * - 「プレビュー」パネルに、実際の見た目を 1920x1080 の画面として出す。Scene2DGizmo のハンドルで動かす・大きさを変える。クリックでも選べる
 * - 編集は UIWidgetTree（設計図）に対して行い、見た目の部品（UICanvas）は組み立て直して反映する
 * - Undo / Redo は CommandHistory。操作が終わるたび（入力欄を離す・ドラッグを離す・追加や削除）に、設計図全体を JSON で覚えて 1 回分にする
 * - ゲームは UILayout::Load で同じファイルを読んで使う
 * - USE_IMGUI が無いときは何もしない
 */
class UIEditor
{
public:
	static UIEditor* GetInstance();
	static bool HasInstance();

	/**
	 * @brief 窓・Inspector・Scene の重ね描きを登録する
	 * @param context 部品を作るのに使う物（spriteCommon / 文字の資源 / sprites）。UIEditor が終わるまで有効な前提
	 */
	void Initialize(const SceneContext& context);
	/** @brief 登録を全部外して片付ける。DebugUIManager の終了より前に呼ぶ */
	void Finalize();

	/** @brief Undo / Redo から呼ばれる。設計図を JSON の状態へ戻す。世代が違えば（別のレイアウトを開いた後なら）何もしない */
	void RestoreSnapshot(const nlohmann::json& snapshot, uint32_t generation);
	uint32_t GetGeneration() const { return generation_; }

	~UIEditor();

private:
	static std::unique_ptr<UIEditor> instance_;
	friend std::unique_ptr<UIEditor> std::make_unique<UIEditor>();

	UIEditor();
	UIEditor(const UIEditor&) = delete;
	UIEditor& operator=(const UIEditor&) = delete;

#ifdef USE_IMGUI
	/** @brief アウトライナー（部品の木と、その操作） */
	void DrawOutliner();
	/** @brief プレビューのパネル。UI を描いた絵と、その上の枠・ハンドル */
	void DrawPreviewPanel();
	/** @brief 窓の上端。レイアウトの選択・新規・保存 */
	void DrawFileBar();
	void DrawTreeToolbar();
	void DrawTreeNode(UIWidgetDesc& widget);
	/** @brief 詳細（選んだ部品のパラメータ） */
	void DrawDetails();
	/** @brief 右クリックのメニューの中身。target が親になる追加、複製、並べ替え、削除。操作は予約して、木をたどり終えてから行う */
	void DrawContextItems(const std::string& target, const Vector2* point);
	/** @brief Delete・Ctrl+D など、パネルにいるときのキー操作 */
	void HandleShortcuts();
	/** @brief 予約した操作を行う（木をたどっていないときに呼ぶ） */
	void ApplyPending();
	void DrawKindFields(UIWidgetDesc& widget, bool& rebuild);
	/** @brief 部品に付けた動きの一覧と編集、試し再生（1 つずつ。つなぐのはゲーム側のコード） */
	void DrawMotionFields(UIWidgetDesc& widget);
	/** @brief プレビューの部品で、動きを 1 つ再生する。部品が無ければ何もしない */
	void PlayMotionPreview(const std::string& widgetName, const UIMotionDesc& motion);
	void DrawRectFields(UIWidgetDesc& widget);
	bool DrawTexturePicker(const char* label, std::string& path);
#endif

	/** @brief プレビュー用のビューの中で呼ばれ、部品を更新して描く */
	void DrawPreviewCanvas();
	/** @brief 毎フレーム呼ぶ。預かった部品の整理、プレビューの入り切り、操作が終わったかの判定 */
	void OnFrame();
	void EnsurePreviewView();
	void ReleasePreviewView();
	/** @brief レイアウトを読み込む。無ければ空で新規として始める */
	void OpenLayout(const std::string& name);
	/** @brief 設計図から部品を組み立て直す。古い部品は GPU が使い終わるまで預かる */
	void Rebuild();
	/** @brief 部品の UIRect だけを、設計図に合わせて更新する（組み立て直さない） */
	void ApplyRect(const std::string& name);
	/** @brief 操作が終わったとき、変化があれば Undo の 1 回分として積む */
	void CommitIfChanged();
	void ClearSelectionIfMissing();
	/** @brief 新しい部品の設計図（種類ごとの既定の大きさ・見た目） */
	static std::unique_ptr<UIWidgetDesc> MakeDefaultWidget(UIWidgetKind kind);
	/** @brief 部品を足して選ぶ。point があれば、画面のその点が中心になるよう置く */
	UIWidgetDesc* AddWidgetUnder(const std::string& parentName, UIWidgetKind kind, const Vector2* point);
	void DuplicateWidget(const std::string& name);
	void DeleteWidget(const std::string& name);
	void MoveWidget(const std::string& name, int delta);
	/** @brief 設計図だけから、部品の画面上の長方形を求める（まだ組み立てていない部品にも使える） */
	UIRectArea ResolveAreaOf(const std::string& name);
	/** @brief 部品の画面上の長方形を指定して動かす（アンカーはそのまま、オフセットを求め直す） */
	void ApplyAreaTo(UIWidgetDesc& widget, const UIRectArea& area);
	/** @brief 部品を子孫ごと複製して、同じ親に足す。名前は重ならないよう付け直す */
	UIWidgetDesc* AddCopy(const std::string& parentName, const UIWidgetDesc& source);
	/** @brief 画面の上の点にある一番手前の部品を選ぶ（Group は除く） */
	bool PickAt(const Vector2& point, std::string& name) const;
	void RefreshFileList();
	/** @brief 開いているレイアウトを保存する。保存できたら真 */
	bool SaveCurrent();
	/** @brief 保存した状態と違えば、窓に未保存の印を付ける（同じなら外す） */
	void UpdateDirtyMark();

	class Window;
	// 独立エディタの窓。DebugUIManager に登録して開閉してもらう
	std::unique_ptr<Window> window_;

	SceneContext context_{};
	UIResources resources_{};
	// ファイルの名前（拡張子なし）。空なら何も開いていない
	std::string layoutName_;
	UIWidgetTree tree_;
	std::unique_ptr<UICanvas> canvas_;
	// 壊す前の見た目の部品。GPU が使い終わるまで預かる（残りフレーム数つき）
	struct Retired
	{
		std::unique_ptr<UICanvas> canvas;
		int framesLeft = 0;
	};
	std::vector<Retired> retired_;
	// 開いたレイアウトごとに増やす番号。Undo のコマンドが、別のレイアウトに作用しないようにする
	uint32_t generation_ = 0;
	// 最後に履歴へ積んだ（または読み込んだ）状態
	nlohmann::ordered_json lastSnapshot_;
	// 保存したときの状態（「保存していない変更」の表示用）
	nlohmann::ordered_json savedSnapshot_;
	// 編集があって、操作が終わったら履歴へ積む必要があるか
	bool touched_ = false;
	// プレビュー。ビューは provider_ が所有する（Finalize で返す）
	ISubViewProvider* provider_ = nullptr;
	RenderView* view_ = nullptr;
	// このフレームにプレビューのパネルを描いたか（描いていなければ、ビューを止める）
	bool previewDrawn_ = false;
	// 一覧
	std::vector<std::string> fileList_;
	bool fileListStale_ = true;
	std::string message_;
#ifdef USE_IMGUI
	std::array<char, 128> newNameBuffer_{};
	std::array<char, 128> renameBuffer_{};
	std::string renameFor_;
	std::array<char, 512> textBuffer_{};
	std::string textFor_;
	// 一覧でドラッグして落とした結果。木をたどり終えてから適用する（たどっている最中に木を変えない）
	std::string pendingMoveName_;
	std::string pendingMoveParent_;
	// 画像のパスの入力欄（Enter で確定）。どの欄のものかは pathFor_ で見分ける
	// 右クリックのメニューなどで頼まれた操作。木やパネルを描いている最中には変えないので、終わってから行う
	enum class PendingOp { None, Add, Duplicate, Delete, MoveUp, MoveDown };
	PendingOp pendingOp_ = PendingOp::None;
	std::string pendingTarget_;
	UIWidgetKind pendingKind_ = UIWidgetKind::Image;
	bool pendingHasPoint_ = false;
	Vector2 pendingPoint_{};
	// プレビューで右クリックした点（画面の座標）
	Vector2 contextPoint_{};
	std::array<char, 256> pathBuffer_{};
	std::string pathFor_;
#endif
};
} // namespace KCE
