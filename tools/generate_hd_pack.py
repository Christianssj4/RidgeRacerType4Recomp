#!/usr/bin/env python3
"""Generate crisp 4x HD texture, font, and HUD replacements for Ridge Racer Type 4 (SCES-01706).

Reads RGBA PNG dumps and writes 4x upscaled replacements compliant with psxrecomp's
hashed texture pack alpha rules (docs/HASHED_TEXTURE_FORMAT.md):
  - Ordinary (P4/P8/C16): alpha < 128 -> transparent (0), >= 128 -> opaque (255).
  - ST (STP4/STP8/STC16): RGBA (0,0,0,0) -> cutout, alpha 143 -> STP, alpha 255 -> opaque;
    opaque ST pure black (0,0,0) is raised to (8,8,8) because ST black with alpha >= 243
    is treated as PSX transparent zero.
"""
from __future__ import annotations

import os
import shutil
import sys
from pathlib import Path

import numpy as np
from PIL import Image, ImageFilter

DUMPS_DIR = Path(
    r"F:\Users\Public\RecompDev\RidgeRacerType4\build\release\mods\texture-packs\SCES-01706\dumps"
)
MOD_REPL_DIR = Path(
    r"F:\Users\Public\RecompDev\RidgeRacerType4\mods\preloaded\packages\sces-01706.enhancement.hd-textures\1.0.0\pack\replacements"
)
LOCAL_REPL_DIR = Path(
    r"F:\Users\Public\RecompDev\RidgeRacerType4\build\release\mods\texture-packs\SCES-01706\replacements"
)


def is_st_texture(name: str) -> bool:
    upper = name.upper()
    return ("-STP4-" in upper) or ("-STP8-" in upper) or ("-STC16-" in upper)


def dilate_rgb_bleed(rgb: np.ndarray, valid_mask: np.ndarray, iterations: int = 6) -> np.ndarray:
    """Propagate occupied RGB colors into transparent pixels to prevent dark halos."""
    out = rgb.astype(np.float32, copy=True)
    known = valid_mask.copy()
    if known.all() or not known.any():
        return rgb.copy()

    h, w = known.shape
    offsets = [
        (-1, 0), (1, 0), (0, -1), (0, 1),
        (-1, -1), (-1, 1), (1, -1), (1, 1),
    ]
    for _ in range(iterations):
        unknown = ~known
        if not unknown.any():
            break
        acc = np.zeros_like(out)
        cnt = np.zeros((h, w), dtype=np.float32)
        p_out = np.pad(out, ((1, 1), (1, 1), (0, 0)), mode="edge")
        p_kn = np.pad(known.astype(np.float32), ((1, 1), (1, 1)), mode="constant", constant_values=0.0)
        for dy, dx in offsets:
            y0 = 1 + dy
            x0 = 1 + dx
            m = p_kn[y0:y0 + h, x0:x0 + w]
            acc += p_out[y0:y0 + h, x0:x0 + w] * m[:, :, None]
            cnt += m
        fill = unknown & (cnt > 0)
        if not fill.any():
            break
        out[fill] = acc[fill] / cnt[fill, None]
        known[fill] = True
    return np.clip(np.round(out), 0, 255).astype(np.uint8)


def _rgb_eq(a: np.ndarray, b: np.ndarray, tol: int) -> np.ndarray:
    if tol <= 0:
        return np.all(a == b, axis=2)
    diff = np.abs(a.astype(np.int16) - b.astype(np.int16))
    return np.max(diff, axis=2) <= tol


