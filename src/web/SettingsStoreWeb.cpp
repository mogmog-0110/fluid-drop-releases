// fluidtetris: 設定を localStorage へ置く（宣言は SettingsStore.hpp）。
//
// IDBFS は非同期の同期処理が要り、ページを閉じる直前に落とすと消える。
// 値は数十バイトなので localStorage で足りる。key はパス形式のまま使うが、
// ブラウザではただの文字列。
#include "SettingsStore.hpp"

#include <emscripten.h>

namespace
{
EM_JS(char*, storeGet, (const char* key), {
	try {
		var v = localStorage.getItem(UTF8ToString(key));
		if (v === null) { return 0; }
		var n = lengthBytesUTF8(v) + 1;
		var p = _malloc(n);
		stringToUTF8(v, p, n);
		return p;
	} catch (e) { return 0; } // プライベートウィンドウでは投げる
});

EM_JS(int, storeSet, (const char* key, const char* value), {
	try {
		localStorage.setItem(UTF8ToString(key), UTF8ToString(value));
		return 1;
	} catch (e) { return 0; }
});
} // namespace

namespace ft
{
std::string readStore(const std::string& key)
{
	char* p = storeGet(key.c_str());
	if (p == nullptr) { return {}; }
	std::string s(p);
	std::free(p);
	return s;
}

bool writeStore(const std::string& key, const std::string& text)
{
	return storeSet(key.c_str(), text.c_str()) != 0;
}
} // namespace ft
