"""Generates the app's art and audio (all original):
  icon.png (48x48 HOME Menu icon), banner.png (flat 256x128 fallback banner),
  banner_logo_3d.png (source for the voxel 3D banner, see tools/gen_banner3d.py),
  banner_chiptune.wav / banner_chill.wav / banner_shop.wav (banner jingles, ~2.9 s each),
  banner.wav (the chosen jingle as 32 kHz stereo for the HOME Menu; pass its name as argv[1]).

  python assets/make_art.py [chiptune|chill|shop|lofi|arcade|dreamy|funk|kawaii|synthwave|orchestral|tropical|space|jazzy]
"""
import math, shutil, sys, wave
from pathlib import Path
import numpy as np
from PIL import Image, ImageDraw, ImageFilter, ImageFont

OUT = Path(__file__).parent
STONE, STONE2, STONE3 = (0x0c, 0x0a, 0x09), (0x1c, 0x19, 0x17), (0x29, 0x25, 0x24)
GREEN, GREEN_L = (0x0a, 0xb3, 0x79), (0x34, 0xd3, 0x99)
PINK, PURPLE = (0xf4, 0x72, 0xb6), (0x7c, 0x3a, 0xed)


def font(size, names=("seguibl.ttf", "segoeuib.ttf", "arialbd.ttf")):
    for n in names:
        try:
            return ImageFont.truetype(n, size)
        except OSError:
            pass
    return ImageFont.load_default()


def lerp(a, b, t):
    return tuple(int(x + (y - x) * t) for x, y in zip(a, b))


def diag_gradient(w, h, c0, c1):
    x = np.linspace(0, 1, w)[None, :]
    y = np.linspace(0, 1, h)[:, None]
    t = np.clip((x + y) / 2, 0, 1)[..., None]
    arr = np.array(c0)[None, None] * (1 - t) + np.array(c1)[None, None] * t
    a = np.full((h, w, 1), 255)
    return Image.fromarray(np.concatenate([arr, a], 2).astype(np.uint8), "RGBA")


def rounded_mask(w, h, r):
    m = Image.new("L", (w, h), 0)
    ImageDraw.Draw(m).rounded_rectangle([0, 0, w - 1, h - 1], radius=r, fill=255)
    return m


