//!kernel composite
// しきい値合成。蓄積したメタボール密度を読んで、相ごとの質感を付けて画面へ出す。
// DirectX 版の PS_COMP をそのまま写したもの。

struct CompConstants {
  flash : f32,
  shakeX : f32,
  shakeY : f32,
  timeF : f32,
  dangerY : f32,
  gridXf : f32,
  gridYf : f32,
  gameOverF : f32,
  worldW : f32,
  fieldOffX : f32, // フィールドの左上。C++ の kFieldOffX / kFieldOffY
  fieldOffY : f32,
  dangerF : f32,   // 1 = 危険。盤面の縁だけが淡く反応する
};

@group(0) @binding(0) var<uniform> rc : CompConstants;
@group(0) @binding(1) var acc : texture_2d<f32>;   // rgb=色×密度 a=密度
@group(0) @binding(2) var macc : texture_2d<f32>;  // x=水密度 y=ゼリー密度

struct CompOut { @builtin(position) pos : vec4f };

@vertex
fn vsMain(@builtin(vertex_index) vid : u32) -> CompOut {
  var x = -1.0;
  var y = 1.0;
  if (vid == 1u) { x = 3.0; }
  if (vid == 2u) { y = -3.0; }
  return CompOut(vec4f(x, y, 0.0, 1.0));
}

