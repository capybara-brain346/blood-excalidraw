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
