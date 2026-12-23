"""Reproduce the December 2026 AppleColor RGB study from the original photo directory.

Requires NumPy, Pillow and SciPy. Patch coordinates, Bayer layout, black level
and approximate Fourier peak locations are specific to these exposures.
"""
import argparse
from pathlib import Path

import numpy as np
from PIL import Image, TiffImagePlugin
from scipy.optimize import least_squares
from scipy.special import chndtr


def spectrum(values):
    window = np.outer(np.hanning(256), np.hanning(256))
    plane = values - values.mean((0, 1))
    if values.ndim == 3:
        window = window[:, :, None]
    return abs(np.fft.fftshift(np.fft.fft2(plane * window, axes=(0, 1)), axes=(0, 1)))


def peak(magnitude, x, y, radius=4):
    """Interpolate a Fourier peak to sub-bin precision in cycles per sample."""
    i, j = 128 + y, 128 + x
    box = magnitude[i-radius:i+radius+1, j-radius:j+radius+1]
    dy, dx = np.unravel_index(box.argmax(), box.shape)
    i, j = i + dy - radius, j + dx - radius

    def offset(triple):
        a, b, c = np.log(triple)
        return .5 * (a-c) / (a+c-2*b)

    return np.array([j-128 + offset(magnitude[i, j-1:j+2]),
                     i-128 + offset(magnitude[i-1:i+2, j])]) / 256


def jpeg_lattice(photo, field):
    measurements = []
    for y in (220, 440, 660, 880, 1100):
        for x in (426, 726, 1026, 1326, 1626, 1926, 2226):
            patch = photo[y-128:y+128, x-128:x+128]
            m = spectrum(patch.mean(2) if field in 'LM' else patch[:, :, 'BCD'.index(field)])
            horizontal = peak(m, 48, 0)
            u, v = peak(m, 24, -42), peak(m, 24, 42)
            # Least-squares constraint on the three reciprocal vectors.
            correction = (horizontal-u-v)/3
            a, b = np.linalg.inv([u+correction, v+correction]).T
            length = np.linalg.norm
            angle = np.degrees(np.arccos(a @ b / length(a) / length(b)))
            row = [length(a+b)/2, length(b-a), angle, 1/length(peak(m, 0, 23))]
            if field in 'LM':
                stripe = peak(m, 13, 0, 3) if field == 'L' else peak(m, 26, 0, 2)
                row.append(length(horizontal)/length(stripe) * (160 if field == 'L' else 320))
            measurements.append(row)
    print(field, 'central', np.round(measurements[11], 3),
          'median', np.round(np.median(measurements, axis=0), 3))


def raw_planes(path):
    """Read the uncompressed RGGB strips without interpolation."""
    with path.open('rb') as f:
        tags = TiffImagePlugin.ImageFileDirectory_v2(f.read(8))
        f.seek(tags.next)
        tags.load(f)
    if (tags[256] != 4032 or tags[257] != 3024 or tags[259] != 1 or
            tags[33422] != bytes([0, 1, 1, 2]) or not np.all(np.diff(tags[273]) == 8064)):
        raise ValueError(f'Unexpected DNG layout in {path}')
    return np.memmap(path, dtype='<u2', mode='r', offset=tags[273][0], shape=(3024, 4032))