def epx2x_rgb(rgb: np.ndarray, tol: int = 0) -> np.ndarray:
    """Vectorized EPX / Scale2x on RGB image."""
    h, w, _ = rgb.shape
    pad = np.pad(rgb, ((1, 1), (1, 1), (0, 0)), mode="edge")
    p = pad[1:h + 1, 1:w + 1]
    a = pad[0:h, 1:w + 1]      # up
    d = pad[2:h + 2, 1:w + 1]  # down
    c = pad[1:h + 1, 0:w]      # left
    b = pad[1:h + 1, 2:w + 2]  # right

    eq_ca = _rgb_eq(c, a, tol)
    eq_cd = _rgb_eq(c, d, tol)
    eq_ab = _rgb_eq(a, b, tol)
    eq_bd = _rgb_eq(b, d, tol)

    p1 = np.where((eq_ca & (~eq_cd) & (~eq_ab))[:, :, None], a, p)
    p2 = np.where((eq_ab & (~eq_ca) & (~eq_bd))[:, :, None], b, p)
    p3 = np.where((eq_cd & (~eq_ca) & (~eq_bd))[:, :, None], c, p)
    p4 = np.where((eq_bd & (~eq_cd) & (~eq_ab))[:, :, None], d, p)

    out = np.empty((h * 2, w * 2, 3), dtype=np.uint8)
    out[0::2, 0::2] = p1
    out[0::2, 1::2] = p2
    out[1::2, 0::2] = p3
    out[1::2, 1::2] = p4
    return out


def epx2x_mask(mask: np.ndarray) -> np.ndarray:
    """Vectorized binary EPX / Scale2x preserving 90-degree corners while smoothing 45-degree diagonals."""
    h, w = mask.shape
    pad = np.pad(mask, ((1, 1), (1, 1)), mode="edge")
    p = pad[1:h + 1, 1:w + 1]
    a = pad[0:h, 1:w + 1]
    d = pad[2:h + 2, 1:w + 1]
    c = pad[1:h + 1, 0:w]
    b = pad[1:h + 1, 2:w + 2]

    eq_ca = c == a
    eq_cd = c == d
    eq_ab = a == b
    eq_bd = b == d

    p1 = np.where(eq_ca & (~eq_cd) & (~eq_ab), a, p)
    p2 = np.where(eq_ab & (~eq_ca) & (~eq_bd), b, p)
    p3 = np.where(eq_cd & (~eq_ca) & (~eq_bd), c, p)
    p4 = np.where(eq_bd & (~eq_cd) & (~eq_ab), d, p)

    out = np.empty((h * 2, w * 2), dtype=bool)
    out[0::2, 0::2] = p1
    out[0::2, 1::2] = p2
    out[1::2, 0::2] = p3
    out[1::2, 1::2] = p4
    return out


def smooth_mask_4x(mask: np.ndarray) -> np.ndarray:
    """2x EPX -> 4x EPX followed by light Gaussian contour reconstruction and threshold >= 128."""
    if mask.all():
        return np.ones((mask.shape[0] * 4, mask.shape[1] * 4), dtype=bool)
    if not mask.any():
        return np.zeros((mask.shape[0] * 4, mask.shape[1] * 4), dtype=bool)
    m4 = epx2x_mask(epx2x_mask(mask))
    m_img = Image.fromarray((m4.astype(np.uint8) * 255), mode="L")
    m_blur = m_img.filter(ImageFilter.GaussianBlur(radius=0.75))
    return np.asarray(m_blur, dtype=np.uint8) >= 128


