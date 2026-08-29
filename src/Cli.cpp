// fluidtetris: コマンドライン引数（宣言は Cli.hpp）。
#include "Cli.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "GameState.hpp"

namespace ft
{
namespace
{
// 値を取る引数。次の argv があるときだけ拾う
bool takeValue(int argc, char** argv, int& i, const char* name, std::string& out)
{
	if (std::strcmp(argv[i], name) != 0 || i + 1 >= argc) { return false; }
	out = argv[++i];
	return true;
}
} // namespace

Options parseArgs(int argc, char** argv)
{
	Options o;
	for (int i = 1; i < argc; ++i)
	{
		if (takeValue(argc, argv, i, "--record", o.recordPath)) { continue; }
		if (takeValue(argc, argv, i, "--replay", o.replayPath)) { continue; }
		if (takeValue(argc, argv, i, "--capture", o.capturePath)) { continue; }
		if (takeValue(argc, argv, i, "--audio-trace", o.audioTracePath)) { continue; }
		if (!std::strcmp(argv[i], "--shot-at") && i + 1 < argc && o.shotAtCount < 8)
		{
			o.shotAtFrames[o.shotAtCount++] = std::atoi(argv[++i]);
			continue;
		}
		if (!std::strcmp(argv[i], "--skip-emit")) { o.skipEmit = true; }
		if (!std::strcmp(argv[i], "--skip-bukkit")) { o.skipBukkit = true; }
		if (!std::strcmp(argv[i], "--skip-g2p2g")) { o.skipG2p2g = true; }
		if (!std::strcmp(argv[i], "--tutorial")) { o.start.tutorial = true; }
		if (!std::strcmp(argv[i], "--opt")) { o.start.opt = true; }
		if (!std::strcmp(argv[i], "--play")) { o.start.play = true; }
		if (!std::strcmp(argv[i], "--ask")) { o.start.ask = true; }
		if (!std::strcmp(argv[i], "--ctrl")) { o.start.ctrl = true; }
		if (!std::strcmp(argv[i], "--demo")) { o.demo = true; o.start.play = true; }
		if (!std::strcmp(argv[i], "--proto")) { o.proto = true; }
		if (!std::strcmp(argv[i], "--proto-fill") && i + 1 < argc)
		{
			o.protoFill = static_cast<float>(std::atof(argv[++i]));
			continue;
		}
		if (!std::strcmp(argv[i], "--proto-soft") && i + 1 < argc)
		{
			o.protoSoft = static_cast<float>(std::atof(argv[++i]));
			continue;
		}
		if (!std::strcmp(argv[i], "--selftest")) { o.selfTest = true; }
		if (!std::strcmp(argv[i], "--minimized")) { o.minimized = true; }
	}
	return o;
}

bool runSelfTest()
{
	// 連鎖の状態が reset で残るバグを何度か出しているので、そこを不変条件にする
	GameState gs;
	gs.chainCount = 7; gs.chainPop = 30; gs.chainShow = 7;
	resetGame(gs);
	const bool pass = gs.chainCount == 0 && gs.chainPop == 0 && gs.chainShow == 0;
	std::printf("selftest chain-reset: chain=%d pop=%d show=%d -> %s\n",
	            gs.chainCount, gs.chainPop, gs.chainShow, pass ? "PASS" : "FAIL");
	return pass;
}
} // namespace ft
