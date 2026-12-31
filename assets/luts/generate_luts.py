#!/usr/bin/env python3
"""Regenerate the bundled .cube LUTs.

The LUTs are intentionally gentle: they add an S-curve for contrast and a
small vibrance lift (more boost for less-saturated pixels, almost none for
already saturated pixels). Endpoints stay at 0 and 1, so they do not clip
new detail on their own.

Usage: python3 generate_luts.py
"""

from pathlib import Path

SIZE = 33


def smoothstep(x: float) -> float:
    return x * x * (3.0 - 2.0 * x)


def transform(r: float, g: float, b: float, contrast: float, base_sat: float, extra_sat: float):
    # Contrast S-curve around 0.5, applied per channel before saturation.
    r1 = r + contrast * (smoothstep(r) - r)
    g1 = g + contrast * (smoothstep(g) - g)
    b1 = b + contrast * (smoothstep(b) - b)

    chroma = max(r1, g1, b1) - min(r1, g1, b1)
    luma = 0.2126 * r1 + 0.7152 * g1 + 0.0722 * b1
    sat = base_sat + extra_sat * (1.0 - chroma)
    out = []
    for c in (r1, g1, b1):
        v = luma + (c - luma) * sat
        out.append(max(0.0, min(1.0, v)))
    return out


def write_cube(path: Path, title: str, contrast: float, base_sat: float, extra_sat: float) -> None:
    lines = [f'TITLE "{title}"', f"LUT_3D_SIZE {SIZE}", "DOMAIN_MIN 0.0 0.0 0.0", "DOMAIN_MAX 1.0 1.0 1.0"]
    # Adobe CUBE ordering: red varies fastest, then green, then blue.
    for bi in range(SIZE):
        b = bi / (SIZE - 1)
        for gi in range(SIZE):
            g = gi / (SIZE - 1)
            for ri in range(SIZE):
                r = ri / (SIZE - 1)
                ro, go, bo = transform(r, g, b, contrast, base_sat, extra_sat)
                lines.append(f"{ro:.6f} {go:.6f} {bo:.6f}")
    path.write_text("\n".join(lines) + "\n", encoding="utf-8")


def main() -> None:
    here = Path(__file__).resolve().parent
    write_cube(here / "fgd_contrast_v1.cube", "FixedGPUDLSS Contrast + Vibrance v1", 0.18, 1.04, 0.10)
    write_cube(here / "fgd_dehaze_v1.cube", "FixedGPUDLSS Dehaze Contrast + Vibrance v1", 0.32, 1.06, 0.12)


if __name__ == "__main__":
    main()

# Regeneration is local-only; the committed .cube files are frozen.
