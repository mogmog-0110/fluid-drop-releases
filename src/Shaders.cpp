// fluidtetris: embedded HLSL shader sources (compute kernels + render shaders).
// Pure data referenced only by PSO creation; moving here cannot change behavior.
#include "Shaders.hpp"

namespace ft
{
// ── HLSL 共通部（WGSL include 群の翻訳）──────────────────────────────
extern constexpr const std::string_view HLSL_COMMON = R"hlsl(
cbuffer SimConstants : register(b0)
{
    uint2 gridSize; float deltaTime; float mouseActivation;
    float2 mousePosition; float2 mouseVelocity;
    float mouseFunction; float elasticityRatio; float gravityStrength; float liquidRelaxation;
    float elasticRelaxation; float liquidViscosity; uint fixedPointMultiplier; uint useGridVolumeForLiquid;
    uint particlesPerCellAxis; float frictionAngle; float plasticity; float mouseRadius;
    uint shapeCount; uint simFrame; uint bukkitCount; uint bukkitCountX;
    uint bukkitCountY; uint iteration; uint iterationCount; float borderFriction;
    float worldYaruki; // 世界共通のやる気 0-1（全粒子が共有）
    float meltSettle;  // 溶解開始直後の整定 1→0
}

#define ParticleDispatchSize 64
#define GridDispatchSize 8
#define BukkitSize 6
#define BukkitHaloSize 1
#define GuardianSize 3
#define MaterialLiquid 0.0
#define MaterialElastic 1.0
#define MaterialSand 2.0
#define MaterialVisco 3.0
#define ShapeTypeBox 0.0
#define ShapeTypeCircle 1.0
#define ShapeFunctionEmit 0.0
#define ShapeFunctionCollider 1.0
#define ShapeFunctionDrain 2.0
#define ShapeFunctionInitialEmit 3.0
#define MouseFunctionPush 0.0
#define MouseFunctionGrab 1.0

struct Particle
{
    float2 position; float2 displacement;
    float4 F; float4 D; // mat2x2 列優先: (m00, m01, m10, m11), m[col][row]
    float liquidDensity; float mass; float material; float volume;
    float lambda; float logJp; float enabled; float pad;
};

struct SimShape
{
    float2 position; float2 halfSize;
    float radius; float rotation; float functionality; float shapeType;
    float emitMaterial; float emissionRate; float emissionSpeed; float padding;
};

struct BukkitThreadData { uint rangeStart; uint rangeCount; uint bukkitX; uint bukkitY; };

uint gridVertexIndex(uint2 gv, uint2 gs) { return 4u * (gv.y * gs.x + gv.x); }
float decodeFixedPoint(int fp, uint mul) { return float(fp) / float(mul); }
int encodeFixedPoint(float f, uint mul) { return int(f * float(mul)); }
uint divUp(uint n, uint d) { return (n + d - 1u) / d; }

// ── mat2x2（WGSL 列優先の 1:1 翻訳。matrix.inc 対応）──
float2 m2Mul(float4 m, float2 v) { return float2(m.x * v.x + m.z * v.y, m.y * v.x + m.w * v.y); }
float4 m2MulM(float4 a, float4 b)
{
    float2 c0 = m2Mul(a, float2(b.x, b.y));
    float2 c1 = m2Mul(a, float2(b.z, b.w));
    return float4(c0.x, c0.y, c1.x, c1.y);
}
float4 m2T(float4 m) { return float4(m.x, m.z, m.y, m.w); }
float m2Det(float4 m) { return m.x * m.w - m.y * m.z; }
float m2Tr(float4 m) { return m.x + m.w; }
float4 m2Rot(float th) { float c = cos(th), s = sin(th); return float4(c, s, -s, c); }
float4 m2Inv(float4 m) { return (1.0 / m2Det(m)) * float4(m.w, -m.y, -m.z, m.x); }
float4 m2Outer(float2 x, float2 y) { return float4(x * y.x, x * y.y); }
float4 m2Diag(float2 d) { return float4(d.x, 0, 0, d.y); }
static const float4 kIdentity = float4(1, 0, 0, 1);

struct SvdResult { float4 U; float2 Sigma; float4 Vt; };
SvdResult svd2(float4 m) // Pedro Gimeno の 2x2 SVD（matrix.inc 原文どおり）
{
    float E = (m.x + m.w) * 0.5;
    float F = (m.x - m.w) * 0.5;
    float G = (m.y + m.z) * 0.5;
    float H = (m.y - m.z) * 0.5;
    float Q = sqrt(E * E + H * H);
    float R = sqrt(F * F + G * G);
    float sx = Q + R;
    float sy = Q - R;
    // HLSL の atan2(0,0) は未定義（実測 NaN → 弾性体が凍結）。WGSL は 0 を返すので
    // 同じ挙動になるようガード（無変形 F=I で踏む）。
    float a1 = (abs(F) + abs(G) > 1e-12) ? atan2(G, F) : 0.0;
    float a2 = (abs(E) + abs(H) > 1e-12) ? atan2(H, E) : 0.0;
    float theta = (a2 - a1) * 0.5;
    float phi = (a2 + a1) * 0.5;
    SvdResult r;
    r.U = m2Rot(phi);
    r.Sigma = float2(sx, sy);
    r.Vt = m2Rot(theta);
    return r;
}

// ── particle.inc ──
float2 projectInsideGuardian(float2 p, uint2 gs, float guardian)
{
    float2 cmin = float2(guardian, guardian);
    float2 cmax = float2(gs) - float2(guardian, guardian) - float2(1, 1);
    return clamp(p, cmin, cmax);
}
bool insideGuardian(uint2 id, uint2 gs, uint guardian)
{
    if (id.x <= guardian) { return false; }
    if (id.x >= gs.x - guardian - 1u) { return false; }
    if (id.y <= guardian) { return false; }
    if (id.y >= gs.y - guardian - 1u) { return false; }
    return true;
}
struct QuadraticWeightInfo { float2 w0; float2 w1; float2 w2; float2 cellIndex; };
float2 pow2v(float2 x) { return x * x; }
QuadraticWeightInfo quadraticWeightInit(float2 position)
{
    float2 rdp = floor(position);
    float2 offset = (position - rdp) - 0.5;
    QuadraticWeightInfo r;
    r.w0 = 0.5 * pow2v(0.5 - offset);
    r.w1 = 0.75 - pow2v(offset);
    r.w2 = 0.5 * pow2v(0.5 + offset);
    r.cellIndex = rdp - 1.0;
    return r;
}
float weightAxis(QuadraticWeightInfo wi, int i, int axis)
{
    float2 w = (i == 0) ? wi.w0 : (i == 1) ? wi.w1 : wi.w2;
    return (axis == 0) ? w.x : w.y;
}

// ── bukkit.inc ──
uint bukkitAddressToIndex(uint2 address, uint countX) { return address.y * countX + address.x; }
int2 positionToBukkitId(float2 position) { return int2(floor(position / float(BukkitSize))); }

// ── shapes.inc ──
struct CollideResult { bool collides; float penetration; float2 normal; float2 pointOnCollider; };
CollideResult collide(SimShape shape, float2 pos)
{
    CollideResult r = (CollideResult)0;
    if (shape.shapeType == ShapeTypeCircle)
    {
        float2 offset = shape.position - pos;
        float offsetLen = length(offset);
        float2 nrm = offset * ((offsetLen == 0.0) ? 0.0 : 1.0 / offsetLen);
        r.collides = (offsetLen <= shape.radius);
        r.penetration = -(offsetLen - shape.radius);
        r.normal = nrm;
        r.pointOnCollider = shape.position + nrm * shape.radius;
    }
    else if (shape.shapeType == ShapeTypeBox)
    {
        float2 offset = pos - shape.position;
        float4 R = m2Rot(shape.rotation / 180.0 * 3.14159);
        float2 rotOffset = m2Mul(R, offset);
        float sx = sign(rotOffset.x);
        float sy = sign(rotOffset.y);
        float2 penetration = -(abs(rotOffset) - shape.halfSize);
        float2 sel = (penetration.y < penetration.x) ? float2(0, sy) : float2(sx, 0);
        float2 nrm = m2Mul(m2T(R), sel);
        float minPen = min(penetration.x, penetration.y);
        float2 pointOnBox = shape.position + m2Mul(m2T(R), clamp(rotOffset, -shape.halfSize, shape.halfSize));
        r.collides = (minPen > 0);
        r.penetration = minPen;
        r.normal = -nrm;
        r.pointOnCollider = pointOnBox;
    }
    return r;
}

uint pcgHash(uint input)
{
    uint state = input * 747796405u + 2891336453u;
    uint word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
    return (word >> 22u) ^ word;
}
)hlsl";

