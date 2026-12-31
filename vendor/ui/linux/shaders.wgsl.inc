// Owned WGSL shaders for ui on Linux (libs/ui/linux/shaders.wgsl.inc), the port of mac/shaders.metal.inc:
// - Instanced 80-byte QuadInst: continuous squircle corners, crisp 1px borders,
//   Wallace analytical Gaussian box shadows (polynomial erf), rounded clip, Jimenez dither.
// - Instanced 32-byte GlyphInst: FreeType R8 4-subpixel-bin atlas with linear-premultiplied blend.
// - Instanced 64-byte StrokeInst: quadratic Bezier and circle-arc distance fields, an arc-length
//   window with a feathered tail, dashes, and round caps, so a canvas line is one instance.
// - Instanced 64-byte ImageInst: an uploaded RGBA8 texture stretched over a rect, clipped and tinted.
// The structs below are mac/ui_types.h (derived from libs/ui/gpu_abi.blood) byte for byte, with
// each f16x4 read as two u32 halves and each f16x2 as one u32, since storage buffers here carry no
// f16. Colours arrive linear and premultiplied; the sRGB target encodes them.

struct QuadInst {
    rect: vec4<f32>,
    clip: vec4<f32>,
    kind: u32,
    flags: u32,
    radii: vec2<u32>,
    border: vec2<u32>,
    fill: vec2<u32>,
    second_ink: vec2<u32>,
    shadow: vec2<u32>,
}

struct TriInst {
    a: vec2<f32>,
    b: vec2<f32>,
    c: vec2<f32>,
    ink_a: vec2<u32>,
    ink_b: vec2<u32>,
    ink_c: vec2<u32>,
    info: vec4<u32>,
}

struct GlyphInst {
    pos: vec2<f32>,
    color: vec2<u32>,
    size: u32,
    uv_pos: u32,
    uv_size: u32,
    clip_ix: u32,
}

// meta in ui_types.h; meta is a reserved word in WGSL.
struct StrokeInst {
    ctrl: vec4<f32>,
    end_w: vec4<f32>,
    arc: vec2<u32>,
    ink: vec2<u32>,
    info: vec4<u32>,
}

struct ImageInst {
    rect: vec4<f32>,
    clip: vec4<f32>,
    uv: vec4<f32>,
    tint: vec2<u32>,
    image: u32,
    flags: u32,
}

struct FrameUniforms {
    viewport_pt: vec2<f32>,
    scale: f32,
    frame_ix: u32,
}

struct ClipRect {
    rect: vec4<f32>,
    radii: vec4<f32>,
}

@group(0) @binding(0) var<uniform> u: FrameUniforms;
@group(0) @binding(1) var<storage, read> quads: array<QuadInst>;
@group(0) @binding(2) var<storage, read> glyphs: array<GlyphInst>;
@group(0) @binding(3) var<storage, read> clips: array<ClipRect>;
@group(0) @binding(4) var<storage, read> strokes: array<StrokeInst>;
@group(0) @binding(5) var<storage, read> images: array<ImageInst>;
@group(0) @binding(6) var atlas: texture_2d<f32>;
@group(0) @binding(7) var atlas_samp: sampler;
@group(0) @binding(9) var<uniform> target_px: vec2<f32>;
@group(1) @binding(0) var image_tex: texture_2d<f32>;
@group(1) @binding(1) var image_samp: sampler;

fn f16x4(v: vec2<u32>) -> vec4<f32> {
    return vec4<f32>(unpack2x16float(v.x), unpack2x16float(v.y));
}

fn to_ndc(pt: vec2<f32>) -> vec4<f32> {
    let vp = max(u.viewport_pt, vec2<f32>(1.0));
    return vec4<f32>((pt.x / vp.x) * 2.0 - 1.0, 1.0 - (pt.y / vp.y) * 2.0, 0.0, 1.0);
}

// Derive logical point coordinates from the rasterized fragment position instead of
// barycentrically interpolated vertex attributes, matching mac/shaders.metal.inc so
// every primitive sharing a pixel center evaluates the exact same pt.
fn frag_pt(pos: vec2<f32>) -> vec2<f32> {
    let s = max(u.scale, 1e-4);
    let vp = max(u.viewport_pt, vec2<f32>(1.0));
    let px = max(target_px, vec2<f32>(1.0));
    return select((pos * vp) / px, pos / s, px == vp * s);
}

// Direct half-open corner bounds [x0, x1) x [y0, y1) for sharp axis-aligned quads,
// avoiding center +/- half_sz rounding drift and 1px overlap or gap seams.
fn sharp_fill_cov(r: vec4<f32>, pt: vec2<f32>) -> f32 {
    let inside = pt.x >= r.x && pt.x < r.x + r.z && pt.y >= r.y && pt.y < r.y + r.w;
    return select(0.0, 1.0, inside);
}

// Per-instance scissor clip in points: all-zero is none; half-open prevents boundary overlap.
fn clipped(c: vec4<f32>, pt: vec2<f32>) -> bool {
    if (all(c == vec4<f32>(0.0))) { return false; }
    return !(c.z > 0.0) || !(c.w > 0.0) ||
        pt.x < c.x || pt.x >= c.x + c.z || pt.y < c.y || pt.y >= c.y + c.w;
}

// Exact 4-corner CSG intersection clip coverage in [0, 1].
// All-zero rect is unclipped (1.0); max(radii) <= 0.01 keeps the exact AABB fast path (0 or 1).
// Inherited radii are never shrunk to the sub-rect, avoiding bleed on short lines/nested clips
// and eliminating midline discontinuities when r_i > min(w, h) * 0.5.
fn clip_coverage(cr: ClipRect, pt: vec2<f32>, aa: f32) -> f32 {
    let c = cr.rect;
    if (all(c == vec4<f32>(0.0))) { return 1.0; }
    let x0 = c.x;
    let y0 = c.y;
    let x1 = c.x + c.z;
    let y1 = c.y + c.w;
    if (!(c.z > 0.0 && c.w > 0.0 && c.z < 1e9 && c.w < 1e9) ||
        !(pt.x >= x0 && pt.x <= x1 && pt.y >= y0 && pt.y <= y1)) {
        return 0.0;
    }
    let tl = select(0.0, cr.radii.x, cr.radii.x > 0.01 && cr.radii.x < 1e9);
    let tr = select(0.0, cr.radii.y, cr.radii.y > 0.01 && cr.radii.y < 1e9);
    let br = select(0.0, cr.radii.z, cr.radii.z > 0.01 && cr.radii.z < 1e9);
    let bl = select(0.0, cr.radii.w, cr.radii.w > 0.01 && cr.radii.w < 1e9);
    let max_r = max(max(tl, tr), max(br, bl));
    if (max_r <= 0.01) { return select(0.0, 1.0, pt.x < x1 && pt.y < y1); }
    let qbox = vec2<f32>(max(x0 - pt.x, pt.x - x1), max(y0 - pt.y, pt.y - y1));
    var d = length(max(qbox, vec2<f32>(0.0))) + min(max(qbox.x, qbox.y), 0.0);
    if (tl > 0.0 && pt.x < x0 + tl && pt.y < y0 + tl) { d = max(d, length(pt - vec2<f32>(x0 + tl, y0 + tl)) - tl); }
    if (tr > 0.0 && pt.x > x1 - tr && pt.y < y0 + tr) { d = max(d, length(pt - vec2<f32>(x1 - tr, y0 + tr)) - tr); }
    if (br > 0.0 && pt.x > x1 - br && pt.y > y1 - br) { d = max(d, length(pt - vec2<f32>(x1 - br, y1 - br)) - br); }
    if (bl > 0.0 && pt.x < x0 + bl && pt.y > y1 - bl) { d = max(d, length(pt - vec2<f32>(x0 + bl, y1 - bl)) - bl); }
    return clamp(0.5 - d / (2.0 * aa), 0.0, 1.0);
}

