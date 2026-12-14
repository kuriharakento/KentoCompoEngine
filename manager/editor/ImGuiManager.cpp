#include "ImGuiManager.h"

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

	// スタイルのカスタマイズ
	ImGuiStyle& style = ImGui::GetStyle();
	
	style.WindowPadding = ImVec2(8.0f, 8.0f);
	style.FramePadding = ImVec2(8.0f, 4.0f);
	style.ItemSpacing = ImVec2(8.0f, 8.0f);
	style.ItemInnerSpacing = ImVec2(6.0f, 6.0f);
	style.IndentSpacing = 20.0f;
	style.ScrollbarSize = 12.0f;
	style.GrabMinSize = 10.0f;

	style.WindowBorderSize = 1.0f;
	style.ChildBorderSize = 1.0f;
	style.PopupBorderSize = 1.0f;
	style.FrameBorderSize = 0.0f;
	style.TabBorderSize = 0.0f;

	style.WindowRounding = 6.0f;
	style.ChildRounding = 4.0f;
	style.FrameRounding = 4.0f;
	style.PopupRounding = 4.0f;
	style.ScrollbarRounding = 9.0f;
	style.GrabRounding = 3.0f;
	style.TabRounding = 4.0f;

	ImVec4* colors = style.Colors;
	colors[ImGuiCol_Text]                   = ImVec4(0.90f, 0.90f, 0.90f, 1.00f);
	colors[ImGuiCol_TextDisabled]           = ImVec4(0.50f, 0.50f, 0.50f, 1.00f);
	colors[ImGuiCol_WindowBg]               = ImVec4(0.13f, 0.13f, 0.13f, 1.00f);
	colors[ImGuiCol_ChildBg]                = ImVec4(0.15f, 0.15f, 0.15f, 1.00f);
	colors[ImGuiCol_PopupBg]                = ImVec4(0.18f, 0.18f, 0.18f, 1.00f);
	colors[ImGuiCol_Border]                 = ImVec4(0.25f, 0.25f, 0.25f, 1.00f);
	colors[ImGuiCol_BorderShadow]           = ImVec4(0.00f, 0.00f, 0.00f, 0.00f);
	colors[ImGuiCol_FrameBg]                = ImVec4(0.20f, 0.20f, 0.20f, 1.00f);
	colors[ImGuiCol_FrameBgHovered]         = ImVec4(0.25f, 0.25f, 0.25f, 1.00f);
	colors[ImGuiCol_FrameBgActive]          = ImVec4(0.30f, 0.30f, 0.30f, 1.00f);
	colors[ImGuiCol_TitleBg]                = ImVec4(0.09f, 0.09f, 0.09f, 1.00f);
	colors[ImGuiCol_TitleBgActive]          = ImVec4(0.13f, 0.13f, 0.13f, 1.00f);
	colors[ImGuiCol_TitleBgCollapsed]      = ImVec4(0.09f, 0.09f, 0.09f, 1.00f);
	colors[ImGuiCol_MenuBarBg]              = ImVec4(0.13f, 0.13f, 0.13f, 1.00f);
	colors[ImGuiCol_ScrollbarBg]            = ImVec4(0.02f, 0.02f, 0.02f, 0.53f);
	colors[ImGuiCol_ScrollbarGrab]          = ImVec4(0.31f, 0.31f, 0.31f, 1.00f);
	colors[ImGuiCol_ScrollbarGrabHovered]   = ImVec4(0.41f, 0.41f, 0.41f, 1.00f);
	colors[ImGuiCol_ScrollbarGrabActive]    = ImVec4(0.51f, 0.51f, 0.51f, 1.00f);
	colors[ImGuiCol_CheckMark]              = ImVec4(0.13f, 0.55f, 0.85f, 1.00f);
	colors[ImGuiCol_SliderGrab]             = ImVec4(0.13f, 0.55f, 0.85f, 1.00f);
	colors[ImGuiCol_SliderGrabActive]       = ImVec4(0.20f, 0.65f, 0.95f, 1.00f);
	colors[ImGuiCol_Button]                 = ImVec4(0.25f, 0.25f, 0.25f, 1.00f);
	colors[ImGuiCol_ButtonHovered]          = ImVec4(0.35f, 0.35f, 0.35f, 1.00f);
	colors[ImGuiCol_ButtonActive]           = ImVec4(0.13f, 0.55f, 0.85f, 1.00f);
	colors[ImGuiCol_Header]                 = ImVec4(0.22f, 0.22f, 0.22f, 1.00f);
	colors[ImGuiCol_HeaderHovered]          = ImVec4(0.28f, 0.28f, 0.28f, 1.00f);
	colors[ImGuiCol_HeaderActive]           = ImVec4(0.35f, 0.35f, 0.35f, 1.00f);
	colors[ImGuiCol_Separator]              = ImVec4(0.25f, 0.25f, 0.25f, 1.00f);
	colors[ImGuiCol_SeparatorHovered]       = ImVec4(0.35f, 0.35f, 0.35f, 1.00f);
	colors[ImGuiCol_SeparatorActive]        = ImVec4(0.13f, 0.55f, 0.85f, 1.00f);
	colors[ImGuiCol_ResizeGrip]             = ImVec4(0.26f, 0.59f, 0.98f, 0.20f);
	colors[ImGuiCol_ResizeGripHovered]      = ImVec4(0.26f, 0.59f, 0.98f, 0.67f);
	colors[ImGuiCol_ResizeGripActive]       = ImVec4(0.26f, 0.59f, 0.98f, 0.95f);
	colors[ImGuiCol_Tab]                    = ImVec4(0.14f, 0.14f, 0.14f, 1.00f);
	colors[ImGuiCol_TabHovered]             = ImVec4(0.25f, 0.35f, 0.45f, 1.00f);
	colors[ImGuiCol_TabActive]              = ImVec4(0.13f, 0.40f, 0.65f, 1.00f);
	colors[ImGuiCol_TabUnfocused]           = ImVec4(0.12f, 0.12f, 0.12f, 1.00f);
	colors[ImGuiCol_TabUnfocusedActive]     = ImVec4(0.16f, 0.20f, 0.24f, 1.00f);
	colors[ImGuiCol_DockingPreview]         = ImVec4(0.13f, 0.55f, 0.85f, 0.70f);
	colors[ImGuiCol_DockingEmptyBg]         = ImVec4(0.20f, 0.20f, 0.20f, 1.00f);
	colors[ImGuiCol_PlotLines]              = ImVec4(0.61f, 0.61f, 0.61f, 1.00f);
	colors[ImGuiCol_PlotLinesHovered]       = ImVec4(1.00f, 0.43f, 0.35f, 1.00f);
	colors[ImGuiCol_PlotHistogram]          = ImVec4(0.90f, 0.70f, 0.00f, 1.00f);
	colors[ImGuiCol_PlotHistogramHovered]   = ImVec4(1.00f, 0.60f, 0.00f, 1.00f);
	colors[ImGuiCol_TextSelectedBg]         = ImVec4(0.26f, 0.59f, 0.98f, 0.35f);
	colors[ImGuiCol_DragDropTarget]         = ImVec4(0.11f, 0.64f, 0.92f, 0.90f);
	colors[ImGuiCol_NavHighlight]           = ImVec4(0.26f, 0.59f, 0.98f, 1.00f);
	colors[ImGuiCol_NavWindowingHighlight]  = ImVec4(1.00f, 1.00f, 1.00f, 0.70f);
	colors[ImGuiCol_NavWindowingDimBg]      = ImVec4(0.80f, 0.80f, 0.80f, 0.20f);
	colors[ImGuiCol_ModalWindowDimBg]       = ImVec4(0.80f, 0.80f, 0.80f, 0.35f);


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