// ── g2p2g（融合カーネル。g2p2g.wgsl の 1:1 翻訳）──────────────────────
extern constexpr const std::string_view CS_G2P2G = R"hlsl(
RWStructuredBuffer<Particle>         g_particles        : register(u0);
RWStructuredBuffer<int>              g_gridSrc          : register(u1);
RWStructuredBuffer<int>              g_gridDst          : register(u2);
RWStructuredBuffer<int>              g_gridToBeCleared  : register(u3);
RWStructuredBuffer<BukkitThreadData> g_bukkitThreadData : register(u4);
RWStructuredBuffer<uint>             g_bukkitParticleData : register(u5);
RWStructuredBuffer<SimShape>         g_shapes           : register(u6);
RWStructuredBuffer<int>              g_freeIndices      : register(u7);

#define TotalBukkitEdgeLength (BukkitSize + BukkitHaloSize * 2)
#define TileDataSize (TotalBukkitEdgeLength * TotalBukkitEdgeLength * 4)
groupshared int s_tileData[TileDataSize];
groupshared int s_tileDataDst[TileDataSize];

uint localGridIndex(uint2 index) { return (index.y * TotalBukkitEdgeLength + index.x) * 4u; }

[numthreads(ParticleDispatchSize, 1, 1)]
void CSMain(uint indexInGroup : SV_GroupIndex, uint3 groupId : SV_GroupID)
{
    BukkitThreadData threadData = g_bukkitThreadData[groupId.x];

    // 格子ロード（タイル + ハロ。ロード時に格子更新 = 正規化/collider/guardian）
    int2 localGridOrigin = int(BukkitSize) * int2(int(threadData.bukkitX), int(threadData.bukkitY))
                         - int2(int(BukkitHaloSize), int(BukkitHaloSize));
    int2 idInGroup = int2(int(indexInGroup) % TotalBukkitEdgeLength, int(indexInGroup) / TotalBukkitEdgeLength);
    int2 gridVertex = idInGroup + localGridOrigin;
    float2 gridPosition = float2(gridVertex);

    float dx = 0.0;
    float dy = 0.0;
    float w = 0.0;
    float v = 0.0;

    bool gridVertexIsValid = all(gridVertex >= int2(0, 0)) && all(gridVertex <= int2(gridSize));

    if (gridVertexIsValid)
    {
        uint gridVertexAddress = gridVertexIndex(uint2(gridVertex), gridSize);

        dx = decodeFixedPoint(g_gridSrc[gridVertexAddress + 0], fixedPointMultiplier);
        dy = decodeFixedPoint(g_gridSrc[gridVertexAddress + 1], fixedPointMultiplier);
        w  = decodeFixedPoint(g_gridSrc[gridVertexAddress + 2], fixedPointMultiplier);
        v  = decodeFixedPoint(g_gridSrc[gridVertexAddress + 3], fixedPointMultiplier);

        if (w < 1e-5) { dx = 0; dy = 0; }
        else          { dx = dx / w; dy = dy / w; }

        float2 gridDisplacement = float2(dx, dy);

        // collider 形状との衝突（格子レベル）
        for (uint shapeIndex = 0u; shapeIndex < shapeCount; shapeIndex++)
        {
            SimShape shape = g_shapes[shapeIndex];
            if (shape.functionality != ShapeFunctionCollider) { continue; }
            float2 displacedGridPosition = gridPosition + gridDisplacement;
            CollideResult c = collide(shape, displacedGridPosition);
            if (c.collides)
            {
                float gap = min(0, dot(c.normal, c.pointOnCollider - gridPosition));
                float penetration = dot(c.normal, gridDisplacement) - gap;
                float radialImpulse = max(penetration, 0);
                gridDisplacement -= radialImpulse * c.normal;
            }
        }

        // guardian（境界）: 変位後位置を内側へ射影し、貫入軸の変位をゼロ + 摩擦
        float2 displacedGridPosition = gridPosition + gridDisplacement;
        float2 projectedGridPosition = projectInsideGuardian(displacedGridPosition, gridSize, float(GuardianSize + 1));
        float2 projectedDifference = projectedGridPosition - displacedGridPosition;
        if (projectedDifference.x != 0)
        {
            gridDisplacement.x = 0;
            gridDisplacement.y = lerp(gridDisplacement.y, 0, borderFriction);
        }
        if (projectedDifference.y != 0)
        {
            gridDisplacement.y = 0;
            gridDisplacement.x = lerp(gridDisplacement.x, 0, borderFriction);
        }
        dx = gridDisplacement.x;
        dy = gridDisplacement.y;
    }

    uint tileDataIndex = localGridIndex(uint2(idInGroup));
    s_tileData[tileDataIndex]     = encodeFixedPoint(dx, fixedPointMultiplier);
    s_tileData[tileDataIndex + 1] = encodeFixedPoint(dy, fixedPointMultiplier);
    s_tileData[tileDataIndex + 2] = encodeFixedPoint(w, fixedPointMultiplier);
    s_tileData[tileDataIndex + 3] = encodeFixedPoint(v, fixedPointMultiplier);
    // HLSL の groupshared はゼロ初期化されない（WGSL は保証）→ 明示ゼロ
    s_tileDataDst[tileDataIndex]     = 0;
    s_tileDataDst[tileDataIndex + 1] = 0;
    s_tileDataDst[tileDataIndex + 2] = 0;
    s_tileDataDst[tileDataIndex + 3] = 0;

    GroupMemoryBarrierWithGroupSync();

    if (indexInGroup < threadData.rangeCount)
    {
        uint myParticleIndex = g_bukkitParticleData[threadData.rangeStart + indexInGroup];
        Particle particle = g_particles[myParticleIndex];

        float2 p = particle.position;
        QuadraticWeightInfo weightInfo = quadraticWeightInit(p);

        if (iteration != 0u)
        {
            // G2P
            float4 B = float4(0, 0, 0, 0);
            float2 d = float2(0, 0);
            float volume = 0.0;
            [unroll] for (int i = 0; i < 3; i++)
            {
                [unroll] for (int j = 0; j < 3; j++)
                {
                    float weight = weightAxis(weightInfo, i, 0) * weightAxis(weightInfo, j, 1);
                    int2 neighbourCellIndex = int2(weightInfo.cellIndex) + int2(i, j);
                    int2 neighbourCellIndexLocal = neighbourCellIndex - localGridOrigin;
                    uint gridVertexIdx = localGridIndex(uint2(neighbourCellIndexLocal));
                    float2 weightedDisplacement = weight * float2(
                        decodeFixedPoint(s_tileData[gridVertexIdx + 0], fixedPointMultiplier),
                        decodeFixedPoint(s_tileData[gridVertexIdx + 1], fixedPointMultiplier));
                    float2 offset = float2(neighbourCellIndex) - p + 0.5;
                    B += m2Outer(weightedDisplacement, offset);
                    d += weightedDisplacement;
                    if (useGridVolumeForLiquid != 0u)
                    {
                        volume += weight * decodeFixedPoint(s_tileData[gridVertexIdx + 3], fixedPointMultiplier);
                    }
                }
            }

            // 格子から測った実体積を液体体積へ混合（圧縮時のみ）
            if (useGridVolumeForLiquid != 0u)
            {
                volume = 1.0 / volume;
                if (volume < 1.0)
                {
                    particle.liquidDensity = lerp(particle.liquidDensity, volume, 0.1);
                }
            }

            particle.D = B * 4.0;
            particle.displacement = d;

            // 統合（最終反復のみ）
            if (iteration == iterationCount - 1u)
            {
                // 弾性体（やる気持ち）は液体側の拘束にも使うので J を常時追跡する
                if (particle.material == MaterialLiquid || particle.material == MaterialElastic)
                {
                    // det(F^n+1) ≈ (1+tr(D))·det(F^n)
                    particle.liquidDensity *= (m2Tr(particle.D) + 1.0);
                    particle.liquidDensity = max(particle.liquidDensity, 0.05);
                }
                if (particle.material != MaterialLiquid)
                {
                    particle.F = m2MulM(kIdentity + particle.D, particle.F);
                }
                // 形状記憶: ゼリー帯（やる気 35% 以上）は忘却ゼロ = 揺れても崩れない。
                // スライム帯（35〜15%）から二次カーブでどろっとたれ始める
                if (particle.material == MaterialElastic)
                {
                    float s = 1.0 - saturate((worldYaruki - 0.15) / 0.20);
                    particle.F = lerp(kIdentity, particle.F, 1.0 - 0.12 * s * s);
                }

                if (particle.material != MaterialLiquid)
                {
                    SvdResult svdResult = svd2(particle.F);
                    svdResult.Sigma = clamp(svdResult.Sigma, float2(0.1, 0.1), float2(10000.0, 10000.0));

                    if (particle.material == MaterialSand)
                    {
                        // Drucker-Prager（Klár et al. 2016）
                        float sinPhi = sin(frictionAngle / 180.0 * 3.14159);
                        float alpha = sqrt(2.0 / 3.0) * 2.0 * sinPhi / (3.0 - sinPhi);
                        float beta = 0.5;
                        float2 eDiag = log(max(abs(svdResult.Sigma), float2(1e-6, 1e-6)));
                        float4 eps = m2Diag(eDiag);
                        float trace = m2Tr(eps) + particle.logJp;
                        float4 eHat = eps - (trace / 2.0) * kIdentity;
                        float frobNrm = length(float2(eHat.x, eHat.w));
                        if (trace >= 0.0)
                        {
                            svdResult.Sigma = float2(1, 1);
                            particle.logJp = beta * trace;
                        }
                        else
                        {
                            particle.logJp = 0;
                            float deltaGammaI = frobNrm + (elasticityRatio + 1.0) * trace * alpha;
                            if (deltaGammaI > 0)
                            {
                                float2 h = eDiag - deltaGammaI / frobNrm * (eDiag - (trace * 0.5));
                                svdResult.Sigma = exp(h);
                            }
                        }
                    }
                    else if (particle.material == MaterialVisco)
                    {
                        float yieldSurface = exp(1.0 - plasticity);
                        float J = svdResult.Sigma.x * svdResult.Sigma.y;
                        svdResult.Sigma = clamp(svdResult.Sigma,
                            float2(1.0 / yieldSurface, 1.0 / yieldSurface),
                            float2(yieldSurface, yieldSurface));
                        float newJ = svdResult.Sigma.x * svdResult.Sigma.y;
                        svdResult.Sigma *= sqrt(J / newJ);
                    }

                    particle.F = m2MulM(m2MulM(svdResult.U, m2Diag(svdResult.Sigma)), svdResult.Vt);
                }

                // 移流
                particle.position += particle.displacement;

                // マウス
                if (mouseActivation > 0)
                {
                    float2 offset = particle.position - mousePosition;
                    float lenOffset = max(length(offset), 0.0001);
                    if (lenOffset < mouseRadius)
                    {
                        float2 normOffset = offset / lenOffset;
                        if (mouseFunction == MouseFunctionPush)
                        {
                            particle.displacement += normOffset * mouseActivation;
                        }
                        else if (mouseFunction == MouseFunctionGrab)
                        {
                            particle.displacement = mouseVelocity * deltaTime;
                        }
                        // 応援は世界ゲージ（CPU 側）を回復する方式に変更（mouseFunction 2 は無効果）
                    }
                }

                // 重力（次サブステップの初速として変位に仕込む）
                particle.displacement.y -= float(gridSize.y) * gravityStrength * deltaTime * deltaTime;

                // 低やる気の鎮静（強化版）: 反復 8 回化で圧力ノイズのエネルギー注入が
                // 増え、旧 3.5% 減衰ではふつふつ沸騰が再発した — 実測。
                // 溶解の深さに比例して最大 7%/フレームまで減衰する
                float calmDepth = 1.0 - saturate(worldYaruki / 0.55);
                particle.displacement *= (1.0 - 0.07 * calmDepth);
                // 硬いゼリー帯（≥40%）: 揺れを強く減衰して「硬さ」を出す。
                // 横は強く（揺れの主成分）、縦は弱めに — 縦まで強く殺すと
                // 支えを失った塊がスローモーションで落ちて不自然になる
                float hard = saturate((worldYaruki - 0.36) / 0.04);
                particle.displacement.x *= (1.0 - 0.45 * hard);
                particle.displacement.y *= (1.0 - 0.18 * hard);
                // 柔ゼリー帯（22-40%）: 中間の減衰。ここが素通しだと圧力ノイズで
                // 表面が弾けて粒が飛ぶ（ふつふつの再発帯）
                float softJ = saturate((worldYaruki - 0.20) / 0.10) * (1.0 - hard);
                particle.displacement *= (1.0 - 0.13 * softJ);
                // 溶け始めの整定: 凍結中に溜まった粒子の重なり・残留速度が
                // シミュ再開で一斉解放されると、置いたはずのブロックが
                // 上へ弾き出される。最初の数十フレームは強めに抑え込む
                particle.displacement *= (1.0 - 0.30 * meltSettle);

                int dummyOrig;
                InterlockedMax(g_freeIndices[0], 0, dummyOrig);

                for (uint shapeIndex = 0u; shapeIndex < shapeCount; shapeIndex++)
                {
                    SimShape shape = g_shapes[shapeIndex];
                    if (shape.functionality == ShapeFunctionCollider)
                    {
                        CollideResult c = collide(shape, particle.position);
                        if (c.collides)
                        {
                            particle.displacement -= c.penetration * c.normal;
                        }
                    }
                    if (shape.functionality == ShapeFunctionDrain)
                    {
                        if (collide(shape, particle.position).collides)
                        {
                            particle.enabled = 0;
                            int freeIndex;
                            InterlockedAdd(g_freeIndices[0], 1, freeIndex);
                            g_freeIndices[1 + uint(freeIndex)] = int(myParticleIndex);
                        }
                    }
                }

                particle.position = projectInsideGuardian(particle.position, gridSize, float(GuardianSize));
            }

            g_particles[myParticleIndex] = particle;
        }

)hlsl"
R"hlsl(
        // 拘束射影（毎反復）+ P2G
        {
            if (particle.material == MaterialLiquid)
            {
                // 粘性: 対称成分の除去
                float4 deviatoric = -1.0 * (particle.D + m2T(particle.D));
                particle.D += liquidViscosity * 0.5 * deviatoric;
                // 体積保存: (1+tr(αI + D))·det(F) = 1 になるよう緩和
                float alpha = 0.5 * (1.0 / particle.liquidDensity - m2Tr(particle.D) - 1.0);
                particle.D += liquidRelaxation * alpha * kIdentity;
            }
            else if (particle.material == MaterialElastic || particle.material == MaterialVisco)
            {
                // 弾性射影（やる気あり = 剛体側）
                float4 F = m2MulM(kIdentity + particle.D, particle.F);
                SvdResult svdResult = svd2(F);
                float df = m2Det(F);
                float cdf = clamp(abs(df), 0.1, 1000.0);
                float4 Q = (1.0 / (sign(df) * sqrt(cdf))) * F;
                float alpha = elasticityRatio;
                float4 tgt = alpha * m2MulM(svdResult.U, svdResult.Vt) + (1.0 - alpha) * Q;
                float4 diff = (m2MulM(tgt, m2Inv(particle.F)) - kIdentity) - particle.D;
                float4 dElastic = elasticRelaxation * diff;
                // 液体射影（やる気なし = 水側。粘性 + 体積保存）
                float4 deviatoric = -1.0 * (particle.D + m2T(particle.D));
                float4 dLiquid = liquidViscosity * 0.5 * deviatoric;
                float alphaL = 0.5 * (1.0 / particle.liquidDensity - m2Tr(particle.D) - 1.0);
                dLiquid += liquidRelaxation * alphaL * kIdentity;
                // ゲージと同期する相帯: ≥35% = 完全弾性（ゼリー帯。形は保つが揺れる）
                // → 35〜15% でスライム→液体へブレンド → ≤15% = 完全な水。
                // 注意: 「変形成分を殺す剛体射影」は F に変形が積もらず弾性復元力まで
                // 消えるため逆効果（実測）。鉄の硬さは凍結（時間停止）が担う
                float w = (particle.material == MaterialElastic)
                    ? saturate((worldYaruki - 0.15) / 0.20) : 0.5;
                particle.D += lerp(dLiquid, dElastic, w);
            }
            else if (particle.material == MaterialSand)
            {
                float4 F = m2MulM(kIdentity + particle.D, particle.F);
                SvdResult svdResult = svd2(F);
                if (particle.logJp == 0)
                {
                    svdResult.Sigma = clamp(svdResult.Sigma, float2(1, 1), float2(1000, 1000));
                }
                float df = m2Det(F);
                float cdf = clamp(abs(df), 0.1, 1.0);
                float4 Q = (1.0 / (sign(df) * sqrt(cdf))) * F;
                float alpha = elasticityRatio;
                float4 tgt = alpha * m2MulM(m2MulM(svdResult.U, m2Diag(svdResult.Sigma)), svdResult.Vt)
                           + (1.0 - alpha) * Q;
                float4 diff = (m2MulM(tgt, m2Inv(particle.F)) - kIdentity) - particle.D;
                particle.D += elasticRelaxation * diff;
                float4 deviatoric = -1.0 * (particle.D + m2T(particle.D));
                particle.D += liquidViscosity * 0.5 * deviatoric;
            }

            // P2G（groupshared の宛先タイルへ）
            [unroll] for (int i = 0; i < 3; i++)
            {
                [unroll] for (int j = 0; j < 3; j++)
                {
                    float weight = weightAxis(weightInfo, i, 0) * weightAxis(weightInfo, j, 1);
                    int2 neighbourCellIndex = int2(weightInfo.cellIndex) + int2(i, j);
                    int2 neighbourCellIndexLocal = neighbourCellIndex - localGridOrigin;
                    uint gridVertexIdx = localGridIndex(uint2(neighbourCellIndexLocal));
                    float2 offset = float2(neighbourCellIndex) - p + 0.5;
                    float weightedMass = weight * particle.mass;
                    float2 momentum = weightedMass * (particle.displacement + m2Mul(particle.D, offset));
                    InterlockedAdd(s_tileDataDst[gridVertexIdx + 0], encodeFixedPoint(momentum.x, fixedPointMultiplier));
                    InterlockedAdd(s_tileDataDst[gridVertexIdx + 1], encodeFixedPoint(momentum.y, fixedPointMultiplier));
                    InterlockedAdd(s_tileDataDst[gridVertexIdx + 2], encodeFixedPoint(weightedMass, fixedPointMultiplier));
                    if (useGridVolumeForLiquid != 0u)
                    {
                        InterlockedAdd(s_tileDataDst[gridVertexIdx + 3], encodeFixedPoint(particle.volume * weight, fixedPointMultiplier));
                    }
                }
            }
        }
    }

    GroupMemoryBarrierWithGroupSync();

    // タイルを宛先格子へ加算 + 「2反復後に使う格子」をクリア
    if (gridVertexIsValid)
    {
        uint gridVertexAddress = gridVertexIndex(uint2(gridVertex), gridSize);
        int dxi = s_tileDataDst[tileDataIndex];
        int dyi = s_tileDataDst[tileDataIndex + 1];
        int wi  = s_tileDataDst[tileDataIndex + 2];
        int vi  = s_tileDataDst[tileDataIndex + 3];
        int orig;
        InterlockedAdd(g_gridDst[gridVertexAddress + 0], dxi, orig);
        InterlockedAdd(g_gridDst[gridVertexAddress + 1], dyi, orig);
        InterlockedAdd(g_gridDst[gridVertexAddress + 2], wi, orig);
        InterlockedAdd(g_gridDst[gridVertexAddress + 3], vi, orig);
        g_gridToBeCleared[gridVertexAddress + 0] = 0;
        g_gridToBeCleared[gridVertexAddress + 1] = 0;
        g_gridToBeCleared[gridVertexAddress + 2] = 0;
        g_gridToBeCleared[gridVertexAddress + 3] = 0;
    }
}
)hlsl";

