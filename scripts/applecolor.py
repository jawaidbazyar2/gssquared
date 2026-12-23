"""Offline AppleColor RGB experiment for GSSquared guest PNG captures.

Install numpy, scipy and Pillow. Run python3 scripts/applecolor.py in.png out.png
Use --slope 0 to compare level scanlines and --compensation 0 for the
original dot-only rendering. Input must precede CRT effects.
"""
import argparse
import math
from pathlib import Path

import numpy as np
from PIL import Image
from scipy.ndimage import gaussian_filter, uniform_filter
from scipy.special import ndtr


def active_area(path):
    """Remove exact line doubling and the IIgs border from known capture sizes."""
    with Image.open(path) as image:
        rgb = np.asarray(image.convert("RGB"))
    h, w = rgb.shape[:2]
    if h in (384, 400, 480):
        if not np.array_equal(rgb[::2], rgb[1::2]):
            raise ValueError("Expected identical pairs of scanlines in doubled capture")
        rgb = rgb[::2]
    if len(rgb) == 240 and w in (736, 644):
        left, width, height = (48, 640, 200) if w == 736 else (42, 560, 192)
        rgb = rgb[19:19+height, left:left+width]
    if rgb.shape[:2] not in ((200, 640), (200, 320), (192, 560)):
        raise ValueError("Expected a IIgs guest PNG or active 640/320×200 or 560×192 raster")
    return (rgb / 255.0) ** 2.2


def beam(signal, x, y, slope, horizontal):
    """Evaluate beam energy at fixed phosphor centers in source-pixel coordinates."""
    h, w = signal.shape
    # Integrate the horizontal Gaussian across each rectangular source pulse.
    sigma = horizontal * w / 640
    taps = np.arange(-math.ceil(4*sigma), math.ceil(4*sigma)+1)
    col = np.floor(x).astype(int)[:, None] + taps
    dx = col - x[:, None]
    weights = ndtr((dx+1)/sigma) - ndtr(dx/sigma)
    weights *= (col >= 0) & (col < w)
    drive = (signal[:, col.clip(0, w-1)] * weights).sum(axis=2)

    # Descending sweep moves the beam, never the glass. Anchor at mid-screen.
    line = y[:, None] - .5 - slope * (x[None, :] / w - .5)
    base = np.floor(line).astype(int)
    light = np.zeros_like(line)
    for offset in (-1, 0, 1, 2):
        row = base + offset
        level = drive[row.clip(0, h-1), np.arange(len(x))]
        # Effective spot before optical spread and tone mapping. Calibrated
        # against G at default gain. The dim endpoint is provisional.
        sigma_y = .175 + .049 * np.sqrt(level)
        light += level * np.exp(-.5 * ((line-row)/sigma_y)**2) * ((row >= 0) & (row < h))
    return light


def dot_profile(pitch, blur):
    """Tabulate a circular emitter blurred by optics and integrated over one pixel."""
    samples = 101
    step = 1 / (samples * pitch)
    radius = math.ceil((.19 + 4*blur + .5/pitch) / step)
    t = np.arange(-radius, radius+1) * step
    disk = (t[:, None]**2 + t**2 <= .19**2).astype(float)
    spread = gaussian_filter(disk, blur/step, mode="constant")
    coverage = uniform_filter(spread, samples, mode="constant")
    return coverage.clip(0, 1), radius, samples


def render(rgb, width=3200, slope=40/65, horizontal=.49, blur=.08, gain=2.5,
           compensation=4.0):
    rows, cols = rgb.shape[:2]
    # 600 staggered columns across the active raster, 1.81 pitches per line.
    step = width / 600
    pitch = step * 2 / np.sqrt(3)
    height = round(rows * 1.81 * pitch)
    profile, radius, samples = dot_profile(pitch, blur)
    frame = np.zeros((height, width, 3), dtype=np.float32)
    px = np.arange(width) + .5
    for channel in range(3):
        for parity in (0, 1):
            # Alternate rows shift by a column. RGB neighbors are 2/3 column apart.
            x = (2*np.arange(-1, 302) + parity + (channel-1)*2/3) * step
            y = (np.arange(-1, math.ceil(height/pitch)+1) + parity/2) * pitch
            energy = beam(rgb[:, :, channel], x*cols/width, y/(pitch*1.81),
                          slope, horizontal)
            # On a given row the same-color dots are sqrt(3) pitches apart.
            nearest = np.rint((px-x[0])/(2*step)).astype(int)
            ix = radius + np.rint((px-x[nearest])*samples).astype(int)
            valid = (ix >= 0) & (ix <= 2*radius)
            ix = ix.clip(0, 2*radius)
            for cy, values in zip(y, energy):
                lo = max(0, math.floor(cy-radius/samples))
                hi = min(height, math.ceil(cy+radius/samples))
                if lo >= hi:
                    continue
                iy = radius + np.rint((np.arange(lo, hi)+.5-cy)*samples).astype(int)
                coverage = profile[iy.clip(0, 2*radius)[:, None], ix]
                frame[lo:hi, :, channel] += coverage * (values[nearest] * valid)
    # Display compensation, separate from the measured optical spread.
    # Redistribute extra energy locally before the highlight rolloff. A gain
    # increase alone mostly brightens dots that are already near the ceiling.
    if compensation:
        for channel in range(3):
            plane = frame[:, :, channel]
            plane += compensation * gaussian_filter(plane, .35 * pitch)

    # Exposure is a viewing preference. Apply a soft shoulder in linear light.
    frame *= gain
    frame /= 1 + frame
    return Image.fromarray(np.rint(255 * frame**(1/2.2)).astype(np.uint8))


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("input", type=Path)
    cli.add_argument("output", type=Path)
    cli.add_argument("--width", type=int, default=3200, help="active output pixels (1600–6000)")
    cli.add_argument("--slope", type=float, default=40/65, help="scanline drop across active width")
    cli.add_argument("--horizontal", type=float, default=.49, help="horizontal sigma in 640 pixels")
    cli.add_argument("--blur", type=float, default=.08, help="optical sigma in dot pitches")
    cli.add_argument("--gain", type=float, default=2.5, help="exposure before tone mapping")
    cli.add_argument("--compensation", type=float, default=4.0,
                     help="extra local light in multiples of dot energy (default 4, original 0)")
    args = cli.parse_args()
    if not 1600 <= args.width <= 6000 or not 0 <= args.blur <= .11:
        cli.error("Use width 1600–6000 and blur 0–0.11 for the supported dot sampling range")
    if not 0 < args.horizontal <= 4 or not 0 < args.gain <= 100 or not abs(args.slope) <= 10:
        cli.error("Check horizontal spread, gain and slope")
    if args.input.resolve() == args.output.resolve():
        cli.error("Choose a different file for output")
    if not 0 <= args.compensation <= 20:
        cli.error("Compensation must be between 0 and 20")
    render(active_area(args.input), args.width, args.slope, args.horizontal,
           args.blur, args.gain, args.compensation).save(args.output)
