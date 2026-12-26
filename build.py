#!/usr/bin/env python3
"""Build Housekeeper Skins Relink Native Runtime Mod (Windows x64 DLL, ABI v17)."""
from __future__ import annotations

import hashlib
import shutil
import subprocess
from pathlib import Path

HERE = Path(__file__).resolve().parent
ZIG = Path(r"H:\WorkStudio\Codex\2026-12-25\new-chat-3\work\compiler\ziglang\zig.exe")
SDK_RUNTIME = Path(
    r"H:\WorkStudio\Codex\2026-12-25\https-github-com-mhrelink-mhguxx-relink"
    r"\work\MHGUXX-Relink-586f4342a2bc7dc5c0ba7bf0af5aa724d1a3feda\runtime"
)
OLD_MOD = Path(r"H:\MHGURelink\mods\30-功能-自定义管家外观\romfs\nativeNX")
DIST = HERE / "dist" / "housekeeper-skins"
OUT_DLL = DIST / "housekeeper-skins.dll"


def main() -> int:
    DIST.mkdir(parents=True, exist_ok=True)
    (DIST / "locales").mkdir(parents=True, exist_ok=True)
    assets_dst = DIST / "assets"
    if assets_dst.exists():
        shutil.rmtree(assets_dst)
    assets_dst.mkdir(parents=True, exist_ok=True)

    cmd = [
        str(ZIG), "cc",
        "-target", "x86_64-windows-gnu",
        "-O2",
        "-Wall",
        "-Wextra",
        "-Wno-unused-function",
        "-shared",
        "-I", str(SDK_RUNTIME),
        "-I", str(HERE / "src"),
        str(HERE / "src" / "main.c"),
        "-o", str(OUT_DLL),
    ]
    print(" ".join(cmd), flush=True)
    rc = subprocess.call(cmd)
    if rc != 0:
        return rc

    for side in (OUT_DLL.with_suffix(".lib"), OUT_DLL.with_suffix(".pdb"), OUT_DLL.with_suffix(".exp")):
        if side.exists():
            side.unlink()

    shutil.copy2(HERE / "mod.ini", DIST / "mod.ini")
    shutil.copy2(HERE / "locales" / "zh.ini", DIST / "locales" / "zh.ini")

    # Bundle built-in Manuka & Shinano ARCs + enter/exit voice WAVs
    for sub in ("manuka", "shinano"):
        src_dir = OLD_MOD / "arc" / "housekeeper_skins" / sub
        if not src_dir.is_dir():
            raise FileNotFoundError(f"Missing built-in skin dir: {src_dir}")
        dst_dir = assets_dst / sub
        dst_dir.mkdir(parents=True, exist_ok=True)
        for arc in sorted(src_dir.glob("*.arc")):
            shutil.copy2(arc, dst_dir / arc.name)

    for wav in ("voice_enter.wav", "voice_exit.wav"):
        src_wav = OLD_MOD / "housekeeper_skins" / wav
        if not src_wav.is_file():
            raise FileNotFoundError(f"Missing voice WAV: {src_wav}")
        shutil.copy2(src_wav, assets_dst / wav)

    data = OUT_DLL.read_bytes()
    sha = hashlib.sha256(data).hexdigest()
    print(f"OK: {OUT_DLL} ({len(data)} bytes) sha256={sha}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