// ── particleEmit（particleEmit.wgsl 翻訳）──
extern constexpr const std::string_view CS_EMIT = R"hlsl(
RWStructuredBuffer<uint>     g_particleCount : register(u0);
RWStructuredBuffer<Particle> g_particles     : register(u1);
RWStructuredBuffer<SimShape> g_shapes        : register(u2);
RWStructuredBuffer<int>      g_freeIndices   : register(u3);
RWStructuredBuffer<int>      g_grid          : register(u4);

Particle createParticle(float2 position, float material, float mass, float volume)
{
    Particle p = (Particle)0;
    p.position = position;
    p.F = kIdentity;
    p.liquidDensity = 1.0;
    p.mass = mass;
    p.material = material;
    p.volume = volume;
    p.logJp = 1.0;
    p.enabled = 1.0;
    return p;
}

void addParticle(float2 position, float material, float volume, float density, float jitterScale)
{
    uint particleIndex = 0u;
    int freeIndexSlot;
    InterlockedAdd(g_freeIndices[0], -1, freeIndexSlot);
    freeIndexSlot -= 1;
    if (freeIndexSlot >= 0)
    {
        particleIndex = uint(g_freeIndices[uint(freeIndexSlot) + 1]);
    }
    else
    {
        InterlockedAdd(g_particleCount[0], 1u, particleIndex);
    }
    uint jitterX = pcgHash(particleIndex);
    uint jitterY = pcgHash(uint(position.x * position.y * 100));
    float2 jitter = float2(-0.25, -0.25) + 0.5 * float2(float(jitterX % 10u) / 10.0, float(jitterY % 10u) / 10.0);
    Particle newParticle = createParticle(position + jitter * jitterScale, material, volume * density, volume);
    if (particleIndex < g_particleCount[1]) // [1] = maxParticles（容量保護。公式は無制限前提）
    {
        g_particles[particleIndex] = newParticle;
    }
}

