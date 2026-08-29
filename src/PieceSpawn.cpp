// fluidtetris: piece supply helpers (declarations in PieceSpawn.hpp).
#include "PieceSpawn.hpp"

#include <utility>

#include "SimTypes.hpp"

namespace ft
{
// 7-bag 乱数: 7 種を 1 袋として撹拌し、順に供給（本家準拠の供給バランス。
// I が極端に来ない/来すぎることがなく、開幕テンプレや T スピン構築が成立する）
int drawFromBag(GameState& gs)
{
	if (gs.bagIdx >= 7)
	{
		for (int i = 0; i < 7; ++i) { gs.bag[i] = i; }
		for (int i = 6; i > 0; --i)
		{
			const int j = static_cast<int>(nextRand(gs) % (i + 1));
			std::swap(gs.bag[i], gs.bag[j]);
		}
		gs.bagIdx = 0;
	}
	return gs.bag[gs.bagIdx++];
}

// 次ピース（先読み 1 個。スポーン時に消費 → 新規ロール）
void rollNext(GameState& gs)
{
	gs.nextType = drawFromBag(gs);
	gs.nextMat = 1; // 物性は世界やる気が一律に決める（ピース個別の材質は無い）
}

void spawnPiece(GameState& gs)
{
	gs.pieceType = gs.nextType;
	gs.pieceMat = gs.nextMat;
	rollNext(gs);
	gs.pieceRot = 0;
	gs.pieceCol = 3; // SRS 標準スポーン（ボックス左端 = 列 3）
	gs.pieceY = kSpawnTopY;
	gs.holdUsed = false;
	gs.lockDelay = 0;
	gs.lockResets = 0;
	gs.grounded = false;
	gs.lastRotate = false;
	++gs.spawnSeq;
}
} // namespace ft
