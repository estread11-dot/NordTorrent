"""Собственный мультфильм для снимков: ночное небо, сияние, горы и озеро. Нужен numpy.
    python demo_film.py <файл.mkv> <путь к make_video.exe>"""
import subprocess, sys, math
import numpy as np
W, H, FPS, SEC = 1280, 720, 25, 60
out = sys.argv[1]
rng = np.random.default_rng(7)
x = np.linspace(0, 1, W); y = np.linspace(0, 1, H)
X, Y = np.meshgrid(x, y)
horizon = 0.66
def ridge(seed, base, amp):
    r = np.random.default_rng(seed); h = np.zeros(W)
    for k in range(1, 9):
        h += r.uniform(.4, 1) / k * np.sin(2 * math.pi * (k * 1.3 * x + r.uniform()))
    h = (h - h.min()) / (h.max() - h.min())
    return base - amp * h
far, near = ridge(3, .60, .20), ridge(11, .655, .13)
stars = [(int(rng.uniform(0, W)), int(rng.uniform(0, H * .5)), rng.uniform(.3, 1), rng.uniform(0, 6.28)) for _ in range(260)]
sky = np.stack([8 + 18 * Y, 14 + 34 * Y, 38 + 62 * Y], -1)
p = subprocess.Popen([sys.argv[2], out, str(SEC), '--raw', '--codec', 'h264_mf', '--size', f'{W}x{H}', '--rate', '5000', '--audio', 'rus,eng', '--subs', 'rus'], stdin=subprocess.PIPE)
for n in range(SEC * FPS):
    t = n / FPS
    f = sky.copy()
    for sx, sy, b, ph in stars:
        v = 190 * b * (.7 + .3 * math.sin(t * 2 + ph)); f[sy, sx] += v; f[sy, min(W - 1, sx + 1)] += v * .5
    for i, (c, g) in enumerate((((70, 235, 150), .24), ((60, 190, 220), .33), ((150, 110, 230), .15))):
        mid = g + .05 * np.sin(6 * x + t * .5 + i * 2) + .03 * np.sin(15 * x - t * .8 + i)
        d = Y - mid[None, :]
        band = np.where(d < 0, np.exp(-(d / .035) ** 2), np.exp(-(d / .16) ** 2)) * (.55 + .45 * np.sin(22 * x + t + i * 3) ** 2)[None, :]
        f += band[..., None] * np.array(c) * .55
    f[Y > far[None, :]] = (20, 32, 52)
    f[Y > near[None, :]] = (9, 16, 26)
    hy = int(H * horizon); depth = H - hy
    src = f[hy - 1 - np.minimum((np.arange(depth) * .95).astype(int), hy - 1)]
    for r in range(depth):
        src[r] = np.roll(src[r], int(3 * math.sin(r * .45 + t * 2.2) * (1 + r / 60)), 0)
    f[hy:] = src * (.62 - .30 * np.linspace(0, 1, depth))[:, None, None] + np.array((3, 8, 14))
    p.stdin.write(np.clip(f, 0, 255).astype(np.uint8).tobytes())
p.stdin.close(); sys.exit(p.wait())