[numthreads(GridDispatchSize, GridDispatchSize, 1)]
void CSMain(uint3 id : SV_DispatchThreadID)
{
    if (!insideGuardian(id.xy, gridSize, GuardianSize + 1u)) { return; }

    float2 pos = float2(id.xy);
    QuadraticWeightInfo weightInfo = quadraticWeightInit(pos);
    int2 nearestCell = int2(weightInfo.cellIndex) + int2(1, 1);
    float nearestCellVolume = decodeFixedPoint(
        g_grid[gridVertexIndex(uint2(nearestCell), gridSize) + 3], fixedPointMultiplier);

    for (uint shapeIndex = 0u; shapeIndex < shapeCount; shapeIndex++)
    {
        SimShape shape = g_shapes[shapeIndex];
        bool isEmitter = (shape.functionality == ShapeFunctionEmit);
        bool isInitialEmitter = (shape.functionality == ShapeFunctionInitialEmit);
        if (!(isEmitter || isInitialEmitter)) { continue; }
        if (isEmitter && shape.emitMaterial == MaterialLiquid && nearestCellVolume > 1.5) { continue; }

        uint ppc = particlesPerCellAxis;
        float volumePerParticle = 1.0 / float(ppc * ppc);
        CollideResult c = collide(shape, pos);
        if (c.collides)
        {
            // 注意: WGSL は x%0 を定義するが HLSL はゼロ除算で GPU フォルトする → ガード
            uint emitEvery = (shape.emissionRate > 0.0)
                ? uint(1.0 / (shape.emissionRate * deltaTime)) : 0u;
            for (uint i = 0u; i < ppc; i++)
            {
                for (uint j = 0u; j < ppc; j++)
                {
                    uint hashCodeX = pcgHash(id.x * ppc + i);
                    uint hashCodeY = pcgHash(id.y * ppc + j);
                    uint hashCode = pcgHash(hashCodeX + hashCodeY);
                    bool emitTurn = isEmitter && emitEvery != 0u
                                 && (0u == ((hashCode + simFrame) % emitEvery));
                    bool emitInitial = isInitialEmitter && (simFrame == 0u);
                    float2 emitPos = pos + float2(float(i), float(j)) / float(ppc);
                    if (emitInitial || emitTurn)
                    {
                        addParticle(emitPos, shape.emitMaterial, volumePerParticle, 1.0, 1.0 / float(ppc));
                    }
                }
            }
        }
    }
}
)hlsl";

