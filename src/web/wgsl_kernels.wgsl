//!kernel setIndirectArgs
@group(0) @binding(0) var<storage, read_write> g_particleCount : array<u32>;
@group(0) @binding(1) var<storage, read_write> g_simIndirectArgs : array<u32>;
@group(0) @binding(2) var<storage, read_write> g_renderArgs : array<u32>;
@compute @workgroup_size(1, 1, 1)
fn main(@builtin(global_invocation_id) id : vec3u) {
  // y/z も書く。ゼロ初期化のまま x だけ更新すると 0 グループの dispatch になる
  g_simIndirectArgs[0] = divUp(g_particleCount[0], ParticleDispatchSize);
  g_simIndirectArgs[1] = 1u;
  g_simIndirectArgs[2] = 1u;
  g_renderArgs[0] = g_particleCount[0];
  g_renderArgs[1] = 1u;
}

//!kernel bukkitCount
@group(0) @binding(0) var<uniform> g_simConstants : SimConstants;
@group(0) @binding(1) var<storage> g_particleCount : array<u32>;
@group(0) @binding(2) var<storage> g_particles : array<Particle>;
@group(0) @binding(3) var<storage, read_write> g_bukkitCounts : array<atomic<u32>>;
@compute @workgroup_size(64, 1, 1)
fn main(@builtin(global_invocation_id) id : vec3u) {
  if (id.x >= g_particleCount[0]) { return; }
  let particle = g_particles[id.x];
  if (particle.enabled == 0.0) { return; }
  let particleBukkit = positionToBukkitId(particle.position);
  if (particleBukkit.x < 0 || particleBukkit.y < 0 ||
      u32(particleBukkit.x) >= g_simConstants.bukkitCountX ||
      u32(particleBukkit.y) >= g_simConstants.bukkitCountY) { return; }
  let bukkitIndex = bukkitAddressToIndex(vec2u(particleBukkit), g_simConstants.bukkitCountX);
  atomicAdd(&g_bukkitCounts[bukkitIndex], 1u);
}

//!kernel bukkitAllocate
@group(0) @binding(0) var<uniform> g_simConstants : SimConstants;
@group(0) @binding(1) var<storage> g_bukkitCounts : array<u32>;
@group(0) @binding(2) var<storage, read_write> g_bukkitIndirectDispatch : array<atomic<u32>>;
@group(0) @binding(3) var<storage, read_write> g_bukkitThreadData : array<BukkitThreadData>;
@group(0) @binding(4) var<storage, read_write> g_bukkitParticleAllocator : array<atomic<u32>>;
@group(0) @binding(5) var<storage, read_write> g_bukkitIndexStart : array<u32>;
@compute @workgroup_size(8, 8, 1)
fn main(@builtin(global_invocation_id) id : vec3u) {
  if (id.x >= g_simConstants.bukkitCountX || id.y >= g_simConstants.bukkitCountY) { return; }
  let bukkitIndex = bukkitAddressToIndex(id.xy, g_simConstants.bukkitCountX);
  let count = g_bukkitCounts[bukkitIndex];
  let countResidual = count % ParticleDispatchSize;
  if (count == 0u) { return; }
  let dispatchCount = divUp(count, ParticleDispatchSize);
  let dispatchStartIndex = atomicAdd(&g_bukkitIndirectDispatch[0], dispatchCount);
  let particleStartIndex = atomicAdd(&g_bukkitParticleAllocator[0], count);
  g_bukkitIndexStart[bukkitIndex] = particleStartIndex;
  for (var i = 0u; i < dispatchCount; i = i + 1u) {
    var groupCount = ParticleDispatchSize;
    if (countResidual != 0u && i == dispatchCount - 1u) { groupCount = countResidual; }
    var td : BukkitThreadData;
    td.rangeStart = particleStartIndex + i * ParticleDispatchSize;
    td.rangeCount = groupCount;
    td.bukkitX = id.x;
    td.bukkitY = id.y;
    g_bukkitThreadData[i + dispatchStartIndex] = td;
  }
}

