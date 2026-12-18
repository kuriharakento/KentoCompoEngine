#pragma once

// Font Awesome 6 Free (Solid) のアイコン。UTF-8 のバイト列で書いてあるので、文字列に ICON_FA_xxx " 文字" のようにつなげられる
// フォントは application/Resources/fonts/fa-solid-900.ttf（SIL OFL 1.1 / ライセンスは同じ場所の FontAwesome-LICENSE.txt）
// 窓の名前には付けない（名前は ImGui の ID で、保存したレイアウトとも結びついているため）

// ImGuiManager が読み込む範囲。Font Awesome 6 のアイコンはこの中に入っている
#define ICON_FA_RANGE_MIN 0xf000
#define ICON_FA_RANGE_MAX 0xf8ff

#define ICON_FA_TRASH "\xef\x87\xb8" // U+F1F8
#define ICON_FA_FLOPPY_DISK "\xef\x83\x87" // U+F0C7
#define ICON_FA_FOLDER_OPEN "\xef\x81\xbc" // U+F07C
#define ICON_FA_ARROW_DOWN "\xef\x81\xa3" // U+F063
#define ICON_FA_COPY "\xef\x83\x85" // U+F0C5
#define ICON_FA_PLUS "\xef\x81\xa7" // U+F067
#define ICON_FA_ROTATE "\xef\x80\xa1" // U+F021
#define ICON_FA_BACKWARD_STEP "\xef\x81\x88" // U+F048
#define ICON_FA_FORWARD_STEP "\xef\x81\x91" // U+F051
#define ICON_FA_PLAY "\xef\x81\x8b" // U+F04B
#define ICON_FA_PAUSE "\xef\x81\x8c" // U+F04C
#define ICON_FA_STOP "\xef\x81\x8d" // U+F04D
#define ICON_FA_ROTATE_LEFT "\xef\x8b\xaa" // U+F2EA
#define ICON_FA_ROTATE_RIGHT "\xef\x8b\xb9" // U+F2F9
