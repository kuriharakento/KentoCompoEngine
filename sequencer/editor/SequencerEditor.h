#pragma once
#include <array>
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "core/Guid.h"
#include "manager/editor/EditorWindow.h"
#include "sequencer/core/Sequence.h"
#include "sequencer/core/SequencePlayer.h"
#include "sequencer/editor/SequencerUIPreview.h"

#ifdef USE_IMGUI
#include "externals/imgui/imgui.h"
#include "sequencer/editor/SequencerCommands.h"
#endif

namespace KCE
{
struct SelectionItem;
enum class LightTrackKind;
class BeamRenderer;
class Camera;
class CameraManager;
class FogRenderer;
class TextOverlay;
class LightManager;
class PostProcessManager;

#ifdef USE_IMGUI

/**
 * @brief タイムラインの表示設定
 */
struct TimelineViewState
{
	//! 表示開始時刻（秒）
	float scrollTime = 0.0f;
	//! 1秒あたりのピクセル数
	float pixelsPerSecond = 120.0f;
	//! トラック1本の高さ（ピクセル）
	float trackHeight = 30.0f;
	//! 左側のトラック名欄の幅（ピクセル）
	float headerWidth = 360.0f;
	//! 時間ルーラーの高さ（ピクセル）
	float rulerHeight = 72.0f;
	//! 行領域の縦スクロール量（ピクセル）
	float verticalScroll = 0.0f;
};

/**
 * @brief シーケンサの編集欄に何を出すか
 */
enum class EditAreaView
{
	DopeSheet,	//!< ドープシートだけを全面に
	Curve,		//!< カーブだけを全面に
	Both,		//!< 上下に並べて見比べる
};
/** @brief EditAreaView の数。Tab で順に回すのに使う */
constexpr int kEditAreaViewCount = 3;

/**
 * @brief 演出シーケンサのエディタUI
 *
 * @details キーの編集はトラックの種類を問わず ICurveChannel だけを通して行う。
 *          トラックを1種類足しても、このクラスを書き換えずに済むようにするため
 *          （SEQUENCER_PLAN Phase 6「カーブ編集の共通化」）。
 *
 *          編集はすべて CommandHistory 経由、選択はすべて SelectionContext 経由で行う。
 *          このクラス内に独自の選択状態や独自の履歴を持たせないこと。
 */
class SequencerEditor
{
public:
	static SequencerEditor* GetInstance();
	static bool HasInstance();

	/**
	 * @brief 初期化してデバッグUIを登録する
	 * @param cameraManager 編集用カメラの追加先。nullptrならカメラ操作機能は無効になる
	 * @param lightManager ライトトラックが駆動するライト管理
	 * @param postProcessManager ポストプロセストラックが駆動するポストプロセス
	 */
	void Initialize(CameraManager* cameraManager, LightManager* lightManager, PostProcessManager* postProcessManager);

	/**
	 * @brief 終了処理
	 */
	void Finalize();
	/** @brief UI プレビューに描画の資源を渡す。SceneContext が揃ってから 1 回呼ぶ */
	void InitializeUIPreview(const SceneContext& context);

	/**
	 * @brief 毎フレームの更新
	 * @details ショートカットの処理と、再生位置の更新を行う。
	 *          ImGuiのフレーム内から呼ぶこと（ショートカット判定にImGuiの入力を使うため）。
	 */
	void Update();

	Sequence& GetSequence() { return sequence_; }
	SequencePlayer& GetPlayer() { return player_; }

	/**
	 * @brief シーケンスが駆動するカメラを設定する
	 * @details 役 "MainCam" に割り当てる。
	 * @param camera 対象のカメラ
	 */
	void SetSequenceCamera(Camera* camera);

	/**
	 * @brief トラックが駆動する大気（フォグとビーム）を設定する
	 * @details 大気はシーケンサより後に作られるため、初期化とは別に渡す。
	 */
	void SetAtmosphere(FogRenderer* fogRenderer, BeamRenderer* beamRenderer);

