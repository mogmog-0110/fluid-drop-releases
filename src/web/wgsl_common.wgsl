// PB-MPM の共通宣言。すべてのコンピュートカーネルの前に連結する。
//
// electronicarts/pbmpm の WGSL 原典を DirectX へ移したものを、再び WGSL へ
// 戻したもの。数式は原典と同じ。Fruit-Drop が足したのは worldYaruki と
// meltSettle の 2 つだけ。2x2 行列を vec4f で持つのは、CPU 側の CpuParticle と
// 1 バイトも違わない並びにするため。列優先で (m00, m01, m10, m11)。

struct SimConstants {
  gridSizeX : u32,
  gridSizeY : u32,
  deltaTime : f32,
  mouseActivation : f32,
  mousePosX : f32,
  mousePosY : f32,
  mouseVelX : f32,
  mouseVelY : f32,
  mouseFunction : f32,
  elasticityRatio : f32,
  gravityStrength : f32,
  liquidRelaxation : f32,
  elasticRelaxation : f32,
  liquidViscosity : f32,
  fixedPointMultiplier : u32,
  useGridVolumeForLiquid : u32,
  particlesPerCellAxis : u32,
  frictionAngle : f32,
  plasticity : f32,
  mouseRadius : f32,
  shapeCount : u32,
  simFrame : u32,
  bukkitCount : u32,
  bukkitCountX : u32,
  bukkitCountY : u32,
  iteration : u32,
  iterationCount : u32,
  borderFriction : f32,
  worldYaruki : f32,
  meltSettle : f32,
};

const ParticleDispatchSize : u32 = 64u;
const GridDispatchSize : u32 = 8u;
const BukkitSize : u32 = 6u;
const BukkitHaloSize : u32 = 1u;
const GuardianSize : u32 = 3u;
const MaterialLiquid : f32 = 0.0;
const MaterialElastic : f32 = 1.0;
const MaterialSand : f32 = 2.0;
const MaterialVisco : f32 = 3.0;
const ShapeTypeBox : f32 = 0.0;
const ShapeTypeCircle : f32 = 1.0;
const ShapeFunctionEmit : f32 = 0.0;
const ShapeFunctionCollider : f32 = 1.0;
const ShapeFunctionDrain : f32 = 2.0;
const ShapeFunctionInitialEmit : f32 = 3.0;
const MouseFunctionPush : f32 = 0.0;
const MouseFunctionGrab : f32 = 1.0;

struct Particle {
  position : vec2f,
  displacement : vec2f,
  F : vec4f,
  D : vec4f,
  liquidDensity : f32,
  mass : f32,
  material : f32,
  volume : f32,
  lambda : f32,
  logJp : f32,
  enabled : f32,
  pad : f32,
};

struct SimShape {
  position : vec2f,
  halfSize : vec2f,
  radius : f32,
  rotation : f32,
  functionality : f32,
  shapeType : f32,
  emitMaterial : f32,
  emissionRate : f32,
  emissionSpeed : f32,
  padding : f32,
};

struct BukkitThreadData {
  rangeStart : u32,
  rangeCount : u32,
  bukkitX : u32,
  bukkitY : u32,
};

fn gridVertexIndex(gv : vec2u, gs : vec2u) -> u32 { return 4u * (gv.y * gs.x + gv.x); }
fn decodeFixedPoint(fp : i32, mul : u32) -> f32 { return f32(fp) / f32(mul); }
fn encodeFixedPoint(f : f32, mul : u32) -> i32 { return i32(f * f32(mul)); }
fn divUp(n : u32, d : u32) -> u32 { return (n + d - 1u) / d; }