// Abramowitz & Stegun 7.1.26 polynomial erf (max error < 1.5e-7) for Wallace analytical box shadows.
fn poly_erf(x: f32) -> f32 {
    let s = sign(x);
    let a = abs(x);
    let t = 1.0 / (1.0 + 0.3275911 * a);
    let y = 1.0 - (((((1.061405429 * t - 1.453152027) * t) + 1.421413741) * t - 0.284496736) * t + 0.254829592) * t * exp(-a * a);
    return s * y;
}

// Analytical Gaussian-convolved rounded box shadow. Straight edges stay flush with the box
// (half-plane erf at signed distance d); rounded corners add a 3-point tangential Gauss-Hermite
// curvature correction for the corner arc, smoothed into the straight-edge segments.
fn shadow_rounded_box(p: vec2<f32>, half_size: vec2<f32>, r: f32, sigma: f32, sharp: bool) -> f32 {
    let s = max(sigma * 0.5, 0.5);
    let inv_s = 1.0 / (1.41421356 * s);
    let qa = abs(p);
    // Sharp rectangle: exact separable Wallace convolution across the entire quad.
    if (sharp) {
        let gx = 0.5 * (poly_erf((half_size.x - qa.x) * inv_s) + poly_erf((half_size.x + qa.x) * inv_s));
        let gy = 0.5 * (poly_erf((half_size.y - qa.y) * inv_s) + poly_erf((half_size.y + qa.y) * inv_s));
        return clamp(gx * gy, 0.0, 1.0);
    }
    let rad = clamp(r, 0.0, min(half_size.x, half_size.y));
    let q = qa - (half_size - vec2<f32>(rad));
    let qp = max(q, vec2<f32>(0.0));
    let d = length(qp) + min(max(q.x, q.y), 0.0) - rad;
    let base = 0.5 * (1.0 - poly_erf(d * inv_s));
    let delta = 3.0 * s * s / (2.0 * max(rad, 1e-3));
    let arc = 0.6666667 * base + 0.3333333 * (0.5 * (1.0 - poly_erf((d + delta) * inv_s)));
    var corner_w = 0.0;
    if (q.x > 0.0 && q.y > 0.0) {
        corner_w = 1.0;
    } else if (q.y > 0.0) {
        corner_w = clamp(0.5 + q.x * (0.5 / s), 0.0, 1.0);
    } else if (q.x > 0.0) {
        corner_w = clamp(0.5 + q.y * (0.5 / s), 0.0, 1.0);
    }
    return clamp(mix(base, arc, corner_w), 0.0, 1.0);
}

// Continuous Apple-style squircle SDF: gentle p=2.7 superellipse for cards/panes, blending
// smoothly to a true circular arc (p=2.0) by rad >= 0.95 * min_half so pills/switches stay round.
fn sdf_rrect(p: vec2<f32>, half_size: vec2<f32>, r: f32, squircle: bool) -> f32 {
    let min_half = min(half_size.x, half_size.y);
    let rad = min(r, min_half);
    let q = abs(p) - (half_size - vec2<f32>(rad));
    let qp = max(q, vec2<f32>(0.0));
    var outer: f32;
    if (squircle && rad > 1.5 && rad < min_half * 0.95 && qp.x > 0.0 && qp.y > 0.0) {
        let ratio = rad / max(min_half, 1e-4);
        let exp_p = mix(2.7, 2.0, smoothstep(0.55, 0.95, ratio));
        let n = qp / rad;
        outer = pow(pow(n.x, exp_p) + pow(n.y, exp_p), 1.0 / exp_p) * rad;
    } else {
        outer = length(qp);
    }
    return outer + min(max(q.x, q.y), 0.0) - rad;
}

// Selects the quadrant corner radius for p from (TL, TR, BR, BL) = (x, y, z, w).
fn quad_corner_radius(p: vec2<f32>, r: vec4<f32>) -> f32 {
    let pair = select(r.xw, r.yz, p.x > 0.0);
    return max(select(pair.x, pair.y, p.y > 0.0), 0.0);
}

fn shadow_corner_radius(sp: vec2<f32>, r: vec4<f32>, sigma: f32) -> f32 {
    let s = max(sigma * 0.5, 0.5);
    let tx = smoothstep(-s, s, sp.x);
    let ty = smoothstep(-s, s, sp.y);
    let top_r = mix(max(r.x, 0.0), max(r.y, 0.0), tx);
    let bot_r = mix(max(r.w, 0.0), max(r.z, 0.0), tx);
    return mix(top_r, bot_r, ty);
}

// Jimenez interleaved gradient noise (sub-LSB triangular dither against 8-bit banding).
fn ign_dither(pixel_pos: vec2<f32>) -> f32 {
    let n = fract(52.9829189 * fract(dot(pixel_pos, vec2<f32>(0.06711056, 0.00583715))));
    return (n - 0.5) / 255.0;
}

// Scale linear-space IGN dither by the local inverse sRGB OETF derivative (dL/dE) so noise
// stays within +-0.5 sRGB LSB across the ramp instead of amplifying by 12.92x near black.
fn ign_dither_srgb(pixel_pos: vec2<f32>, premul: vec4<f32>) -> vec3<f32> {
    let d = ign_dither(pixel_pos);
    let unpre = premul.rgb / max(premul.a, 1e-6);
    let slope = clamp(2.27488 * pow(max(unpre, vec3<f32>(0.0031308)), vec3<f32>(7.0 / 12.0)),
                      vec3<f32>(1.0 / 12.92), vec3<f32>(1.0));
    return max(premul.rgb + d * slope * premul.a, vec3<f32>(0.0));
}

struct QuadVOut {
    @builtin(position) pos: vec4<f32>,
    @location(0) pt: vec2<f32>,
    @location(1) @interpolate(flat) iid: u32,
}

@vertex
fn quad_vs(@builtin(vertex_index) vid: u32, @builtin(instance_index) iid: u32) -> QuadVOut {
    let q = quads[iid];
    let sh = f16x4(q.shadow);
    // Only a plain rect casts a shadow: a glass quad keeps its rim light in the shadow lanes.
    let pad = select(1.5, sh.x * 2.4 + abs(sh.y) + 2.0, q.kind == 0u && sh.x > 0.01 && sh.w > 0.001);
    let lo = q.rect.xy - vec2<f32>(pad);
    let hi = q.rect.xy + q.rect.zw + vec2<f32>(pad);
    var corners = array<vec2<f32>, 6>(
        vec2<f32>(lo.x, lo.y), vec2<f32>(hi.x, lo.y), vec2<f32>(lo.x, hi.y),
        vec2<f32>(hi.x, lo.y), vec2<f32>(hi.x, hi.y), vec2<f32>(lo.x, hi.y),
    );
    var out: QuadVOut;
    out.pt = corners[vid];
    out.pos = to_ndc(out.pt);
    out.iid = iid;
    return out;
}