	/** @brief Text トラックの出力先を渡す（Framework 所有） */
	void SetTextOverlay(TextOverlay* textOverlay);

	/** @brief Ctrl+S でシーケンスと一緒に保存する処理を設定する。 */
	void SetStageSaveCallback(std::function<bool()> callback) { stageSaveCallback_ = std::move(callback); }

public:
	~SequencerEditor() = default;

private:
	static std::unique_ptr<SequencerEditor> instance_;
	friend std::unique_ptr<SequencerEditor> std::make_unique<SequencerEditor>();

	SequencerEditor() = default;
	SequencerEditor(const SequencerEditor&) = delete;
	SequencerEditor& operator=(const SequencerEditor&) = delete;

	std::unique_ptr<EditorWindow> window_;	//!< 独立エディタの窓
	SequencerUIPreview uiPreview_;			//!< UI トラックの確認用プレビュー

	// --- UI描画 ---

	/** @brief タイムラインウィンドウ（Projectエリア） */
	void DrawTimelineWindow();
	/** @brief インスペクタ（Inspectorエリア）。選択中のトラック・キーを編集する */
	void DrawInspectorWindow();
	/** @brief GameObject のインスペクタにシーケンサ連携を描画する */
	void DrawGameObjectSequencerInspector(const SelectionItem& item);
	/** @brief シーケンスのカメラを SceneGizmo に登録する。何も選んでいないときにギズモで動かせるように */
	void RegisterSequenceCameraGizmo();

	/** @brief 再生とキー編集のツールバー */
	void DrawToolbar();
	/** @brief ファイル・表示のメニューと、今のファイル名 */
	void DrawMenuBar();
	/** @brief メニューの下に横に並べる設定欄（シーケンスの情報・プレビュー・スナップ） */
	void DrawSettingsPane();
	/** @brief ドープシート（ルーラー・トラック行・キー） */
	void DrawDopeSheet();
	/** @brief 時間ルーラーとビートグリッド */
	void DrawRuler(const ImVec2& canvasMin, float canvasWidth);
	/** @brief 選択中の音声の波形をルーラー内に描く */
	void DrawWaveform(const ImVec2& canvasMin, float canvasWidth);
	/** @brief トラック行とキーを描く */
	void DrawTracks(const ImVec2& canvasMin, const ImVec2& canvasSize);
	/** @brief 再生ヘッドを描き、ドラッグによるスクラブを処理する */
	void DrawPlayhead(const ImVec2& canvasMin, const ImVec2& canvasSize);
	/** @brief 選択中のキーのベジェハンドルを編集するUI */
	void DrawBezierEditor();
	/** @brief トラック自体の設定（名前・役・プレビュー用の割り当て） */
	void DrawTrackInspector(size_t trackIndex);
	/**
	 * @brief 役にプレビュー用の GameObject を割り当てる選択欄
	 * @param role 役の名前
	 * @param label 欄の見出し
	 */
	void DrawPreviewObjectCombo(const std::string& role, const char* label);

	// --- 操作 ---

