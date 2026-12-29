#!/usr/bin/env python3
"""Rebuild the embedded uber smoke vertex shaders from ReUC-Recomp's smoke.slang
with the static texcoord-selection patch and update include/reuc_shaders_data.hpp.

Usage:
  python tools/reuc_shaders/embed_smoke_vs.py            # rebuild + rewrite header
  python tools/reuc_shaders/embed_smoke_vs.py --check    # verify only, write nothing

The patch (smoke_static_texcoord.patch) replaces the dynamic input-register read
`input.texcoords[source - 5]` with a switch over constant indices. slangc/fxc lower the
dynamic read to `dcl_indexrange v3.xy 8` + `v[r + imm]`, which returns the wrong register
on the tested AMD driver (32.0.21045.35002). Original commands from
reuc-recomp/cmake/directx_shaders.cmake:
  slangc smoke.slang -DUC_DIRECTX -DUBER -entry vertexMain -stage vertex \
      -target dxbc -profile sm_5_0 -o smoke.dx11.vert.cso
  slangc smoke.slang -DUC_DIRECTX -DUBER -entry vertexMain -stage vertex \
      -target dxil -profile sm_6_0 -o smoke.dx12.vert.cso
"""
import argparse
import hashlib
import pathlib
import re
import shutil
import subprocess
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[2]
DEFAULT_REUC_SHADERS = pathlib.Path(r"C:\Users\Valerio\Desktop\reuc-recomp\renderer\shaders")
DEFAULT_HEADER = ROOT / "include" / "reuc_shaders_data.hpp"
PATCH = pathlib.Path(__file__).with_name("smoke_static_texcoord.patch")
EXPECTED = {
    "kSmokeDx11VertHex": "f9cb4a87ccecdb04a9306fbcca2766638f22ad7a44b16f1a855f7d53f580aeb1",
    "kSmokeDx12VertHex": "2c51a60cc9a1a23867eb1db1b94209bef4ce703ce90ee0c1c5b07797e307e553",
}
TARGETS = {
    "kSmokeDx11VertHex": ("dxbc", "sm_5_0"),
    "kSmokeDx12VertHex": ("dxil", "sm_6_0"),
}


def blob_regex(name):
    return re.compile(r"(inline std::string_view " + name + r"\(\) \{\s*return\s*)(.*?)(;\s*\})", re.S)


def extract_blob(header, name):
    m = blob_regex(name).search(header)
    if not m:
        raise SystemExit(f"blob {name} not found in header")
    hexs = "".join(re.findall(r'"([0-9a-fA-F]+)"', m.group(2)))
    return bytes.fromhex(hexs)


def format_blob(data):
    hexs = data.hex()
    lines = [f'        "{hexs[i:i + 120]}"' for i in range(0, len(hexs), 120)]
    return "\n" + "\n".join(lines) + "\n    "


def compile_vs(slangc, source_dir):
    blobs = {}
    with tempfile.TemporaryDirectory(prefix="reuc_smoke_vs_") as tmp:
        tmp = pathlib.Path(tmp)
        shaders = tmp / "renderer" / "shaders"
        shaders.mkdir(parents=True)
        for name in ("smoke.slang", "tev.slang", "gbuffer.slang"):
            shutil.copy2(source_dir / name, shaders / name)
        subprocess.run(["git", "apply", str(PATCH)], cwd=tmp, check=True)
        for name, (target, profile) in TARGETS.items():
            out = tmp / (name + ".cso")
            cmd = [str(slangc), "renderer/shaders/smoke.slang", "-DUC_DIRECTX", "-DUBER", "-entry", "vertexMain",
                   "-stage", "vertex", "-target", target, "-profile", profile, "-o", str(out)]
            subprocess.run(cmd, cwd=tmp, check=True)
            blobs[name] = out.read_bytes()
    return blobs


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--reuc-shaders", type=pathlib.Path, default=DEFAULT_REUC_SHADERS)
    ap.add_argument("--slangc", default="slangc")
    ap.add_argument("--out", type=pathlib.Path, default=DEFAULT_HEADER)
    ap.add_argument("--check", action="store_true")
    args = ap.parse_args()

    blobs = compile_vs(args.slangc, args.reuc_shaders)
    header = args.out.read_text(encoding="utf-8")
    ok = True
    for name, data in blobs.items():
        digest = hashlib.sha256(data).hexdigest()
        match = digest == EXPECTED[name]
        print(f"{name}: {len(data)} B sha256={digest[:16]} {'ok' if match else 'UNEXPECTED'}")
        if not match:
            ok = False
        current = extract_blob(header, name)
        if current != data:
            if args.check:
                print(f"  header blob differs ({len(current)} B)")
                ok = False
            else:
                header = blob_regex(name).sub(lambda m: m.group(1) + format_blob(data) + m.group(3), header, count=1)
                print("  header blob updated")
    if not ok:
        raise SystemExit(1)
    if not args.check:
        args.out.write_text(header, encoding="utf-8", newline="\n")
        print(f"wrote {args.out}")


if __name__ == "__main__":
    main()
