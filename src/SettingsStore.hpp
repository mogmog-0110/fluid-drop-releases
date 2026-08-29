#pragma once
// 設定の保存先。

// Settings は「テキストを組み立てて解釈する」だけを担い、どこへ置くかは知らない。
// デスクトップは exe の隣のファイル、ブラウザは localStorage。key はどちらでも
// 同じ文字列（デスクトップではそれがファイル名になる）。

#include <string>

namespace ft
{
/// 無ければ空文字を返す。
std::string readStore(const std::string& key);

/// 失敗したら false。呼び出し側は警告を出すだけで続行する。
bool writeStore(const std::string& key, const std::string& text);
} // namespace ft