def glow(img, radius, color, alpha):
    a = img.getchannel("A").filter(ImageFilter.GaussianBlur(radius))
    g = Image.new("RGBA", img.size, color + (0,))
    g.putalpha(a.point(lambda v: v * alpha // 255))
    return g


def mini_3ds(S):
    """A little open 3DS showing a colourful theme, drawn at scale S (canvas S x S)."""
    img = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)
    u = S / 100
    # top shell + screen (theme: pink->purple sky with stars and hills)
    d.rounded_rectangle([12 * u, 10 * u, 88 * u, 52 * u], radius=7 * u, fill=(0xf5, 0xf5, 0xf4, 255))
    scr = diag_gradient(int(66 * u), int(32 * u), PINK, PURPLE)
    sd = ImageDraw.Draw(scr)
    w, h = scr.size
    sd.ellipse([-0.2 * w, 0.62 * h, 0.7 * w, 1.6 * h], fill=GREEN + (255,))
    sd.ellipse([0.45 * w, 0.7 * h, 1.3 * w, 1.7 * h], fill=GREEN_L + (255,))
    for sx, sy, r in ((0.15, 0.2, 0.05), (0.42, 0.12, 0.035), (0.8, 0.25, 0.045), (0.62, 0.38, 0.03)):
        sd.ellipse([(sx - r) * w, (sy - r) * w, (sx + r) * w, (sy + r) * w], fill=(255, 255, 255, 230))
    img.paste(scr, (int(17 * u), int(15 * u)), rounded_mask(w, h, int(3 * u)))
    # hinge + bottom shell + touch screen + buttons
    d.rectangle([14 * u, 52 * u, 86 * u, 56 * u], fill=(0xd6, 0xd3, 0xd1, 255))
    d.rounded_rectangle([12 * u, 56 * u, 88 * u, 92 * u], radius=7 * u, fill=(0xe7, 0xe5, 0xe4, 255))
    d.rounded_rectangle([30 * u, 60 * u, 70 * u, 87 * u], radius=2 * u, fill=STONE2 + (255,))
    for i in range(3):
        d.rounded_rectangle([34 * u, (64 + i * 7) * u, (66 - i * 6) * u, (68 + i * 7) * u], radius=1.5 * u, fill=STONE3 + (255,))
    d.ellipse([17 * u, 66 * u, 25 * u, 74 * u], fill=(0x78, 0x71, 0x6c, 255))
    for bx, by in ((79, 64), (83, 69), (75, 69), (79, 74)):
        d.ellipse([(bx - 2.2) * u, (by - 2.2) * u, (bx + 2.2) * u, (by + 2.2) * u], fill=(0x78, 0x71, 0x6c, 255))
    return img


def download_badge(S, cx, cy, r):
    img = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)
    d.ellipse([cx - r, cy - r, cx + r, cy + r], fill=GREEN + (255,), outline=(255, 255, 255, 255), width=max(2, int(r * 0.16)))
    t = r * 0.2
    d.rectangle([cx - t / 2, cy - r * 0.5, cx + t / 2, cy + r * 0.12], fill=(255, 255, 255, 255))
    d.polygon([(cx - r * 0.42, cy + r * 0.02), (cx + r * 0.42, cy + r * 0.02), (cx, cy + r * 0.5)], fill=(255, 255, 255, 255))
    d.rectangle([cx - r * 0.45, cy + r * 0.56, cx + r * 0.45, cy + r * 0.56 + t * 0.8], fill=(255, 255, 255, 255))
    return img


