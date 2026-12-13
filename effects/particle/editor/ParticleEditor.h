#pragma once
/**
 * @file ParticleEditor.h
 * @brief パーティクルエディタ
 * 
 * ImGuiベースのリアルタイムパーティクル編集UI。
 * エフェクトの作成、編集、保存、読み込みが可能。
 */
#include <string>
#include <vector>
#include <memory>
#include <functional>
#include "math/Vector3.h"
#include "math/Vector4.h"

namespace KCE
{
class ParticleEffect;
class ParticleEmitter;
class DirectXCommon;
class SrvManager;
class CameraManager;
class PostProcessManager;
class ParticleManager;
class ParticlePreview;
class CurveOption;
struct AnimationCurve;
class ISubViewProvider;

/**
 * @brief パーティクルエディタ
 * 
 * ImGuiベースのリアルタイムパーティクル編集UI。
 * エフェクトの作成、編集、保存、読み込みが可能。
 */
class ParticleEditor
{
public:
	ParticleEditor();
	~ParticleEditor();

	/**
	 * @brief 初期化
	 * @param dxCommon DirectXCommonポインタ
	 * @param srvManager SrvManagerポインタ
	 * @param postProcessManager PostProcessManagerポインタ（Emissive有効化時に選択的ブルームを自動有効化するために使用。nullptr可）
	 * @param subViewProvider サブビューの作成元。渡すと、編集中のエフェクトはゲームと別の箱に入り、
	 *                        「パーティクルプレビュー」窓にだけ映る。nullptr ならこれまで通りゲームのシーンに出す
	 */
	void Initialize(DirectXCommon* dxCommon, SrvManager* srvManager, PostProcessManager* postProcessManager = nullptr,
		ISubViewProvider* subViewProvider = nullptr);

	/**
	 * @brief 更新（ImGui描画）
	 * @param camera カメラマネージャー
	 */
	void Update(CameraManager* camera);

	/**
	 * @brief デバッグ表示描画（エミッター位置、パーティクル位置をライン描画）
	 */
	void DrawDebug();

	void DrawImGui();

	/**
	 * @brief エディタの表示状態を設定
	 * @param visible 表示する場合true
	 */
	void SetVisible(bool visible);
	
	/**
	 * @brief エディタの表示状態を取得
	 * @return 表示中の場合true
	 */
	bool IsVisible() const { return isVisible_; }
	
	/**
	 * @brief エディタの表示/非表示を切り替え
	 */
	void ToggleVisible() { SetVisible(!isVisible_); }

	/**
	 * @brief 天球（Skydome）の色を取得する
	 */
	Vector4 GetSkydomeColor() const { return skydomeColor_; }

	/**
	 * @brief 新規エフェクトを作成
	 */
	void NewEffect();

	/**
	 * @brief 現在のエフェクトを閉じる（ポインタを安全に切り離す）
	 */
	void CloseCurrentEffect();

	/**
	 * @brief エフェクトを読み込み
	 * @param path JSONファイルパス
	 */
	bool LoadEffect(const std::string& path);

	/**
	 * @brief エフェクトを保存
	 * @param path 保存先JSONファイルパス
	 */
	bool SaveEffect(const std::string& path);

	/**
	 * @brief 編集中のエフェクトを取得
	 * @return 現在のエフェクト（nullptrの可能性あり）
	 */
	ParticleEffect* GetCurrentEffect() const { return currentEffect_; }

	/** Inspectorで表示するEmitterを安全に選択する。範囲外なら選択解除。 */
	bool SelectEmitter(size_t index);

private:
	/** インスペクタに表示する対象 */
	enum class InspectorTarget
	{
		Effect,
		Emitter,
		Module,
		Renderer
	};

	/**
	 * @brief ツールバー（ファイル操作・再生制御・表示設定）を描画
	 */
	void DrawToolbar();

	// シーンに試し置きしたエフェクト。一覧は Hierarchy、詳細は Inspector、移動はギズモで行う
	struct SceneEffect
	{
		std::string name;  // ParticleManager 内の名前。選択もこれで指す
		std::string label; // 一覧に出すファイル名
		std::string path;  // 読み込んだ JSON
		Vector3 position{};
		bool loop = true;
		bool screenSpace = false; // 2D（Sprite）を含む。位置は画面のピクセルで、ギズモは出さない
	};