extern constexpr const std::string_view CS_SET_INDIRECT = R"hlsl(
RWStructuredBuffer<uint> g_particleCount   : register(u0);
RWStructuredBuffer<uint> g_simIndirectArgs : register(u1);
RWStructuredBuffer<uint> g_renderArgs      : register(u2);
[numthreads(1, 1, 1)]
void CSMain(uint3 id : SV_DispatchThreadID)
{
    // 注意: y/z も明示的に書く（公式は [0,1,1,0] 初期化前提で x のみ更新。
    // ゼロ初期化だと Dispatch(n,0,0) = 0 グループになる — 実測でハマった）
    g_simIndirectArgs[0] = divUp(g_particleCount[0], ParticleDispatchSize);
    g_simIndirectArgs[1] = 1u;
    g_simIndirectArgs[2] = 1u;
    g_renderArgs[0] = g_particleCount[0]; // 点描画: VertexCountPerInstance
    g_renderArgs[1] = 1u;
}
)hlsl";

extern constexpr const std::string_view CS_BUKKIT_COUNT = R"hlsl(
RWStructuredBuffer<uint>     g_particleCount : register(u0);
RWStructuredBuffer<Particle> g_particles     : register(u1);
RWStructuredBuffer<uint>     g_bukkitCounts  : register(u2);
[numthreads(ParticleDispatchSize, 1, 1)]
void CSMain(uint3 id : SV_DispatchThreadID)
{
    if (id.x >= g_particleCount[0]) { return; }
    Particle particle = g_particles[id.x];
    if (particle.enabled == 0.0) { return; }
    int2 particleBukkit = positionToBukkitId(particle.position);
    if (any(particleBukkit < int2(0, 0)) || uint(particleBukkit.x) >= bukkitCountX ||
        uint(particleBukkit.y) >= bukkitCountY) { return; }
    uint bukkitIndex = bukkitAddressToIndex(uint2(particleBukkit), bukkitCountX);
    uint orig;
    InterlockedAdd(g_bukkitCounts[bukkitIndex], 1u, orig);
}
)hlsl";

extern constexpr const std::string_view CS_BUKKIT_ALLOCATE = R"hlsl(
RWStructuredBuffer<uint>             g_bukkitCounts          : register(u0);
RWStructuredBuffer<uint>             g_bukkitIndirectDispatch : register(u1);
RWStructuredBuffer<BukkitThreadData> g_bukkitThreadData      : register(u2);
RWStructuredBuffer<uint>             g_bukkitParticleAllocator : register(u3);
RWStructuredBuffer<uint>             g_bukkitIndexStart      : register(u4);
[numthreads(GridDispatchSize, GridDispatchSize, 1)]
void CSMain(uint3 id : SV_DispatchThreadID)
{
    if (id.x >= bukkitCountX || id.y >= bukkitCountY) { return; }
    uint bukkitIndex = bukkitAddressToIndex(id.xy, bukkitCountX);
    uint count = g_bukkitCounts[bukkitIndex];
    uint countResidual = count % ParticleDispatchSize;
    if (count == 0u) { return; }
    uint dispatchCount = divUp(count, ParticleDispatchSize);
    uint dispatchStartIndex;
    InterlockedAdd(g_bukkitIndirectDispatch[0], dispatchCount, dispatchStartIndex);
    uint particleStartIndex;
    InterlockedAdd(g_bukkitParticleAllocator[0], count, particleStartIndex);
    g_bukkitIndexStart[bukkitIndex] = particleStartIndex;
    for (uint i = 0u; i < dispatchCount; i++)
    {
        uint groupCount = ParticleDispatchSize;
        if (countResidual != 0u && i == dispatchCount - 1u) { groupCount = countResidual; }
        BukkitThreadData td;
        td.rangeStart = particleStartIndex + i * ParticleDispatchSize;
        td.rangeCount = groupCount;
        td.bukkitX = id.x;
        td.bukkitY = id.y;
        g_bukkitThreadData[i + dispatchStartIndex] = td;
    }
}
)hlsl";

// 消去カーネル（ゲーム層）: マスクのセル & 材質一致の粒子を無効化し free list へ
extern constexpr const std::string_view CS_CLEAR = R"hlsl(
RWStructuredBuffer<uint>     g_particleCount : register(u0);
RWStructuredBuffer<Particle> g_particles     : register(u1);
RWStructuredBuffer<uint>     g_clearMask     : register(u2); // セルごと 0=対象外 / 材質+1
RWStructuredBuffer<int>      g_freeIndices   : register(u3);
[numthreads(ParticleDispatchSize, 1, 1)]
void CSMain(uint3 id : SV_DispatchThreadID)
{
    if (id.x >= g_particleCount[0]) { return; }
    Particle p = g_particles[id.x];
    if (p.enabled == 0.0) { return; }
    int2 cell = int2(floor(p.position));
    if (cell.x < 0 || cell.y < 0 || cell.x >= (int)gridSize.x || cell.y >= (int)gridSize.y) { return; }
    uint m = g_clearMask[uint(cell.y) * gridSize.x + uint(cell.x)];
    // マスクは「やる気ビン」で構築される（材質は全粒子共通になったため空間判定のみ）
    if (m != 0u)
    {
        p.enabled = 0.0;
        g_particles[id.x] = p;
        int freeIndex;
        InterlockedAdd(g_freeIndices[0], 1, freeIndex);
        if (freeIndex >= 0) { g_freeIndices[1 + uint(freeIndex)] = int(id.x); }
    }
}
)hlsl";

