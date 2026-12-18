#include "ImGuiManager.h"
#include "EditorIcons.h"

#include "externals/imgui/imgui.h"
#include "externals/imgui/imgui_internal.h"
#include "externals/imgui/imgui_impl_win32.h"
#include "externals/imgui/imgui_impl_dx12.h"
#ifdef USE_IMGUI
#include "externals/ImGuizmo/ImGuizmo.h"
#endif

//system
#include "base/PathManager.h"
#include "base/WinApp.h"
#include "manager/system/SrvManager.h"
#include <fstream>
#include <filesystem>
#include <cmath>
#include <Windows.h>

namespace KCE
{
#ifdef USE_IMGUI
namespace
{
// FiraMono は欧文だけなので、日本語はここに並べた Windows のフォントを上から探して重ねる
constexpr const wchar_t* kJapaneseFontFiles[] = { L"YuGothM.ttc", L"meiryo.ttc", L"BIZ-UDGothicR.ttc", L"msgothic.ttc" };

// ImGui の日本語の範囲に入っていないが、UI の文字列で使っている文字
constexpr const char* kExtraGlyphs = "閾";

/**
 * @brief Windows の日本語フォントを、今のフォントに重ねて足す。
 * @param io ImGui の IO
 * @param fontSize 重ねる先と同じ大きさ
 * @return 重ねられたら true。フォントが見つからなければ false（欧文だけで続ける）
 */
bool MergeJapaneseSystemFont(ImGuiIO& io, float fontSize)
{
	wchar_t windowsDirectory[MAX_PATH] = {};
	const UINT length = GetWindowsDirectoryW(windowsDirectory, MAX_PATH);
	if (length == 0 || length >= MAX_PATH)
	{
		return false;
	}

	for (const wchar_t* fileName : kJapaneseFontFiles)
	{
		const std::filesystem::path fontPath = std::filesystem::path(windowsDirectory) / L"Fonts" / fileName;
		if (!std::filesystem::exists(fontPath))
		{
			continue;
		}

		// 範囲はフォントアトラスを作るときまで読まれるので、関数を抜けても残るよう static で持つ
		static ImVector<ImWchar> ranges;
		if (ranges.empty())
		{
			ImFontGlyphRangesBuilder builder;
			builder.AddRanges(io.Fonts->GetGlyphRangesJapanese());
			builder.AddText(kExtraGlyphs);
			builder.BuildRanges(&ranges);
		}

		// 重ねる先のフォントが無いと MergeMode が効かないので、そのときは既定のフォントを先に入れる
		if (io.Fonts->Fonts.empty())
		{
			io.Fonts->AddFontDefault();
		}

		ImFontConfig config;
		config.MergeMode = true;
		return io.Fonts->AddFontFromFileTTF(fontPath.string().c_str(), fontSize, &config, ranges.Data) != nullptr;
	}
	return false;
}

/**
 * @brief アイコンフォント（Font Awesome）を、今のフォントに重ねて足す。
 * @param io ImGui の IO
 * @param fontSize 重ねる先と同じ大きさ
 * @param iconFontFile アプリの Resources からのパス
 * @return 重ねられたら true。ファイルが無ければ false（アイコンは □ になるだけで動く）
 */
bool MergeIconFont(ImGuiIO& io, float fontSize, const std::string& iconFontFile)
{
	const std::filesystem::path fontPath = PathManager::ResolveApplicationResource(iconFontFile);
	if (!std::filesystem::exists(fontPath))
	{
		return false;
	}

	// 範囲はフォントアトラスを作るときまで読まれるので static で持つ（0 終わり）
	static const ImWchar ranges[] = { ICON_FA_RANGE_MIN, ICON_FA_RANGE_MAX, 0 };

	ImFontConfig config;
	config.MergeMode = true;
	// アイコンごとに幅がばらつくので、文字の幅をそろえて文字列との並びを安定させる
	config.GlyphMinAdvanceX = fontSize;
	return io.Fonts->AddFontFromFileTTF(fontPath.string().c_str(), fontSize, &config, ranges) != nullptr;
}

// 強調色。選んでいる所と、オンになっている所にだけ使う
constexpr ImVec4 kAccent(0.24f, 0.52f, 0.88f, 1.00f);

// 背景や枠の暗い灰色を持ち上げる量。全体が暗い・明るいと感じたら、ここだけ変える
constexpr float kGrayLift = 0.12f;

/** @brief 明るさだけ違う灰色。暗い側には kGrayLift を足し、文字などの明るい側はそのまま使う。 */
constexpr ImVec4 Gray(float value, float alpha = 1.0f)
{
	const float lifted = value < 0.5f ? value + kGrayLift : value;
	return ImVec4(lifted, lifted, lifted, alpha);
}

/** @brief 強調色を透かした色。 */
constexpr ImVec4 Accent(float alpha)
{
	return ImVec4(kAccent.x, kAccent.y, kAccent.z, alpha);
}

/**
 * @brief 画面で見える色（sRGB）を、ImGui に渡すリニアの値へ直す。
 * @details 描画先が _SRGB なので、書いた値は明るく変換されて表示される。直さないと濃い灰色が中間の灰色になる
 */
float ToLinear(float value)
{
	return value <= 0.04045f ? value / 12.92f : std::pow((value + 0.055f) / 1.055f, 2.4f);
}

/** @brief エディタの配色と余白。色は画面で見える値で書く。 */
void ApplyEditorTheme(ImGuiStyle& style)
{
	style.WindowPadding = ImVec2(10.0f, 10.0f);
	style.FramePadding = ImVec2(8.0f, 4.0f);
	style.CellPadding = ImVec2(6.0f, 3.0f);
	style.ItemSpacing = ImVec2(8.0f, 7.0f);
	style.ItemInnerSpacing = ImVec2(6.0f, 6.0f);
	style.IndentSpacing = 18.0f;
	style.ScrollbarSize = 12.0f;
	style.GrabMinSize = 10.0f;

	style.WindowBorderSize = 1.0f;
	style.ChildBorderSize = 1.0f;
	style.PopupBorderSize = 1.0f;
	style.FrameBorderSize = 0.0f;
	style.TabBorderSize = 0.0f;

	style.WindowRounding = 4.0f;
	style.ChildRounding = 3.0f;
	style.FrameRounding = 3.0f;
	style.PopupRounding = 3.0f;
	style.ScrollbarRounding = 3.0f;
	style.GrabRounding = 3.0f;
	style.TabRounding = 3.0f;

	ImVec4* colors = style.Colors;
	colors[ImGuiCol_Text]                   = Gray(0.86f);
	colors[ImGuiCol_TextDisabled]           = Gray(0.50f);
	colors[ImGuiCol_WindowBg]               = Gray(0.13f);
	colors[ImGuiCol_ChildBg]                = Gray(0.00f, 0.00f);
	colors[ImGuiCol_PopupBg]                = Gray(0.16f);
	colors[ImGuiCol_Border]                 = Gray(0.23f);
	colors[ImGuiCol_BorderShadow]           = Gray(0.00f, 0.00f);
	colors[ImGuiCol_FrameBg]                = Gray(0.19f);
	colors[ImGuiCol_FrameBgHovered]         = Gray(0.24f);
	colors[ImGuiCol_FrameBgActive]          = Gray(0.28f);
	colors[ImGuiCol_TitleBg]                = Gray(0.09f);
	colors[ImGuiCol_TitleBgActive]          = Gray(0.09f);
	colors[ImGuiCol_TitleBgCollapsed]       = Gray(0.09f);
	colors[ImGuiCol_MenuBarBg]              = Gray(0.09f);
	colors[ImGuiCol_ScrollbarBg]            = Gray(0.00f, 0.00f);
	colors[ImGuiCol_ScrollbarGrab]          = Gray(0.28f);
	colors[ImGuiCol_ScrollbarGrabHovered]   = Gray(0.35f);
	colors[ImGuiCol_ScrollbarGrabActive]    = Gray(0.42f);
	colors[ImGuiCol_CheckMark]              = kAccent;
	colors[ImGuiCol_SliderGrab]             = kAccent;
	colors[ImGuiCol_SliderGrabActive]       = ImVec4(0.36f, 0.64f, 0.96f, 1.00f);
	colors[ImGuiCol_Button]                 = Gray(0.23f);
	colors[ImGuiCol_ButtonHovered]          = Gray(0.29f);
	colors[ImGuiCol_ButtonActive]           = kAccent;
	colors[ImGuiCol_Header]                 = Accent(0.40f);
	colors[ImGuiCol_HeaderHovered]          = Gray(0.23f);
	colors[ImGuiCol_HeaderActive]           = Accent(0.55f);
	colors[ImGuiCol_Separator]              = Gray(0.23f);
	colors[ImGuiCol_SeparatorHovered]       = Accent(0.70f);
	colors[ImGuiCol_SeparatorActive]        = kAccent;
	colors[ImGuiCol_ResizeGrip]             = Accent(0.15f);
	colors[ImGuiCol_ResizeGripHovered]      = Accent(0.60f);
	colors[ImGuiCol_ResizeGripActive]       = kAccent;
	colors[ImGuiCol_Tab]                    = Gray(0.09f);
	colors[ImGuiCol_TabHovered]             = Gray(0.22f);
	colors[ImGuiCol_TabSelected]            = Gray(0.13f);
	colors[ImGuiCol_TabSelectedOverline]    = kAccent;
	colors[ImGuiCol_TabDimmed]              = Gray(0.09f);
	colors[ImGuiCol_TabDimmedSelected]      = Gray(0.13f);
	colors[ImGuiCol_TabDimmedSelectedOverline] = Gray(0.30f);
	colors[ImGuiCol_DockingPreview]         = Accent(0.60f);
	colors[ImGuiCol_DockingEmptyBg]         = Gray(0.09f);
	colors[ImGuiCol_TableHeaderBg]          = Gray(0.17f);
	colors[ImGuiCol_TableBorderStrong]      = Gray(0.23f);
	colors[ImGuiCol_TableBorderLight]       = Gray(0.19f);
	colors[ImGuiCol_PlotLines]              = Gray(0.62f);
	colors[ImGuiCol_PlotLinesHovered]       = ImVec4(1.00f, 0.43f, 0.35f, 1.00f);
	colors[ImGuiCol_PlotHistogram]          = ImVec4(0.90f, 0.70f, 0.00f, 1.00f);
	colors[ImGuiCol_PlotHistogramHovered]   = ImVec4(1.00f, 0.60f, 0.00f, 1.00f);
	colors[ImGuiCol_TextSelectedBg]         = Accent(0.35f);
	colors[ImGuiCol_DragDropTarget]         = Accent(0.90f);
	colors[ImGuiCol_NavHighlight]           = kAccent;
	colors[ImGuiCol_NavWindowingHighlight]  = Gray(1.00f, 0.70f);
	colors[ImGuiCol_NavWindowingDimBg]      = Gray(0.00f, 0.40f);
	colors[ImGuiCol_ModalWindowDimBg]       = Gray(0.00f, 0.55f);

	for (int i = 0; i < ImGuiCol_COUNT; ++i)
	{
		ImVec4& color = colors[i];
		color = ImVec4(ToLinear(color.x), ToLinear(color.y), ToLinear(color.z), color.w);
	}
}
} // namespace
#endif

void ImGuiManager::Initialize([[maybe_unused]] WinApp* winApp, [[maybe_unused]] DirectXCommon* dxCommon, [[maybe_unused]] SrvManager* srvManager)
{
#ifdef USE_IMGUI
	// 引数をメンバ変数に記録
	winApp_ = winApp;
	dxCommon_ = dxCommon;
	srvManager_ = srvManager;

	// ImGuiのコンテキストを生成
	ImGui::CreateContext();

	// ImGuiのスタイルを設定（ダークテーマ）
	ImGui::StyleColorsDark();

	ApplyEditorTheme(ImGui::GetStyle());

	// ドッキング機能を有効にする
	ImGuiIO& io = ImGui::GetIO();
	io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
	// 窓はタイトルバー（タブ）でだけ動かす。既定のままだと、余白や画像の上の左ドラッグで窓ごと動いてしまう
	io.ConfigWindowsMoveFromTitleBarOnly = true;
	// 窓をゲームのウィンドウの外へ出せるようにする（マルチビューポート）。
	// ImGui の座標はスクリーン座標になるので、クライアント座標が要る所はメインビューポートの位置を引くこと
	io.ConfigFlags |= ImGuiConfigFlags_ViewportsEnable;
	// 外に出した窓をゲームのウィンドウの子にしない。子のままだと、ゲームのウィンドウの最小化で一緒に隠れる
	io.ConfigViewportsNoDefaultParent = true;
	// 親が無いと後ろに隠れた窓を探しにくいので、外に出した窓ごとにタスクバーへアイコンを出す
	io.ConfigViewportsNoTaskBarIcon = false;
	// 外に出した窓にOSのタイトルバー・枠を付ける。最大化や画面端へのスナップ（Win+←/→）が使える
	io.ConfigViewportsNoDecoration = false;
	// 外に出した窓はOSのウィンドウになる。角の丸みと半透明の背景が残ると、四隅が抜けて見えるので消す
	ImGuiStyle& viewportStyle = ImGui::GetStyle();
	viewportStyle.WindowRounding = 0.0f;
	viewportStyle.Colors[ImGuiCol_WindowBg].w = 1.0f;

	// フォントを読み込んで設定する
	float fontSize = 15.0f;
	std::filesystem::path fontPath = PathManager::ResolveApplicationResource(FiraMonoFontPath_);
	if (std::filesystem::exists(fontPath))
	{
		ImFont* myFont = io.Fonts->AddFontFromFileTTF(fontPath.string().c_str(), fontSize, nullptr, io.Fonts->GetGlyphRangesJapanese());
		if (myFont)
		{
			io.FontDefault = myFont;
		}
	}

	// FiraMono には日本語の文字が入っていないので、Windows の日本語フォントを重ねる
	MergeJapaneseSystemFont(io, fontSize);

	// アイコンは日本語の後に重ねる（範囲が重ならないので順番は見た目に影響しない）
	MergeIconFont(io, fontSize, IconFontPath_);

	// SRVの確保とインデックスの取得
	uint32_t srvIndex = srvManager_->Allocate();

	// Win32用の初期化（ウィンドウハンドルを渡す）
	ImGui_ImplWin32_Init(winApp_->GetHwnd());

	// DX12用の初期化（デバイス、バックバッファ、SRVヒープを設定）
	ImGui_ImplDX12_Init(
		dxCommon_->GetDevice(),
		static_cast<int>(dxCommon_->GetBackBufferCount()),
		DXGI_FORMAT_R8G8B8A8_UNORM_SRGB,
		srvManager_->GetSrvHeap(),
		srvManager_->GetCPUDescriptorHandle(srvIndex),
		srvManager_->GetGPUDescriptorHandle(srvIndex)
	);
#endif
}

void ImGuiManager::Finalize()
{
#ifdef USE_IMGUI
	// ImGuiの終了処理（DX12、Win32、コンテキストの順に解放）
	ImGui_ImplDX12_Shutdown();
	ImGui_ImplWin32_Shutdown();
	ImGui::DestroyContext();
#endif
}

void ImGuiManager::Begin()
{
#ifdef USE_IMGUI
	// ImGuiの新規フレーム開始（DX12、Win32、ImGuiの順に呼び出す）
	ImGui_ImplDX12_NewFrame();
	ImGui_ImplWin32_NewFrame();
	ImGui::NewFrame();

	// 外に出した窓は、ImGui のタイトルバーで掴んで運んでいる間だけメインへ合体させる。
	// そうしないと、最大化や画面端へのスナップでメインの範囲に収まった瞬間に取り込まれてしまう
	const ImGuiContext& context = *ImGui::GetCurrentContext();
	for (int i = 1; i < context.Viewports.Size; ++i)
	{
		ImGuiWindow* window = context.Viewports[i]->Window;
		if (!window)
		{
			continue;
		}
		const bool moving = context.MovingWindow && context.MovingWindow->RootWindowDockTree == window;
		ImGuiViewportFlags& flags = window->WindowClass.ViewportFlagsOverrideSet;
		flags = moving ? (flags & ~ImGuiViewportFlags_NoAutoMerge) : (flags | ImGuiViewportFlags_NoAutoMerge);
	}

	// ギズモのフレーム開始。ImGui::NewFrame() の後に毎フレーム呼ぶ必要がある。
	ImGuizmo::BeginFrame();
#endif
}

void ImGuiManager::End()
{
#ifdef USE_IMGUI
	// 描画前準備（描画データを確定させる）
	ImGui::Render();

	// 外に出した窓の更新は、描くかどうかに関わらず毎フレーム呼ぶ（呼ばないと次の NewFrame で ImGui が止まる）。
	// ゲーム画面だけを出しているときは Draw を呼ばないので、ここに置く。窓が無くなれば外のウィンドウも閉じる
	if (ImGui::GetIO().ConfigFlags & ImGuiConfigFlags_ViewportsEnable)
	{
		ImGui::UpdatePlatformWindows();
	}
#endif
}

void ImGuiManager::Draw()
{
#ifdef USE_IMGUI
	ID3D12GraphicsCommandList* commandList = dxCommon_->GetCommandList();

	// ディスクリプタヒープの配列をセットするコマンド
	ID3D12DescriptorHeap* ppHeaps[] = { srvManager_->GetSrvHeap() };
	commandList->SetDescriptorHeaps(_countof(ppHeaps), ppHeaps);
	
	// 描画コマンドを発行
	ImGui_ImplDX12_RenderDrawData(ImGui::GetDrawData(), commandList);

	// ゲームのウィンドウの外に出した窓を更新して描く。それぞれが自分のスワップチェーンとコマンドキューを持つ
	if (ImGui::GetIO().ConfigFlags & ImGuiConfigFlags_ViewportsEnable)
	{
		// UpdatePlatformWindows は End() で済んでいる
		ImGui::RenderPlatformWindowsDefault(nullptr, static_cast<void*>(commandList));
	}
#endif
}
} // namespace KCE