@fragment
fn quad_fs(in: QuadVOut) -> @location(0) vec4<f32> {
    let q = quads[in.iid];
    let fill = f16x4(q.fill);
    let aa = 0.5 / max(u.scale, 1.0);
    let pt = frag_pt(in.pos.xy);
    var clip_cov = 1.0;
    if ((q.flags & 32u) != 0u) {
        let cslot = q.flags >> 16u;
        if (cslot >= arrayLength(&clips)) { discard; }
        clip_cov = clip_coverage(clips[cslot], pt, aa);
        if (clip_cov <= 0.0005) { discard; }
    } else if (clipped(q.clip, pt)) {
        discard;
    }
    let half_sz = q.rect.zw * 0.5;
    let p = pt - (q.rect.xy + half_sz);
    let r4 = f16x4(q.radii);
    let rad = quad_corner_radius(p, r4);
    let max_rad = max(max(r4.x, r4.y), max(r4.z, r4.w));
    let d = sdf_rrect(p, half_sz, rad, (q.flags & 1u) != 0u);
    var fill_cov = clamp(0.5 - d / (2.0 * aa), 0.0, 1.0);
    if (max_rad <= 0.01) {
        fill_cov = sharp_fill_cov(q.rect, pt);
    }
    // Vibrancy hole (kind 1): handled via vibrancy_fs + vibrancy_pso; discard zero-cov fallback here.
    if (q.kind == 1u) {
        let vc = fill_cov * clip_cov;
        if (vc <= 0.0005) { discard; }
        return fill * vc;
    }
    // Radial Gaussian glow (kind 4): rect = center/half-extents, fill = peak premul linear sRGB, shadow.x = sigma.
    if (q.kind == 4u) {
        let ur = p / max(half_sz, vec2<f32>(1e-4));
        let d2 = dot(ur, ur);
        if (d2 >= 1.0) { discard; }
        let s0 = f16x4(q.shadow).x;
        let sigma = select(0.45, s0, s0 > 0.01);
        let k = 0.5 / (sigma * sigma);
        let edge = exp(-k);
        let fall = clamp((exp(-k * d2) - edge) / max(1.0 - edge, 1e-5), 0.0, 1.0) * (1.0 - d2);
        let out_col = fill * (fall * clip_cov);
        if (out_col.a <= 0.0005) { discard; }
        return vec4<f32>(ign_dither_srgb(in.pos.xy, out_col), out_col.a);
    }
    // Glass (kind 2 a surface, kind 3 a pill), lit as mac/shaders.metal.inc lights it. border: rim width,
    // glow spread, glow strength; shadow: rim sheen, corner catch-light, top-down wash.
    if (q.kind == 2u || q.kind == 3u) {
        if (fill_cov <= 0.0005) { discard; }
        let rim = f16x4(q.border);
        let lit = f16x4(q.shadow);
        let rim_ink = f16x4(q.second_ink);
        let pill = q.kind == 3u;
        // A C-infinity smooth two-sided outward normal inside the rounded rect (max_rad prevents midline steps on asymmetric radii).
        let k = min(vec2<f32>(max(max_rad * 1.25, 12.0)), max(half_sz * 0.85, vec2<f32>(2.0)));
        let d_pos = max(half_sz - p, vec2<f32>(0.0));
        let d_neg = max(half_sz + p, vec2<f32>(0.0));
        let raw_n = exp(-d_pos / k) - exp(-d_neg / k);
        let n = raw_n / sqrt(dot(raw_n, raw_n) + 0.015);
        let top_light = clamp(-n.y, 0.0, 1.0);
        let bot_bounce = clamp(n.y, 0.0, 1.0);
        let diag_tl = pow(clamp(dot(n, normalize(vec2<f32>(-0.65, -0.76))), 0.0, 1.0), 2.1);
        let diag_br = pow(clamp(dot(n, normalize(vec2<f32>(0.65, 0.76))), 0.0, 1.0), 2.4);
        // The highlight takes the rim's hue at full brightness: white when the rim is neutral.
        var hi = vec3<f32>(1.0);
        if (rim_ink.w > 0.0005) {
            let unpre = clamp(rim_ink.rgb / max(rim_ink.w, 0.0005), vec3<f32>(0.0), vec3<f32>(1.0));
            hi = unpre / max(max(unpre.r, unpre.g), max(unpre.b, 0.001));
        }
        var col = fill * fill_cov;
        if (lit.z > 0.0005) {
            // Cap the e-fold in points so a tall sheet is lit no deeper than a button.
            let wash_span = min(max(q.rect.w, 1.0) / 5.2, 6.0);
            let sheen = exp(-max(pt.y - q.rect.y, 0.0) / wash_span) * lit.z * fill_cov;
            col = vec4<f32>(col.rgb + hi * sheen, clamp(col.a + sheen * 0.4, 0.0, 1.0));
        }
        if (rim.z > 0.0005) {
            let fresnel = exp(-max(-d, 0.0) / (max(rim.y, 1.0) * 0.36)) * fill_cov;
            let dir_w = select(0.72 + 0.28 * top_light + 0.14 * bot_bounce + lit.y * (0.25 * diag_tl + 0.18 * diag_br), 0.45 + 0.65 * top_light, pill);
            let g = fresnel * rim.z * dir_w;
            let gc = vec4<f32>(hi * g, clamp(g * 0.82, 0.0, 0.88));
            col = gc + col * (1.0 - gc.a);
        }
        let ring = clamp(fill_cov - clamp(0.5 - (d + max(rim.x, 0.5)) / (2.0 * aa), 0.0, 1.0), 0.0, 1.0);
        if (ring > 0.0005 && rim_ink.w > 0.0005) {
            let rim_w = select(0.45 + 0.55 * top_light + 0.25 * bot_bounce + lit.x * (0.35 * diag_tl + 0.22 * diag_br), 0.30 + 0.85 * top_light, pill);
            var bc = rim_ink * (ring * rim_w);
            if ((q.flags & 16u) == 0u && rim.w > 0.0005) {
                let prism = rim.w * ring * (0.35 + 0.65 * (diag_tl + diag_br));
                let disp = vec3<f32>(clamp(-n.x, 0.0, 1.0), clamp(abs(n.y), 0.0, 1.0) * 0.5, clamp(n.x, 0.0, 1.0));
                bc = vec4<f32>(bc.rgb + disp * (prism * 0.35), bc.a);
            }
            col = bc + col * (1.0 - clamp(bc.a, 0.0, 1.0));
        }
        col = col * clip_cov;
        if (col.a <= 0.0005) { discard; }
        return vec4<f32>(ign_dither_srgb(in.pos.xy, col), col.a);
    }
    // Rounded 2-stop linear gradient (kind 5): fill -> second_ink, shadow.x > 0.5 vertical,
    // border.x + shadow.y optional inner rim.
    if (q.kind == 5u) {
        if (fill_cov <= 0.0005) { discard; }
        let gsh = f16x4(q.shadow);
        let gb = f16x4(q.border);
        let tx = clamp((pt.x - q.rect.x) / max(q.rect.z, 1.0), 0.0, 1.0);
        let ty = clamp((pt.y - q.rect.y) / max(q.rect.w, 1.0), 0.0, 1.0);
        let t = select(tx, ty, gsh.x > 0.5);
        let grad = mix(fill, f16x4(q.second_ink), t);
        var ra = 0.0;
        if (gb.x > 0.01 && gsh.y > 0.001) {
            let ring = clamp(fill_cov - clamp(0.5 - (d + gb.x) / (2.0 * aa), 0.0, 1.0), 0.0, 1.0);
            ra = clamp(gsh.y * ring, 0.0, 1.0);
        }
        let gcol = (vec4<f32>(ra, ra, ra, ra) + grad * max(fill_cov - ra, 0.0)) * clip_cov;
        if (gcol.a <= 0.0005) { discard; }
        return vec4<f32>(ign_dither_srgb(in.pos.xy, gcol), gcol.a);
    }
    // 1. Wallace analytical Gaussian box shadow (exterior only; box covers its own shadow).
    var out_col = vec4<f32>(0.0);
    let shadow = f16x4(q.shadow);
    let has_shadow = shadow.x > 0.01 && shadow.w > 0.001 && fill_cov < 1.0;
    if (has_shadow) {
        let sp = p - vec2<f32>(0.0, shadow.y);
        out_col = vec4<f32>(0.0, 0.0, 0.0, shadow_rounded_box(sp, half_sz, shadow_corner_radius(sp, r4, shadow.x), shadow.x, max_rad <= 0.01) * shadow.w);
    }
    // 2. Partition the shared outer SDF coverage between border ring, interior fill, and exterior
    //    shadow so outer AA is never double-counted and translucent fills stay unshadowed.
    var bc = vec4<f32>(0.0);
    let bw = f16x4(q.border).x;
    let ink = f16x4(q.second_ink);
    if (bw > 0.01 && ink.w > 0.001) {
        let inner_cov = clamp(0.5 - (d + bw) / (2.0 * aa), 0.0, 1.0);
        bc = ink * clamp(fill_cov - inner_cov, 0.0, 1.0);
    }
    let quad_col = bc + fill * max(fill_cov - bc.a, 0.0);
    out_col = quad_col + out_col * (1.0 - fill_cov);
    out_col = out_col * clip_cov;
    if (out_col.a <= 0.0005) { discard; }
    // A constant fill has no ramp to band; dither only where the shadow ramp is visible.
    if (has_shadow) {
        out_col = vec4<f32>(ign_dither_srgb(in.pos.xy, out_col), out_col.a);
    }
    return out_col;
}

