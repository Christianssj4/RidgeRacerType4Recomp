#!/usr/bin/env python3
"""Build a standalone, non-destructive Windows x64 release zip for Ridge Racer Type 4 v0.2.0."""

import hashlib
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import zipfile


ROOT = Path(__file__).resolve().parent.parent
BUILD_REL = ROOT / "build" / "release"
OUT_DIR = Path(os.environ.get("R4_RELEASE_OUT", r"F:\Temp\release_out"))

WINDOWS_SYSTEM_DLL_PREFIXES = (
    "api-ms-win-",
    "ext-ms-win-",
)
WINDOWS_SYSTEM_DLLS = {
    "advapi32.dll", "bcrypt.dll", "comdlg32.dll", "d2d1.dll", "dbghelp.dll",
    "dwrite.dll", "gdi32.dll", "imm32.dll", "kernel32.dll", "msvcrt.dll",
    "ntdll.dll", "ole32.dll", "oleaut32.dll", "opengl32.dll", "setupapi.dll",
    "shell32.dll", "shlwapi.dll", "ucrtbase.dll", "user32.dll", "version.dll",
    "winmm.dll", "ws2_32.dll",
}

FORBIDDEN_EXACT = {
    "settings.toml",
    "mods/cars_remap.json",
    "mods/state.toml",
    "disc.cfg",
    "bios.cfg",
    "input.ini",
    "keybinds.ini",
}


def read_version() -> str:
    return (ROOT / "VERSION").read_text(encoding="utf-8").strip()


def add_file(zf: zipfile.ZipFile, src: Path, arc_posix: str, seen: set[str]) -> None:
    assert "\\" not in arc_posix, f"Backslash in archive path: {arc_posix}"
    assert src.is_file(), f"Missing required file: {src}"
    if arc_posix in seen:
        return
    seen.add(arc_posix)
    zf.write(src, arc_posix)


def add_tree(zf: zipfile.ZipFile, src_dir: Path, dst_prefix: str, seen: set[str]) -> None:
    assert src_dir.is_dir(), f"Missing required directory: {src_dir}"
    for p in sorted(src_dir.rglob("*")):
        if not p.is_file():
            continue
        rel = p.relative_to(src_dir).as_posix()
        arc = f"{dst_prefix}/{rel}" if dst_prefix else rel
        add_file(zf, p, arc, seen)


def verify_pe_imports(exe_path: Path) -> None:
    objdump = shutil.which("llvm-objdump") or r"C:\Users\Administrator\.local\share\retcomm\toolchains\cmake-clang-v1\latest\bin\llvm-objdump.exe"
    if not objdump or not Path(objdump).is_file():
        print(f"WARN: llvm-objdump not found, skipping DLL audit for {exe_path.name}")
        return
    out = subprocess.check_output([objdump, "-p", str(exe_path)], text=True, errors="ignore")
    dlls = [m.group(1).strip() for m in re.finditer(r"DLL Name:\s*(\S+)", out)]
    non_std = [
        d for d in dlls
        if d.lower() not in WINDOWS_SYSTEM_DLLS
        and not d.lower().startswith(WINDOWS_SYSTEM_DLL_PREFIXES)
    ]
    assert not non_std, f"{exe_path.name} imports non-standard Windows DLL(s): {non_std}"
    print(f"DLL audit OK ({exe_path.name}): {len(dlls)} system DLLs, 0 non-standard DLLs")


