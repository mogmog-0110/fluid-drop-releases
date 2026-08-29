// fluidtetris: ベストスコアとオプションの読み書き（宣言は Settings.hpp）。
//
// 保存先は知らない。テキストを組み立てて解釈するだけで、置き場所は
// SettingsStore が持つ（デスクトップはファイル、ブラウザは localStorage）。
#include "Settings.hpp"

#include <algorithm>
#include <cstdio>

#include "SettingsStore.hpp"

namespace ft
{
long long loadBestScore(const std::string& path)
{
	const std::string text = readStore(path);
	long long bestScore = 0;
	if (std::sscanf(text.c_str(), "%lld", &bestScore) != 1) { return 0; }
	return bestScore;
}

void saveBestScore(const std::string& path, long long score)
{
	char buf[64];
	std::snprintf(buf, sizeof(buf), "%lld\n", score);
	if (!writeStore(path, buf))
	{
		std::fprintf(stderr, "fluidtetris: ベストスコアの保存に失敗しました: %s\n",
		             path.c_str());
	}
}

void loadOptions(const std::string& path, float& bgm, float& se, bool& shake, int& difficulty)
{
	const std::string text = readStore(path);
	int sh = 1, df = 2;
	float b = bgm, s = se;
	const int got = std::sscanf(text.c_str(), "%f %f %d %d", &b, &s, &sh, &df);
	if (got < 3) { return; } // 読めなかった項目は既定値のまま
	bgm = std::clamp(b, 0.0f, 1.0f);
	se = std::clamp(s, 0.0f, 1.0f);
	shake = sh != 0;
	if (got >= 4) { difficulty = std::clamp(df, 1, 3); }
}

void saveOptions(const std::string& path, float bgm, float se, bool shake, int difficulty)
{
	char buf[96];
	std::snprintf(buf, sizeof(buf), "%.3f %.3f %d %d\n", bgm, se, shake ? 1 : 0, difficulty);
	if (!writeStore(path, buf))
	{
		std::fprintf(stderr, "fluidtetris: オプションの保存に失敗しました: %s\n",
		             path.c_str());
	}
}
} // namespace ft