// Vibrancy hole punch (kind 1): clears premultiplied RGB and alpha by (1 - fill_cov) under
// vibrancy_pso (Zero, OneMinusSrcAlpha) so whatever lies behind the surface shows through cleanly.
@fragment
fn vibrancy_fs(in: QuadVOut) -> @location(0) vec4<f32> {
    let q = quads[in.iid];
    let pt = frag_pt(in.pos.xy);
    let aa = 0.5 / max(u.scale, 1.0);
    var clip_cov = 1.0;
    if ((q.flags & 32u) != 0u) {
        let cslot = q.flags >> 16u;
        if (cslot >= arrayLength(&clips)) { discard; }
        clip_cov = clip_coverage(clips[cslot], pt, aa);
        if (clip_cov <= 0.0005) { discard; }
    } else if (clipped(q.clip, pt)) {
        discard;
    }
    let half_sz = q.rect.zw * 0.5;
    let p = pt - (q.rect.xy + half_sz);
    let r4 = f16x4(q.radii);
    let rad = quad_corner_radius(p, r4);
    let max_rad = max(max(r4.x, r4.y), max(r4.z, r4.w));
    let d = sdf_rrect(p, half_sz, rad, (q.flags & 1u) != 0u);
    var fill_cov = clamp(0.5 - d / (2.0 * aa), 0.0, 1.0);
    if (max_rad <= 0.01) {
        fill_cov = sharp_fill_cov(q.rect, pt);
    }
    fill_cov = fill_cov * clip_cov;
    if (fill_cov <= 0.0005) { discard; }
    return vec4<f32>(0.0, 0.0, 0.0, fill_cov);
}

struct GlyphVOut {
    @builtin(position) pos: vec4<f32>,
    @location(0) uv: vec2<f32>,
    @location(1) pt: vec2<f32>,
    @location(2) @interpolate(flat) color: vec4<f32>,
    @location(3) @interpolate(flat) clip_ix: u32,
    // The pixel's place in the glyph's bitmap, in texels from its top left.
    @location(4) cell: vec2<f32>,
    // How far right of and below the pixel grid the glyph sits, 0..1 pixels: zero for text at rest.
    @location(5) @interpolate(flat) frac: vec2<f32>,
    @location(6) @interpolate(flat) size: vec2<f32>,
}

// Corner vid of the two triangles (0,0) (1,0) (0,1) and (1,0) (1,1) (0,1) covering a unit square.
fn unit_quad(vid: u32) -> vec2<f32> {
    return vec2<f32>(f32((0x1Au >> vid) & 1u), f32((0x34u >> vid) & 1u));
}

@vertex
fn glyph_vs(@builtin(vertex_index) vid: u32, @builtin(instance_index) iid: u32) -> GlyphVOut {
    let g = glyphs[iid];
    let o = unit_quad(vid);
    // Text at rest sits on whole pixels, where px0 is g.pos and frac and grow are zero. A run in
    // motion (TextRun.shift) sits between pixels: its quad stays on the grid, a pixel wider and
    // taller, and glyph_fs moves the coverage by frac inside it.
    let px0 = floor(g.pos);
    let frac = g.pos - px0;
    let grow = ceil(frac);
    let sz = unpack2x16float(g.size);
    let uvs = unpack2x16float(g.uv_size);
    var out: GlyphVOut;
    out.cell = o * sz + o * grow;
    out.pt = (px0 + out.cell) / max(u.scale, 1e-4);
    out.pos = to_ndc(out.pt);
    out.uv = unpack2x16float(g.uv_pos) + o * uvs + o * grow * (uvs / max(sz, vec2<f32>(1.0)));
    out.color = f16x4(g.color);
    out.clip_ix = g.clip_ix;
    out.frac = frac;
    out.size = sz;
    return out;
}

fn txb_srgb_encode(l: f32) -> f32 {
    return select(1.055 * pow(max(l, 0.0031308), 1.0 / 2.4) - 0.055, l * 12.92, l <= 0.0031308);
}

fn txb_srgb_decode(c: f32) -> f32 {
    return select(pow(max(c + 0.055, 0.09545) / 1.055, 2.4), c / 12.92, c <= 0.04045);
}

fn txb_srgb_cov(a: f32, ink_lin: f32, ink_srgb: f32, bg_srgb: f32) -> f32 {
    let bg_lin = txb_srgb_decode(bg_srgb);
    let denom = ink_lin - bg_lin;
    if (abs(denom) < 0.02) { return a; }
    let target_lin = txb_srgb_decode(mix(bg_srgb, ink_srgb, a));
    return clamp((target_lin - bg_lin) / denom, 0.0, 1.0);
}

// Linear-light *_sRGB coverage transfer (matches mac/shaders.metal.inc): analytical IEC 61966-2-1
// sRGB-blend inverse across light backdrops (pol == 1) and dark backdrops (pol == 2).
fn txb_text_coverage(cov: f32, luminance: f32, pol: u32) -> f32 {
    let a = clamp(cov, 0.0, 1.0);
    let ink_lin = clamp(luminance, 0.0, 1.0);
    let ink_srgb = txb_srgb_encode(ink_lin);
    if (pol == 1u) { return txb_srgb_cov(a, ink_lin, ink_srgb, 0.94); }
    if (pol == 2u) { return txb_srgb_cov(a, ink_lin, ink_srgb, 0.06); }
    let t = smoothstep(0.35, 0.65, ink_srgb);
    return mix(txb_srgb_cov(a, ink_lin, ink_srgb, 0.94), txb_srgb_cov(a, ink_lin, ink_srgb, 0.06), t);
}