	/** @brief キーボードショートカットを処理する */
	void HandleShortcuts();
	/** @brief 対象の現在の状態を、現在時刻にキーとして打つ */
	void AddKeyAtCurrentTime();
	/**
	 * @brief 指定トラックの今の時刻にキーを打つ
	 * @param trackIndex 対象のトラック番号
	 */
	void AddKeyToTrack(int trackIndex);
	/** @brief シーケンスカメラの今の位置・向きを、カメラトラックのキーにする。トラックが無ければ作る */
	void RecordCameraKey();
	/**
	 * @brief チャンネル1本の指定時刻にキーを打つ。空の行なら、割り当て先の今の状態から打つ
	 * @return 打てたら真
	 */
	bool AddChannelKey(size_t trackIndex, ICurveChannel& channel, float time);
	/**
	 * @brief 自動キー。ギズモで動かした物（シーケンスカメラか選択中の GameObject）を、再生ヘッドの時刻にキーにする
	 * @details GameObject に Transform トラックが無ければ作る
	 */
	void RecordAutoKey();
	/** @brief チャンネル行の見出しに、再生ヘッドの値の編集欄とキーの有無の印を描く */
	void DrawInlineValue(size_t trackIndex, ICurveChannel& channel, float left, float right, float rowCenter);
	/** @brief 「+ トラック」のメニューの中身を描く。対象が要る種別は、GameObject をその場で選ばせる */
	void DrawAddTrackMenu();
	/** @brief 選択中のキーをすべて削除する。何本のトラックにまたがっても Undo は1回 */
	void DeleteSelectedKey();
	/**
	 * @brief トラックを1本削除する。Undo で元の位置に戻せる
	 * @details 他のトラックが使っていない役の定義も一緒に外す。対象に書き込んでいた分は元の状態へ戻す
	 */
	void DeleteTrack(int trackIndex);
	/**
	 * @brief 選択中のキーをまとめて掴む
	 * @param grabbed マウスで掴んだキー。動かす量はこのキーの時刻を基準に決める
	 */
	void BeginKeyDrag(const SelectionItem& grabbed);
	/**
	 * @brief 掴んだキーをマウスの位置に合わせて動かす
	 * @param mouseTime マウスの位置の時刻（スナップ前）
	 */
	void UpdateKeyDrag(float mouseTime);
	/** @brief キーのドラッグを終えて、1回の Undo で戻せるよう履歴に積む */
	void EndKeyDrag();
	/**
	 * @brief 範囲選択の四角に入ったキーを選ぶ
	 * @param canvasMin タイムラインのキャンバスの左上
	 * @param rectMin 四角の左上
	 * @param rectMax 四角の右下
	 * @param additive 真なら今の選択に足す
	 */
	void SelectKeysInRect(const ImVec2& canvasMin, const ImVec2& rectMin, const ImVec2& rectMax, bool additive);
	/** @brief 選択中のキーをクリップボードに写す */
	void CopySelectedKeys();
	/** @brief クリップボードのキーを、再生位置を先頭にしてコピー元と同じトラックに貼り付ける */
	void PasteKeysAtCurrentTime();
	/** @brief コピーしたキーを指定時刻を先頭にして貼り付ける */
	void PasteKeysAt(float time);
	/** @brief タイムライン行の右クリックメニューを描く */
	void DrawTimelineContextMenu();
	/** @brief 選択中チャンネルを時間×値のグラフで編集する */
	void DrawCurveEditor();
	/** @brief 選択中カーブが収まる表示へ合わせる */
	void FrameSelectedCurves();
	/** @brief 指定種別のトラックを追加する */
	void AddTrack(const std::string& typeName);
	/**
	 * @brief シーケンスを読み込む
	 * @details 中身が入れ替わるので、選択と履歴を捨てる。成功したら保存先もこのファイルにする。
	 * @param path Resources/json/sequence からの相対パス、または絶対パス
	 */
	void LoadSequenceFile(const std::string& path);
	/**
	 * @brief 読み込みを頼む。保存していない変更があれば、捨ててよいかを先に聞く
	 * @param path 読み込むパス
	 */
	void RequestLoadSequenceFile(const std::string& path);
	/** @brief Resources/json/sequence にある .json の一覧を読み直す */
	void RefreshSequenceFileList();
	/**
	 * @brief 今のシーケンスを保存する。成功したら保存先もこのファイルにする
	 * @param path Resources/json/sequence からの相対パス、または絶対パス
	 */
	bool SaveSequenceFile(const std::string& path, bool saveStage = false);
	/**
	 * @brief 新規作成を頼む。保存していない変更があれば、捨ててよいかを先に聞く
	 * @param path 作るファイルのパス
	 */
	void RequestNewSequence(const std::string& path);
	/**
	 * @brief 空のシーケンスを作ってすぐ保存する
	 * @details 中身が入れ替わるので、選択と履歴を捨てる。
	 * @param path 作るファイルのパス
	 */
	void CreateNewSequence(const std::string& path);
	/** @brief どのシーケンスにも要る役（MainCam）を足す */
	void AddRequiredBindings();
	/**
	 * @brief 現在のプレビュー対象に応じてアクティブカメラを切り替える
	 * @details オンにするときは直前のカメラを覚えておき、オフにしたらそこへ戻す。
	 *          シーンのデバッグカメラは元のカメラを動かしているので、別のカメラへ切り替えると操作が効かなくなる。
	 */
	void ApplyActiveCamera();
	/**
	 * @brief プレビュー用の割り当てをバインディングコンテキストへ反映する
	 * @details GameObject は GUID で覚えておき、毎フレーム引き直す。
	 *          ポインタで覚えると、対象が破棄されたときにダングリングする。
	 *          名前で読み込んでまだ見つかっていない割り当てがあれば、ここで探し直す。
	 */
	void ApplyPreviewBindings();
	/** @brief 手動の割り当てが無い物の役を、同じ名前（なければ同じタグ）の GameObject へ自動で割り当てる。見つからなければ赤ログを1回だけ出す */
	void AutoBindObjectRoles();
	// 設定欄を開いているか（見出しではなくボタンで開閉する）
	bool settingsOpen_ = false;
	// 終了位置の旗の上にカーソルがある（前のフレームの結果）。ルーラーのスクラブを始めないために使う
	bool endHandleHovered_ = false;
	bool wasSequencePlaying_ = false;
	bool pendingReevaluate_ = false;
	// 右クリックメニューから「対象を変更」を選んだ。メニューを閉じた次の描画で割り当ての窓を開く
	bool openAssignPopupRequested_ = false;
	/** @brief カメラトラックの位置カーブを、シーン上に線で描く（軌道・キーの位置・今の位置） */
	void DrawCameraPath() const;
	/**
	 * @brief プレビュー用の割り当てをシーケンスのエディタ用データへ書く
	 * @details GUID は生成のたびに振り直されて次の起動では合わないので、名前で保存する。
	 */
	void StorePreviewBindings();
	/** @brief シーケンスのエディタ用データから、プレビュー用の割り当てを読み直す */
	void RestorePreviewBindings();
	/** @brief 名前で読み込んだ割り当てを、今いる GameObject から探して GUID に直す */
	void ResolvePendingObjectBindings();
	/** @brief プレビュー用の割り当てを全部外す。シーケンスを入れ替える前に呼ぶ */
	void ClearPreviewBindings();
	/** @brief 全キーが時間方向に収まる表示へ合わせる */
	void FrameAllKeys();
	/** @brief 折りたたみ状態を含むトラックの表示行数 */
	size_t GetVisibleRowCount(size_t trackIndex) const;
	/**
	 * @brief GameObject を割り当てたトラックを追加し、追加した番号を返す
	 * @details 1つの対象に1本で足りる種別（Transform・Screen）は、もうあれば作らずにそれを返す
	 * @param select 追加した（見つけた）トラックを選ぶか。GameObject の選択を保ちたいときは偽
	 */
	int AddGameObjectTrack(const std::string& typeName, GameObject& object, bool select = true);
	/**
	 * @brief ライトを割り当てたトラックを追加し、追加した番号を返す。同じライトのトラックがあればそれを選ぶ
	 * @param lightName ライトの名前。平行光源では使わない
	 */
	int AddLightTrack(LightTrackKind kind, const std::string& lightName);
	/**
	 * @brief 指定種別で、object を割り当てたトラックを探す
	 * @return トラック番号。無ければ -1
	 */
	int FindObjectTrack(const std::string& typeName, const GameObject& object) const;
	/** @brief トラックを選んで、表示に入るようスクロールさせる */
	void SelectTrack(int trackIndex);
	/** @brief 「+ トラック」で、GameObject を選んでトラックを作るメニューを描く */
	void DrawObjectTrackMenu(const char* typeName, const char* label, const char* hint);
	/** @brief 「+ トラック」で、ライトの種類と対象を選んでトラックを作るメニューを描く */
	void DrawLightTrackMenu();
	/**
	 * @brief トラックの見出しに出す、割り当て先の名前を求める
	 * @param outAssignable タイムライン上で選び直せる種別なら真
	 * @return 名前。割り当てを使わないトラックなら空
	 */
	std::string GetTrackTargetName(const ITrack& track, bool& outAssignable) const;
	/** @brief トラック1本の割り当て先を GameObject に替える。他のトラックの割り当ては変えない */
	void AssignTrackObject(size_t trackIndex, GameObject& object);
	/** @brief トラック1本の割り当て先をライトに替える */
	void AssignTrackLight(size_t trackIndex, const std::string& lightName);
	/** @brief タイムラインの見出しから開く、割り当て先を選び直す小窓を描く */
	void DrawAssignTargetPopup();
	/** @brief オブジェクト名を基に、別オブジェクトと競合しない役名を作る */
	std::string MakeUniqueObjectRole(const GameObject& object) const;
	/** @brief 選択中、または先頭のカメラトラックを返す */
	int FindTargetCameraTrackIndex() const;

