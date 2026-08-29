#pragma once
// fluidtetris: best-score + options persistence (see Settings.cpp).
// 純粋関数群: パス計算と replay 書き込みガードは呼び出し側(main)が担う。
#include <string>

namespace ft
{
// ベストスコアの読み込み。ファイルが無い/壊れている場合は 0 を返す。
long long loadBestScore(const std::string& path);

// ベストスコアの書き込み。書き込み失敗時は stderr に警告を出す。
void saveBestScore(const std::string& path, long long score);

// オプション(BGM/SE 音量・画面ゆれ・難易度)の読み込み。
// 読めなかった項目は引数の既定値を保持する。読めた値は範囲クランプして返す。
void loadOptions(const std::string& path, float& bgm, float& se, bool& shake, int& difficulty);

// オプションの書き込み。書き込み失敗時は stderr に警告を出す。
void saveOptions(const std::string& path, float bgm, float se, bool shake, int difficulty);
} // namespace ft