def process_image(src: Path, dst: Path) -> str:
    st_mode = is_st_texture(src.name)
    with Image.open(src) as im:
        rgba = np.asarray(im.convert("RGBA"), dtype=np.uint8)

    h, w, _ = rgba.shape
    rgb = rgba[:, :, :3]
    alpha = rgba[:, :, 3]

    if st_mode:
        # In ST dumps: exact RGBA (0,0,0,0) is cutout; occupied STP has alpha <= 242; opaque has alpha >= 243.
        cutout = (rgb[:, :, 0] == 0) & (rgb[:, :, 1] == 0) & (rgb[:, :, 2] == 0) & (alpha == 0)
        occupied = ~cutout
        is_stp = occupied & (alpha <= 242)
    else:
        occupied = alpha >= 128
        is_stp = None

    has_transparency = not occupied.all()

    # Count unique RGB colors among occupied pixels to classify UI/font vs photographic/world.
    if occupied.any():
        occ_rgb = rgb[occupied]
        # Fast unique color count (cap early if huge)
        packed = (
            (occ_rgb[:, 0].astype(np.uint32) << 16)
            | (occ_rgb[:, 1].astype(np.uint32) << 8)
            | occ_rgb[:, 2].astype(np.uint32)
        )
        n_colors = len(np.unique(packed))
    else:
        n_colors = 0

    is_ui_font = (n_colors <= 24) and (has_transparency or n_colors <= 16)

    # 1. Anti-bleeding RGB dilation from occupied pixels into transparent area.
    rgb_clean = dilate_rgb_bleed(rgb, occupied, iterations=6) if has_transparency else rgb

    # 2. 4x adaptive RGB upscale.
    tol = 8 if is_ui_font else 0
    rgb_epx = epx2x_rgb(epx2x_rgb(rgb_clean, tol=tol), tol=tol).astype(np.float32)
    rgb_lanczos_img = Image.fromarray(rgb_clean, mode="RGB").resize((w * 4, h * 4), Image.Resampling.LANCZOS)

    if is_ui_font:
        rgb_lan = np.asarray(rgb_lanczos_img, dtype=np.float32)
        rgb_4x = np.clip(np.round(0.75 * rgb_epx + 0.25 * rgb_lan), 0, 255).astype(np.uint8)
        category = "ui_font"
    else:
        rgb_lan = np.asarray(rgb_lanczos_img, dtype=np.float32)
        rgb_mix = np.clip(np.round(0.50 * rgb_epx + 0.50 * rgb_lan), 0, 255).astype(np.uint8)
        rgb_4x_img = Image.fromarray(rgb_mix, mode="RGB").filter(
            ImageFilter.UnsharpMask(radius=1.1, percent=110, threshold=2)
        )
        rgb_4x = np.asarray(rgb_4x_img, dtype=np.uint8)
        category = "world"

    # 3. 4x contour reconstruction for alpha masks & strict PSX alpha compliance.
    out = np.empty((h * 4, w * 4, 4), dtype=np.uint8)
    out[:, :, :3] = rgb_4x

    if st_mode:
        occ_4x = smooth_mask_4x(occupied)
        stp_4x = smooth_mask_4x(is_stp) & occ_4x
        out_alpha = np.zeros((h * 4, w * 4), dtype=np.uint8)
        out_alpha[occ_4x & (~stp_4x)] = 255
        out_alpha[stp_4x] = 143
        # Transparent cutout must be exact RGBA (0,0,0,0).
        out[~occ_4x] = 0
        # Opaque ST pure black becomes PSX transparent zero -> lift to (8,8,8).
        opaque_black = (
            (out_alpha == 255)
            & (out[:, :, 0] == 0)
            & (out[:, :, 1] == 0)
            & (out[:, :, 2] == 0)
        )
        out[opaque_black, 0] = 8
        out[opaque_black, 1] = 8
        out[opaque_black, 2] = 8
        out[:, :, 3] = out_alpha
    else:
        occ_4x = smooth_mask_4x(occupied)
        out_alpha = np.where(occ_4x, 255, 0).astype(np.uint8)
        out[~occ_4x, :3] = 0
        out[:, :, 3] = out_alpha

    dst.parent.mkdir(parents=True, exist_ok=True)
    Image.fromarray(out, mode="RGBA").save(dst, format="PNG", compress_level=9)
    return category


def main() -> int:
    if not DUMPS_DIR.is_dir():
        print(f"ERROR: dumps dir not found: {DUMPS_DIR}", file=sys.stderr)
        return 1

    dumps = sorted(DUMPS_DIR.glob("*.png"))
    if not dumps:
        print(f"ERROR: no PNG dumps found in {DUMPS_DIR}", file=sys.stderr)
        return 1

    MOD_REPL_DIR.mkdir(parents=True, exist_ok=True)
    LOCAL_REPL_DIR.mkdir(parents=True, exist_ok=True)

    counts = {"ui_font": 0, "world": 0}
    total_bytes = 0
    for i, src in enumerate(dumps, 1):
        dst = MOD_REPL_DIR / src.name
        cat = process_image(src, dst)
        counts[cat] += 1
        total_bytes += dst.stat().st_size
        local_dst = LOCAL_REPL_DIR / src.name
        shutil.copy2(dst, local_dst)
        if i % 100 == 0 or i == len(dumps):
            print(f"[{i}/{len(dumps)}] processed ({counts['ui_font']} ui/font, {counts['world']} world)", flush=True)

    print(
        f"DONE: {len(dumps)} 4x HD PNGs generated "
        f"(ui_font={counts['ui_font']}, world={counts['world']}, "
        f"total={total_bytes / (1024 * 1024):.2f} MiB)"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
