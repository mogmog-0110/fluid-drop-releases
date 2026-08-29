//!kernel g2p2g
@group(0) @binding(0) var<uniform> g_simConstants : SimConstants;
@group(0) @binding(1) var<storage, read_write> g_particles : array<Particle>;
@group(0) @binding(2) var<storage> g_gridSrc : array<i32>;
@group(0) @binding(3) var<storage, read_write> g_gridDst : array<atomic<i32>>;
@group(0) @binding(4) var<storage, read_write> g_gridToBeCleared : array<i32>;
@group(0) @binding(5) var<storage> g_bukkitThreadData : array<BukkitThreadData>;
@group(0) @binding(6) var<storage> g_bukkitParticleData : array<u32>;
@group(0) @binding(7) var<storage> g_shapes : array<SimShape>;
@group(0) @binding(8) var<storage, read_write> g_freeIndices : array<atomic<i32>>;

const TotalBukkitEdgeLength : u32 = BukkitSize + BukkitHaloSize * 2u;
const TileDataSize : u32 = TotalBukkitEdgeLength * TotalBukkitEdgeLength * 4u;
var<workgroup> s_tileData : array<atomic<i32>, TileDataSize>;
var<workgroup> s_tileDataDst : array<atomic<i32>, TileDataSize>;

fn localGridIndex(index : vec2u) -> u32 {
  return (index.y * TotalBukkitEdgeLength + index.x) * 4u;
}