def make_icon():
    S = 48 * 8
    bg = diag_gradient(S, S, (0x16, 0x13, 0x11), STONE)
    gl = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    ImageDraw.Draw(gl).ellipse([-S * 0.3, -S * 0.45, S * 1.3, S * 0.55], fill=GREEN + (90,))
    bg = Image.alpha_composite(bg, gl.filter(ImageFilter.GaussianBlur(S * 0.12)))
    icon = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    icon.paste(bg, (0, 0), rounded_mask(S, S, S // 5))
    dev = mini_3ds(S)
    icon = Image.alpha_composite(icon, glow(dev, 10, (0, 0, 0), 160))
    icon = Image.alpha_composite(icon, dev)
    icon = Image.alpha_composite(icon, download_badge(S, S * 0.76, S * 0.74, S * 0.17))
    border = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    ImageDraw.Draw(border).rounded_rectangle([3, 3, S - 4, S - 4], radius=S // 5, outline=GREEN + (200,), width=8)
    icon = Image.alpha_composite(icon, border)
    icon.resize((48, 48), Image.LANCZOS).save(OUT / "icon.png")


def make_banner():
    W, H, SS = 256, 128, 4
    img = Image.new("RGBA", (W * SS, H * SS), (0, 0, 0, 0))
    ch = int(H * SS * 0.84)
    top = (H * SS - ch) // 2
    card = diag_gradient(W * SS, ch, (0x1f, 0x1b, 0x19), STONE)
    gl = Image.new("RGBA", card.size, (0, 0, 0, 0))
    ImageDraw.Draw(gl).ellipse([-200, -300, W * SS + 200, ch * 0.6], fill=GREEN + (80,))
    card = Image.alpha_composite(card, gl.filter(ImageFilter.GaussianBlur(60)))
    img.paste(card, (0, top), rounded_mask(W * SS, ch, 48))
    d = ImageDraw.Draw(img)
    d.rounded_rectangle([6, top + 6, W * SS - 7, top + ch - 7], radius=44, outline=GREEN + (255,), width=8)
    dev = mini_3ds(int(ch * 0.95))
    dx, dy = 30, top + (ch - dev.height) // 2
    img.alpha_composite(glow(dev, 14, (0, 0, 0), 170), (dx + 6, dy + 10))
    img.alpha_composite(dev, (dx, dy))
    img.alpha_composite(download_badge(dev.width, int(dev.width * 0.78), int(dev.height * 0.76), int(dev.width * 0.15)), (dx, dy))
    d = ImageDraw.Draw(img)
    tx = dx + dev.width + 18
    d.text((tx, top + 84), "Themezer", font=font(100), fill=(255, 255, 255))
    d.text((tx + 6, top + 232), "3DS THEME BROWSER", font=font(34), fill=GREEN_L)
    img.resize((W, H), Image.LANCZOS).save(OUT / "banner.png")


def make_logo3d():
    """Source for the voxel banner: logo mark on top, gap, wordmark below (blender_banner.py splits at the gap)."""
    mark = Image.new("RGBA", (900, 900), (0, 0, 0, 0))
    sq = diag_gradient(900, 900, PINK, PURPLE)
    mark.paste(sq, (0, 0), rounded_mask(900, 900, 230))
    dev = mini_3ds(900)
    # white console silhouette on the gradient square, with the screens cut through in colour
    d = ImageDraw.Draw(mark)
    u = 9
    d.rounded_rectangle([18 * u, 14 * u, 82 * u, 50 * u], radius=6 * u, fill=(255, 255, 255, 255))
    d.rounded_rectangle([24 * u, 19 * u, 76 * u, 45 * u], radius=3 * u, fill=GREEN + (255,))
    d.rounded_rectangle([18 * u, 53 * u, 82 * u, 86 * u], radius=6 * u, fill=(255, 255, 255, 255))
    d.rounded_rectangle([33 * u, 57 * u, 67 * u, 82 * u], radius=2 * u, fill=(0x1c, 0x19, 0x17, 255))
    del dev
    f = font(250)
    word = "THEMEZER"
    tw = int(ImageDraw.Draw(mark).textlength(word, font=f))
    W = max(900, tw) + 40
    img = Image.new("RGBA", (W, 900 + 140 + 260), (0, 0, 0, 0))
    img.alpha_composite(mark, ((W - 900) // 2, 0))
    ImageDraw.Draw(img).text(((W - tw) // 2, 900 + 120), word, font=f, fill=GREEN_L + (255,))
    img.save(OUT / "banner_logo_3d.png")


# ---------------------------------------------------------------- audio
RATE = 22050
LEN = 2.9


def midi(n):
    return 440.0 * 2 ** ((n - 69) / 12)


def adsr(n, a, d, s, r_len, total):
    t = np.arange(total) / RATE
    env = np.where(t < a, t / max(a, 1e-4), s + (1 - s) * np.exp(-(t - a) / max(d, 1e-4)))
    rel = np.clip((t - n) / max(r_len, 1e-4), 0, 1)
    return env * (1 - rel)


def tone(kind, f, dur, vel, tail=0.25):
    total = int((dur + tail) * RATE)
    t = np.arange(total) / RATE
    ph = f * t
    if kind == "pulse":
        w = np.where((ph % 1) < 0.25, 1.0, -1.0) * 0.6
        e = adsr(dur, 0.003, 0.15, 0.6, 0.03, total)
    elif kind == "pulse12":
        w = np.where((ph % 1) < 0.125, 1.0, -1.0) * 0.5
        e = adsr(dur, 0.003, 0.1, 0.5, 0.02, total)
    elif kind == "tri":
        w = (4 * np.abs((ph % 1) - 0.5) - 1) * 0.9
        e = adsr(dur, 0.002, 0.3, 0.8, 0.02, total)
    elif kind == "pad":
        w = (np.sin(2 * np.pi * ph) + 0.5 * np.sin(2 * np.pi * ph * 1.005) + 0.3 * np.sin(2 * np.pi * ph * 2.001)) * 0.45
        e = adsr(dur, 0.35, 1.0, 0.85, tail, total)
    elif kind == "bell":
        mod = np.sin(2 * np.pi * ph * 3.0) * 1.6 * np.exp(-t * 5)
        w = np.sin(2 * np.pi * ph + mod) * 0.8
        e = np.exp(-t * 2.2) * np.clip(t / 0.004, 0, 1)
    elif kind == "marimba":
        mod = np.sin(2 * np.pi * ph * 3.5) * 2.0 * np.exp(-t * 20)
        w = np.sin(2 * np.pi * ph + mod) * 0.9 + 0.2 * np.sin(4 * np.pi * ph) * np.exp(-t * 10)
        e = np.exp(-t * 5.5) * np.clip(t / 0.002, 0, 1)
    elif kind == "vibe":
        w = (np.sin(2 * np.pi * ph) + 0.25 * np.sin(2 * np.pi * ph * 4.0) * np.exp(-t * 6)) * 0.7
        e = np.exp(-t * 1.6) * np.clip(t / 0.003, 0, 1) * (1 + 0.25 * np.sin(2 * np.pi * 5.5 * t))
    elif kind == "bass":
        w = (np.sin(2 * np.pi * ph) + 0.3 * np.sin(4 * np.pi * ph)) * 0.9
        e = adsr(dur, 0.005, 0.25, 0.7, 0.05, total)
    elif kind == "saw":
        w = sum(np.sin(2 * np.pi * ph * k) / k for k in range(1, 12)) * 0.5
        e = adsr(dur, 0.01, 0.2, 0.7, 0.06, total)
    elif kind == "strings":
        w = sum(np.sin(2 * np.pi * ph * k * d) / k for k in range(1, 8) for d in (0.997, 1.0, 1.004)) * 0.22
        e = adsr(dur, 0.25, 0.8, 0.9, tail, total)
    elif kind == "organ":
        w = (np.sin(2 * np.pi * ph) + 0.6 * np.sin(4 * np.pi * ph) + 0.35 * np.sin(6 * np.pi * ph) + 0.2 * np.sin(8 * np.pi * ph)) * 0.45
        e = adsr(dur, 0.01, 0.1, 0.95, 0.05, total) * (1 + 0.12 * np.sin(2 * np.pi * 6.5 * t))
    elif kind == "pluck":                       # Karplus-Strong string
        per = max(2, int(RATE / f))
        rng = np.random.default_rng(int(f * 10))
        w = np.zeros(total)
        w[:per] = rng.uniform(-1, 1, per)
        for k in range(per, total):
            w[k] = 0.497 * (w[k - per] + w[k - per + 1 if k - per + 1 < k else k - per])
        e = adsr(dur, 0.001, 1.0, 1.0, 0.08, total)
    elif kind == "steel":
        w = (np.sin(2 * np.pi * ph) + 0.5 * np.sin(2 * np.pi * ph * 2.0) * np.exp(-t * 4)
             + 0.35 * np.sin(2 * np.pi * ph * 3.01) * np.exp(-t * 7) + 0.2 * np.sin(2 * np.pi * ph * 4.2) * np.exp(-t * 12)) * 0.6
        e = np.exp(-t * 3.2) * np.clip(t / 0.003, 0, 1)
    elif kind == "kick":
        fr = 45 + 110 * np.exp(-t * 30)
        w = np.sin(2 * np.pi * np.cumsum(fr) / RATE)
        e = np.exp(-t * 9)
    elif kind == "snare":
        w = np.random.default_rng(int(f)).uniform(-1, 1, total) * 0.8 + np.sin(2 * np.pi * 190 * t) * 0.4
        e = np.exp(-t * 18)
    elif kind == "noise":
        w = np.random.default_rng(int(f)).uniform(-1, 1, total)
        e = np.exp(-t * (60 if dur < 0.05 else 25))
    else:
        raise ValueError(kind)
    return w * e * vel


def render(events, echo=0.0, lp=None):
    buf = np.zeros(int(LEN * RATE) + RATE)
    for kind, n, t0, dur, vel in events:
        if t0 >= LEN:
            continue
        f = midi(n) if kind not in ("noise", "kick", "snare") else n
        s = tone(kind, f, dur, vel, 1.2 if kind in ("pad", "bell", "vibe", "strings", "steel") else 0.4 if kind == "pluck" else 0.25)
        i = int(t0 * RATE)
        end = min(len(buf), i + len(s))
        buf[i:end] += s[:end - i]
    if echo:
        d = int(RATE * 0.19)
        for k in range(d, len(buf)):
            buf[k] += buf[k - d] * echo
    if lp:
        y = 0.0
        out = np.empty_like(buf)
        for k, v in enumerate(buf):
            y += lp * (v - y)
            out[k] = y
        buf = out
    buf = buf[:int(LEN * RATE)]
    fade = int(0.25 * RATE)
    buf[-fade:] *= np.linspace(1, 0, fade)
    buf /= max(1e-6, np.abs(buf).max()) / 0.85
    return buf


def song_chiptune():
    b = 0.125  # 16th note at 120 bpm
    ev = []
    mel = [72, 76, 79, 84, 83, 79, 76, 79, 81, 84, 88, 86, 84, 79, 81, 83]
    for i, n in enumerate(mel):
        ev.append(("pulse", n, i * b, b * 0.9, 0.55))
        ev.append(("pulse12", n + 12, i * b + 0.06, b * 0.5, 0.12))
    for i, n in enumerate([48, 48, 55, 55, 53, 53, 55, 55]):
        ev.append(("tri", n, i * b * 2, b * 1.8, 0.7))
    for i in range(16):
        ev.append(("noise", 1000 + i, i * b, 0.03 if i % 2 else 0.08, 0.18 if i % 4 == 0 else 0.08))
    end = 16 * b
    for n in (72, 76, 79, 84):
        ev.append(("pulse", n, end, 0.75, 0.42))
    ev.append(("tri", 36, end, 0.75, 0.8))
    ev.append(("pulse12", 96, end + 0.05, 0.08, 0.2))
    ev.append(("pulse12", 100, end + 0.15, 0.08, 0.15))
    return render(ev)


def song_chill():
    ev = []
    for n in (53, 57, 60, 64):       # Fmaj7
        ev.append(("pad", n, 0.0, 1.25, 0.25))
    for n in (48, 55, 62, 64, 67):   # Cmaj9
        ev.append(("pad", n, 1.2, 1.4, 0.22))
    for n, t in ((76, 0.05), (79, 0.4), (84, 0.75), (83, 1.2), (79, 1.55), (88, 1.9)):
        ev.append(("bell", n, t, 0.3, 0.38))
    ev.append(("bass", 41, 0.0, 1.1, 0.35))
    ev.append(("bass", 36, 1.2, 1.4, 0.35))
    return render(ev, echo=0.33, lp=0.32)


def song_shop():
    sw = 0.18  # swung eighth ~ 112 bpm
    ev = []
    # walking bass: C  A  D  G  C
    for i, n in enumerate([36, 40, 45, 43, 38, 41, 43, 47, 36]):
        ev.append(("bass", n, i * sw * 1.5 if i < 8 else 12 * sw, sw * 1.3 if i < 8 else 0.7, 0.55))
    mel = [(72, 0), (76, 1), (79, 2), (81, 3), (79, 4.5), (77, 5), (76, 6), (74, 7), (79, 8), (83, 9), (84, 10.5)]
    for n, k in mel:
        t = k * sw + (0.06 if k % 1 else 0)
        ev.append(("marimba", n, t, sw, 0.6))
    for i, ch in enumerate([(64, 67, 71), (61, 64, 67), (62, 65, 69), (65, 67, 71)]):
        for n in ch:
            ev.append(("vibe", n, i * sw * 3 + 0.02, sw * 2.5, 0.14))
    for n in (72, 76, 79, 81, 84):   # C6/9 finish
        ev.append(("vibe", n, 12 * sw, 1.0, 0.2))
    ev.append(("marimba", 88, 12 * sw + 0.08, 0.4, 0.5))
    for i in range(14):
        ev.append(("noise", 3000 + i, i * sw, 0.03, 0.05 if i % 2 else 0.09))
    return render(ev, echo=0.12)


def song_lofi():
    ev = []
    for n in (50, 53, 57, 60, 64):       # Dm9
        ev.append(("vibe", n, 0.0, 1.3, 0.2))
    for n in (43, 53, 57, 59, 64):       # G13
        ev.append(("vibe", n, 1.4, 1.3, 0.2))
    ev += [("bass", 38, 0.0, 1.2, 0.45), ("bass", 31, 1.4, 1.2, 0.45)]
    for b in range(6):
        t = b * 0.47
        ev.append(("kick", 1, t + (0.03 if b % 2 else 0), 0.2, 0.55 if b % 2 == 0 else 0))
        ev.append(("snare", 500 + b, t + 0.47 * 0.5 + 0.02, 0.1, 0.18 if b % 2 else 0.0))
        ev.append(("noise", 700 + b, t + 0.235, 0.03, 0.05))
    for n, t in ((74, 0.3), (72, 0.65), (69, 0.9), (77, 1.7), (76, 2.05)):
        ev.append(("bell", n, t, 0.25, 0.22))
    for i in range(40):                  # vinyl crackle
        ev.append(("noise", 9000 + i, (i * 0.0731) % LEN, 0.02, 0.025))
    return render(ev, echo=0.2, lp=0.18)


def song_arcade():
    b = 0.09
    ev = []
    arp = [60, 64, 67, 72, 65, 69, 72, 77, 67, 71, 74, 79, 72, 76, 79, 84]
    for i, n in enumerate(arp):
        ev.append(("saw", n + 12, i * b, b * 0.8, 0.35))
    for i, n in enumerate([36, 41, 43, 48]):
        ev.append(("pulse", n, i * 4 * b, 4 * b * 0.9, 0.35))
    for i in range(16):
        ev.append(("noise", 1200 + i, i * b, 0.03, 0.12 if i % 4 == 0 else 0.05))
    end = 16 * b
    for k in range(10):                  # power-up sweep
        ev.append(("pulse12", 72 + k * 2.4, end + k * 0.04, 0.05, 0.25))
    for n in (72, 76, 79, 84):
        ev.append(("saw", n, end + 0.42, 0.9, 0.22))
    ev.append(("kick", 1, end + 0.42, 0.3, 0.6))
    return render(ev, echo=0.15)


def song_dreamy():
    ev = []
    for i, n in enumerate([60, 64, 67, 71, 74, 76, 79, 83, 86]):
        ev.append(("pluck", n, i * 0.13, 0.5, 0.45))
    for n in (48, 55, 64, 71):           # Cmaj7 pad
        ev.append(("pad", n, 0.0, 2.4, 0.18))
    for n, t in ((88, 1.25), (84, 1.6), (91, 1.95)):
        ev.append(("bell", n, t, 0.4, 0.3))
    return render(ev, echo=0.45, lp=0.3)


def song_funk():
    s = 0.115
    ev = []
    bass = [(40, 0), (40, 2), (52, 3), (43, 5), (45, 6), (40, 8), (52, 10), (50, 11), (47, 12), (45, 14)]
    for n, k in bass:
        ev.append(("bass", n, k * s, s * 0.7, 0.6))
    for k in range(0, 16, 2):            # clav skank
        for n in (64, 67, 71):
            ev.append(("pulse12", n, k * s + s, s * 0.35, 0.12))
    for k in range(16):
        if k % 4 == 0: ev.append(("kick", 1, k * s, 0.2, 0.6))
        if k % 8 == 4: ev.append(("snare", 400 + k, k * s, 0.1, 0.35))
        ev.append(("noise", 800 + k, k * s, 0.03, 0.06))
    end = 16 * s
    for t in (end, end + 0.2):           # horn stabs
        for n in (64, 67, 71, 74):
            ev.append(("saw", n, t, 0.14, 0.2))
    for n in (64, 68, 71, 74, 78):       # E9 finish
        ev.append(("saw", n, end + 0.45, 0.7, 0.16))
    ev.append(("bass", 40, end + 0.45, 0.7, 0.6))
    return render(ev, echo=0.08, lp=0.45)


def song_kawaii():
    s = 0.14
    ev = []
    mel = [84, 88, 91, 88, 86, 89, 93, 89, 88, 91, 96, 95, 96]
    for i, n in enumerate(mel):
        ev.append(("bell", n, i * s, s, 0.35))
    for i, n in enumerate([60, 67, 64, 67, 62, 69, 65, 69, 64, 71, 67, 71]):
        ev.append(("pluck", n, i * s, s, 0.35))
    for i in range(12):
        ev.append(("noise", 2200 + i, i * s, 0.02, 0.06 if i % 2 else 0.1))
    for n in (72, 76, 79, 84):
        ev.append(("vibe", n, 12 * s, 1.0, 0.18))
    return render(ev, echo=0.22)


def song_synthwave():
    e8 = 0.15
    ev = []
    for n in (57, 60, 64):               # Am
        ev.append(("strings", n, 0.0, 1.15, 0.2))
    for n in (53, 57, 60, 65):           # F
        ev.append(("strings", n, 1.2, 1.5, 0.2))
    for i in range(16):
        root = 33 if i < 8 else 29
        ev.append(("saw", root + (12 if i % 2 else 0), i * e8, e8 * 0.8, 0.3))
        if i % 2 == 0: ev.append(("kick", 1, i * e8, 0.2, 0.55))
        if i % 4 == 2: ev.append(("snare", 300 + i, i * e8, 0.15, 0.35))
    for n, t, d in ((76, 0.3, 0.4), (79, 0.75, 0.2), (81, 0.95, 0.5), (84, 1.5, 0.3), (81, 1.85, 0.8)):
        ev.append(("saw", n, t, d, 0.22))
    return render(ev, echo=0.3, lp=0.35)


def song_orchestral():
    ev = []
    for n in (48, 55, 60, 64, 67):       # C major swell
        ev.append(("strings", n, 0.0, 2.6, 0.2))
    for i in range(6):                   # timpani roll
        ev.append(("kick", 1, 0.9 + i * 0.06, 0.15, 0.15 + i * 0.05))
    fan = [(67, 0.0, 0.18), (67, 0.2, 0.1), (72, 0.33, 0.55), (76, 0.95, 0.18), (79, 1.15, 0.25), (84, 1.45, 1.2)]
    for n, t, d in fan:
        ev.append(("saw", n, t, d, 0.25))
        ev.append(("saw", n - 12, t, d, 0.15))
    ev.append(("kick", 1, 1.45, 0.4, 0.8))
    ev.append(("bell", 96, 1.48, 0.5, 0.2))
    return render(ev, echo=0.25, lp=0.28)


def song_tropical():
    s = 0.13
    ev = []
    mel = [(72, 0), (76, 1.5), (79, 3), (81, 4), (79, 5.5), (76, 7), (77, 8), (81, 9.5), (84, 11), (88, 12)]
    for n, k in mel:
        ev.append(("steel", n, k * s, s * 1.5, 0.45))
    for i, n in enumerate([60, 67, 64, 67, 65, 69, 65, 69, 67, 71, 67, 71]):
        ev.append(("pluck", n - 12, i * s, s, 0.3))
    for k in range(16):
        ev.append(("noise", 4000 + k, k * s, 0.04, 0.07 if k % 2 else 0.03))
        if k % 3 == 0: ev.append(("kick", 1, k * s, 0.15, 0.4))
    for n in (60, 64, 67, 72):
        ev.append(("steel", n, 12 * s + 0.02, 1.0, 0.18))
    return render(ev, echo=0.18)


def song_space():
    ev = []
    for i, n in enumerate([62, 69, 74, 76, 81, 74, 69, 76, 81, 86, 88, 93]):
        ev.append(("vibe", n, i * 0.16, 0.2, 0.28))
    for n in (38, 45, 52, 57):
        ev.append(("pad", n, 0.0, 2.6, 0.2))
    for k in range(18):                  # falling comet
        ev.append(("pulse12", 100 - k * 1.7, 1.6 + k * 0.035, 0.04, 0.08))
    ev.append(("bell", 98, 2.3, 0.4, 0.25))
    return render(ev, echo=0.5, lp=0.25)


def song_jazzy():
    q = 0.24
    ev = []
    chords = [((62, 65, 69, 72), 38), ((65, 67, 71, 76), 43), ((64, 67, 71, 74), 36)]  # Dm7 G9 Cmaj9
    for i, (ch, root) in enumerate(chords):
        t = i * 4 * q * 0.8
        for n in ch:
            ev.append(("vibe", n, t + 0.01, q * 3, 0.17))
        for k, d in enumerate((0, 4, 7, 9)):   # walking bass
            ev.append(("bass", root + d, t + k * q * 0.8, q * 0.7, 0.5))
        for k in range(4):                     # brush
            ev.append(("noise", 6000 + i * 4 + k, t + k * q * 0.8, 0.05, 0.05 if k % 2 == 0 else 0.09))
    for n, t in ((77, 0.1), (76, 0.3), (74, 0.5), (72, 0.95), (71, 1.4), (74, 1.6), (79, 2.1)):
        ev.append(("marimba", n, t, 0.2, 0.4))
    return render(ev, echo=0.15, lp=0.4)


SONGS = {"chiptune": song_chiptune, "chill": song_chill, "shop": song_shop,
         "lofi": song_lofi, "arcade": song_arcade, "dreamy": song_dreamy, "funk": song_funk,
         "kawaii": song_kawaii, "synthwave": song_synthwave, "orchestral": song_orchestral,
         "tropical": song_tropical, "space": song_space, "jazzy": song_jazzy}


def write_banner_wav(src, dst, rate=32000, max_s=2.8):
    """HOME Menu banner audio: the 3DS only plays it as 16-bit STEREO PCM under 3 s,
    so the mono jingle is resampled and duplicated into two channels."""
    with wave.open(str(src)) as w:
        sr = w.getframerate()
        mono = np.frombuffer(w.readframes(w.getnframes()), "<i2").astype(np.float64)
    n = min(int(len(mono) * rate / sr), int(max_s * rate))
    t = np.arange(n) * (sr / rate)
    out = np.interp(t, np.arange(len(mono)), mono)
    fade = min(n, int(0.05 * rate))
    out[-fade:] *= np.linspace(1, 0, fade)
    st = np.repeat(np.clip(out, -32768, 32767).astype("<i2")[:, None], 2, axis=1)
    with wave.open(str(dst), "wb") as w:
        w.setnchannels(2); w.setsampwidth(2); w.setframerate(rate); w.writeframes(st.tobytes())


def write_wav(path, data):
    pcm = (np.clip(data, -1, 1) * 30000).astype("<i2")
    with wave.open(str(path), "wb") as w:
        w.setnchannels(1); w.setsampwidth(2); w.setframerate(RATE); w.writeframes(pcm.tobytes())


if __name__ == "__main__":
    make_icon(); make_banner(); make_logo3d()
    for name, fn in SONGS.items():
        write_wav(OUT / f"banner_{name}.wav", fn())
    pick = sys.argv[1] if len(sys.argv) > 1 else "chiptune"
    write_banner_wav(OUT / f"banner_{pick}.wav", OUT / "banner.wav")
    print("art written to", OUT, "- banner.wav =", pick)
