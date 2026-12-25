#!/usr/bin/env python3
"""Looks for patterns that repeat (grids, weaving) in screenshots: weave.py PICTURE...

Every square of 160 pixels, without its coarse shades, is laid over itself, shifted by 8 to 32 pixels, and by twice
as much. In a grid both match, with a dip between them, and that in two directions; clouds, woods and waves may match
once, by chance, and layers at the horizon in one direction.
Prints OK or FAIL with the place and the shift for each picture; the exit code is 1 if any failed.
Needs numpy and ffmpeg."""
import os
os.environ.setdefault("OPENBLAS_NUM_THREADS", "1")
import subprocess
import sys
import numpy as np

N, LIMIT = 160, 0.35
hann = np.hanning(N)[:, None] * np.hanning(N)[None]
fy, fx = np.meshgrid(np.fft.fftfreq(N), np.fft.fftfreq(N), indexing="ij")
f2 = fx * fx + fy * fy
band = (1 - np.exp(-2 * np.pi**2 * 9.0**2 * f2)) * np.exp(-2 * np.pi**2 * 0.8**2 * f2)
g = np.linspace(-1, 1, N)
slopes = np.stack([np.broadcast_to(z, (N, N)) for z in (np.ones((N, N)), g[None], g[:, None], g[None] * g[:, None], g[None] ** 2, g[:, None] ** 2)], -1)
fit = np.linalg.pinv(slopes.reshape(-1, 6))
edge = np.clip((1 - np.abs(g)) * 8, 0, 1)
edge = edge[:, None] * edge[None]
own = np.fft.ifft2(np.abs(np.fft.fft2(hann, (2 * N, 2 * N))) ** 2).real
own = own.clip(own[0, 0] * 0.12)
sy, sx = np.meshgrid(np.arange(-32, 33), np.arange(0, 33), indexing="ij")
far = np.hypot(sx, sy)
shifts = [(int(y), int(x)) for y, x, d in zip(sy.ravel(), sx.ravel(), far.ravel()) if 8 <= d <= 32]


def picture(name):
    size = subprocess.run(["ffprobe", "-v", "error", "-show_entries", "stream=width,height", "-of", "csv=p=0", name], capture_output=True, text=True).stdout
    w, h = map(int, size.strip().split(","))
    raw = subprocess.run(["ffmpeg", "-v", "error", "-i", name, "-f", "rawvideo", "-pix_fmt", "gray", "-"], capture_output=True).stdout
    return np.frombuffer(raw, np.uint8).reshape(h, w).astype(float)


def look(a, step=54):
    """The squares, the most woven first: how much, x, y, shift."""
    out = []
    for y in range(0, a.shape[0] - N + 1, step):
        for x in range(0, a.shape[1] - N + 1, step):
            p = a[y:y + N, x:x + N]
            if p.min() < 8:
                continue
            p = p - slopes @ (fit @ p.ravel())  # (or it would ring where the edges meet)
            q = np.fft.ifft2(np.fft.fft2(p * edge) * band).real
            s = q.std()
            # (A smooth sky has only the steps between its shades; and a few shapes on an even ground may stand in line by chance.)
            if s < 1.5 or (q**4).mean() > 7 * s**4:
                continue
            c = np.fft.ifft2(np.abs(np.fft.fft2(np.clip(q, -2.5 * s, 2.5 * s) * hann, (2 * N, 2 * N))) ** 2).real / own
            c /= c[0, 0]
            c = np.roll(c, (70, 70), (0, 1))[:141, :141]  # (no shift in the middle)
            found = []
            for v, u in shifts:
                once = c[70 + v, 70 + u]
                if once < 0.15 or once < c[69 + v:72 + v, 69 + u:72 + u].max():
                    continue
                twice = c[68 + 2 * v:73 + 2 * v, 68 + 2 * u:73 + 2 * u].max()
                dip = min(c[70 + round(v * t), 70 + round(u * t)] for t in (0.3, 0.4, 0.5, 0.6, 0.7))
                found.append((min(once, twice) - max(dip, 0.0), u, v))
            best = (0.0, 0, 0)
            for k, (m, u, v) in enumerate(found):
                for m2, u2, v2 in found[:k]:
                    if min(m, m2) > best[0] and abs(u * v2 - v * u2) > 0.4 * np.hypot(u, v) * np.hypot(u2, v2):
                        best = (min(m, m2), u, v)
            out.append((best[0], x + N // 2, y + N // 2, best[1], best[2]))
    return sorted(out, reverse=True) or [(0.0, 0, 0, 0, 0)]


if __name__ == "__main__":
    bad = 0
    for name in sys.argv[1:]:
        top = look(picture(name))[0]
        bad += top[0] > LIMIT
        print("weave %s: %s (%.2f%s)" % (os.path.basename(name)[:-4], "FAIL" if top[0] > LIMIT else "OK", top[0], " about x %d y %d, every %+d %+d pixels" % top[1:] if top[0] > 0.2 else ""))
    sys.exit(1 if bad else 0)