@fragment
fn glyph_fs(in: GlyphVOut) -> @location(0) vec4<f32> {
    var coverage_scale = 1.0;
    let pol = in.clip_ix >> 30u;
    let slot = in.clip_ix & 0xFFFFu;
    if (slot < arrayLength(&clips)) {
        let pt = frag_pt(in.pos.xy);
        let cr = clips[slot];
        let cc = clip_coverage(cr, pt, 0.5 / max(u.scale, 1.0));
        if (cc <= 0.0005) { discard; }
        coverage_scale = cc;
        let box = cr.rect;
        let feather = (in.clip_ix >> 16u) & 0x3FFFu;
        if (feather != 0u) {
            let edge = min(pt.y - box.y, box.y + box.w - pt.y);
            coverage_scale = coverage_scale * clamp(edge * (64.0 / f32(feather)), 0.0, 1.0);
        }
    }
    var cov = textureSampleLevel(atlas, atlas_samp, in.uv, 0.0).r;
    if (in.frac.x > 0.0 || in.frac.y > 0.0) {
        // The glyph is frac of a pixel right of and below this pixel grid, so each pixel takes its
        // own texel and the ones to the left and above, weighted by frac: the bitmap moved by a
        // fraction of a pixel. A texel outside the glyph's own bitmap counts as empty, whatever
        // the atlas holds there.
        let texel = 1.0 / vec2<f32>(textureDimensions(atlas));
        let here = step(in.cell, in.size);
        let back = step(vec2<f32>(1.0), in.cell);
        let c00 = cov * here.x * here.y;
        let c10 = textureSampleLevel(atlas, atlas_samp, in.uv - vec2<f32>(texel.x, 0.0), 0.0).r * back.x * here.y;
        let c01 = textureSampleLevel(atlas, atlas_samp, in.uv - vec2<f32>(0.0, texel.y), 0.0).r * here.x * back.y;
        let c11 = textureSampleLevel(atlas, atlas_samp, in.uv - texel, 0.0).r * back.x * back.y;
        cov = mix(mix(c00, c10, in.frac.x), mix(c01, c11, in.frac.x), in.frac.y);
    }
    if (cov <= 0.002) { discard; }
    // Unpremultiply the linear run colour to judge polarity, then apply polarity-aware coverage.
    let lin = in.color;
    let alpha = max(lin.a, 1e-6);
    let luminance = clamp(dot(lin.rgb / alpha, vec3<f32>(0.2126, 0.7152, 0.0722)), 0.0, 1.0);
    let boosted = txb_text_coverage(cov, luminance, pol) * coverage_scale;
    if (boosted <= 0.002) { discard; }
    return lin * boosted;
}

struct StrokeVOut {
    @builtin(position) pos: vec4<f32>,
    @location(0) pt: vec2<f32>,
    @location(1) @interpolate(flat) iid: u32,
}

// One stroke instance covers its curve's bounding box plus a point of feather; the fragment shader
// keeps only what lies within half_width of the centre line and inside the arc window.
@vertex
fn stroke_vs(@builtin(vertex_index) vid: u32, @builtin(instance_index) iid: u32) -> StrokeVOut {
    let s = strokes[iid];
    let pad = s.end_w.z + 2.0;
    var lo: vec2<f32>;
    var hi: vec2<f32>;
    if (s.info.w == 2u) {
        let r = s.end_w.x + pad;
        lo = s.ctrl.xy - vec2<f32>(r);
        hi = s.ctrl.xy + vec2<f32>(r);
    } else {
        lo = min(s.ctrl.xy, min(s.ctrl.zw, s.end_w.xy)) - vec2<f32>(pad);
        hi = max(s.ctrl.xy, max(s.ctrl.zw, s.end_w.xy)) + vec2<f32>(pad);
    }
    var corners = array<vec2<f32>, 6>(
        vec2<f32>(lo.x, lo.y), vec2<f32>(hi.x, lo.y), vec2<f32>(lo.x, hi.y),
        vec2<f32>(hi.x, lo.y), vec2<f32>(hi.x, hi.y), vec2<f32>(lo.x, hi.y),
    );
    var out: StrokeVOut;
    out.pt = corners[vid];
    out.pos = to_ndc(out.pt);
    out.iid = iid;
    return out;
}

fn bezier_at(p0: vec2<f32>, p1: vec2<f32>, p2: vec2<f32>, t: f32) -> vec2<f32> {
    let m = 1.0 - t;
    return m * m * p0 + 2.0 * m * t * p1 + t * t * p2;
}

// The t on a quadratic Bezier nearest p, by five Newton steps from the midpoint.
fn bezier_t(p: vec2<f32>, p0: vec2<f32>, p1: vec2<f32>, p2: vec2<f32>) -> f32 {
    var t = 0.5;
    for (var i = 0; i < 5; i = i + 1) {
        let m = 1.0 - t;
        let db = 2.0 * m * (p1 - p0) + 2.0 * t * (p2 - p1);
        t = clamp(t - dot(bezier_at(p0, p1, p2, t) - p, db) / (dot(db, db) + 1e-5), 0.0, 1.0);
    }
    return t;
}

// Antiderivative of sqrt(u^2 + d2) for exact quadratic Bezier arc length (factor of 2 cancels).
fn bezier_speed_int(x: f32, d2: f32, eps: f32) -> f32 {
    let r = sqrt(x * x + d2);
    var lt = 0.0;
    if (d2 > eps) {
        lt = d2 * sign(x) * log(max((abs(x) + r) / sqrt(d2), 1.0));
    }
    return 0.5 * (x * r + lt);
}

// Half-arc-length integral int_0^t |a + x*b| dx where a = p1 - p0, b = p0 - 2*p1 + p2.
fn bezier_arc_len(a: vec2<f32>, b: vec2<f32>, t: f32) -> f32 {
    let c2 = dot(a, a);
    let a2 = dot(b, b);
    if (a2 <= 1e-4 * c2) { return t * length(a + (0.5 * t) * b); }
    let sa = sqrt(a2);
    let u0 = dot(a, b) / sa;
    let u1 = u0 + sa * t;
    let d2 = max(c2 - u0 * u0, 0.0);
    let eps = 1e-10 * max(c2, a2);
    return max((bezier_speed_int(u1, d2, eps) - bezier_speed_int(u0, d2, eps)) / sa, 0.0);
}

// Safeguarded Newton inversion of normalized arc length s_norm in (0, 1) to parameter t.
fn bezier_t_for_s(a: vec2<f32>, b: vec2<f32>, total: f32, s_norm: f32) -> f32 {
    if (s_norm <= 0.0 || s_norm >= 1.0 || total <= 1e-6) { return s_norm; }
    let goal = s_norm * total;
    var lo = 0.0;
    var hi = 1.0;
    var t = s_norm;
    for (var i = 0; i < 6; i = i + 1) {
        let err = bezier_arc_len(a, b, t) - goal;
        if (abs(err) <= 1e-5 * total) { return t; }
        if (err < 0.0) { lo = t; } else { hi = t; }
        let spd = length(a + t * b);
        let mid = 0.5 * (lo + hi);
        let cand = select(mid, t - err / spd, spd > 1e-5);
        t = select(mid, cand, cand > lo && cand < hi);
    }
    return t;
}

// >>> BloodDraw
// BloodDraw: wet blood. Not part of upstream `ui`. Generated from vendor/ui/blood.shader by
// tools/shader.py, which writes the same code for Vulkan, Metal and Direct3D. Edit that file.
//
// A StrokeInst whose kind is 16 or more carries one of these surfaces:
//
//   16 ink    a stroke of liquid    ctrl p0, control   end_w p1, widest half, start along
//                                   arc half at p0, half at p1, wetness, ends (1 first, 2 last)
//   17 film   a worn-edged film     ctrl lo, hi        end_w touched point, pad, seconds since
//                                   arc edge wear, height, lean of the light x, y
//   18 drop   one hanging drop      as film
//   19 mist   the page behind       ctrl lo, hi        arc strength, grain, -, -
//
// Each one gives a height field. Its slope is the normal, and `wet_light` does the optics:
// absorption in the depth (Beer-Lambert), a refracted glow on the side away from the light, and
// the Fresnel reflection of a dark room with one soft window and one strip lamp.

fn bl_hash(p: vec2<f32>) -> f32 {
    var q: vec3<f32> = fract(vec3<f32>(p.x, p.y, p.x) * 0.1031);
    q = q + dot(q, q.yzx + 33.33);
    return fract((q.x + q.y) * q.z);
}

fn bl_noise(p: vec2<f32>) -> f32 {
    let i: vec2<f32> = floor(p);
    let f: vec2<f32> = p - i;
    let w: vec2<f32> = f * f * f * (f * (f * 6.0 - 15.0) + 10.0);
    let a: f32 = mix(bl_hash(i), bl_hash(i + vec2<f32>(1.0, 0.0)), w.x);
    let b: f32 = mix(bl_hash(i + vec2<f32>(0.0, 1.0)), bl_hash(i + vec2<f32>(1.0, 1.0)), w.x);
    return mix(a, b, w.y);
}