@compute @workgroup_size(64, 1, 1)
fn main(@builtin(local_invocation_index) indexInGroup : u32,
        @builtin(workgroup_id) groupId : vec3u) {
  let gridSize = vec2u(g_simConstants.gridSizeX, g_simConstants.gridSizeY);
  let fpm = g_simConstants.fixedPointMultiplier;
  let threadData = g_bukkitThreadData[groupId.x];

  // 格子ロード（タイル + ハロ）。ロードの途中で正規化・collider・guardian を通す
  let localGridOrigin = i32(BukkitSize) * vec2i(i32(threadData.bukkitX), i32(threadData.bukkitY))
                      - vec2i(i32(BukkitHaloSize), i32(BukkitHaloSize));
  let idInGroup = vec2i(i32(indexInGroup) % i32(TotalBukkitEdgeLength),
                        i32(indexInGroup) / i32(TotalBukkitEdgeLength));
  let gridVertex = idInGroup + localGridOrigin;
  let gridPosition = vec2f(gridVertex);

  var dx = 0.0;
  var dy = 0.0;
  var w = 0.0;
  var v = 0.0;

  let gridVertexIsValid = all(gridVertex >= vec2i(0, 0)) && all(gridVertex <= vec2i(gridSize));

  if (gridVertexIsValid) {
    let gridVertexAddress = gridVertexIndex(vec2u(gridVertex), gridSize);
    dx = decodeFixedPoint(g_gridSrc[gridVertexAddress + 0u], fpm);
    dy = decodeFixedPoint(g_gridSrc[gridVertexAddress + 1u], fpm);
    w  = decodeFixedPoint(g_gridSrc[gridVertexAddress + 2u], fpm);
    v  = decodeFixedPoint(g_gridSrc[gridVertexAddress + 3u], fpm);

    if (w < 1e-5) { dx = 0.0; dy = 0.0; } else { dx = dx / w; dy = dy / w; }

    var gridDisplacement = vec2f(dx, dy);

    for (var shapeIndex = 0u; shapeIndex < g_simConstants.shapeCount; shapeIndex = shapeIndex + 1u) {
      let shape = g_shapes[shapeIndex];
      if (shape.functionality != ShapeFunctionCollider) { continue; }
      let displacedGridPosition = gridPosition + gridDisplacement;
      let c = collide(shape, displacedGridPosition);
      if (c.collides) {
        let gap = min(0.0, dot(c.normal, c.pointOnCollider - gridPosition));
        let penetration = dot(c.normal, gridDisplacement) - gap;
        let radialImpulse = max(penetration, 0.0);
        gridDisplacement = gridDisplacement - radialImpulse * c.normal;
      }
    }

    // guardian: 変位後の位置を内側へ射影し、貫入した軸の変位をゼロにして摩擦を掛ける
    let displacedGridPosition = gridPosition + gridDisplacement;
    let projectedGridPosition = projectInsideGuardian(displacedGridPosition, gridSize,
                                                      f32(GuardianSize + 1u));
    let projectedDifference = projectedGridPosition - displacedGridPosition;
    if (projectedDifference.x != 0.0) {
      gridDisplacement.x = 0.0;
      gridDisplacement.y = mix(gridDisplacement.y, 0.0, g_simConstants.borderFriction);
    }
    if (projectedDifference.y != 0.0) {
      gridDisplacement.y = 0.0;
      gridDisplacement.x = mix(gridDisplacement.x, 0.0, g_simConstants.borderFriction);
    }
    dx = gridDisplacement.x;
    dy = gridDisplacement.y;
  }

  let tileDataIndex = localGridIndex(vec2u(idInGroup));
  atomicStore(&s_tileData[tileDataIndex], encodeFixedPoint(dx, fpm));
  atomicStore(&s_tileData[tileDataIndex + 1u], encodeFixedPoint(dy, fpm));
  atomicStore(&s_tileData[tileDataIndex + 2u], encodeFixedPoint(w, fpm));
  atomicStore(&s_tileData[tileDataIndex + 3u], encodeFixedPoint(v, fpm));
  atomicStore(&s_tileDataDst[tileDataIndex], 0);
  atomicStore(&s_tileDataDst[tileDataIndex + 1u], 0);
  atomicStore(&s_tileDataDst[tileDataIndex + 2u], 0);
  atomicStore(&s_tileDataDst[tileDataIndex + 3u], 0);

  workgroupBarrier();

  if (indexInGroup < threadData.rangeCount) {
    let myParticleIndex = g_bukkitParticleData[threadData.rangeStart + indexInGroup];
    var particle = g_particles[myParticleIndex];

    let p = particle.position;
    let weightInfo = quadraticWeightInit(p);

    if (g_simConstants.iteration != 0u) {
      // G2P
      var B = vec4f(0.0, 0.0, 0.0, 0.0);
      var d = vec2f(0.0, 0.0);
      var volume = 0.0;
      for (var i = 0; i < 3; i = i + 1) {
        for (var j = 0; j < 3; j = j + 1) {
          let weight = weightAxis(weightInfo, i, 0) * weightAxis(weightInfo, j, 1);
          let neighbourCellIndex = vec2i(weightInfo.cellIndex) + vec2i(i, j);
          let neighbourCellIndexLocal = neighbourCellIndex - localGridOrigin;
          let gridVertexIdx = localGridIndex(vec2u(neighbourCellIndexLocal));
          let weightedDisplacement = weight * vec2f(
            decodeFixedPoint(atomicLoad(&s_tileData[gridVertexIdx + 0u]), fpm),
            decodeFixedPoint(atomicLoad(&s_tileData[gridVertexIdx + 1u]), fpm));
          let offset = vec2f(neighbourCellIndex) - p + 0.5;
          B = B + m2Outer(weightedDisplacement, offset);
          d = d + weightedDisplacement;
          if (g_simConstants.useGridVolumeForLiquid != 0u) {
            volume = volume + weight *
              decodeFixedPoint(atomicLoad(&s_tileData[gridVertexIdx + 3u]), fpm);
          }
        }
      }

      // 格子から測った実体積を液体体積へ混ぜる（圧縮しているときだけ）
      if (g_simConstants.useGridVolumeForLiquid != 0u) {
        volume = 1.0 / volume;
        if (volume < 1.0) {
          particle.liquidDensity = mix(particle.liquidDensity, volume, 0.1);
        }
      }

      particle.D = B * 4.0;
      particle.displacement = d;

      // 統合は最終反復だけ
      if (g_simConstants.iteration == g_simConstants.iterationCount - 1u) {
        // 弾性体は液体側の拘束にも使うので J を常に追う
        if (particle.material == MaterialLiquid || particle.material == MaterialElastic) {
          particle.liquidDensity = particle.liquidDensity * (m2Tr(particle.D) + 1.0);
          particle.liquidDensity = max(particle.liquidDensity, 0.05);
        }
        if (particle.material != MaterialLiquid) {
          particle.F = m2MulM(kIdentity + particle.D, particle.F);
        }
        // 形状記憶: ゼリー帯（やる気 35% 以上）は忘却ゼロ = 揺れても崩れない。
        // スライム帯（35〜15%）から二次カーブでどろっとたれ始める
        if (particle.material == MaterialElastic) {
          let s = 1.0 - clamp((g_simConstants.worldYaruki - 0.15) / 0.20, 0.0, 1.0);
          particle.F = mix(kIdentity, particle.F, 1.0 - 0.12 * s * s);
        }

        if (particle.material != MaterialLiquid) {
          var svdResult = svd2(particle.F);
          svdResult.Sigma = clamp(svdResult.Sigma, vec2f(0.1, 0.1), vec2f(10000.0, 10000.0));

          if (particle.material == MaterialSand) {
            // Drucker-Prager (Klar et al. 2016)
            let sinPhi = sin(g_simConstants.frictionAngle / 180.0 * 3.14159);
            let alpha = sqrt(2.0 / 3.0) * 2.0 * sinPhi / (3.0 - sinPhi);
            let beta = 0.5;
            let eDiag = log(max(abs(svdResult.Sigma), vec2f(1e-6, 1e-6)));
            let eps = m2Diag(eDiag);
            let trace = m2Tr(eps) + particle.logJp;
            let eHat = eps - (trace / 2.0) * kIdentity;
            let frobNrm = length(vec2f(eHat.x, eHat.w));
            if (trace >= 0.0) {
              svdResult.Sigma = vec2f(1.0, 1.0);
              particle.logJp = beta * trace;
            } else {
              particle.logJp = 0.0;
              let deltaGammaI = frobNrm + (g_simConstants.elasticityRatio + 1.0) * trace * alpha;
              if (deltaGammaI > 0.0) {
                let h = eDiag - deltaGammaI / frobNrm * (eDiag - (trace * 0.5));
                svdResult.Sigma = exp(h);
              }
            }
          } else if (particle.material == MaterialVisco) {
            let yieldSurface = exp(1.0 - g_simConstants.plasticity);
            let J = svdResult.Sigma.x * svdResult.Sigma.y;
            svdResult.Sigma = clamp(svdResult.Sigma,
              vec2f(1.0 / yieldSurface, 1.0 / yieldSurface),
              vec2f(yieldSurface, yieldSurface));
            let newJ = svdResult.Sigma.x * svdResult.Sigma.y;
            svdResult.Sigma = svdResult.Sigma * sqrt(J / newJ);
          }

          particle.F = m2MulM(m2MulM(svdResult.U, m2Diag(svdResult.Sigma)), svdResult.Vt);
        }

        particle.position = particle.position + particle.displacement;

        if (g_simConstants.mouseActivation > 0.0) {
          let mousePosition = vec2f(g_simConstants.mousePosX, g_simConstants.mousePosY);
          let offset = particle.position - mousePosition;
          let lenOffset = max(length(offset), 0.0001);
          if (lenOffset < g_simConstants.mouseRadius) {
            let normOffset = offset / lenOffset;
            if (g_simConstants.mouseFunction == MouseFunctionPush) {
              particle.displacement = particle.displacement +
                normOffset * g_simConstants.mouseActivation;
            } else if (g_simConstants.mouseFunction == MouseFunctionGrab) {
              particle.displacement = vec2f(g_simConstants.mouseVelX, g_simConstants.mouseVelY) *
                g_simConstants.deltaTime;
            }
          }
        }

        // 重力は次のサブステップの初速として変位に仕込む
        particle.displacement.y = particle.displacement.y -
          f32(gridSize.y) * g_simConstants.gravityStrength *
          g_simConstants.deltaTime * g_simConstants.deltaTime;

        // 低やる気の鎮静。反復を 8 回にしたぶん圧力ノイズのエネルギー注入が増え、
        // 3.5% の減衰ではふつふつ沸騰が再発した。溶解の深さに比例して最大 7%/フレーム
        let calmDepth = 1.0 - clamp(g_simConstants.worldYaruki / 0.55, 0.0, 1.0);
        particle.displacement = particle.displacement * (1.0 - 0.07 * calmDepth);
        // 硬いゼリー帯（40% 以上）: 横は強く、縦は弱めに殺す。縦まで強く殺すと
        // 支えを失った塊がスローモーションで落ちて不自然になる
        let hard = clamp((g_simConstants.worldYaruki - 0.36) / 0.04, 0.0, 1.0);
        particle.displacement.x = particle.displacement.x * (1.0 - 0.45 * hard);
        particle.displacement.y = particle.displacement.y * (1.0 - 0.18 * hard);
        // 柔ゼリー帯（22-40%）: ここが素通しだと圧力ノイズで表面が弾けて粒が飛ぶ
        let softJ = clamp((g_simConstants.worldYaruki - 0.20) / 0.10, 0.0, 1.0) * (1.0 - hard);
        particle.displacement = particle.displacement * (1.0 - 0.13 * softJ);
        // 溶け始めの整定。凍結中に溜まった重なりと残留速度が再開で一斉に解放されると、
        // 置いたはずのブロックが上へ弾き出される
        particle.displacement = particle.displacement * (1.0 - 0.30 * g_simConstants.meltSettle);

        atomicMax(&g_freeIndices[0], 0);

        for (var shapeIndex = 0u; shapeIndex < g_simConstants.shapeCount;
             shapeIndex = shapeIndex + 1u) {
          let shape = g_shapes[shapeIndex];
          if (shape.functionality == ShapeFunctionCollider) {
            let c = collide(shape, particle.position);
            if (c.collides) {
              particle.displacement = particle.displacement - c.penetration * c.normal;
            }
          }
          if (shape.functionality == ShapeFunctionDrain) {
            if (collide(shape, particle.position).collides) {
              particle.enabled = 0.0;
              let freeIndex = atomicAdd(&g_freeIndices[0], 1);
              atomicStore(&g_freeIndices[1u + u32(freeIndex)], i32(myParticleIndex));
            }
          }
        }

        particle.position = projectInsideGuardian(particle.position, gridSize, f32(GuardianSize));
      }

      g_particles[myParticleIndex] = particle;
    }

    // 拘束射影（毎反復）+ P2G
    {
      if (particle.material == MaterialLiquid) {
        // 粘性: 対称成分を除く
        let deviatoric = -1.0 * (particle.D + m2T(particle.D));
        particle.D = particle.D + g_simConstants.liquidViscosity * 0.5 * deviatoric;
        // 体積保存: (1 + tr(alpha*I + D)) * det(F) = 1 になるよう緩和する
        let alpha = 0.5 * (1.0 / particle.liquidDensity - m2Tr(particle.D) - 1.0);
        particle.D = particle.D + g_simConstants.liquidRelaxation * alpha * kIdentity;
      } else if (particle.material == MaterialElastic || particle.material == MaterialVisco) {
        let F = m2MulM(kIdentity + particle.D, particle.F);
        let svdResult = svd2(F);
        let df = m2Det(F);
        let cdf = clamp(abs(df), 0.1, 1000.0);
        let Q = (1.0 / (sign(df) * sqrt(cdf))) * F;
        let alpha = g_simConstants.elasticityRatio;
        let tgt = alpha * m2MulM(svdResult.U, svdResult.Vt) + (1.0 - alpha) * Q;
        let diff = (m2MulM(tgt, m2Inv(particle.F)) - kIdentity) - particle.D;
        let dElastic = g_simConstants.elasticRelaxation * diff;
        let deviatoric = -1.0 * (particle.D + m2T(particle.D));
        var dLiquid = g_simConstants.liquidViscosity * 0.5 * deviatoric;
        let alphaL = 0.5 * (1.0 / particle.liquidDensity - m2Tr(particle.D) - 1.0);
        dLiquid = dLiquid + g_simConstants.liquidRelaxation * alphaL * kIdentity;
        // ゲージと同期する相帯: 35% 以上は完全弾性（形は保つが揺れる）→
        // 35〜15% でスライムから液体へブレンド → 15% 以下は完全な水。
        // 「変形成分を殺す剛体射影」は F に変形が積もらず弾性復元力まで消えるので逆効果。
        // 鉄の硬さは凍結（時間停止）が担う
        var wq = 0.5;
        if (particle.material == MaterialElastic) {
          wq = clamp((g_simConstants.worldYaruki - 0.15) / 0.20, 0.0, 1.0);
        }
        particle.D = particle.D + mix(dLiquid, dElastic, wq);
      } else if (particle.material == MaterialSand) {
        let F = m2MulM(kIdentity + particle.D, particle.F);
        var svdResult = svd2(F);
        if (particle.logJp == 0.0) {
          svdResult.Sigma = clamp(svdResult.Sigma, vec2f(1.0, 1.0), vec2f(1000.0, 1000.0));
        }
        let df = m2Det(F);
        let cdf = clamp(abs(df), 0.1, 1.0);
        let Q = (1.0 / (sign(df) * sqrt(cdf))) * F;
        let alpha = g_simConstants.elasticityRatio;
        let tgt = alpha * m2MulM(m2MulM(svdResult.U, m2Diag(svdResult.Sigma)), svdResult.Vt)
                + (1.0 - alpha) * Q;
        let diff = (m2MulM(tgt, m2Inv(particle.F)) - kIdentity) - particle.D;
        particle.D = particle.D + g_simConstants.elasticRelaxation * diff;
        let deviatoric = -1.0 * (particle.D + m2T(particle.D));
        particle.D = particle.D + g_simConstants.liquidViscosity * 0.5 * deviatoric;
      }

      // P2G（workgroup 側の宛先タイルへ）
      for (var i = 0; i < 3; i = i + 1) {
        for (var j = 0; j < 3; j = j + 1) {
          let weight = weightAxis(weightInfo, i, 0) * weightAxis(weightInfo, j, 1);
          let neighbourCellIndex = vec2i(weightInfo.cellIndex) + vec2i(i, j);
          let neighbourCellIndexLocal = neighbourCellIndex - localGridOrigin;
          let gridVertexIdx = localGridIndex(vec2u(neighbourCellIndexLocal));
          let offset = vec2f(neighbourCellIndex) - p + 0.5;
          let weightedMass = weight * particle.mass;
          let momentum = weightedMass * (particle.displacement + m2Mul(particle.D, offset));
          atomicAdd(&s_tileDataDst[gridVertexIdx + 0u], encodeFixedPoint(momentum.x, fpm));
          atomicAdd(&s_tileDataDst[gridVertexIdx + 1u], encodeFixedPoint(momentum.y, fpm));
          atomicAdd(&s_tileDataDst[gridVertexIdx + 2u], encodeFixedPoint(weightedMass, fpm));
          if (g_simConstants.useGridVolumeForLiquid != 0u) {
            atomicAdd(&s_tileDataDst[gridVertexIdx + 3u],
                      encodeFixedPoint(particle.volume * weight, fpm));
          }
        }
      }
    }
  }

  workgroupBarrier();

  // タイルを宛先格子へ加算し、2 反復あとに使う格子をゼロにしておく
  if (gridVertexIsValid) {
    let gridVertexAddress = gridVertexIndex(vec2u(gridVertex), gridSize);
    let dxi = atomicLoad(&s_tileDataDst[tileDataIndex]);
    let dyi = atomicLoad(&s_tileDataDst[tileDataIndex + 1u]);
    let wi  = atomicLoad(&s_tileDataDst[tileDataIndex + 2u]);
    let vi  = atomicLoad(&s_tileDataDst[tileDataIndex + 3u]);
    atomicAdd(&g_gridDst[gridVertexAddress + 0u], dxi);
    atomicAdd(&g_gridDst[gridVertexAddress + 1u], dyi);
    atomicAdd(&g_gridDst[gridVertexAddress + 2u], wi);
    atomicAdd(&g_gridDst[gridVertexAddress + 3u], vi);
    g_gridToBeCleared[gridVertexAddress + 0u] = 0;
    g_gridToBeCleared[gridVertexAddress + 1u] = 0;
    g_gridToBeCleared[gridVertexAddress + 2u] = 0;
    g_gridToBeCleared[gridVertexAddress + 3u] = 0;
  }
}