//!kernel bukkitInsert
@group(0) @binding(0) var<uniform> g_simConstants : SimConstants;
@group(0) @binding(1) var<storage> g_particleCount : array<u32>;
@group(0) @binding(2) var<storage, read_write> g_particleInsertCounters : array<atomic<u32>>;
@group(0) @binding(3) var<storage> g_particles : array<Particle>;
@group(0) @binding(4) var<storage, read_write> g_particleData : array<u32>;
@group(0) @binding(5) var<storage> g_bukkitIndexStart : array<u32>;
@compute @workgroup_size(64, 1, 1)
fn main(@builtin(global_invocation_id) id : vec3u) {
  if (id.x >= g_particleCount[0]) { return; }
  let particle = g_particles[id.x];
  if (particle.enabled == 0.0) { return; }
  let particleBukkit = positionToBukkitId(particle.position);
  if (particleBukkit.x < 0 || particleBukkit.y < 0 ||
      u32(particleBukkit.x) >= g_simConstants.bukkitCountX ||
      u32(particleBukkit.y) >= g_simConstants.bukkitCountY) { return; }
  let bukkitIndex = bukkitAddressToIndex(vec2u(particleBukkit), g_simConstants.bukkitCountX);
  let startIdx = g_bukkitIndexStart[bukkitIndex];
  let counter = atomicAdd(&g_particleInsertCounters[bukkitIndex], 1u);
  g_particleData[counter + startIdx] = id.x;
}

//!kernel clearRegion
@group(0) @binding(0) var<uniform> g_simConstants : SimConstants;
@group(0) @binding(1) var<storage> g_particleCount : array<u32>;
@group(0) @binding(2) var<storage, read_write> g_particles : array<Particle>;
@group(0) @binding(3) var<storage> g_clearMask : array<u32>;
@group(0) @binding(4) var<storage, read_write> g_freeIndices : array<atomic<i32>>;
@compute @workgroup_size(64, 1, 1)
fn main(@builtin(global_invocation_id) id : vec3u) {
  if (id.x >= g_particleCount[0]) { return; }
  var p = g_particles[id.x];
  if (p.enabled == 0.0) { return; }
  let cell = vec2i(floor(p.position));
  if (cell.x < 0 || cell.y < 0 ||
      cell.x >= i32(g_simConstants.gridSizeX) || cell.y >= i32(g_simConstants.gridSizeY)) {
    return;
  }
  // マスクはやる気ビンで作られる。材質は全粒子で共通なので空間の判定だけ
  let m = g_clearMask[u32(cell.y) * g_simConstants.gridSizeX + u32(cell.x)];
  if (m != 0u) {
    p.enabled = 0.0;
    g_particles[id.x] = p;
    let freeIndex = atomicAdd(&g_freeIndices[0], 1);
    if (freeIndex >= 0) { atomicStore(&g_freeIndices[1u + u32(freeIndex)], i32(id.x)); }
  }
}

//!kernel transform
@group(0) @binding(0) var<uniform> g_simConstants : SimConstants;
@group(0) @binding(1) var<storage> g_particleCount : array<u32>;
@group(0) @binding(2) var<storage, read_write> g_particles : array<Particle>;
@compute @workgroup_size(64, 1, 1)
fn main(@builtin(global_invocation_id) id : vec3u) {
  if (id.x >= g_particleCount[0]) { return; }
  var p = g_particles[id.x];
  if (p.enabled == 0.0) { return; }
  // 相転移の from / to / 上限 y は SimConstants のマウス欄に相乗りしている
  if (p.material != g_simConstants.mousePosX) { return; }
  if (p.position.y >= g_simConstants.mouseVelX) { return; }
  p.material = g_simConstants.mousePosY;
  p.F = kIdentity;        // 今の形をそのまま新しい安静形状にする（凍結が映える）
  p.liquidDensity = 1.0;
  p.logJp = 1.0;
  g_particles[id.x] = p;
}

//!kernel emit
@group(0) @binding(0) var<uniform> g_simConstants : SimConstants;
@group(0) @binding(1) var<storage, read_write> g_particleCount : array<atomic<u32>>;
@group(0) @binding(2) var<storage, read_write> g_particles : array<Particle>;
@group(0) @binding(3) var<storage> g_shapes : array<SimShape>;
@group(0) @binding(4) var<storage, read_write> g_freeIndices : array<atomic<i32>>;
@group(0) @binding(5) var<storage> g_grid : array<i32>;