fn bl_fbm(p: vec2<f32>) -> f32 {
    return bl_noise(p) * 0.55 + bl_noise(p * 2.03 + vec2<f32>(17.3, 9.1)) * 0.29 + bl_noise(p * 4.11 + vec2<f32>(3.7, 41.9)) * 0.16;
}

// The room the liquid mirrors, by the slope of the surface that shows it.
fn bl_room(s: vec2<f32>) -> f32 {
    let wx: f32 = max(abs(s.x + 0.36) - 0.12, 0.0);
    let wy: f32 = max(abs(s.y + 0.46) - 0.17, 0.0);
    let window: f32 = 1.0 - smoothstep(-0.05, 0.20, sqrt(wx * wx + wy * wy));
    let off: f32 = s.x - 0.35 * s.y - 1.25;
    let lamp: f32 = exp(-40.0 * off * off) * smoothstep(-0.9, 0.4, s.y);
    let sky: f32 = 1.0 - smoothstep(-1.4, 0.9, s.y);
    return 0.03 + 0.26 * sky + 17.0 * window + 1.5 * lamp;
}

// Linear light leaving blood of color `base`, `depth` deep (1 is a full bead), where the surface
// rises by `slope`. `wet` is 0 for a dry stain and 1 for fresh blood.
fn wet_light(base: vec3<f32>, slope: vec2<f32>, depth: f32, wet: f32) -> vec3<f32> {
    let n: vec3<f32> = normalize(vec3<f32>(-slope.x, -slope.y, 1.0));
    let key: vec3<f32> = normalize(vec3<f32>(-0.50, -0.62, 0.60));
    let tint: vec3<f32> = base / max(base.r, 0.001);
    // Red light goes far in blood, green and blue do not.
    let through: vec3<f32> = exp(vec3<f32>(-0.95, -3.4, -3.0) * depth);
    // Where there is almost no blood there is almost nothing to send light back.
    let body: f32 = 0.30 + 0.70 * (1.0 - exp(-6.0 * depth));
    let lit: f32 = 0.46 + 0.62 * max(dot(n, key), 0.0);
    var c: vec3<f32> = base * through * (body * lit * 1.22);
    // Light that entered at the top left leaves at the bottom right.
    let exit: f32 = max(-dot(n.xy, key.xy), 0.0);
    c = c + tint * vec3<f32>(0.62, 0.030, 0.026) * (exit * exit * min(depth, 1.0) * (0.35 + 0.65 * wet));
    let fresnel: f32 = 0.03 + 0.97 * pow(1.0 - clamp(n.z, 0.0, 1.0), 5.0);
    c = c + vec3<f32>(1.0, 0.90, 0.86) * (bl_room(-slope) * fresnel * wet);
    return c / (1.0 + 0.22 * max(c.r - 0.8, 0.0));
}

fn bl_box(p: vec2<f32>, lo: vec2<f32>, hi: vec2<f32>, r: f32) -> f32 {
    let q: vec2<f32> = abs(p - (lo + hi) * 0.5) - (hi - lo) * 0.5 + r;
    return length(max(q, vec2<f32>(0.0, 0.0))) + min(max(q.x, q.y), 0.0) - r;
}

// Signed distance to a film, less than zero inside. The body is a smooth liquid; only its last
// half point is worn like old print, so the light on it stays calm.
fn bl_film_body(p: vec2<f32>, lo: vec2<f32>, hi: vec2<f32>, wear: f32, seed: f32) -> f32 {
    let q: vec2<f32> = p + vec2<f32>(seed * 13.7, seed * 7.3);
    let coarse: f32 = (bl_noise(q * 0.15) - 0.5) * 2.6 + (bl_noise(q * 0.40 + 5.0) - 0.5) * 0.9;
    return bl_box(p, lo + 1.6, hi - 1.6, 2.4) + coarse * wear;
}

fn bl_film_h(p: vec2<f32>, lo: vec2<f32>, hi: vec2<f32>, touch: vec2<f32>, age: f32, wear: f32, deep: f32, seed: f32) -> f32 {
    let d: f32 = max(-bl_film_body(p, lo, hi, wear, seed), 0.0);
    // Surface tension: a round lip, then a nearly level pool with slow swells.
    let lip: f32 = 1.0 - exp(-d * 0.75);
    let q: vec2<f32> = p + vec2<f32>(seed * 5.1, seed * 9.7);
    let swell: f32 = (bl_noise(q * 0.085) - 0.5) * 3.6 + (bl_noise(q * 0.19 + 7.0) - 0.5) * 0.7;
    let r: f32 = length(p - touch);
    let ring: f32 = 0.8 * exp(-3.6 * age) * sin(r * 0.45 - age * 19.0) * exp(-r * 0.035);
    return deep * (lip + (swell + ring) * smoothstep(0.0, 5.0, d) * 0.5);
}

// Half the width of a hanging drop at height `y`: a turned solid, so its light has no crease.
fn bl_drop_r(y: f32, lo: vec2<f32>, hi: vec2<f32>) -> f32 {
    let v: f32 = clamp(1.0 - 2.0 * (y - lo.y) / (hi.y - lo.y), -1.0, 1.0);
    return (hi.x - lo.x) * 0.712 * sqrt(1.0 - v * v) * pow(max((1.0 - v) * 0.5, 0.0), 0.75);
}

fn bl_drop_edge(p: vec2<f32>, lo: vec2<f32>, hi: vec2<f32>) -> f32 {
    let r: f32 = bl_drop_r(p.y, lo, hi);
    let bend: f32 = (bl_drop_r(p.y + 0.3, lo, hi) - r) / 0.3;
    return (abs(p.x - (lo.x + hi.x) * 0.5) - r) / sqrt(1.0 + bend * bend);
}

fn bl_drop_h(p: vec2<f32>, lo: vec2<f32>, hi: vec2<f32>) -> f32 {
    let r: f32 = bl_drop_r(p.y, lo, hi);
    let x: f32 = p.x - (lo.x + hi.x) * 0.5;
    return sqrt(max(r * r - x * x, 0.0));
}

// A page with blood far out of focus behind it. The strength stays under what text needs.
fn bl_mist(p: vec2<f32>, lo: vec2<f32>, hi: vec2<f32>, page: vec3<f32>, strength: f32, grain: f32, k: f32) -> vec3<f32> {
    var c: vec3<f32> = page;
    if (strength > 0.0) {
        let q: vec2<f32> = (p - lo) / 900.0;
        let sag: f32 = bl_fbm(q * vec2<f32>(1.3, 0.8) + 4.7) - 0.5;
        let m: f32 = bl_fbm(vec2<f32>(q.x * 2.7 + sag * 0.9 + 2.2, q.y * 0.62 + sag * 0.35 + 7.9));
        let fall: f32 = 1.0 - 0.55 * smoothstep(0.1, 0.9, (p.y - lo.y) / max(hi.y - lo.y, 1.0));
        c = c + vec3<f32>(0.0042, 0.0004, 0.0007) * (smoothstep(0.50, 0.86, m) * strength * fall);
        c = c + vec3<f32>(0.0060, 0.0003, 0.0006) * (smoothstep(0.64, 0.92, m) * strength * fall);
    }
    let tooth: f32 = (bl_hash(floor(p * k) + 0.5) - 0.5) * grain * (0.25 + page.r);
    return max(c + tooth, vec3<f32>(0.0, 0.0, 0.0));
}

