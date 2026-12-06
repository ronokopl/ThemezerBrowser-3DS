"""Builds the animated 3D HOME Menu banner: a little 3DS opens, shows the app, puffs out hearts/stars/notes/badges
(tools/blender_banner_3ds.py), converted to CGFX with pycgfx -> cia/banner.cgfx.

  python tools/gen_banner_3ds.py [--plaza] [preview frames...]

--plaza makes the experimental build's banner (purple 3DS, "THEMEZER + PLAZA / EXPERIMENTAL") -> cia/banner_plaza.cgfx.

Screen pictures: assets/banner_screen_top.png / banner_screen_bottom.png (128x128, stretched onto the screens).
Override tool locations with the BLENDER and PYCGFX environment variables.
"""
import json, os, subprocess, sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BLENDER = os.environ.get('BLENDER', r'E:/SteamLibrary/steamapps/common/Blender/blender.exe')
PYCGFX = os.environ.get('PYCGFX', r'E:/AI/claude/3dsDoom/tools/pycgfx')
WORK = os.path.join(ROOT, 'build', 'banner3ds')
FONT = 'C:/Windows/Fonts/seguibl.ttf'
TITLE_Z = (7.8, 5.0)   # line centres (lower = closer to the 3DS)

FLAVORS = {
    'normal': dict(out='banner.cgfx', lines=[('THEMEZER', (255, 255, 255), 110), ('3DS EDITION', (94, 234, 212), 120)],
                   outline=(8, 60, 64), body=[(0.10, 0.70, 0.68), (0.06, 0.55, 0.55), (0.04, 0.42, 0.45), (0.03, 0.30, 0.34)]),
    'plaza': dict(out='banner_plaza.cgfx', lines=[('THEMEZER + PLAZA', (255, 255, 255), 150), ('EXPERIMENTAL', (252, 211, 77), 120)],
                  outline=(46, 16, 80), body=[(0.55, 0.36, 0.96), (0.45, 0.27, 0.85), (0.35, 0.20, 0.70), (0.24, 0.13, 0.50)]),
}


def text_png(path, text, fill, outline, cell=10):
    from PIL import Image, ImageDraw, ImageFont
    f = ImageFont.truetype(FONT, cell * 13)
    d = ImageDraw.Draw(Image.new('RGBA', (8, 8)))
    x0, y0, x1, y1 = d.textbbox((0, 0), text, font=f, stroke_width=cell)
    im = Image.new('RGBA', (x1 - x0 + 4 * cell, y1 - y0 + 4 * cell), (0, 0, 0, 0))
    ImageDraw.Draw(im).text((2 * cell - x0, 2 * cell - y0), text, font=f, fill=fill + (255,), stroke_width=cell,
                            stroke_fill=outline + (255,))
    im.save(path)
    return im.size


def set_alpha_mask(glb, mat_name):
    """the flat title uses alpha testing (cut-out letters, no blending/sorting)"""
    import struct
    d = open(glb, 'rb').read()
    n = struct.unpack('<I', d[12:16])[0]
    js = json.loads(d[20:20 + n])
    for m in js.get('materials', []):
        if m.get('name') == mat_name:
            m['alphaMode'] = 'MASK'
            m['alphaCutoff'] = 0.5
            m['doubleSided'] = False
    j = json.dumps(js, separators=(',', ':')).encode()
    j += b' ' * (-len(j) % 4)
    rest = d[20 + n:]
    body = struct.pack('<II', len(j), 0x4E4F534A) + j + rest
    open(glb, 'wb').write(d[:8] + struct.pack('<I', 12 + len(body)) + body)


def main():
    args = sys.argv[1:]
    flavor = 'plaza' if '--plaza' in args else 'normal'
    args = [a for a in args if a != '--plaza']
    fl = FLAVORS[flavor]
    out = os.path.join(ROOT, 'cia', fl['out'])
    work = os.path.join(WORK, flavor)
    os.makedirs(os.path.join(work, 'preview'), exist_ok=True)
    glb = os.path.join(work, 'banner3ds.glb')
    # flat (2D) title: both lines packed into one small texture, shown on camera-facing quads
    from PIL import Image
    AW, AH = 256, 128
    atlas = Image.new('RGBA', (AW, AH), (0, 0, 0, 0))
    titles = []
    for i, (txt, col, vox) in enumerate(fl['lines']):
        p = os.path.join(work, 'title%d.png' % i)
        text_png(p, txt, col, fl['outline'])
        im = Image.open(p)
        im = im.crop(im.getbbox())
        k = min((AW - 4) / im.width, (AH // 2 - 4) / im.height)
        w, h = max(1, int(im.width * k)), max(1, int(im.height * k))
        im = im.resize((w, h), Image.LANCZOS)
        x, y = (AW - w) // 2, i * (AH // 2) + (AH // 2 - h) // 2
        atlas.alpha_composite(im, (x, y))
        width = 15.0 * vox / 120 if i == 0 else 11.0 * vox / 120
        # uv rect (0,0 = bottom-left)
        titles.append({'width': width, 'height': width * h / w, 'z': TITLE_Z[i],
                       'uv': [x / AW, 1 - (y + h) / AH, (x + w) / AW, 1 - y / AH]})
    atlas_path = os.path.join(work, 'title_atlas.png')
    atlas.save(atlas_path)
    cfg = {
        'top_png': os.path.join(ROOT, 'assets', 'banner_screen_top.png'),
        'bottom_png': os.path.join(ROOT, 'assets', 'banner_screen_bottom.png'),
        'logo_png': os.path.join(ROOT, 'assets', 'banner_logo_3d.png'),
        'camera_gltf': os.path.join(PYCGFX, 'banner-camera.gltf'),
        'title_atlas': atlas_path,
        'titles': titles,
        'body_colors': fl['body'],
        'scale': 0.49,
        'stage_z': -0.2,
        'out_glb': glb,
        'preview_dir': os.path.join(work, 'preview'),
        'preview_frames': [int(a) for a in (args or [0, 50, 75, 100, 130, 160, 185])],
    }
    cfgpath = os.path.join(work, 'banner3ds.json')
    json.dump(cfg, open(cfgpath, 'w'), indent=1)
    r = subprocess.run([BLENDER, '--background', '--factory-startup', '--python',
                        os.path.join(ROOT, 'tools', 'blender_banner_3ds.py'), '--', cfgpath],
                       capture_output=True, text=True)
    ok = [l for l in r.stdout.splitlines() if l.startswith('BANNER_OK')]
    if r.returncode or not ok:
        print(r.stdout[-4000:], r.stderr[-3000:])
        raise SystemExit('Blender failed')
    set_alpha_mask(glb, 'title_mat')
    r = subprocess.run([sys.executable, os.path.join(ROOT, 'tools', 'cgfx_convert.py'), PYCGFX, glb, out], capture_output=True, text=True, cwd=PYCGFX)
    if r.returncode or not os.path.exists(out):
        print(r.stdout, r.stderr)
        raise SystemExit('pycgfx failed')
    if r.stdout.strip():
        print(r.stdout.strip()[-1500:])
    size = os.path.getsize(out)
    print(out, '%d KiB' % (size // 1024))
    if size > 512 * 1024:
        raise SystemExit('banner CGFX over the 512 KiB HOME Menu limit')


if __name__ == '__main__':
    main()
