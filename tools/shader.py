#!/usr/bin/env python3
"""Writes the blood shader into the three shader files of vendor/ui.

    vendor/ui/blood.shader --+--> linux/shaders.wgsl.inc    (WGSL, Vulkan)
                             +--> mac/shaders.metal.inc     (Metal)
                             '--> win/shaders.hlsl          (Direct3D 12)

    python3 tools/shader.py            write
    python3 tools/shader.py --check    fail if a file is out of date

Linux and the Mac compile their text when the program starts. Windows takes bytecode: after a change
run `DXC=<path to dxc> sh vendor/ui/win/build-dxil.sh` too.

The source is WGSL with a type on every name, which is what lets a few substitutions make the rest.
"""
import os, re, sys

UI = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "vendor", "ui")
BEGIN, END = "// >>> BloodDraw\n", "// <<< BloodDraw\n"
KINDS = {"f32": "float", "u32": "uint", "bool": "bool", "vec2<f32>": "float2", "vec3<f32>": "float3", "vec4<f32>": "float4"}


def c_like(src, metal):
    out = src
    kind = r"(vec[234]<f32>|f32|u32|bool)"

    def head(m):
        args = ", ".join(re.sub(rf"(\w+): {kind}", lambda a: f"{KINDS[a[2]]} {a[1]}", x) for x in m[2].split(", "))
        return f"{'static ' if metal else ''}{KINDS[m[3]]} {m[1]}({args}) {{"

    out = re.sub(rf"^fn (\w+)\((.*)\) -> {kind} \{{", head, out, flags=re.M)
    out = re.sub(rf"\b(?:let|var) (\w+): {kind} =", lambda m: f"{KINDS[m[2]]} {m[1]} =", out)
    for a, b in KINDS.items():
        if a.startswith("vec"):
            out = out.replace(a, b)
    if metal:
        out = out.replace("discard;", "discard_fragment();")
        out = re.sub(r"(?<![\w.])(\d+\.\d+(?:e-?\d+)?)(?!\w)", r"\1f", out)
    else:
        out = re.sub(r"\bmix\(", "lerp(", re.sub(r"\bfract\(", "frac(", out))
    return out


def put(path, body, before, hook_at, hook, check):
    full = os.path.join(UI, path)
    old = open(full).read()
    s = re.sub(re.escape(BEGIN) + ".*?" + re.escape(END), "", old, flags=re.S)
    for mark, text in ((before, body), (hook_at, hook)):
        assert s.count(mark) == 1, (path, mark)
        s = s.replace(mark, BEGIN + text + END + mark)
    if s == old:
        return True
    if not check:
        open(full, "w", newline="\n").write(s)
        print("wrote", path)
    return False


src = open(os.path.join(UI, "blood.shader")).read()
check = "--check" in sys.argv
ok = [
    put("linux/shaders.wgsl.inc", src, "@fragment\nfn stroke_fs(", "    let p = pt;\n    let arc = f16x4(s.arc);",
        "    if (s.info.w >= 16u) { return blood_fs(s.info.w, f32(s.info.y), s.ctrl, s.end_w, f16x4(s.arc), f16x4(s.ink), pt, max(u.scale, 1.0), clip_cov); }\n", check),
    put("mac/shaders.metal.inc", c_like(src, True), "fragment float4 stroke_fs(", "    float hw = float(s.end_w.z);\n    float len = float(s.end_w.w);",
        "    if (s.meta.w >= 16u) return blood_fs(s.meta.w, float(s.meta.y), s.ctrl, s.end_w, float4(s.arc), float4(s.ink), pt, max(u.scale, 1.0f), clip_cov);\n", check),
    put("win/shaders.hlsl", c_like(src, False), "float4 stroke_fs(StrokeVOut inp)", "    float hw = s.end_w.z;\n    float len = s.end_w.w;",
        "    if (s.meta.w >= 16u) { return blood_fs(s.meta.w, float(s.meta.y), s.ctrl, s.end_w, unpack_f16x4(s.arc), unpack_f16x4(s.ink), inp.pt, max(scale, 1.0), clip_cov); }\n", check),
]
if check and not all(ok):
    sys.exit("shader files are out of date: run tools/shader.py")