	/** @brief Hierarchy の欄・Inspector・ギズモを登録する */
	void RegisterSceneTools();
	/** @brief Hierarchy の「パーティクル」欄を描画 */
	void DrawSceneHierarchy();
	/** @brief 置いたエフェクトの Inspector を描画 */
	void DrawSceneInspector(const std::string& name);
	/** @brief 置いたエフェクトの JSON を読んで、同じ名前で出し直す */
	bool SpawnSceneEffect(const SceneEffect& entry);
	/** @brief ループ再生と位置の目印。シーン切り替えで消えたものは一覧から外す */
	void UpdateSceneEffects();
	/** @return 名前の合う試し置き。無ければ nullptr（次に一覧を変えるまで有効） */
	SceneEffect* FindSceneEffect(const std::string& name);

	/**
	 * @brief アウトライナー（エミッター一覧＋モジュールスタック）を描画
	 */
	void DrawOutliner();

	/**
	 * @brief アウトライナー内のモジュールスタックを描画
	 * @param emitter 対象エミッター
	 * @param emitterIndex 対象エミッターのindex（選択時に使用）
	 */
	void DrawModuleStack(ParticleEmitter* emitter, size_t emitterIndex);

	/**
	 * @brief 選択対象に応じたインスペクタを描画
	 */
	void DrawInspector();

	/**
	 * @brief エフェクト設定パネルを描画
	 */
	void DrawEffectPanel();

	/**
	 * @brief エミッター設定パネルを描画
	 */
	void DrawEmitterPanel();

	/**
	 * @brief エミッターパラメータ・Dynamic Inputを描画
	 * @param emitter 対象エミッター
	 */
	void DrawEmitterParameterPanel(ParticleEmitter* emitter);

	/**
	 * @brief レンダラー設定パネルを描画
	 */
	void DrawRendererPanel();

	/**
	 * @brief カーブをグラフで編集する欄を描画（点のドラッグ、追加、削除）
	 * @return 変更したら true
	 */
	bool DrawCurveEditor(AnimationCurve& curve);

	/** @brief カーブの使用切り替えとキーの編集欄を描画 */
	void DrawCurveOption(CurveOption& option);

	/**
	 * @brief モジュールのプロパティUIを描画
	 * @param module モジュールポインタ
	 */
	void DrawModuleProperties(class IModule* module);

	/** @brief エフェクトに入っているエミッターの種類。2D（Sprite）と 3D（それ以外）は混ぜない */
	struct RendererKinds
	{
		bool screen = false;
		bool world = false;
	};

	/** @param excluding 数えないエミッター（切り替え中の自分）。無ければ nullptr */
	RendererKinds CollectRendererKinds(const ParticleEmitter* excluding = nullptr) const;

	/** @brief 2D だけのエフェクトは画面の中央へ、2D が無くなって中央にあるものは原点へ戻す */
	void AdjustPositionForRenderers();

	/**
	 * @brief エミッター追加ダイアログを表示
	 */
	void AddEmitterDialog();

	/**
	 * @brief モジュール追加ダイアログを表示
	 * @param emitter 対象エミッター
	 */
	void AddModuleDialog(ParticleEmitter* emitter);

	/**
	 * @brief 名前を付けて保存ダイアログを表示
	 */
	void SaveAsDialog();

	/**
	 * @brief 未保存の変更を破棄するか確認するダイアログを表示
	 */
	void DiscardConfirmDialog();

	/**
	 * @brief 未保存の変更があれば確認してからactionを実行する
	 */
	void RunWithDiscardCheck(std::function<void()> action);

	/** エミッターを複製して末尾に追加する */
	void DuplicateEmitter(size_t index);

	/** 指定エミッター以外をミュートする（既にソロなら全員のミュートを解除） */
	void SoloEmitter(size_t index);

	/** エミッターのミュート状態を設定する（ミュート中は生成せず既存パーティクルも消す） */
	void SetEmitterMuted(ParticleEmitter* emitter, bool muted);

	/** 選択中のモジュールを取得（エミッター内に存在しなければnullptr） */
	class IModule* GetSelectedModule(ParticleEmitter* emitter) const;