fn m2Mul(m : vec4f, v : vec2f) -> vec2f {
  return vec2f(m.x * v.x + m.z * v.y, m.y * v.x + m.w * v.y);
}
fn m2MulM(a : vec4f, b : vec4f) -> vec4f {
  let c0 = m2Mul(a, vec2f(b.x, b.y));
  let c1 = m2Mul(a, vec2f(b.z, b.w));
  return vec4f(c0.x, c0.y, c1.x, c1.y);
}
fn m2T(m : vec4f) -> vec4f { return vec4f(m.x, m.z, m.y, m.w); }
fn m2Det(m : vec4f) -> f32 { return m.x * m.w - m.y * m.z; }
fn m2Tr(m : vec4f) -> f32 { return m.x + m.w; }
fn m2Rot(th : f32) -> vec4f { let c = cos(th); let s = sin(th); return vec4f(c, s, -s, c); }
fn m2Inv(m : vec4f) -> vec4f { return (1.0 / m2Det(m)) * vec4f(m.w, -m.y, -m.z, m.x); }
fn m2Outer(x : vec2f, y : vec2f) -> vec4f {
  return vec4f(x.x * y.x, x.y * y.x, x.x * y.y, x.y * y.y);
}
fn m2Diag(d : vec2f) -> vec4f { return vec4f(d.x, 0.0, 0.0, d.y); }
const kIdentity : vec4f = vec4f(1.0, 0.0, 0.0, 1.0);

struct SvdResult { U : vec4f, Sigma : vec2f, Vt : vec4f };

// Pedro Gimeno の 2x2 SVD（原典 matrix.inc のまま）。
// atan2(0,0) は HLSL では未定義で NaN を返し、無変形 F=I で踏むと弾性体が
// 凍る。WGSL は 0 を返すので、DirectX 側でも 0 に倒すガードが入っている。
// 両者を同じ挙動にするため、ここでも同じガードを残す。
fn svd2(m : vec4f) -> SvdResult {
  let E = (m.x + m.w) * 0.5;
  let F = (m.x - m.w) * 0.5;
  let G = (m.y + m.z) * 0.5;
  let H = (m.y - m.z) * 0.5;
  let Q = sqrt(E * E + H * H);
  let R = sqrt(F * F + G * G);
  let sx = Q + R;
  let sy = Q - R;
  var a1 = 0.0;
  if (abs(F) + abs(G) > 1e-12) { a1 = atan2(G, F); }
  var a2 = 0.0;
  if (abs(E) + abs(H) > 1e-12) { a2 = atan2(H, E); }
  let theta = (a2 - a1) * 0.5;
  let phi = (a2 + a1) * 0.5;
  var r : SvdResult;
  r.U = m2Rot(phi);
  r.Sigma = vec2f(sx, sy);
  r.Vt = m2Rot(theta);
  return r;
}

fn projectInsideGuardian(p : vec2f, gs : vec2u, guardian : f32) -> vec2f {
  let cmin = vec2f(guardian, guardian);
  let cmax = vec2f(gs) - vec2f(guardian, guardian) - vec2f(1.0, 1.0);
  return clamp(p, cmin, cmax);
}
fn insideGuardian(id : vec2u, gs : vec2u, guardian : u32) -> bool {
  if (id.x <= guardian) { return false; }
  if (id.x >= gs.x - guardian - 1u) { return false; }
  if (id.y <= guardian) { return false; }
  if (id.y >= gs.y - guardian - 1u) { return false; }
  return true;
}

struct QuadraticWeightInfo { w0 : vec2f, w1 : vec2f, w2 : vec2f, cellIndex : vec2f };
fn pow2v(x : vec2f) -> vec2f { return x * x; }
fn quadraticWeightInit(position : vec2f) -> QuadraticWeightInfo {
  let rdp = floor(position);
  let offset = (position - rdp) - 0.5;
  var r : QuadraticWeightInfo;
  r.w0 = 0.5 * pow2v(0.5 - offset);
  r.w1 = 0.75 - pow2v(offset);
  r.w2 = 0.5 * pow2v(0.5 + offset);
  r.cellIndex = rdp - 1.0;
  return r;
}
fn weightAxis(wi : QuadraticWeightInfo, i : i32, axis : i32) -> f32 {
  var w = wi.w2;
  if (i == 0) { w = wi.w0; } else if (i == 1) { w = wi.w1; }
  if (axis == 0) { return w.x; }
  return w.y;
}

fn bukkitAddressToIndex(address : vec2u, countX : u32) -> u32 {
  return address.y * countX + address.x;
}
fn positionToBukkitId(position : vec2f) -> vec2i {
  return vec2i(floor(position / f32(BukkitSize)));
}

