// fluidtetris: 設定をファイルへ置く（宣言は SettingsStore.hpp）。
// key はそのままパスとして使う。ブラウザ版は src/web/SettingsStoreWeb.cpp。
#include "SettingsStore.hpp"

#include <cstdio>

namespace ft
{
std::string readStore(const std::string& key)
{
	std::FILE* f = std::fopen(key.c_str(), "rb");
	if (f == nullptr) { return {}; }
	char buf[256] = {};
	const std::size_t n = std::fread(buf, 1, sizeof(buf) - 1, f);
	std::fclose(f);
	return std::string(buf, n);
}

bool writeStore(const std::string& key, const std::string& text)
{
	std::FILE* f = std::fopen(key.c_str(), "wb");
	if (f == nullptr) { return false; }
	const bool ok = std::fwrite(text.data(), 1, text.size(), f) == text.size();
	std::fclose(f);
	return ok;
}
} // namespace ft