fn bl_ink(mixed: f32, ctrl: vec4<f32>, end_w: vec4<f32>, arc: vec4<f32>, ink: vec4<f32>, p: vec2<f32>, k: f32, clip_cov: f32) -> vec4<f32> {
    // One number carries the seed and, above it, the scale of the pattern: the same for a whole stroke.
    let size: f32 = max(floor(mixed / 1024.0) / 16.0, 0.5);
    let seed: f32 = mixed - floor(mixed / 1024.0) * 1024.0;
    let p0: vec2<f32> = ctrl.xy;
    let p1: vec2<f32> = ctrl.zw;
    let p2: vec2<f32> = end_w.xy;
    let t: f32 = bezier_t(p, p0, p1, p2);
    var way: vec2<f32> = 2.0 * (1.0 - t) * (p1 - p0) + 2.0 * t * (p2 - p1);
    if (dot(way, way) < 1.0e-8) { way = p2 - p0; }
    way = way / max(length(way), 0.0001);
    let off: vec2<f32> = p - bezier_at(p0, p1, p2, t);
    let along: f32 = dot(off, way);
    // A cut end meets the next piece edge to edge; half a pixel of overlap hides the seam.
    let slack: f32 = 0.5 / k;
    let first: bool = arc.w == 1.0 || arc.w == 3.0;
    let last: bool = arc.w >= 2.0;
    if (t <= 0.0 && along < -slack && !first) { discard; }
    if (t >= 1.0 && along > slack && !last) { discard; }
    let base_half: f32 = mix(arc.x, arc.y, t);
    let walk: f32 = (end_w.w + t * length(p2 - p0) + along) / size;
    let side: f32 = sign(off.y * way.x - off.x * way.y);
    // The liquid gathers here and thins there, and its edge is not a ruler line.
    let run: f32 = bl_noise(vec2<f32>(walk * 0.17, seed * 0.37));
    let nib: f32 = 1.0 + (bl_noise(vec2<f32>(walk * 0.9, seed * 0.37 + side * 3.0 + 9.0)) - 0.5) * 0.12 + (run - 0.5) * 0.34;
    let wide: f32 = max(base_half * nib, 0.001);
    let d: f32 = length(off);
    let aa: f32 = 0.8 / k;
    let cov: f32 = clamp((wide + 0.5 * aa - d) / aa, 0.0, 1.0);
    if (cov * ink.a <= 0.002) { discard; }
    let base: vec3<f32> = ink.rgb / max(ink.a, 0.001);
    let x: f32 = min(d / wide, 0.985);
    let up: f32 = sqrt(1.0 - x * x);
    let full: f32 = 0.30 + 1.25 * run;
    let q: vec2<f32> = vec2<f32>(walk * 0.7, side * x * 1.3 + seed * 0.37) * 0.8;
    var slope: vec2<f32> = off * (-(x / up) * (0.35 + 0.55 * full) / max(d, 0.0001));
    slope = slope + vec2<f32>(bl_noise(q) - 0.5, bl_noise(q + 31.0) - 0.5) * (0.8 * up);
    // Under three pixels there is no room for a highlight. Let it melt into the color.
    let c: vec3<f32> = mix(base * 0.80, wet_light(base, slope, up * full, arc.z), smoothstep(0.7, 2.2, base_half * k));
    let a: f32 = cov * ink.a * clip_cov;
    return vec4<f32>(c * a, a);
}

