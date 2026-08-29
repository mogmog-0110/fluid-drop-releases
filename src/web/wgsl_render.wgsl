//!kernel splatParticle
@group(0) @binding(0) var<uniform> rc : RenderConstants;
@group(0) @binding(1) var<storage> parts : array<Particle>;

@vertex
fn vsMain(@builtin(vertex_index) vid : u32, @builtin(instance_index) iid : u32) -> SplatOut {
  let p = parts[iid];
  let mask = u32(rc.maskF);
  if (p.enabled == 0.0 || ((1u << u32(p.material)) & mask) == 0u) { return offscreen(); }

  let gridSizeF = vec2f(rc.gridSizeX, rc.gridSizeY);
  let c = quadCorner(vid);
  let center = p.position / gridSizeF * 2.0 - 1.0;
  let r = rc.radiusCells / gridSizeF * 2.0;

  var o : SplatOut;
  o.pos = vec4f(center + c * r, 0.0, 1.0);
  o.uv = c;
  if (p.material == 1.0) {
    // 色はミノ種の 4 色。やる気が下がると色味を残したまま水っぽく薄まり、
    // シェーディング（透け・光沢）も一律に水へ寄る
    let base = pieceColor(u32(p.pad));
    let wv = clamp(rc.worldW, 0.0, 1.0);
    o.col = mix(mix(base, vec3f(0.30, 0.48, 0.76), 0.55), base, wv);
    o.mf = vec2f(1.0 - wv, wv);
  } else {
    o.col = matColor(p.material);
    var water = 0.0;
    if (p.material == 0.0) { water = 1.0; }
    o.mf = vec2f(water, 0.0);
  }
  return o;
}

struct SplatTargets {
  @location(0) acc : vec4f,
  @location(1) mat : vec4f,
};

@fragment
fn fsMain(i : SplatOut) -> SplatTargets {
  var w = clamp(1.0 - length(i.uv), 0.0, 1.0);
  w = w * w;
  return SplatTargets(vec4f(i.col * w, w), vec4f(i.mf * w, 0.0, 0.0));
}

//!kernel splatPoint
@group(0) @binding(0) var<uniform> rc : RenderConstants;
@group(0) @binding(1) var<storage> pts : array<vec4f>;

// 落下中のピース・発光・着地パフ。xy=セル z=材質 w=ミノ種
@vertex
fn vsMain(@builtin(vertex_index) vid : u32, @builtin(instance_index) iid : u32) -> SplatOut {
  let p = pts[iid];
  let mask = u32(rc.maskF);
  if (((1u << u32(p.z)) & mask) == 0u) { return offscreen(); }

  let gridSizeF = vec2f(rc.gridSizeX, rc.gridSizeY);
  let c = quadCorner(vid);
  let center = p.xy / gridSizeF * 2.0 - 1.0;
  let r = rc.radiusCells / gridSizeF * 2.0;

  var o : SplatOut;
  o.pos = vec4f(center + c * r, 0.0, 1.0);
  o.uv = c;
  if (p.z >= 4.0) {
    o.col = vec3f(1.9, 1.9, 1.7); // 発光。白地なので控えめに
    o.mf = vec2f(0.0, 0.0);
  } else {
    let base = pieceColor(u32(p.w));
    let wv = clamp(rc.worldW, 0.0, 1.0);
    o.col = mix(mix(base, vec3f(0.30, 0.48, 0.76), 0.55), base, wv);
    o.mf = vec2f(1.0 - wv, wv);
  }
  return o;
}

struct SplatTargets {
  @location(0) acc : vec4f,
  @location(1) mat : vec4f,
};

@fragment
fn fsMain(i : SplatOut) -> SplatTargets {
  var w = clamp(1.0 - length(i.uv), 0.0, 1.0);
  w = w * w;
  return SplatTargets(vec4f(i.col * w, w), vec4f(i.mf * w, 0.0, 0.0));
}

//!kernel grainParticle
@group(0) @binding(0) var<uniform> rc : RenderConstants;
@group(0) @binding(1) var<storage> parts : array<Particle>;

