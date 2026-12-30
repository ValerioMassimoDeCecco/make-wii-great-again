#!/usr/bin/env python3
"""Rebuild the embedded uber smoke pixel shaders (specialized HLSL source and
DirectX 12 DXIL blobs) from ReUC-Recomp's smoke.slang with the WiiRecomp shader
patches, and update include/reuc_shaders_data.hpp.

Usage:
  python tools/reuc_shaders/embed_smoke_ps.py            # rebuild + rewrite header
  python tools/reuc_shaders/embed_smoke_ps.py --check    # verify only, write nothing

Patches applied in a temporary copy of renderer/shaders:
  smoke_static_texcoord.patch       static texcoord selection (vertex shader)
  tev_indirect_disabled_stage.patch TEV indirect transform on every stage, sampling still
                                    gated by the texture enable bit (GX hardware behavior)

Original commands from reuc-recomp/cmake/directx_shaders.cmake:
  slangc smoke.slang -DUC_DIRECTX -DUBER -DUC_SPEC -entry fragmentMain -stage fragment \
      -target hlsl -profile sm_5_0 -o smoke.spec.hlsl
  slangc smoke.slang -DUC_DIRECTX -DUBER -entry fragmentMain -stage fragment \
      -target dxil -profile sm_6_0 -o smoke.dx12.frag.cso
  slangc smoke.slang -DUC_DIRECTX -DUC_LOGIC -DUBER -entry fragmentMain -stage fragment \
      -target dxil -profile sm_6_0 -o smoke.logic.dx12.frag.cso
"""
import argparse
import hashlib
import pathlib
import re
import shutil
import subprocess
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[2]
DEFAULT_REUC_SHADERS = pathlib.Path(r"C:\Users\Valerio\Desktop\reuc-recomp\renderer\shaders")
DEFAULT_HEADER = ROOT / "include" / "reuc_shaders_data.hpp"
PATCHES = [
    pathlib.Path(__file__).with_name("smoke_static_texcoord.patch"),
    pathlib.Path(__file__).with_name("tev_indirect_disabled_stage.patch"),
]
EXPECTED = {
    "kSmokeDx12FragHex": "da03e2fb1f59b6a01b388d10afc40b8a5b9145ffda10501b02732c2601ae1f03",
    "kSmokeLogicDx12FragHex": "744c4e350744d2d4405e7133202bcab26ded22faeb85e862cf73ccf5ea35d83f",
    "kSmokeSpecHlsl": "e84548e0743fce20c3c48b4d19ea93c41865263747f058169ecb5490e73254e1",
}
# MSVC C2026: un singolo literal string non puo' superare 16380 byte.
MAX_CHUNK = 16000
# name: (extra defines, entry, stage, target, profile, output name)
TARGETS = {
    "kSmokeDx12FragHex": (["-DUC_DIRECTX", "-DUBER"], "fragmentMain", "fragment", "dxil", "sm_6_0", "smoke.dx12.frag.cso"),
    "kSmokeLogicDx12FragHex": (["-DUC_DIRECTX", "-DUBER", "-DUC_LOGIC"], "fragmentMain", "fragment", "dxil", "sm_6_0",
                               "smoke.logic.dx12.frag.cso"),
    "kSmokeSpecHlsl": (["-DUC_DIRECTX", "-DUBER", "-DUC_SPEC"], "fragmentMain", "fragment", "hlsl", "sm_5_0", "smoke.spec.hlsl"),
}


def blob_regex(name):
    return re.compile(r"(inline std::string_view " + name + r"\(\) \{\s*return\s*)(.*?)(;\s*\})", re.S)


def extract_blob(header, name):
    m = blob_regex(name).search(header)
    if not m:
        raise SystemExit(f"blob {name} not found in header")
    return bytes.fromhex("".join(re.findall(r'"([0-9a-fA-F]+)"', m.group(2))))


