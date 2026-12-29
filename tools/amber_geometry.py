#!/usr/bin/env python3
"""Shared geometry for the Amber tach arc and shift lamps.

The reference arc is a shallow parabola in the 1280x480 source image.  Centers
are parameterized by arc length so segment spacing stays uniform at both ends.
Coordinates are generated into amber_arc.h; the same constants erase the baked
mock arc before runtime drawing.
"""
from __future__ import annotations

import math
from dataclasses import dataclass

WIDTH = 1280
HEIGHT = 480

# Quadratic centerline fitted to bright bar centroids in the reference JPG.
A = 4.61626756e-4
B = -0.568753148
C = 265.494285
X0 = 63.0
X1 = 1208.0

BAR_COUNT = 91
# The source artwork's ticks grow longer toward the redline (measured from
# ~22 px at the left end to ~64 px at the right end).
BAR_HALF_START = 11.0
BAR_HALF_END = 32.0
BAR_DRAW_WIDTH = 9
BAR_ERASE_WIDTH = 15

RPM_MAX = 9000
# In the supplied artwork the red/redline bars begin near 90% of the scale.
RED_FRACTION = 0.90

DOT_RADIUS = 9
DOT_ERASE_RADIUS = 13
DOT_RED_FIRST = 11
DOT_XY = [
    (814, 54),
    (848, 59),
    (883, 66),
    (917, 73),
    (951, 82),
    (985, 91),
    (1018, 101),
    (1051, 113),
    (1084, 125),
    (1117, 138),
    (1149, 152),
    (1180, 167),
    (1211, 183),
    (1242, 200),
]

# Dense arc-length lookup table.
_SAMPLES = 8192
_XS = [X0 + (X1 - X0) * i / (_SAMPLES - 1) for i in range(_SAMPLES)]
_YS = [A * x * x + B * x + C for x in _XS]
_S = [0.0]
for i in range(1, _SAMPLES):
    _S.append(_S[-1] + math.hypot(_XS[i] - _XS[i - 1], _YS[i] - _YS[i - 1]))
ARC_LENGTH = _S[-1]


def _interp_x_by_s(target_s: float) -> tuple[float, float]:
    lo = 0
    hi = len(_S) - 1
    while lo + 1 < hi:
        mid = (lo + hi) // 2
        if _S[mid] <= target_s:
            lo = mid
        else:
            hi = mid
    span = _S[hi] - _S[lo]
    t = 0.0 if span <= 1e-9 else (target_s - _S[lo]) / span
    x = _XS[lo] + (_XS[hi] - _XS[lo]) * t
    y = _YS[lo] + (_YS[hi] - _YS[lo]) * t
    return x, y


def fraction_by_x(x: float) -> float:
    if x <= X0:
        return 0.0
    if x >= X1:
        return 1.0
    # X is monotonic on this fitted interval.
    lo = 0
    hi = len(_XS) - 1
    while lo + 1 < hi:
        mid = (lo + hi) // 2
        if _XS[mid] <= x:
            lo = mid
        else:
            hi = mid
    span = _XS[hi] - _XS[lo]
    t = 0.0 if span <= 1e-9 else (x - _XS[lo]) / span
    s = _S[lo] + (_S[hi] - _S[lo]) * t
    return s / ARC_LENGTH


@dataclass(frozen=True)
class Bar:
    x1: int
    y1: int
    x2: int
    y2: int
    fraction: float
    red: bool


def bars() -> list[Bar]:
    out: list[Bar] = []
    for i in range(BAR_COUNT):
        f = i / (BAR_COUNT - 1)
        x, y = _interp_x_by_s(f * ARC_LENGTH)
        dydx = 2.0 * A * x + B
        tx, ty = 1.0, dydx
        norm = math.hypot(tx, ty)
        tx /= norm
        ty /= norm
        # Unit normal to the centerline.
        nx, ny = -ty, tx
        half_len = BAR_HALF_START + (BAR_HALF_END - BAR_HALF_START) * f
        x1 = round(x - nx * half_len)
        y1 = round(y - ny * half_len)
        x2 = round(x + nx * half_len)
        y2 = round(y + ny * half_len)
        out.append(Bar(x1, y1, x2, y2, f, f >= RED_FRACTION))
    return out


@dataclass(frozen=True)
class Dot:
    x: int
    y: int
    rpm: int
    red: bool


def centerline_points() -> list[tuple[int, int]]:
    return [((b.x1 + b.x2) // 2, (b.y1 + b.y2) // 2) for b in bars()]


def dots() -> list[Dot]:
    out: list[Dot] = []
    for i, (x, y) in enumerate(DOT_XY):
        f = fraction_by_x(float(x))
        out.append(Dot(x, y, round(f * RPM_MAX), i >= DOT_RED_FIRST))
    return out


def red_start_index() -> int:
    for i in range(BAR_COUNT):
        if i / (BAR_COUNT - 1) >= RED_FRACTION:
            return i
    return BAR_COUNT - 1