def patch(raw, x, y, n):
    tile = raw[y-n:y+n, x-n:x+n].astype(float) - 64
    return np.stack([tile[k//2::2, k%2::2] for k in range(4)], axis=2)


def triad(raw):
    """Measure primary offsets within one exposure to avoid registration error."""
    white, red, green, blue = [patch(im, 2016, 1512, 256) for im in raw[:4]]
    unmix = np.linalg.pinv(np.array([p.mean((0, 1)) for p in (red, green, blue)]).T)
    m = spectrum(white).sum(2)
    weighted = (white-white.mean((0, 1))) * np.outer(np.hanning(256), np.hanning(256))[:, :, None]
    for x, y in [(34, -61), (36, 60), (70, -1)]:
        fx, fy = peak(m, x, y, 6)/2
        phase = np.exp(-2j*np.pi*np.arange(256)[:, None]*2*np.array([fx, fy]))
        coeff = np.einsum('ijk,i,j->k', weighted, phase[:, 1], phase[:, 0])
        rgb = unmix @ (coeff * np.exp(-2j*np.pi*np.array([0, fx, fy, fx+fy])))
        print('RGB phase relative to green (cycles)', np.round(np.angle(rgb/rgb[1])/(2*np.pi), 3))


def radial_profile(tile, plane):
    """Fold a 192-square patch into 0.02-pitch rings using its own lattice."""
    window = np.outer(np.hanning(96), np.hanning(96))
    centered = (tile-tile.mean((0, 1))) * window[:, :, None]
    m = abs(np.fft.fftshift(np.fft.fft2(centered, s=(256, 256), axes=(0, 1)), axes=(0, 1))).sum(2)
    f, g, h = [peak(m, x, y, 6)/2 for x, y in [(34, -61), (36, 60), (70, -1)]]
    basis = np.array([f, g]) + (h-f-g)/3
    y, x = np.indices(window.shape)*2 - 96
    uv = basis @ np.array([x.ravel()+plane%2, y.ravel()+plane//2])
    values = tile[:, :, plane].ravel()
    if values.max() >= 959:
        raise ValueError('Selected sensor plane is clipped')
    phase = -np.angle(np.exp(-2j*np.pi*uv) @ (values*window.ravel()))/(2*np.pi)
    uv -= phase[:, None]
    u, v = uv - np.rint(uv)
    rings = (np.sqrt(u*u+v*v+u*v)/.02).astype(int)
    profile = (np.bincount(rings, values)/np.maximum(np.bincount(rings), 1))[:25]
    return profile / profile[:2].mean()


def fit(profile, gaussian):
    r = (np.arange(25)+.5)*.02

    def model(params):
        base, amplitude, sigma = params[:3]
        # Integral of a 2D Gaussian over a disk via the noncentral chi-square CDF.
        shape = (np.exp(-.5*(r/sigma)**2) if gaussian else
                 chndtr((params[3]/2/sigma)**2, 2, (r/sigma)**2))
        return base + amplitude*shape

    n = 3 if gaussian else 4
    result = least_squares(lambda p: model(p)-profile, [.03, 1, .13, .25][:n],
                           bounds=([0, 0, .03, .02][:n], [.3, 100, .4, .6][:n]))
    return result.x, model(result.x)


def profiles(raw):
    for field, im, planes in zip('BCDE', raw[1:], [(0, 1), (0, 3), (1, 2), (1, 2)]):
        samples = []
        for y in (1320, 1512, 1704):
            for x in (1824, 2016, 2208):
                tile = patch(im, x, y, 96)
                samples.append(np.mean([radial_profile(tile, k) for k in planes], axis=0))
        errors = []
        for gaussian in (True, False):
            predictions = [fit(np.delete(samples, i, 0).mean(0), gaussian)[1] for i in range(9)]
            errors.append(np.sqrt(np.mean(np.square(np.subtract(predictions, samples)))))
        params = fit(np.mean(samples, 0), False)[0]
        print(field, 'diameter, sigma', params[3:1:-1].round(4),
              'Gaussian/disk prediction RMSE', np.round(errors, 4))


def crosshair(image):
    """Center the stroke in each section to compensate for curvature."""
    x, y = image.mean(0).argmax(), image.mean(1).argmax()
    grid = np.linspace(-3, 3, 241)
    for vertical, frame, center, skip, scale in [(True, image.T, y, x, 11.1),
                                                (False, image, x, y, 4.93)]:
        sections = []
        for i in range(0, len(frame), 128):
            distance = abs(i+64-skip)
            if distance < 100 or (vertical and distance > 680):
                continue
            p = frame[i:i+128, center-32:center+33]/255.
            t = np.arange(-32, 33)
            q = np.where(p < .04045, p/12.92, ((p+.055)/1.055)**2.4).mean(0)
            q = np.maximum(q-np.median(q[abs(t)>24]), 0)
            centroid = q @ t / q.sum()
            w = q * (abs(t-centroid) < scale*(1.4 if vertical else 2.6))
            centroid = w @ t / w.sum()
            sections.append(np.interp(grid, (t-centroid)/scale, q/q.sum()))
        avg = np.mean(sections, 0)
        result = least_squares(lambda v: v[0]*np.exp(-.5*((grid-v[1])/v[2])**2)-avg/avg.max(),
                               [1, 0, .4], bounds=([0, -1, .05], [2, 1, 2]))
        yield round(result.x[2]*2.355, 3)


def main(folder):
    files = sorted(folder.glob('*.jpg'))
    if len(files) != 18:
        raise ValueError('Expected the 18 original A–R JPEGs in filename order')
    raw = [raw_planes(folder/f'2026-12-22_{stamp}.dng') for stamp in
           ('20-51-59', '20-52-07', '20-52-14', '20-52-22', '21-16-46')]
    print('Column step, vertical pitch, angle, scanline period, optional column count')
    for field in 'BCDLMGHIJK':
        with Image.open(files[ord(field)-65]) as im:
            photo = np.asarray(im.convert('RGB'))
        if field in 'BCDLM':
            jpeg_lattice(photo, field)
        else:
            vertical, horizontal = crosshair(photo[:, :, 0 if field == 'H' else 2 if field == 'J' else 1])
            print(field, 'FWHM (scanlines, SHR pixels)', vertical, horizontal if field != 'K' else 'too dim')
    triad(raw)
    profiles(raw)


if __name__ == '__main__':
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument('folder', type=Path)
    main(cli.parse_args().folder)