	/** @brief 選択から、操作対象のトラック番号を求める。無ければ -1 */
	int GetSelectedTrackIndex() const;

	// --- 座標変換 ---

	/** @brief 時刻をキャンバス上のX座標に変換する */
	float TimeToPixel(float time, float canvasLeft) const;
	/** @brief キャンバス上のX座標を時刻に変換する */
	float PixelToTime(float pixelX, float canvasLeft) const;
	/** @brief 設定に応じて時刻をグリッドにスナップする */
	float SnapTime(float time) const;

	/** @brief 現在シーケンスを駆動しているカメラを返す */
	Camera* GetSequenceCamera() const;

	// 編集中のシーケンス
	Sequence sequence_;
	// 再生を司るプレイヤー
	SequencePlayer player_;
	// タイムラインの表示状態
	TimelineViewState view_;

	// カメラの追加先
	CameraManager* cameraManager_ = nullptr;
	// ライトトラックの駆動先
	LightManager* lightManager_ = nullptr;
	// ポストプロセストラックの駆動先
	PostProcessManager* postProcessManager_ = nullptr;
	// シーケンスが駆動するカメラの名前
	std::string sequenceCameraName_;
	// シーケンスカメラで見る前にアクティブだったカメラの名前。オフにしたらここへ戻す
	std::string cameraBeforePreview_;

