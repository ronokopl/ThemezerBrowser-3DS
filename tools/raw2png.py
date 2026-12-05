"""Converts the app's autotest framebuffer dumps (shot_*.raw on the SD card) to PNGs.
   python tools/raw2png.py <sd>/3ds/ThemezerBrowser <outdir>"""
import struct, sys
from pathlib import Path
from PIL import Image

src, out = Path(sys.argv[1]), Path(sys.argv[2])
out.mkdir(parents=True, exist_ok=True)
for f in sorted(src.glob("shot_*.raw")):
    data = f.read_bytes()
    w, h = struct.unpack("<HH", data[:4])          # framebuffer is stored rotated: w=240 rows of h pixels
    img = Image.frombytes("RGB", (w, h), data[4:4 + w * h * 3], "raw", "BGR")
    img = img.transpose(Image.Transpose.ROTATE_90)
    img.save(out / (f.stem + ".png"))
# pair each screen's top/bottom into one picture
for top in sorted(out.glob("shot_*_top.png")):
    bot = top.with_name(top.name.replace("_top", "_bottom"))
    if not bot.exists():
        continue
    t, b = Image.open(top), Image.open(bot)
    c = Image.new("RGB", (400, 480), (0, 0, 0))
    c.paste(t, (0, 0)); c.paste(b, (40, 240))
    c.save(out / top.name.replace("_top", ""))
print("converted", src)