@fragment
fn fsMain(i : CompOut) -> @location(0) vec4f {
  // 組み込みの position はウィンドウ座標。フィールドの左上を引いて蓄積
  // テクスチャの座標にする
  let px = vec2i(i.pos.xy) - vec2i(i32(rc.fieldOffX), i32(rc.fieldOffY)) +
           vec2i(i32(rc.shakeX), i32(rc.shakeY));
  let a = textureLoad(acc, px, 0);
  let mw = textureLoad(macc, px, 0).xy;
  let dim = vec2f(textureDimensions(acc));

  // ── 背景: 縦グラデ + 壁 + 危険ライン ──
  var cellF = vec2f(px) / dim * vec2f(rc.gridXf, rc.gridYf);
  cellF.y = rc.gridYf - cellF.y; // 格子座標は下が 0
  // 紙のような明るい地。奥ほどわずかに沈めて奥行きだけ残す
  var bg = mix(vec3f(0.972, 0.972, 0.968), vec3f(0.906, 0.906, 0.918),
               cellF.y / rc.gridYf);
  // フィールド境界。kFieldX0=6 / 幅 60 セル / 床 = guardian+1 = 4 と同期
  let inField = (cellF.x >= 6.0 && cellF.x < 66.0 && cellF.y >= 4.0);
  if (!inField) {
    bg = vec3f(0.858, 0.858, 0.872); // 壁と床は一段落とす
    // 危険ラインは引かない代わりに、積み上がったときだけ縁が反応する。
    // 平常時は何も出ないので、静かなまま機能する
    if (rc.dangerF > 0.0) {
      bg = mix(bg, vec3f(0.86, 0.30, 0.36),
               rc.dangerF * (0.28 + 0.16 * sin(rc.timeF * 4.0)));
    }
  }
  // フィールド背景は無地のグラデーションだけにする。格子や柄はゴーストやミノと
  // 混ざって視認性を落とす。プレイの主役はブロックの側。
  // 危険ラインも引かない。積み上がりは盤面そのもので分かる

  var col = bg;
  if (a.a > 0.55) {
    let aN = max(a.a, 1e-4);
    var body = a.rgb / aN;
    let waterF = clamp(mw.x / aN, 0.0, 1.0);
    let jellyF = clamp(mw.y / aN, 0.0, 1.0);
    // 凍結帯ほどベタ塗りを強める。溶解中は混色のにじみを残す
    let blocky = clamp((rc.worldW - 0.50) / 0.05, 0.0, 1.0);
    // パレットスナップ。本体色を最も近いキャンディ色へ吸着して、粒子由来の
    // 中間調ノイズをつぶす。溶解中は混色も味なので弱める
    var pal = array<vec3f, 5>(
      vec3f(0.16, 0.60, 0.82), vec3f(0.93, 0.66, 0.14),
      vec3f(0.90, 0.31, 0.50), vec3f(0.26, 0.70, 0.38),
      vec3f(0.46, 0.49, 0.55));
    var bestD = 1e9;
    var palIdx = 0;
    for (var pi = 0; pi < 5; pi = pi + 1) {
      let dc = body - pal[pi];
      let d2 = dot(dc, dc);
      if (d2 < bestD) { bestD = d2; palIdx = pi; }
    }
    body = mix(body, pal[palIdx], 0.45 + 0.40 * blocky);

    // 密度勾配からスクリーンスペースの擬似法線を作る
    let gx = textureLoad(acc, px + vec2i(2, 0), 0).a - textureLoad(acc, px - vec2i(2, 0), 0).a;
    let gy = textureLoad(acc, px + vec2i(0, 2), 0).a - textureLoad(acc, px - vec2i(0, 2), 0).a;
    let N = normalize(vec3f(-gx, -gy, 0.9));
    let L = normalize(vec3f(-0.35, -0.6, 0.7)); // 画面の上方から。画素の y は下向き
    let diff = clamp(dot(N, L), 0.0, 1.0);
    let Hv = normalize(L + vec3f(0.0, 0.0, 1.0));
    // フラットな 2 値セル + 紫へ転ぶ色トレス影 + 硬い白ハイライト
    // 影は紫へ転がしつつ、明るい地では実際に暗くしないと形が読めない
    let shadowTint = vec3f(0.86, 0.82, 1.00);
    var lit = body * shadowTint * 0.74;
    if (diff > 0.45) { lit = body; }
    let specRaw = pow(clamp(dot(N, Hv), 0.0, 1.0), 24.0) *
                  (0.3 + 0.5 * waterF + 0.7 * jellyF);
    var spec = 0.0;
    if (specRaw > 0.18) { spec = 0.16; } // 白地では加算を控える
    var shaded = lit + vec3f(spec);
    if (a.a >= 0.88 && a.a < 1.20 && diff > 0.62) {
      shaded = mix(shaded, vec3f(1.0, 1.0, 1.0), 0.28); // セル画の艶 = 縁の白リム
    }

    // ── 固体（カチカチ）相: ガラス飴の硬い光沢 ──
    // 表面シェーディングだけ。セル周期の模様は作らない（格子ノイズになる）
    let solidF = blocky * (1.0 - waterF) * clamp(1.0 - jellyF * 1.6, 0.0, 1.0);
    if (solidF > 0.01 && palIdx != 4 && a.a >= 0.88) {
      let ndh = clamp(dot(N, Hv), 0.0, 1.0);
      let glint = pow(ndh, 64.0);  // 鋭い白グリント（飴の点ツヤ）
      let sheen = pow(ndh, 10.0);  // 広い柔らかな艶
      shaded = shaded + (glint * 0.30 + sheen * 0.09) * solidF;
      let fres = pow(1.0 - clamp(N.z, 0.0, 1.0), 2.5); // 縁が光を拾う
      shaded = shaded + fres * 0.14 * solidF * vec3f(1.0, 0.98, 1.0);
      // 硬い相は鮮やかに。飴や宝石らしさを出すため彩度を少し上げる
      let lum = dot(shaded, vec3f(0.299, 0.587, 0.114));
      shaded = mix(shaded, vec3f(lum) + (shaded - vec3f(lum)) * 1.18, solidF);
    }

    // ── ゼリー相: ぷにぷに・半透明グミ ──
    // 固体の硬い点グリントと対比させ、広くぼやけた艶と光漏れとリムを足す
    if (jellyF > 0.01 && palIdx != 4 && a.a >= 0.88) {
      let ndh = clamp(dot(N, Hv), 0.0, 1.0);
      let sheen = pow(ndh, 8.0) * 0.17;
      shaded = shaded + sheen * jellyF * vec3f(1.0, 1.0, 1.02);
      // 光が内部を透け抜ける近似。光の側で本体色を明るい方へ押す
      let sssLit = clamp(diff * 1.4, 0.0, 1.0);
      let subsurface = body * vec3f(1.28, 1.20, 1.16);
      shaded = mix(shaded, subsurface, sssLit * jellyF * 0.28);
      let rimJ = pow(1.0 - clamp(N.z, 0.0, 1.0), 3.0); // 丸い縁が光を散らす
      shaded = shaded + rimJ * 0.09 * jellyF * mix(vec3f(1.0, 0.95, 1.0), body, 0.5);
    }

    // ── 液体相: 湿った輝きとゆらめき ──
    // 透明感は下の alphaM が担う。ここは点光沢と時間揺らぎだけ
    if (waterF > 0.01 && palIdx != 4 && a.a >= 0.88) {
      let ndh = clamp(dot(N, Hv), 0.0, 1.0);
      let sparkle = pow(ndh, 48.0) * 0.22;
      let ripple = sin(N.x * 14.0 + rc.timeF * 4.5) * sin(N.y * 11.0 + rc.timeF * 3.1);
      let shimmer = pow(clamp(ndh + ripple * 0.06, 0.0, 1.0), 32.0) * 0.09;
      shaded = shaded + (sparkle + shimmer) * waterF;
    }

    if (palIdx == 4 && a.a >= 0.88) {
      // 灰のブロック。市松 + 斜めの筋 + ヘアライン光沢
      let bid = floor(cellF / 6.0);
      shaded = shaded * (1.0 - fract((bid.x + bid.y) * 0.5) * 0.06);
      if (fract((cellF.x + cellF.y) * 0.14) < 0.06) { shaded = shaded * 0.88; }
      shaded = shaded - 0.06 * pow(clamp(sin(cellF.y * 3.1) * 0.5 + 0.5, 0.0, 1.0), 6.0);
    }
    if (a.a < 0.88) { shaded = vec3f(0.52, 0.47, 0.62); } // 輪郭はやわらかい紫
    let alphaM = mix(0.97, 0.74, waterF); // 水は背景が透ける
    col = mix(bg, shaded, alphaM);
  }
  col = col + vec3f(rc.flash) * 0.35; // 白地では閃光も控えめに
  // ゲームオーバーは全体を赤暗く沈める（脈動する）
  col = mix(col, vec3f(0.62, 0.16, 0.20),
            rc.gameOverF * (0.45 + 0.1 * sin(rc.timeF * 2.0)));
  return vec4f(col, 1.0);
}