// 相転移カーネル（ゲーム層）: from 材質の粒子を to 材質へ変換（領域 y < yMax）。
// パラメータは未使用の mouse フィールドを間借り:
//   mousePosition = (from, to) / mouseVelocity.x = yMax
extern constexpr const std::string_view CS_TRANSFORM = R"hlsl(
RWStructuredBuffer<uint>     g_particleCount : register(u0);
RWStructuredBuffer<Particle> g_particles     : register(u1);
[numthreads(ParticleDispatchSize, 1, 1)]
void CSMain(uint3 id : SV_DispatchThreadID)
{
    if (id.x >= g_particleCount[0]) { return; }
    Particle p = g_particles[id.x];
    if (p.enabled == 0.0) { return; }
    if (p.material != mousePosition.x) { return; }
    if (p.position.y >= mouseVelocity.x) { return; }
    p.material = mousePosition.y;
    p.F = kIdentity;       // 現在の形をそのまま新しい安静形状に（凍結が映える）
    p.liquidDensity = 1.0;
    p.logJp = 1.0;
    g_particles[id.x] = p;
}
)hlsl";

extern constexpr const std::string_view CS_BUKKIT_INSERT = R"hlsl(
RWStructuredBuffer<uint>     g_particleCount         : register(u0);
RWStructuredBuffer<uint>     g_particleInsertCounters : register(u1);
RWStructuredBuffer<Particle> g_particles             : register(u2);
RWStructuredBuffer<uint>     g_particleData          : register(u3);
RWStructuredBuffer<uint>     g_bukkitIndexStart      : register(u4);
[numthreads(ParticleDispatchSize, 1, 1)]
void CSMain(uint3 id : SV_DispatchThreadID)
{
    if (id.x >= g_particleCount[0]) { return; }
    Particle particle = g_particles[id.x];
    if (particle.enabled == 0.0) { return; }
    int2 particleBukkit = positionToBukkitId(particle.position);
    if (any(particleBukkit < int2(0, 0)) || uint(particleBukkit.x) >= bukkitCountX ||
        uint(particleBukkit.y) >= bukkitCountY) { return; }
    uint bukkitIndex = bukkitAddressToIndex(uint2(particleBukkit), bukkitCountX);
    uint startIdx = g_bukkitIndexStart[bukkitIndex];
    uint counter;
    InterlockedAdd(g_particleInsertCounters[bukkitIndex], 1u, counter);
    g_particleData[counter + startIdx] = id.x;
}
)hlsl";

// ── メタボール描画（材質結合）──
// パス1: 粒子をガウシアンスプラットで加算合成。MRT:
//   RT0 (RGBA16F) = 前乗算色 + 密度 / RT1 (RG16F) = 水・ゼリーの密度（材質別シェーディング用）
// パス2: しきい値で「面」として塗り、密度勾配の擬似法線でライティング。
// 材質→描画は固定: 水/ゼリー/粘性体 = 面（質感は材質別）、砂 = 粒（VS_GRAIN）。
extern constexpr const std::string_view VS_SPLAT = R"hlsl(
struct P
{
    float2 position; float2 displacement;
    float4 F; float4 D;
    float liquidDensity; float mass; float material; float volume;
    float lambda; float logJp; float enabled; float pad;
};
StructuredBuffer<P> parts : register(t0);
cbuffer RC : register(b0) { float2 gridSizeF; float radiusCells; float maskF; float timeF; float worldW; float2 padRC; }
struct VSOut { float4 pos : SV_POSITION; float2 uv : TEXCOORD0; float3 col : COLOR0; float2 mf : TEXCOORD1; };
float3 matColor(float m)
{
    if (m == 1.0) { return float3(0.22, 0.72, 0.34); }  // ゼリー
    if (m == 2.0) { return float3(0.88, 0.66, 0.20); }  // 砂
    if (m == 3.0) { return float3(0.78, 0.36, 0.82); }  // 粘性体
    return float3(0.20, 0.44, 0.86);                    // 水
}
float3 pieceColor(uint t) // ミノ種 % 4 → 4 色（色そろえ消去が成立する色数に圧縮）
{
    // 白地に置くので、元のパステルより明度を落として彩度を上げてある
    if (t >= 7u) { return float3(0.46, 0.49, 0.55); } // 7 = 灰（再結晶で固まったブロック）
    t = t & 3u;
    if (t == 0u) { return float3(0.16, 0.60, 0.82); } // ソーダ
    if (t == 1u) { return float3(0.93, 0.66, 0.14); } // レモン
    if (t == 2u) { return float3(0.90, 0.31, 0.50); } // いちご
    return float3(0.26, 0.70, 0.38);                  // メロン
}
VSOut VSMain(uint vid : SV_VertexID, uint iid : SV_InstanceID)
{
    P p = parts[iid];
    VSOut o;
    uint mask = uint(maskF); // 材質ビットマスク
    if (p.enabled == 0.0 || ((1u << uint(p.material)) & mask) == 0u)
    {
        o.pos = float4(9, 9, 9, 1); o.uv = 0; o.col = 0; o.mf = 0; return o;
    }
    float2 c = float2((vid & 1) ? 1.0 : -1.0, (vid & 2) ? 1.0 : -1.0);
    float2 center = p.position / gridSizeF * 2.0 - 1.0;
    float2 r = radiusCells / gridSizeF * 2.0;
    o.pos = float4(center + c * r, 0, 1);
    o.uv = c;
    if (p.material == 1.0)
    {
        // 色 = ミノ種 % 4 の 4 色。世界やる気が下がると色味を残したまま
        // 水っぽく薄まり、シェーディング（透け・光沢）も一律に水へ寄る
        float3 base = pieceColor(uint(p.pad));
        float wv = saturate(worldW);
        o.col = lerp(lerp(base, float3(0.30, 0.48, 0.76), 0.55), base, wv);
        o.mf = float2(1.0 - wv, wv);
    }
    else
    {
        o.col = matColor(p.material);
        o.mf = float2((p.material == 0.0) ? 1.0 : 0.0, 0.0);
    }
    return o;
}
)hlsl";

// 粒描画（砂・ゼリー用のクッキリ粒。材質マスクで対象選択）
extern constexpr const std::string_view VS_GRAIN = R"hlsl(
struct P
{
    float2 position; float2 displacement;
    float4 F; float4 D;
    float liquidDensity; float mass; float material; float volume;
    float lambda; float logJp; float enabled; float pad;
};
StructuredBuffer<P> parts : register(t0);
cbuffer RC : register(b0) { float2 gridSizeF; float sizeCells; float maskF; float timeF; float3 padRC; }
struct VSOut { float4 pos : SV_POSITION; float3 col : COLOR0; };
float3 matColor(float m)
{
    if (m == 1.0) { return float3(0.25, 1.0, 0.35); }
    if (m == 2.0) { return float3(1.0, 0.85, 0.35); }
    if (m == 3.0) { return float3(1.0, 0.5, 1.0); }
    return float3(0.3, 0.55, 1.0);
}
VSOut VSMain(uint vid : SV_VertexID, uint iid : SV_InstanceID)
{
    P p = parts[iid];
    VSOut o;
    uint mask = uint(maskF);
    if (p.enabled == 0.0 || ((1u << uint(p.material)) & mask) == 0u)
    {
        o.pos = float4(9, 9, 9, 1); o.col = 0; return o;
    }
    float2 c = float2((vid & 1) ? 1.0 : -1.0, (vid & 2) ? 1.0 : -1.0);
    float2 center = p.position / gridSizeF * 2.0 - 1.0;
    float2 r = sizeCells / gridSizeF * 2.0;
    o.pos = float4(center + c * r, 0, 1);
    float h = frac(sin(float(iid) * 12.9898) * 43758.5453); // 粒ごとの明度ゆらぎ
    o.col = matColor(p.material) * (0.75 + 0.5 * h);
    return o;
}
)hlsl";
extern constexpr const std::string_view PS_GRAIN = R"hlsl(
struct PSIn { float4 pos : SV_POSITION; float3 col : COLOR0; };
float4 PSMain(PSIn i) : SV_TARGET { return float4(i.col, 1.0); }
)hlsl";
// VS_SPLAT_PT（pos+uv+col+mf 出力）とペアにする粒 PS（シグネチャ一致用）
extern constexpr const std::string_view PS_GRAIN_PT = R"hlsl(
struct PSIn { float4 pos : SV_POSITION; float2 uv : TEXCOORD0; float3 col : COLOR0; float2 mf : TEXCOORD1; };
float4 PSMain(PSIn i) : SV_TARGET { return float4(i.col, 1.0); }
)hlsl";