fn createParticle(position : vec2f, material : f32, mass : f32, volume : f32) -> Particle {
  var p = Particle(vec2f(0.0), vec2f(0.0), vec4f(0.0), vec4f(0.0),
                   0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0);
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

fn addParticle(position : vec2f, material : f32, volume : f32, density : f32, jitterScale : f32) {
  var particleIndex = 0u;
  var freeIndexSlot = atomicAdd(&g_freeIndices[0], -1);
  freeIndexSlot = freeIndexSlot - 1;
  if (freeIndexSlot >= 0) {
    particleIndex = u32(atomicLoad(&g_freeIndices[u32(freeIndexSlot) + 1u]));
  } else {
    particleIndex = atomicAdd(&g_particleCount[0], 1u);
  }
  let jitterX = pcgHash(particleIndex);
  let jitterY = pcgHash(u32(position.x * position.y * 100.0));
  let jitter = vec2f(-0.25, -0.25) +
    0.5 * vec2f(f32(jitterX % 10u) / 10.0, f32(jitterY % 10u) / 10.0);
  let newParticle = createParticle(position + jitter * jitterScale, material,
                                   volume * density, volume);
  // [1] は maxParticles。原典は無制限前提だがここは容量を守る
  if (particleIndex < atomicLoad(&g_particleCount[1])) {
    g_particles[particleIndex] = newParticle;
  }
}

@compute @workgroup_size(8, 8, 1)
fn main(@builtin(global_invocation_id) id : vec3u) {
  let gridSize = vec2u(g_simConstants.gridSizeX, g_simConstants.gridSizeY);
  if (!insideGuardian(id.xy, gridSize, GuardianSize + 1u)) { return; }

  let pos = vec2f(id.xy);
  let weightInfo = quadraticWeightInit(pos);
  let nearestCell = vec2i(weightInfo.cellIndex) + vec2i(1, 1);
  let nearestCellVolume = decodeFixedPoint(
    g_grid[gridVertexIndex(vec2u(nearestCell), gridSize) + 3u],
    g_simConstants.fixedPointMultiplier);

  for (var shapeIndex = 0u; shapeIndex < g_simConstants.shapeCount; shapeIndex = shapeIndex + 1u) {
    let shape = g_shapes[shapeIndex];
    let isEmitter = (shape.functionality == ShapeFunctionEmit);
    let isInitialEmitter = (shape.functionality == ShapeFunctionInitialEmit);
    if (!(isEmitter || isInitialEmitter)) { continue; }
    if (isEmitter && shape.emitMaterial == MaterialLiquid && nearestCellVolume > 1.5) { continue; }

    let ppc = g_simConstants.particlesPerCellAxis;
    let volumePerParticle = 1.0 / f32(ppc * ppc);
    let c = collide(shape, pos);
    if (c.collides) {
      // 除数 0 のガード。HLSL 側はゼロ除算で GPU フォルトするので同じ形にしてある
      var emitEvery = 0u;
      if (shape.emissionRate > 0.0) {
        emitEvery = u32(1.0 / (shape.emissionRate * g_simConstants.deltaTime));
      }
      for (var i = 0u; i < ppc; i = i + 1u) {
        for (var j = 0u; j < ppc; j = j + 1u) {
          let hashCodeX = pcgHash(id.x * ppc + i);
          let hashCodeY = pcgHash(id.y * ppc + j);
          let hashCode = pcgHash(hashCodeX + hashCodeY);
          let emitTurn = isEmitter && emitEvery != 0u &&
                         (0u == ((hashCode + g_simConstants.simFrame) % emitEvery));
          let emitInitial = isInitialEmitter && (g_simConstants.simFrame == 0u);
          let emitPos = pos + vec2f(f32(i), f32(j)) / f32(ppc);
          if (emitInitial || emitTurn) {
            addParticle(emitPos, shape.emitMaterial, volumePerParticle, 1.0, 1.0 / f32(ppc));
          }
        }
      }
    }
  }
}