def format_blob(data):
    hexs = data.hex()
    lines = [f'        "{hexs[i:i + 120]}"' for i in range(0, len(hexs), 120)]
    return "\n" + "\n".join(lines) + "\n    "


def spec_regex():
    return re.compile(r'(inline std::string_view kSmokeSpecHlsl\(\) \{)(.*?)(    ;\n\})', re.S)


def extract_spec(header):
    m = spec_regex().search(header)
    if not m:
        raise SystemExit("kSmokeSpecHlsl not found in header")
    chunks = re.findall(r'R"UC_SPEC_HLSL\((.*?)\)UC_SPEC_HLSL"', m.group(2), re.S)
    if not chunks:
        raise SystemExit("kSmokeSpecHlsl has no raw chunks")
    return "".join(chunks).encode("utf-8")


def spec_bytes(data):
    # slangc emits the host's line endings for HLSL text; store and hash LF.
    return data.decode("utf-8").replace("\r\n", "\n").encode("utf-8")


def format_spec(data):
    text = spec_bytes(data).decode("utf-8")
    if ")UC_SPEC_HLSL\"" in text:
        raise SystemExit("spec HLSL contains the raw string delimiter")
    chunks, cur = [], ""
    for line in text.splitlines(keepends=True):
        if cur and len(cur) + len(line) > MAX_CHUNK:
            chunks.append(cur)
            cur = ""
        cur += line
    if cur:
        chunks.append(cur)
    body = "".join(f'        R"UC_SPEC_HLSL({chunk})UC_SPEC_HLSL"\n' for chunk in chunks)
    return "\n    return\n" + body


def compile_shaders(slangc, source_dir):
    outputs = {}
    with tempfile.TemporaryDirectory(prefix="reuc_smoke_ps_") as tmp:
        tmp = pathlib.Path(tmp)
        shaders = tmp / "renderer" / "shaders"
        shaders.mkdir(parents=True)
        for name in ("smoke.slang", "tev.slang", "gbuffer.slang"):
            shutil.copy2(source_dir / name, shaders / name)
        for patch in PATCHES:
            subprocess.run(["git", "apply", str(patch)], cwd=tmp, check=True)
        for name, (defines, entry, stage, target, profile, filename) in TARGETS.items():
            out = tmp / filename
            cmd = [str(slangc), "renderer/shaders/smoke.slang", *defines, "-entry", entry, "-stage", stage,
                   "-target", target, "-profile", profile, "-o", str(out)]
            subprocess.run(cmd, cwd=tmp, check=True)
            outputs[name] = out.read_bytes()
    return outputs


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--reuc-shaders", type=pathlib.Path, default=DEFAULT_REUC_SHADERS)
    ap.add_argument("--slangc", default="slangc")
    ap.add_argument("--out", type=pathlib.Path, default=DEFAULT_HEADER)
    ap.add_argument("--check", action="store_true")
    args = ap.parse_args()

    outputs = compile_shaders(args.slangc, args.reuc_shaders)
    header = args.out.read_text(encoding="utf-8")
    ok = True
    for name, data in outputs.items():
        if name == "kSmokeSpecHlsl":
            data = spec_bytes(data)
        digest = hashlib.sha256(data).hexdigest()
        expected = EXPECTED[name]
        match = not expected or digest == expected
        print(f"{name}: {len(data)} B sha256={digest} {'ok' if match else 'UNEXPECTED'}")
        if not match:
            ok = False
        if name == "kSmokeSpecHlsl":
            m = spec_regex().search(header)
            if not m:
                raise SystemExit("kSmokeSpecHlsl not found in header")
            expected = m.group(1) + format_spec(data) + m.group(3)
            if m.group(0) != expected:
                if args.check:
                    print(f"  header spec differs ({len(extract_spec(header))} B)")
                    ok = False
                else:
                    header = header[:m.start()] + expected + header[m.end():]
                    print("  header spec updated")
        else:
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