// 落下中ピース/発光用スプラット（float4: xy=セル座標 z=材質(4=発光白) w=ミノ種 0-6）
// ピースは剛体スタートなので揺らさない（やる気満タン = カチコチ）
extern constexpr const std::string_view VS_SPLAT_PT = R"hlsl(
StructuredBuffer<float4> pts : register(t0);
cbuffer RC : register(b0) { float2 gridSizeF; float radiusCells; float maskF; float timeF; float worldW; float2 padRC; }
struct VSOut { float4 pos : SV_POSITION; float2 uv : TEXCOORD0; float3 col : COLOR0; float2 mf : TEXCOORD1; };
float3 pieceColor(uint t)
{
    if (t >= 7u) { return float3(0.46, 0.49, 0.55); } // 7 = 灰（再結晶で固まったブロック）
    t = t & 3u;
    if (t == 0u) { return float3(0.16, 0.60, 0.82); }
    if (t == 1u) { return float3(0.93, 0.66, 0.14); }
    if (t == 2u) { return float3(0.90, 0.31, 0.50); }
    return float3(0.26, 0.70, 0.38);
}
VSOut VSMain(uint vid : SV_VertexID, uint iid : SV_InstanceID)
{
    float4 p = pts[iid];
    VSOut o;
    uint mask = uint(maskF);
    if (((1u << uint(p.z)) & mask) == 0u)
    {
        o.pos = float4(9, 9, 9, 1); o.uv = 0; o.col = 0; o.mf = 0; return o;
    }
    float2 c = float2((vid & 1) ? 1.0 : -1.0, (vid & 2) ? 1.0 : -1.0);
    float2 center = p.xy / gridSizeF * 2.0 - 1.0;
    float2 r = radiusCells / gridSizeF * 2.0;
    o.pos = float4(center + c * r, 0, 1);
    o.uv = c;
    // 落下ピースも世界やる気ゲージを反映（色のくすみ・水寄りのシェーディング）
    if (p.z >= 4.0)
    {
        o.col = float3(1.9, 1.9, 1.7); // 発光。白地なので控えめに
        o.mf = float2(0.0, 0.0);
    }
    else
    {
        float3 base = pieceColor(uint(p.w));
        float wv = saturate(worldW);
        o.col = lerp(lerp(base, float3(0.30, 0.48, 0.76), 0.55), base, wv);
        o.mf = float2(1.0 - wv, wv);
    }
    return o;
}
)hlsl";

extern constexpr const std::string_view PS_SPLAT = R"hlsl(
struct PSIn { float4 pos : SV_POSITION; float2 uv : TEXCOORD0; float3 col : COLOR0; float2 mf : TEXCOORD1; };
struct PSOut { float4 acc : SV_TARGET0; float4 mat : SV_TARGET1; };
PSOut PSMain(PSIn i)
{
    float w = saturate(1.0 - length(i.uv));
    w = w * w;
    PSOut o;
    o.acc = float4(i.col * w, w);
    o.mat = float4(i.mf * w, 0, 0); // x=水密度 y=ゼリー密度
    return o;
}
)hlsl";

extern constexpr const std::string_view VS_COMP = R"hlsl(
struct VSOut { float4 pos : SV_POSITION; };
VSOut VSMain(uint vid : SV_VertexID)
{
    VSOut o;
    float2 xy = float2((vid == 1) ? 3.0 : -1.0, (vid == 2) ? -3.0 : 1.0);
    o.pos = float4(xy, 0, 1);
    return o;
}
)hlsl";

extern constexpr const std::string_view PS_COMP = R"hlsl(
Texture2D acc  : register(t0);
Texture2D macc : register(t1); // x=水密度 y=ゼリー密度
cbuffer RC : register(b0) { float flash; float shakeX; float shakeY; float timeF;
                            float dangerY; float gridXf; float gridYf; float gameOverF;
                            float worldW; float fieldOffX; float fieldOffY; float dangerF; }