	// エディタでのプレビュー用の割り当て（役 → GameObject の GUID）
	std::unordered_map<std::string, Guid> previewObjectBindings_;
	// エディタでのプレビュー用の割り当て（役 → ライト名）
	std::unordered_map<std::string, std::string> previewLightBindings_;
	// ファイルから名前で読んだが、まだ同じ名前の GameObject が見つかっていない割り当て（役 → 名前）。
	// 保存するときもそのまま書き戻す（シーンに居ないだけで消さない）
	std::unordered_map<std::string, std::string> pendingObjectBindings_;
	// 自動で割り当てた役と相手の GUID。保存はしない（毎回名前・タグから引き直す）
	std::unordered_map<std::string, Guid> autoObjectBindings_;
	// 見つからないと赤ログを出した役。同じ役で毎フレーム出さないため
	std::unordered_set<std::string> autoBindMissLogged_;

	// 「トラックを追加」で選んでいる種別
	// 追加直後に表示へ入れるトラック。負なら自動スクロールしない
	int pendingScrollToTrack_ = -1;
	// タイムライン上にマウスがあるか。F の対象判定に使う
	bool timelineHovered_ = false;
	// 中ボタンで表示をつかんでいるか
	bool panningTimeline_ = false;
	// 折りたたまれているトラック番号
	std::vector<size_t> collapsedTracks_;