def main() -> int:
    ver = read_version()
    verify_pe_imports(BUILD_REL / "R4_Launcher.exe")
    verify_pe_imports(BUILD_REL / "engine" / "Ridge_Racer_Type_4__Europe_.exe")
    zip_name = f"Ridge_Racer_Type_4__Europe_-v{ver}-windows-x64.zip"
    OUT_DIR.mkdir(parents=True, exist_ok=True)
    zip_path = OUT_DIR / zip_name
    sha_path = OUT_DIR / f"{zip_name}.sha256"

    seen: set[str] = set()
    with zipfile.ZipFile(zip_path, "w", compression=zipfile.ZIP_DEFLATED, compresslevel=6) as zf:
        # Root launcher & metadata
        add_file(zf, BUILD_REL / "R4_Launcher.exe", "R4_Launcher.exe", seen)
        add_file(zf, BUILD_REL / "WebView2Loader.dll", "WebView2Loader.dll", seen)
        add_file(zf, ROOT / "recomplauncher.json", "recomplauncher.json", seen)
        add_file(zf, ROOT / "game.toml", "game.toml", seen)
        add_file(zf, ROOT / "README.md", "README.md", seen)
        add_file(zf, ROOT / "packaging" / "release" / "START_HERE.txt", "START_HERE.txt", seen)

        # Launcher HTML UI
        add_file(zf, ROOT / "launcher" / "r4_launcher_prototype.html", "launcher/r4_launcher_prototype.html", seen)

        # Engine runtime
        add_file(zf, BUILD_REL / "engine" / "Ridge_Racer_Type_4__Europe_.exe", "engine/Ridge_Racer_Type_4__Europe_.exe", seen)
        exec_json = BUILD_REL / "engine" / "Ridge_Racer_Type_4__Europe_.execution.json"
        if exec_json.is_file():
            add_file(zf, exec_json, "engine/Ridge_Racer_Type_4__Europe_.execution.json", seen)
        add_file(zf, ROOT / "game.toml", "engine/game.toml", seen)

        # OpenBIOS
        add_file(zf, ROOT / "psxrecomp" / "bios" / "openbios.bin", "bios/openbios.bin", seen)
        openbios_lic = ROOT / "psxrecomp" / "bios" / "OpenBIOS.LICENSE"
        if openbios_lic.is_file():
            add_file(zf, openbios_lic, "bios/OpenBIOS.LICENSE", seen)

        # Runtime UI assets (fonts, images, pause overlay icon)
        add_tree(zf, ROOT / "psxrecomp" / "assets", "assets", seen)

        # Licenses
        lic_dir = ROOT / "psxrecomp" / "runtime" / "licenses"
        if lic_dir.is_dir():
            add_tree(zf, lic_dir, "licenses", seen)

        # Bundled mods (including 4x HD texture pack) & reference default config
        add_tree(zf, BUILD_REL / "mods" / "bundled", "mods/bundled", seen)
        add_file(zf, ROOT / "mods" / "cars_remap.json", "mods/cars_remap.default.json", seen)

    # Verify archive integrity & safety rules
    with zipfile.ZipFile(zip_path, "r") as zf:
        names = zf.namelist()
        bad_slash = [n for n in names if "\\" in n]
        assert not bad_slash, f"Backslashes found in zip: {bad_slash[:5]}"

        bad_mutable = [n for n in names if n.lower() in FORBIDDEN_EXACT or n.lower().startswith("saves/")]
        assert not bad_mutable, f"Mutable user files found in zip: {bad_mutable}"

        bad_disc = [
            n for n in names
            if (n.lower().endswith((".cue", ".iso", ".chd")) or "scph" in n.lower())
            or (n.lower().endswith(".bin") and n.lower() != "bios/openbios.bin")
        ]
        assert not bad_disc, f"Forbidden disc/BIOS files found in zip: {bad_disc}"

        required = {
            "R4_Launcher.exe",
            "WebView2Loader.dll",
            "recomplauncher.json",
            "game.toml",
            "bios/openbios.bin",
            "assets/psxrecomp.png",
            "launcher/r4_launcher_prototype.html",
            "engine/Ridge_Racer_Type_4__Europe_.exe",
        }
        missing = required - set(names)
        assert not missing, f"Missing mandatory files in zip: {missing}"

    digest = hashlib.sha256(zip_path.read_bytes()).hexdigest()
    sha_path.write_text(f"{digest}  {zip_name}\n", encoding="utf-8")
    print(f"OK: {zip_path} ({zip_path.stat().st_size} bytes, {len(names)} entries)")
    print(f"SHA256: {digest}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