	/** 選択中のエミッターを取得 */
	ParticleEmitter* GetSelectedEmitter() const;

	void MarkDirty() { isDirty_ = true; }

private:
	ParticleEffect* currentEffect_ = nullptr;

	// 編集中のエフェクトを入れる箱。プレビューがあればその箱、無ければグローバルの方
	ParticleManager* particles_ = nullptr;
	// ゲームと別に再生して映すプレビュー（subViewProvider を渡したときだけ）
	std::unique_ptr<ParticlePreview> preview_;

	DirectXCommon* dxCommon_ = nullptr;
	SrvManager* srvManager_ = nullptr;
	PostProcessManager* postProcessManager_ = nullptr;

	bool isVisible_ = false;
	bool showDebug_ = true;  // デバッグ表示ON/OFF
	bool showParticleMarkers_ = false; // パーティクルクロスマーカー表示ON/OFF
	bool showAddEmitterDialog_ = false;
	bool showAddModuleDialog_ = false;
	bool showSaveAsDialog_ = false;
	int selectedEmitterIndex_ = -1;
	// モジュールはエミッター内で優先度ソートされindexが変わるため、ポインタで選択を保持する
	class IModule* selectedModule_ = nullptr;
	InspectorTarget inspectorTarget_ = InspectorTarget::Effect;

	// 未保存の変更管理
	bool isDirty_ = false;
	std::function<void()> pendingDiscardAction_;
	bool openDiscardConfirm_ = false;

	// レイアウト
	float outlinerHeight_ = 260.0f;          // 縦並び時のアウトライナー高さ
	int renameEmitterIndex_ = -1;            // リネーム中のエミッター
	bool openRenamePopup_ = false;
	int addEmitterTemplate_ = 0;             // エミッター追加時のテンプレート
	// カーブの点を掴んでいる欄（ImGui の ID、0 はなし）と点の番号、掴んだときの縦の範囲
	unsigned int curveDragCanvas_ = 0;
	int curveDragKey_ = -1;
	float curveRangeMin_ = 0.0f;
	float curveRangeMax_ = 1.0f;
	int addEmitterRenderer_ = 0;             // テンプレートの描き方。0=2D(Sprite), 1=3D(Mesh の板)
	char renameBuffer_[256] = {};
	char saveAsBuffer_[256] = {};
	char loadFilterBuffer_[128] = {};
	char addModuleFilterBuffer_[128] = {};
	char newParameterNameBuffer_[96] = "User.Value";
	int addModulePhaseFilter_ = 0;           // 0=All, 1=Spawn, 2=Update
	std::string addModuleSelection_;         // 選択中のモジュールID

	// シーンに試し置きした分。本体はグローバルの ParticleManager が持つ
	CameraManager* cameraManager_ = nullptr; // 所有は Framework。エディタより長く生きる
	std::vector<SceneEffect> sceneEffects_;
	uint32_t sceneEffectSerial_ = 0;

	// プレビュー制御
	bool previewLooping_ = false;           // ループ再生フラグ
	float previewRepeatInterval_ = 2.0f;    // ループ間隔（秒）
	float previewElapsed_ = 0.0f;           // ループ用経過時間

	// トレイルプレビュー用ダミーターゲット設定
	bool enablePreviewTarget_ = false;       // ダミーターゲット有効フラグ
	float previewTargetSpeed_ = 3.0f;        // ダミー移動速度
	float previewTargetRadius_ = 4.0f;       // ダミー円運動半径
	float previewTargetTime_ = 0.0f;         // ダミー移動経過時間
	uint32_t previewSourceId_ = 0;           // プレビュー用ソースID
	Vector3 previewTargetPos_ = {};          // ダミーの現在位置
	Vector3 previewRestPosition_ = {};       // 動かし始めたときのエフェクト位置（軌道の中心）

	std::string effectPath_;
	std::string operationStatus_;
	bool operationSucceeded_ = true;
	char effectNameBuffer_[256] = {};
	char emitterNameBuffer_[256] = {};

	// 天球（Skydome）のカラー調整 (RGB)
	Vector4 skydomeColor_ = { 1.0f, 1.0f, 1.0f, 1.0f };
};
} // namespace KCE