// `p` is the pixel in points, `k` the pixels in a point. Color comes in and goes out linear and
// premultiplied.
fn blood_fs(kind: u32, seed: f32, ctrl: vec4<f32>, end_w: vec4<f32>, arc: vec4<f32>, ink: vec4<f32>, p: vec2<f32>, k: f32, clip_cov: f32) -> vec4<f32> {
    if (kind == 16u) { return bl_ink(seed, ctrl, end_w, arc, ink, p, k, clip_cov); }
    let base: vec3<f32> = ink.rgb / max(ink.a, 0.001);
    let lo: vec2<f32> = ctrl.xy;
    let hi: vec2<f32> = ctrl.zw;
    if (kind == 19u) {
        if (p.x < lo.x || p.y < lo.y || p.x > hi.x || p.y > hi.y) { discard; }
        return vec4<f32>(bl_mist(p, lo, hi, base, arc.x, arc.y, k) * clip_cov, clip_cov);
    }
    let aa: f32 = 0.8 / k;
    let e: f32 = 0.35;
    let px: vec2<f32> = p + vec2<f32>(e, 0.0);
    let py: vec2<f32> = p + vec2<f32>(0.0, e);
    var d: f32 = 0.0;
    var h: f32 = 0.0;
    var hx: f32 = 0.0;
    var hy: f32 = 0.0;
    var deep: f32 = 1.0;
    if (kind == 18u) {
        d = bl_drop_edge(p, lo, hi);
        h = bl_drop_h(p, lo, hi);
        hx = bl_drop_h(px, lo, hi);
        hy = bl_drop_h(py, lo, hi);
        deep = 1.0 / max((hi.x - lo.x) * 0.42, 1.0);
    } else {
        let touch: vec2<f32> = end_w.xy;
        let age: f32 = end_w.w;
        d = bl_film_body(p, lo, hi, arc.x, seed) + (bl_noise(p * 1.25 + seed) - 0.5) * 0.9 * arc.x;
        // The film runs out from where it was touched.
        if (age < 1.0) { d = max(d, length(p - touch) - age * age * 1500.0 - age * 90.0 - 4.0 + (bl_noise(p * 0.3) - 0.5) * 8.0); }
        if (d < aa) {
            h = bl_film_h(p, lo, hi, touch, age, arc.x, arc.y, seed);
            hx = bl_film_h(px, lo, hi, touch, age, arc.x, arc.y, seed);
            hy = bl_film_h(py, lo, hi, touch, age, arc.x, arc.y, seed);
        }
        deep = 0.62 / max(arc.y, 0.01);
    }
    let cov: f32 = clamp(0.5 - d / aa, 0.0, 1.0) * ink.a * clip_cov;
    if (cov <= 0.002) { discard; }
    let slope: vec2<f32> = vec2<f32>(clamp((hx - h) / e, -4.0, 4.0), clamp((hy - h) / e, -4.0, 4.0)) + arc.zw;
    return vec4<f32>(wet_light(base, slope, h * deep, 1.0) * cov, cov);
}
// <<< BloodDraw
@fragment
fn stroke_fs(in: StrokeVOut) -> @location(0) vec4<f32> {
    let s = strokes[in.iid];
    let hw = s.end_w.z;
    let len = s.end_w.w;
    let aa = 0.75 / max(u.scale, 1.0);
    var clip_cov = 1.0;
    let cix = s.info.x;
    let pt = frag_pt(in.pos.xy);
    if (cix != 0xFFFFFFFFu && cix < arrayLength(&clips)) {
        clip_cov = clip_coverage(clips[cix], pt, 0.5 / max(u.scale, 1.0));
        if (clip_cov <= 0.0005) { discard; }
    }
// >>> BloodDraw
    if (s.info.w >= 16u) { return blood_fs(s.info.w, f32(s.info.y), s.ctrl, s.end_w, f16x4(s.arc), f16x4(s.ink), pt, max(u.scale, 1.0), clip_cov); }
// <<< BloodDraw
    let p = pt;
    let arc = f16x4(s.arc);
    let s0 = arc.x;
    let s1 = arc.y;
    let feather = arc.z;
    let period = arc.w;
    let dashed = (s.info.z & 16u) != 0u && period > 0.01;
    let is_arc = s.info.w == 2u;
    let a0 = s.ctrl.z;
    let sweep = s.ctrl.w - a0;
    var d: f32;
    var t: f32;
    if (is_arc) {
        // Where p falls along the swept angle, as a fraction of the sweep. Wrapping forward into
        // [0, 2*pi), or back into (-2*pi, 0] when the sweep runs the other way, keeps a sweep past
        // 180 degrees whole. WGSL's float % truncates like C's fmod.
        let v = p - s.ctrl.xy;
        d = abs(length(v) - s.end_w.x);
        var ang = a0;
        if (dot(v, v) >= 1e-12) { ang = atan2(v.y, v.x); }
        var rel = (ang - a0) % 6.2831853;
        if (sweep >= 0.0) {
            if (rel < 0.0) { rel = rel + 6.2831853; }
        } else if (rel > 0.0) {
            rel = rel - 6.2831853;
        }
        t = select(rel / sweep, 0.0, sweep == 0.0);
    } else {
        t = bezier_t(p, s.ctrl.xy, s.ctrl.zw, s.end_w.xy);
        d = length(p - bezier_at(s.ctrl.xy, s.ctrl.zw, s.end_w.xy, t));
    }
    var use_arc_len = false;
    var ba = vec2<f32>(0.0);
    var bb = vec2<f32>(0.0);
    var bez_total = 0.0;
    let t_raw = t;
    if (!is_arc && (s0 > 0.0 || s1 < 1.0 || feather > 0.01 || dashed)) {
        let p0 = s.ctrl.xy;
        let p1 = s.ctrl.zw;
        let p2 = s.end_w.xy;
        ba = p1 - p0;
        bb = p0 - 2.0 * p1 + p2;
        if (dot(bb, bb) > 1e-4 * dot(ba, ba)) {
            bez_total = bezier_arc_len(ba, bb, 1.0);
            if (bez_total > 1e-6) {
                use_arc_len = true;
                if (t_raw <= 0.0) {
                    t = 0.0;
                } else if (t_raw >= 1.0) {
                    t = 1.0;
                } else {
                    t = clamp(bezier_arc_len(ba, bb, t_raw) / bez_total, 0.0, 1.0);
                }
            }
        }
    }
    // A round cap is a disc of the half width at each end of the visible window, so its distance
    // folds in before the window discards anything, and only the ends the window shows get a cap.
    if ((s.info.z & 1u) != 0u) {
        var e0: vec2<f32>;
        var e1: vec2<f32>;
        if (is_arc) {
            let r = s.end_w.x;
            e0 = s.ctrl.xy + r * vec2<f32>(cos(a0 + sweep * s0), sin(a0 + sweep * s0));
            e1 = s.ctrl.xy + r * vec2<f32>(cos(a0 + sweep * s1), sin(a0 + sweep * s1));
        } else {
            let t0 = select(s0, bezier_t_for_s(ba, bb, bez_total, s0), use_arc_len);
            let t1 = select(s1, bezier_t_for_s(ba, bb, bez_total, s1), use_arc_len);
            e0 = bezier_at(s.ctrl.xy, s.ctrl.zw, s.end_w.xy, t0);
            e1 = bezier_at(s.ctrl.xy, s.ctrl.zw, s.end_w.xy, t1);
        }
        let d0 = length(p - e0);
        let d1 = length(p - e1);
        let cap_d = min(d0, d1);
        if (t < s0 || t > s1) {
            if (cap_d > hw + aa) { discard; }
            d = cap_d;
            t = select(s1, s0, d0 <= d1);
        } else {
            d = min(d, cap_d);
        }
    } else {
        if (t < s0 || t > s1) { discard; }
        if (!is_arc) {
            let p0 = s.ctrl.xy;
            let p1 = s.ctrl.zw;
            let p2 = s.end_w.xy;
            if (s0 <= 0.0 && t_raw <= 0.0) {
                var tg0 = p1 - p0;
                if (dot(tg0, tg0) < 1e-8) { tg0 = p2 - p0; }
                if (dot(p - p0, tg0) < 0.0) { discard; }
            }
            if (s1 >= 1.0 && t_raw >= 1.0) {
                var tg1 = p2 - p1;
                if (dot(tg1, tg1) < 1e-8) { tg1 = p2 - p0; }
                if (dot(p - p2, tg1) > 0.0) { discard; }
            }
        }
    }
    let cov = clamp((hw + 0.5 * aa - d) / max(aa, 1e-4), 0.0, 1.0) * clip_cov;
    if (cov <= 0.002) { discard; }
    var fade = 1.0;
    if (feather > 0.01) {
        let span = max(len * u.scale, 1e-3);
        fade = clamp((t - s0) * span / feather, 0.0, 1.0);
        fade = fade * fade;
    }
    if (dashed) {
        let duty = f32(s.info.y) / 255.0;
        if (fract(t * len / period) > duty) { discard; }
    }
    let ink = f16x4(s.ink);
    let a = ink.a * cov * fade;
    if (a <= 0.0005) { discard; }
    var out_col = vec4<f32>(ink.rgb * cov * fade, a);
    if (feather > 0.01) {
        out_col = vec4<f32>(ign_dither_srgb(in.pos.xy, out_col), a);
    }
    return out_col;
}

struct ImageVOut {
    @builtin(position) pos: vec4<f32>,
    @location(0) pt: vec2<f32>,
    @location(1) uv: vec2<f32>,
    @location(2) @interpolate(flat) iid: u32,
}

// One image instance is its rect as two triangles, its texture coordinates spread across it.
@vertex
fn image_vs(@builtin(vertex_index) vid: u32, @builtin(instance_index) iid: u32) -> ImageVOut {
    let m = images[iid];
    let o = unit_quad(vid);
    var out: ImageVOut;
    out.pt = m.rect.xy + o * m.rect.zw;
    out.pos = to_ndc(out.pt);
    out.uv = mix(m.uv.xy, m.uv.zw, o);
    out.iid = iid;
    return out;
}

// The texture holds straight-alpha sRGB texels the sampler reads back linear: premultiply, then tint.
@fragment
fn image_fs(in: ImageVOut) -> @location(0) vec4<f32> {
    let m = images[in.iid];
    var clip_cov = 1.0;
    let pt = frag_pt(in.pos.xy);
    if ((m.flags & 32u) != 0u) {
        let cslot = m.flags >> 16u;
        if (cslot >= arrayLength(&clips)) { discard; }
        clip_cov = clip_coverage(clips[cslot], pt, 0.5 / max(u.scale, 1.0));
        if (clip_cov <= 0.0005) { discard; }
    } else if (clipped(m.clip, pt)) {
        discard;
    }
    let c = textureSampleLevel(image_tex, image_samp, in.uv, 0.0);
    let out_col = vec4<f32>(c.rgb * c.a, c.a) * f16x4(m.tint) * clip_cov;
    if (out_col.a <= 0.0005) { discard; }
    return out_col;
}

// Premultiplied linear corner colors. Fixed-function rasterization owns shared
// edges; a diagonal never double blends when a gradient spans two triangles.
@group(0) @binding(8) var<storage, read> triangles: array<TriInst>;
struct TriVOut {
    @builtin(position) pos: vec4f,
    @location(0) pt: vec2f,
    @location(1) color: vec4f,
    @location(2) @interpolate(flat) clip_ix: u32,
}
@vertex
fn tri_vs(@builtin(vertex_index) v: u32, @builtin(instance_index) i: u32) -> TriVOut {
    let t = triangles[i];
    let pt = array<vec2f,3>(t.a,t.b,t.c)[v];
    let color = array<vec2u,3>(t.ink_a,t.ink_b,t.ink_c)[v];
    return TriVOut(to_ndc(pt),pt,f16x4(color),t.info.x);
}
@fragment
fn tri_fs(in: TriVOut) -> @location(0) vec4f {
    let slot = in.clip_ix & 0xffffu;
    var clip_cov = 1.0;
    if (in.clip_ix != 0xffffffffu && slot < arrayLength(&clips)) {
        clip_cov = clip_coverage(clips[slot], frag_pt(in.pos.xy), 0.5 / max(u.scale, 1.0));
        if (clip_cov <= 0.0005) { discard; }
    }
    return in.color * clip_cov;
}
