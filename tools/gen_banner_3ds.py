"""Builds the animated 3D HOME Menu banner: a little 3DS opens, shows the app, puffs out hearts/stars/notes/badges
(tools/blender_banner_3ds.py), converted to CGFX with pycgfx -> cia/banner.cgfx.

  python tools/gen_banner_3ds.py

Screen pictures: assets/banner_screen_top.png / banner_screen_bottom.png (128x128, stretched onto the screens).
Override tool locations with the BLENDER and PYCGFX environment variables.
"""
import json, os, subprocess, sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BLENDER = os.environ.get('BLENDER', r'E:/SteamLibrary/steamapps/common/Blender/blender.exe')
PYCGFX = os.environ.get('PYCGFX', r'E:/AI/claude/3dsDoom/tools/pycgfx')
WORK = os.path.join(ROOT, 'build', 'banner3ds')
OUT = os.path.join(ROOT, 'cia', 'banner.cgfx')


def main():
    os.makedirs(os.path.join(WORK, 'preview'), exist_ok=True)
    glb = os.path.join(WORK, 'banner3ds.glb')
    cfg = {
        'top_png': os.path.join(ROOT, 'assets', 'banner_screen_top.png'),
        'bottom_png': os.path.join(ROOT, 'assets', 'banner_screen_bottom.png'),
        'logo_png': os.path.join(ROOT, 'assets', 'banner_logo_3d.png'),
        'camera_gltf': os.path.join(PYCGFX, 'banner-camera.gltf'),
        'out_glb': glb,
        'preview_dir': os.path.join(WORK, 'preview'),
        'preview_frames': [int(a) for a in (sys.argv[1:] or [0, 50, 75, 100, 130, 160, 185])],
    }
    cfgpath = os.path.join(WORK, 'banner3ds.json')
    json.dump(cfg, open(cfgpath, 'w'), indent=1)
    r = subprocess.run([BLENDER, '--background', '--factory-startup', '--python',
                        os.path.join(ROOT, 'tools', 'blender_banner_3ds.py'), '--', cfgpath],
                       capture_output=True, text=True)
    ok = [l for l in r.stdout.splitlines() if l.startswith('BANNER_OK')]
    if r.returncode or not ok:
        print(r.stdout[-4000:], r.stderr[-3000:])
        raise SystemExit('Blender failed')
    r = subprocess.run([sys.executable, os.path.join(PYCGFX, 'main.py'), glb, OUT], capture_output=True, text=True, cwd=PYCGFX)
    if r.returncode or not os.path.exists(OUT):
        print(r.stdout, r.stderr)
        raise SystemExit('pycgfx failed')
    if r.stdout.strip():
        print(r.stdout.strip()[-1500:])
    size = os.path.getsize(OUT)
    print(OUT, '%d KiB' % (size // 1024))
    if size > 512 * 1024:
        raise SystemExit('banner CGFX over the 512 KiB HOME Menu limit')


if __name__ == '__main__':
    main()