	// シーケンスカメラ視点でプレビューするか
	bool previewThroughSequenceCamera_ = false;

	// カメラの軌道をシーンに線で出すか
	bool showCameraPath_ = true;

	// 割り当て先を選び直す小窓の対象のトラック番号
	int assignTargetTrack_ = -1;

	// 自動キー。ギズモを離したときに、動かした物のキーを再生ヘッドの時刻に打つ
	bool autoKey_ = false;
	// 前のフレームでギズモを掴んでいたか。離した瞬間を知るため
	bool wasGizmoDragging_ = false;
	// 今のドラッグでシーケンスカメラをギズモで動かしたか
	bool cameraMovedByGizmo_ = false;

	// グリッドスナップを有効にするか
	bool snapEnabled_ = true;
	// スナップの間隔（秒）。BPMが設定されている場合は拍に従う
	float snapInterval_ = 0.1f;

	// 保存先のファイル名
	std::string filePath_ = "sequence.json";
	// Resources/json/sequence にある .json のファイル名。一覧を開いたときに読み直す
	std::vector<std::string> sequenceFiles_;
	// 保存していない変更を捨ててよいか聞いている間の、読み込み先
	std::string pendingLoadPath_;
	// 次の描画で確認の小窓を開くか。一覧の中から開くと ID がずれるので、外で開く
	bool discardPopupRequested_ = false;
	// 保存していない変更を捨ててよいか聞いている間の、新規作成のパス。空なら読み込みの確認
	std::string pendingNewPath_;
	// 次の描画で「新規作成」「名前を付けて保存」の小窓を開くか。メニューの中から開くと ID がずれるため
	bool newPopupRequested_ = false;
	bool saveAsPopupRequested_ = false;
	// 「新規作成」「名前を付けて保存」で打っているファイル名
	std::array<char, 128> fileNameInput_{};
	// メニューの下の設定欄を出すか
	bool showSettingsPane_ = true;
	// 編集欄に出すもの。ふだんは縦に両方並べる
	EditAreaView editAreaView_ = EditAreaView::DopeSheet;
	// 編集欄の上にマウスがあるか。Tab の切り替えをここだけで効かせるため
	bool editAreaHovered_ = false;
	// カーブ欄の高さ（ピクセル）。境目のドラッグで変わる
	float curvePaneHeight_ = 220.0f;
	// 最後の保存・読み込みの結果メッセージ
	std::string statusMessage_;
	// ステージ（LevelManager）を直接持たず、保存操作だけを借りる
	std::function<bool()> stageSaveCallback_;
	// 状態メッセージを目立たせ始めた時刻
	double statusMessageTime_ = 0.0;
	std::string observedStatusMessage_;
	// 右クリックした行と時刻
	int contextTrackIndex_ = -1;
	int contextChannelIndex_ = -1;
	float contextTime_ = 0.0f;
	float curveTimeStart_ = 0.0f;
	float curvePixelsPerSecond_ = 100.0f;
	float curveValueCenter_ = 0.0f;
	float curvePixelsPerValue_ = 50.0f;
	bool curvePanning_ = false;
	int curveDragTrack_ = -1;
	int curveDragChannel_ = -1;
	int curveDragKey_ = -1;
	int curveDragComponent_ = -1;
	float curveDragStartTime_ = 0.0f;
	float curveDragStartValue_ = 0.0f;
	ImVec2 curveDragMouseStart_{};
	std::unique_ptr<TrackEditCommand> curveDragCommand_;
	int curveHandleTrack_ = -1;
	int curveHandleChannel_ = -1;
	int curveHandleKey_ = -1;
	int curveHandleComponent_ = 0;
	int curveHandlePoint_ = 0;
	std::unique_ptr<TrackEditCommand> curveHandleCommand_;

