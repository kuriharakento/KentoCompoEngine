#pragma once

namespace KCE::EditorWidgets
{
/**
 * @brief 折りたためる区画を始める。帯は塗らず、中身を一段下げて区切る。CollapsingHeader の代わりに使う。
 * @param label 見出し。同じ窓の中で重ならないこと
 * @return 開いていれば真。真のときは必ず EndSection を呼ぶ
 */
bool BeginSection(const char* label, bool defaultOpen = true);
/** @brief BeginSection が真を返したときだけ呼ぶ。 */
void EndSection();

/**
 * @brief ラベルと値の2列で1行を作る。左に項目名を出し、次の入力欄を右の列いっぱいにする。
 * @details ImGui::DragFloat(Property("露出"), ...) のように、入力欄のラベルの位置で呼ぶ。表で囲まなくてよい。
 *          "名前##識別子" の形なら、出すのは名前だけで、識別子まで含めて ID にする
 * @return 画面に出ない入力欄の ID。次に呼ぶまで有効
 */
const char* Property(const char* label);
} // namespace KCE::EditorWidgets