struct PSIn { float4 pos : SV_POSITION; };
float4 PSMain(PSIn i) : SV_TARGET
{
    // SV_Position はウィンドウ座標。フィールドの左上を引いて蓄積テクスチャ座標へ
    int2 px = int2(i.pos.xy) - int2(int(fieldOffX), int(fieldOffY))
            + int2(int(shakeX), int(shakeY));
    float4 a = acc.Load(int3(px, 0));
    float2 mw = macc.Load(int3(px, 0)).xy;
    uint tw, th;
    acc.GetDimensions(tw, th);

    // ── 背景: 縦グラデ + フィールド格子 + 壁 + 危険ライン ──
    float2 cellF = float2(px) / float2(tw, th) * float2(gridXf, gridYf);
    cellF.y = gridYf - cellF.y; // 格子座標は下が 0
    // 深いニュートラル背景: 鮮やかな流体・結晶を浮かび上がらせる（プレミアム路線）
    // 紙のような明るい地。奥ほどわずかに沈めて奥行きだけ残す
    float3 bg = lerp(float3(0.972, 0.972, 0.968), float3(0.906, 0.906, 0.918),
                     cellF.y / gridYf);
    // フィールド境界（kFieldX0=6 / 幅 60 セル / 床 = guardian+1 = 4 と同期）
    bool inField = (cellF.x >= 6.0 && cellF.x < 66.0 && cellF.y >= 4.0);
    if (!inField)
    {
        bg = float3(0.858, 0.858, 0.872); // 壁と床は一段落とす
        // 危険ラインを引かない代わりに、積み上がったときだけ縁が反応する
        if (dangerF > 0.0)
        {
            bg = lerp(bg, float3(0.86, 0.30, 0.36),
                      dangerF * (0.28 + 0.16 * sin(timeF * 4.0)));
        }
    }
    // フィールド背景は無地のグラデーションのみ（格子・点・柄はゴーストや
    // ミノと混ざって視認性を落とす — プレイの主役はあくまでブロック）
    // 危険ラインは引かない。積み上がりは盤面そのもので分かる

    float3 col = bg;
    if (a.a > 0.55)
    {
        float aN = max(a.a, 1e-4);
        float3 body = a.rgb / aN;
        float waterF = saturate(mw.x / aN);
        float jellyF = saturate(mw.y / aN);
        // 凍結帯ほどベタ塗りを強める係数（溶解中は混色のにじみを残す）
        float blocky = saturate((worldW - 0.50) / 0.05);
        // パレットスナップ: 本体色を最も近いキャンディ色へ吸着して、粒子由来の
        // 中間調ノイズをつぶす（ベタ塗りのセル画感）。溶解中は混色も味なので弱める
        float3 pal[5] = { float3(0.16, 0.60, 0.82), float3(0.93, 0.66, 0.14),
                          float3(0.90, 0.31, 0.50), float3(0.26, 0.70, 0.38),
                          float3(0.46, 0.49, 0.55) };
        float bestD = 1e9;
        int palIdx = 0;
        [unroll] for (int pi = 0; pi < 5; ++pi)
        {
            float3 dc = body - pal[pi];
            float d2 = dot(dc, dc);
            if (d2 < bestD) { bestD = d2; palIdx = pi; }
        }
        body = lerp(body, pal[palIdx], 0.45 + 0.40 * blocky);
        // 密度勾配 → 擬似法線（スクリーンスペース）
        float gx = acc.Load(int3(px + int2(2, 0), 0)).a - acc.Load(int3(px - int2(2, 0), 0)).a;
        float gy = acc.Load(int3(px + int2(0, 2), 0)).a - acc.Load(int3(px - int2(0, 2), 0)).a;
        float3 N = normalize(float3(-gx, -gy, 0.9));
        float3 L = normalize(float3(-0.35, -0.6, 0.7)); // 画面上方から（pixel y は下向き）
        float diff = saturate(dot(N, L));
        float3 Hv = normalize(L + float3(0, 0, 1));
        // キャンディポップ×アニメ塗り: フラット 2 値セル + 紫に転ぶ色トレス影 +
        // ハードな白ハイライト + 光側の縁のリムライト + 太い単色アウトライン
        // 影は紫へ転がしつつ、明るい地では実際に暗くしないと形が読めない
        float3 shadowTint = float3(0.86, 0.82, 1.00);
        float3 lit = (diff > 0.45) ? body : body * shadowTint * 0.74;
        float specRaw = pow(saturate(dot(N, Hv)), 24.0) * (0.3 + 0.5 * waterF + 0.7 * jellyF);
        float spec = (specRaw > 0.18) ? 0.16 : 0.0; // 白地では加算を控える
        float3 shaded = lit + spec.xxx;
        if (a.a >= 0.88 && a.a < 1.20 && diff > 0.62) // セル画の艶 = 縁の白リム
        {
            shaded = lerp(shaded, float3(1.0, 1.0, 1.0), 0.28);
        }
        // ── 固体（カチカチ）相: ガラス飴の硬い光沢 ──
        // 表面シェーディングのみ（密度勾配の擬似法線を使う）。セル周期の模様は
        // 作らない（格子ノイズ回避）。丸まったメタボール面の縁・角に艶が乗る。
        float solidF = blocky * (1.0 - waterF) * saturate(1.0 - jellyF * 1.6);
        if (solidF > 0.01 && palIdx != 4 && a.a >= 0.88)
        {
            float ndh = saturate(dot(N, Hv));
            float glint = pow(ndh, 64.0);            // 鋭い白グリント（飴の点ツヤ）
            float sheen = pow(ndh, 10.0);            // 広い柔らかな艶
            shaded += (glint * 0.30 + sheen * 0.09) * solidF;
            float fres = pow(1.0 - saturate(N.z), 2.5); // 縁が光を拾う
            shaded += fres * 0.14 * solidF * float3(1.0, 0.98, 1.0);
            // 硬い相は鮮やかに（飴・宝石らしさ）: 彩度を少し上げる
            float lum = dot(shaded, float3(0.299, 0.587, 0.114));
            shaded = lerp(shaded, lum + (shaded - lum) * 1.18, solidF);
        }
        // ブロック内のパターン描画（区切り線・ベベル・丸ツヤ）は置かない —
        // 6 セル周期の模様は画面全体では格子と斑点のノイズに見える。
        // ブロックの識別はピース輪郭・リム・フラット塗りに任せる
        // ── ゼリー相: ぷにぷに・半透明グミの質感 ──
        // 固体の硬い点グリントと対比させ、広くぼやけた艶 + SSS 風の光漏れ + リム。
        if (jellyF > 0.01 && palIdx != 4 && a.a >= 0.88)
        {
            float ndh = saturate(dot(N, Hv));
            float sheen = pow(ndh, 8.0) * 0.17;             // 広い柔らかな艶（グミ表面）
            shaded += sheen * jellyF * float3(1.0, 1.0, 1.02);
            // 光が内部を透け抜ける SSS 近似: 光側で本体色を明るい方向へ押す
            float sssLit = saturate(diff * 1.4);
            float3 subsurface = body * float3(1.28, 1.20, 1.16); // 本体色の明るい版
            shaded = lerp(shaded, subsurface, sssLit * jellyF * 0.28);
            float rimJ = pow(1.0 - saturate(N.z), 3.0);     // 丸い縁が光を散らす
            shaded += rimJ * 0.09 * jellyF * lerp(float3(1.0, 0.95, 1.0), body, 0.5);
        }
        // ── 液体相: 湿った輝き + ゆらめきスパークル ──
        // 透明感は alphaM が担う。ここではウェットな点光沢と時間揺らぎを足す。
        if (waterF > 0.01 && palIdx != 4 && a.a >= 0.88)
        {
            float ndh = saturate(dot(N, Hv));
            float sparkle = pow(ndh, 48.0) * 0.22;          // 鋭い水面スパークル
            float ripple = sin(N.x * 14.0 + timeF * 4.5) * sin(N.y * 11.0 + timeF * 3.1);
            float shimmer = pow(saturate(ndh + ripple * 0.06), 32.0) * 0.09;
            shaded += (sparkle + shimmer) * waterF;
        }
        if (palIdx == 4 && a.a >= 0.88) // 灰のブロック: 金属質（市松 + 斜めの筋 + ヘアライン光沢）
        {
            float2 bid = floor(cellF / 6.0);
            shaded *= 1.0 - frac((bid.x + bid.y) * 0.5) * 0.06;
            // 斜めの暗い筋（鉄板のつなぎ目）
            if (frac((cellF.x + cellF.y) * 0.14) < 0.06) { shaded *= 0.88; }
            // ヘアライン状の横方向ハイライト（金属の光沢）
            shaded -= 0.06 * pow(saturate(sin(cellF.y * 3.1) * 0.5 + 0.5), 6.0);
        }
        if (a.a < 0.88) { shaded = float3(0.52, 0.47, 0.62); } // 輪郭 = やわらかい紫
        float alphaM = lerp(0.97, 0.74, waterF); // 水は背景の格子が透ける
        col = lerp(bg, shaded, alphaM);
    }
    col += flash.xxx * 0.35; // 白地では閃光も控えめに
    // ゲームオーバー: 全体を赤暗く沈める（脈動）
    col = lerp(col, float3(0.62, 0.16, 0.20),
               gameOverF * (0.45 + 0.1 * sin(timeF * 2.0)));
    return float4(col, 1);
}
)hlsl";

// 塗りつぶし矩形（次ピース表示・スコア数字用）
extern constexpr const std::string_view PS_FILL = R"hlsl(
cbuffer BC : register(b0) { float4 rect; float4 color; }
struct PSIn { float4 pos : SV_POSITION; float2 uv : TEXCOORD0; };
float4 PSMain(PSIn i) : SV_TARGET { return float4(color.rgb, 1.0); }
)hlsl";

// 落下中ピースの枠線（中身はスプラットが描く。枠だけで操作対象を示す）
extern constexpr const std::string_view VS_BALL = R"hlsl(
cbuffer BC : register(b0) { float4 rect; float4 color; }
struct VSOut { float4 pos : SV_POSITION; float2 uv : TEXCOORD0; };
VSOut VSMain(uint vid : SV_VertexID)
{
    float2 c = float2((vid & 1) ? 1.0 : -1.0, (vid & 2) ? 1.0 : -1.0);
    VSOut o;
    o.pos = float4(rect.xy + c * rect.zw, 0.0, 1.0);
    o.uv = c;
    return o;
}
)hlsl";
extern constexpr const std::string_view PS_BALL = R"hlsl(
cbuffer BC : register(b0) { float4 rect; float4 color; }
struct PSIn { float4 pos : SV_POSITION; float2 uv : TEXCOORD0; };
float4 PSMain(PSIn i) : SV_TARGET
{
    float edge = max(abs(i.uv.x), abs(i.uv.y));
    if (edge < 0.88) { discard; } // 細枠のみ（中身は材質描画が担う）
    return float4(color.rgb * 1.4, 1.0);
}
)hlsl";
} // namespace ft