struct CollideResult {
  collides : bool,
  penetration : f32,
  normal : vec2f,
  pointOnCollider : vec2f,
};
fn collide(shape : SimShape, pos : vec2f) -> CollideResult {
  var r = CollideResult(false, 0.0, vec2f(0.0), vec2f(0.0));
  if (shape.shapeType == ShapeTypeCircle) {
    let offset = shape.position - pos;
    let offsetLen = length(offset);
    var inv = 0.0;
    if (offsetLen != 0.0) { inv = 1.0 / offsetLen; }
    let nrm = offset * inv;
    r.collides = (offsetLen <= shape.radius);
    r.penetration = -(offsetLen - shape.radius);
    r.normal = nrm;
    r.pointOnCollider = shape.position + nrm * shape.radius;
  } else if (shape.shapeType == ShapeTypeBox) {
    let offset = pos - shape.position;
    let R = m2Rot(shape.rotation / 180.0 * 3.14159);
    let rotOffset = m2Mul(R, offset);
    let sx = sign(rotOffset.x);
    let sy = sign(rotOffset.y);
    let penetration = -(abs(rotOffset) - shape.halfSize);
    var sel = vec2f(sx, 0.0);
    if (penetration.y < penetration.x) { sel = vec2f(0.0, sy); }
    let nrm = m2Mul(m2T(R), sel);
    let minPen = min(penetration.x, penetration.y);
    let pointOnBox = shape.position +
      m2Mul(m2T(R), clamp(rotOffset, -shape.halfSize, shape.halfSize));
    r.collides = (minPen > 0.0);
    r.penetration = minPen;
    r.normal = -nrm;
    r.pointOnCollider = pointOnBox;
  }
  return r;
}

fn pcgHash(inputValue : u32) -> u32 {
  let state = inputValue * 747796405u + 2891336453u;
  let word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
  return (word >> 22u) ^ word;
}

// ── 描画パスが共有する定数と色 ──
// DirectX 版は VS_SPLAT / VS_SPLAT_PT / VS_GRAIN に同じ色表を 3 回書いていた。
// こちらでは 1 つにまとめてある。コンピュート側からは使わない。

struct RenderConstants {
  gridSizeX : f32,
  gridSizeY : f32,
  radiusCells : f32,
  maskF : f32,       // 材質ビットマスク
  timeF : f32,
  worldW : f32,
  pad0 : f32,
  pad1 : f32,
};

struct SplatOut {
  @builtin(position) pos : vec4f,
  @location(0) uv : vec2f,
  @location(1) col : vec3f,
  @location(2) mf : vec2f,   // x=水密度 y=ゼリー密度
};

fn matColor(m : f32) -> vec3f {
  if (m == 1.0) { return vec3f(0.22, 0.72, 0.34); }  // ゼリー
  if (m == 2.0) { return vec3f(0.88, 0.66, 0.20); }  // 砂
  if (m == 3.0) { return vec3f(0.78, 0.36, 0.82); }  // 粘性体
  return vec3f(0.20, 0.44, 0.86);                    // 水
}

// ミノ種を 4 色へ落とす。色そろえ消去が成立する色数まで圧縮してある。
// 7 は灰（再結晶で固まったブロック）で、種別 0-6 の外に置いてある。
// 白地に置くので、元のパステルより明度を落として彩度を上げてある
fn pieceColor(tIn : u32) -> vec3f {
  if (tIn >= 7u) { return vec3f(0.46, 0.49, 0.55); }
  let t = tIn & 3u;
  if (t == 0u) { return vec3f(0.16, 0.60, 0.82); }  // ソーダ
  if (t == 1u) { return vec3f(0.93, 0.66, 0.14); }  // レモン
  if (t == 2u) { return vec3f(0.90, 0.31, 0.50); }  // いちご
  return vec3f(0.26, 0.70, 0.38);                   // メロン
}

// 4 頂点のトライアングルストリップで 1 枚の四角を張る
fn quadCorner(vid : u32) -> vec2f {
  var c = vec2f(-1.0, -1.0);
  if ((vid & 1u) != 0u) { c.x = 1.0; }
  if ((vid & 2u) != 0u) { c.y = 1.0; }
  return c;
}

fn offscreen() -> SplatOut {
  return SplatOut(vec4f(9.0, 9.0, 9.0, 1.0), vec2f(0.0), vec3f(0.0), vec2f(0.0));
}
