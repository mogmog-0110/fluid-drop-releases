// FLUID DROP — 材質が変わる落ちものパズル
//
// 落下中のテトロミノは剛体。着地した瞬間に粒子へ変わり、以降は PB-MPM の
// 物理に従う。世界の物性は時間で固体からゼリー、液体へと移り変わり、
// 消去のルールもそれに合わせて切り替わる。
//
// 物理は electronicarts/pbmpm（BSD-3-Clause）の移植。カーネルは DirectX 12 と
// WebGPU の両方にあり、どちらも同じ数式を実装している。
//
// このファイルは入口だけを持つ。実際の駆動は src/DesktopHost、
// ブラウザ版は src/web/WebMain にある。

#include "Cli.hpp"
#include "DesktopHost.hpp"

int main(int argc, char** argv)
{
	const ft::Options opt = ft::parseArgs(argc, argv);
	if (opt.selfTest) { return ft::runSelfTest() ? 0 : 1; }

	ft::DesktopHost host(opt);
	if (!host.init(argv[0])) { return 1; }
	return host.run();
}