	/** @brief ドラッグ中のキー1つ分。番号は並べ替えのたびに追従させる */
	struct DraggedKey
	{
		int trackIndex = -1;
		int channelIndex = -1;
		size_t keyIndex = 0;
		float originalTime = 0.0f; //!< 掴んだときの時刻。動かす量はここからの差で決める
	};
	/** @brief コピーしたキー1つ分 */
	struct ClipboardKey
	{
		int trackIndex = -1;
		int channelIndex = -1;
		std::string trackType;	 //!< 貼り付け先が同じ種類のトラックかを確かめるため
		std::string bindingRole; //!< 貼り付け先を、同じ役のトラックから探すため（別のシーケンスへも貼れるように）
		std::string channelName; //!< 貼り付け先が同じチャンネルかを確かめるため
		float offset = 0.0f;	 //!< コピーしたキーのうち一番早いものからの時間差（秒）
		nlohmann::json key;		 //!< ICurveChannel::CopyKey() の中身
	};

	// タイムライン上でキーをドラッグ中かどうか
	bool draggingKey_ = false;
	// ドラッグ中のキー。grabbedKey_ がマウスで掴んだキーの番号
	std::vector<DraggedKey> draggedKeys_;
	size_t grabbedKey_ = 0;
	// ドラッグ開始時のトラックの状態（トラックごとに1つ）。離したときにまとめて履歴に積む
	std::vector<std::unique_ptr<TrackEditCommand>> dragCommands_;
	// 範囲選択中かどうかと、引き始めの位置
	bool boxSelecting_ = false;
	ImVec2 boxStart_{};
	// コピーしたキー
	std::vector<ClipboardKey> clipboard_;
	// ベジェのグラフで掴んでいる制御点（1 か 2。掴んでいなければ 0）
	int bezierDragHandle_ = 0;
	// 再生ヘッドをドラッグ中かどうか
	bool draggingPlayhead_ = false;
	// タップ間隔の平均を取るため、直近の時刻だけ固定長で持つ
	std::array<double, 8> tapTimes_{};
	size_t tapCount_ = 0;
	// 別々のUI操作をUndoで一緒にしないための番号
	uint32_t metaEditId_ = 0;
	// 初期化済みかどうか
	bool initialized_ = false;
};

#else

/**
 * @brief 非ImGui環境向けの空実装
 * @details リリースビルドでもシーケンス自体は再生できるよう、
 *          エディタUIだけを取り除く。
 */
class SequencerEditor
{
public:
	static SequencerEditor* GetInstance();
	static bool HasInstance();

	void Initialize(CameraManager* cameraManager, LightManager* lightManager, PostProcessManager* postProcessManager)
	{
		(void)cameraManager;
		(void)lightManager;
		(void)postProcessManager;
	}
	void Finalize() {}
	void InitializeUIPreview(const SceneContext&) {}
	void Update() {}

	Sequence& GetSequence() { return sequence_; }
	SequencePlayer& GetPlayer() { return player_; }
	void SetSequenceCamera(Camera* camera) { (void)camera; }
	void SetAtmosphere(FogRenderer* fogRenderer, BeamRenderer* beamRenderer)
	{
		player_.GetBindingContext().SetFogRenderer(fogRenderer);
		player_.GetBindingContext().SetBeamRenderer(beamRenderer);
	}
	void SetTextOverlay(TextOverlay* textOverlay) { player_.GetBindingContext().SetTextOverlay(textOverlay); }
	void SetStageSaveCallback(std::function<bool()> callback) { (void)callback; }

public:
	~SequencerEditor() = default;

private:
	static std::unique_ptr<SequencerEditor> instance_;
	friend std::unique_ptr<SequencerEditor> std::make_unique<SequencerEditor>();

	SequencerEditor() = default;
	SequencerEditor(const SequencerEditor&) = delete;
	SequencerEditor& operator=(const SequencerEditor&) = delete;

	Sequence sequence_;
	SequencePlayer player_;
};

#endif // USE_IMGUI
} // namespace KCE