struct GrainOut {
  @builtin(position) pos : vec4f,
  @location(0) col : vec3f,
};

// 砂はメタボールにせず粒のまま描く。radiusCells をそのまま辺の長さに使う
@vertex
fn vsMain(@builtin(vertex_index) vid : u32, @builtin(instance_index) iid : u32) -> GrainOut {
  let p = parts[iid];
  let mask = u32(rc.maskF);
  if (p.enabled == 0.0 || ((1u << u32(p.material)) & mask) == 0u) {
    return GrainOut(vec4f(9.0, 9.0, 9.0, 1.0), vec3f(0.0));
  }
  let gridSizeF = vec2f(rc.gridSizeX, rc.gridSizeY);
  let c = quadCorner(vid);
  let center = p.position / gridSizeF * 2.0 - 1.0;
  let r = rc.radiusCells / gridSizeF * 2.0;
  var o : GrainOut;
  o.pos = vec4f(center + c * r, 0.0, 1.0);
  let h = fract(sin(f32(iid) * 12.9898) * 43758.5453); // 粒ごとの明度ゆらぎ
  o.col = matColor(p.material) * (0.75 + 0.5 * h);
  return o;
}

@fragment
fn fsMain(i : GrainOut) -> @location(0) vec4f {
  return vec4f(i.col, 1.0);
}

//!kernel grainPoint
@group(0) @binding(0) var<uniform> rc : RenderConstants;
@group(0) @binding(1) var<storage> pts : array<vec4f>;

struct GrainOut {
  @builtin(position) pos : vec4f,
  @location(0) col : vec3f,
};

@vertex
fn vsMain(@builtin(vertex_index) vid : u32, @builtin(instance_index) iid : u32) -> GrainOut {
  let p = pts[iid];
  let mask = u32(rc.maskF);
  if (((1u << u32(p.z)) & mask) == 0u) {
    return GrainOut(vec4f(9.0, 9.0, 9.0, 1.0), vec3f(0.0));
  }
  let gridSizeF = vec2f(rc.gridSizeX, rc.gridSizeY);
  let c = quadCorner(vid);
  let center = p.xy / gridSizeF * 2.0 - 1.0;
  let r = rc.radiusCells / gridSizeF * 2.0;
  var o : GrainOut;
  o.pos = vec4f(center + c * r, 0.0, 1.0);
  if (p.z >= 4.0) {
    o.col = vec3f(1.9, 1.9, 1.7); // 発光。白地なので控えめに
  } else {
    let base = pieceColor(u32(p.w));
    let wv = clamp(rc.worldW, 0.0, 1.0);
    o.col = mix(mix(base, vec3f(0.30, 0.48, 0.76), 0.55), base, wv);
  }
  return o;
}

@fragment
fn fsMain(i : GrainOut) -> @location(0) vec4f {
  return vec4f(i.col, 1.0);
}

//!kernel ghostBox
// ゴーストピースの枠。rect = (中心 xy, 半径 xy) をクリップ空間で受ける
struct BoxConstants { rect : vec4f, color : vec4f };
@group(0) @binding(0) var<uniform> bc : BoxConstants;

struct BoxOut {
  @builtin(position) pos : vec4f,
  @location(0) uv : vec2f,
};

@vertex
fn vsMain(@builtin(vertex_index) vid : u32) -> BoxOut {
  let c = quadCorner(vid);
  return BoxOut(vec4f(bc.rect.xy + c * bc.rect.zw, 0.0, 1.0), c);
}

@fragment
fn fsFill(i : BoxOut) -> @location(0) vec4f {
  return vec4f(bc.color.rgb, 1.0);
}

@fragment
fn fsFrame(i : BoxOut) -> @location(0) vec4f {
  let edge = max(abs(i.uv.x), abs(i.uv.y));
  if (edge < 0.88) { discard; } // 細枠だけ。中身は材質の描画が担う
  return vec4f(bc.color.rgb * 1.4, 1.0);
}
