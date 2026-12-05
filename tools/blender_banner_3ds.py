"""Blender script (run by tools/gen_banner_3ds.py): the animated HOME Menu banner - a little 3DS that opens up,
shows the app on both screens, and puffs out hearts, stars, sparkles, music notes and badges, then closes again.

  blender --background --factory-startup --python tools/blender_banner_3ds.py -- <config.json>

config: {"top_png", "bottom_png", "logo_png", "title_pngs", "body_colors", "scale", "camera_gltf", "out_glb",
         "preview_dir", "preview_frames"}
The title ("THEMEZER" / "3DS EDITION") is a static voxel mesh at the top that never moves.

Everything is boxes/voxels coloured from one small palette texture (nearest filtering), the two screens are
textured quads. Animated nodes only use X rotations (lid hinge, tilt), small Z wobbles and Y rolls, because
pycgfx keeps Euler Y (glTF) within +-90 degrees.
"""
import json, math, os, sys
import bpy, bmesh
import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
cfg = json.load(open(sys.argv[sys.argv.index('--') + 1]))
FPS = 30
LOOP = 210            # 7 s
KEY_STEP = 3          # keyframe every 3 frames (linear in between)

# ------------------------------------------------------------------ palette texture
PAL = {
    'body': (0.10, 0.70, 0.68), 'body2': (0.06, 0.55, 0.55), 'edge': (0.04, 0.42, 0.45), 'hinge': (0.03, 0.30, 0.34),
    'bezel': (0.10, 0.08, 0.10), 'dpad': (0.18, 0.16, 0.20), 'white': (0.98, 0.97, 0.98), 'red': (0.94, 0.27, 0.27),
    'pink': (0.98, 0.55, 0.75), 'yellow': (1.0, 0.82, 0.20), 'gold': (0.96, 0.62, 0.05), 'green': (0.06, 0.73, 0.50),
    'mint': (0.45, 0.92, 0.70), 'cyan': (0.35, 0.85, 1.0), 'blue': (0.25, 0.50, 0.98), 'violet': (0.55, 0.36, 0.96),
    'lav': (0.80, 0.70, 1.0), 'led': (0.30, 0.95, 0.55), 'grey': (0.55, 0.52, 0.58),
}
if cfg.get('body_colors'):
    for k, v in zip(('body', 'body2', 'edge', 'hinge'), cfg['body_colors']):
        PAL[k] = tuple(v)
NAMES = list(PAL)
PAL_N = 8             # 8x8 cells
CELL = 4              # texels per cell -> 32x32 texture


def palette_image():
    S = PAL_N * CELL
    px = np.ones((S, S, 4), np.float32)
    for i, n in enumerate(NAMES):
        r, c = divmod(i, PAL_N)
        px[r * CELL:(r + 1) * CELL, c * CELL:(c + 1) * CELL, :3] = PAL[n]
    img = bpy.data.images.new('palette', S, S, alpha=False)
    img.pixels.foreach_set(px[::-1].ravel())
    img.filepath_raw = '//palette.png'
    img.file_format = 'PNG'
    img.pack()
    return img


def pal_uv(name):
    i = NAMES.index(name)
    r, c = divmod(i, PAL_N)
    S = PAL_N * CELL
    return ((c * CELL + CELL / 2) / S, 1 - (r * CELL + CELL / 2) / S)


def material(name, img, cull=True):
    mat = bpy.data.materials.new(name)
    mat.use_backface_culling = cull
    if hasattr(mat, 'use_nodes'):
        mat.use_nodes = True
    nt = mat.node_tree
    bsdf = nt.nodes.get('Principled BSDF') or nt.nodes.new('ShaderNodeBsdfPrincipled')
    tex = nt.nodes.new('ShaderNodeTexImage')
    tex.image = img
    tex.interpolation = 'Closest' if name == 'pal_mat' else 'Linear'
    nt.links.new(tex.outputs['Color'], bsdf.inputs['Base Color'])
    bsdf.inputs['Roughness'].default_value = 1.0
    bsdf.inputs['Metallic'].default_value = 0.0
    out = nt.nodes.get('Material Output') or nt.nodes.new('ShaderNodeOutputMaterial')
    if not out.inputs['Surface'].is_linked:
        nt.links.new(bsdf.outputs['BSDF'], out.inputs['Surface'])
    return mat


# ------------------------------------------------------------------ geometry helpers
def link(obj, parent=None):
    bpy.context.scene.collection.objects.link(obj)
    obj.parent = parent
    return obj


def empty(name, parent=None, loc=(0, 0, 0), rot=(0, 0, 0)):
    e = link(bpy.data.objects.new(name, None), parent)
    e.location = loc
    e.rotation_euler = rot
    return e


def boxes_object(name, boxes, mat, parent=None, loc=(0, 0, 0)):
    """boxes: [((x0,y0,z0),(x1,y1,z1), colour)] -> one mesh, every face a flat palette colour; hidden faces
    between touching boxes of the same colour are dissolved away."""
    bm = bmesh.new()
    uvl = bm.loops.layers.uv.new('UVMap')
    for (a, b, col) in boxes:
        x0, y0, z0 = a
        x1, y1, z1 = b
        v = [bm.verts.new(p) for p in ((x0, y0, z0), (x1, y0, z0), (x1, y1, z0), (x0, y1, z0),
                                       (x0, y0, z1), (x1, y0, z1), (x1, y1, z1), (x0, y1, z1))]
        for f in ((0, 3, 2, 1), (4, 5, 6, 7), (0, 1, 5, 4), (1, 2, 6, 5), (2, 3, 7, 6), (3, 0, 4, 7)):
            face = bm.faces.new([v[i] for i in f])
            uv = pal_uv(col)
            for l in face.loops:
                l[uvl].uv = uv
    bmesh.ops.remove_doubles(bm, verts=bm.verts, dist=1e-4)
    bmesh.ops.recalc_face_normals(bm, faces=bm.faces)
    me = bpy.data.meshes.new(name)
    bm.to_mesh(me)
    bm.free()
    me.materials.append(mat)
    obj = link(bpy.data.objects.new(name, me), parent)
    obj.location = loc
    return obj


def quad_object(name, corners, mat, parent=None):
    """textured quad; corners = bottom-left, bottom-right, top-right, top-left (UV 0,0 .. 1,1)."""
    bm = bmesh.new()
    uvl = bm.loops.layers.uv.new('UVMap')
    v = [bm.verts.new(c) for c in corners]
    f = bm.faces.new(v)
    for l, uv in zip(f.loops, ((0, 0), (1, 0), (1, 1), (0, 1))):
        l[uvl].uv = uv
    me = bpy.data.meshes.new(name)
    bm.to_mesh(me)
    bm.free()
    me.materials.append(mat)
    return link(bpy.data.objects.new(name, me), parent)


def sprite_boxes(rows, px, depth, cmap):
    """pixel-art rows (chars -> palette colour via cmap, '.' empty) -> voxel boxes, centred, in the XZ plane."""
    h, w = len(rows), max(len(r) for r in rows)
    out = []
    for j, row in enumerate(rows):
        for i, ch in enumerate(row):
            if ch == '.':
                continue
            x0, z1 = (i - w / 2) * px, (h / 2 - j) * px
            out.append(((x0, -depth / 2, z1 - px), (x0 + px, depth / 2, z1), cmap[ch]))
    return out


# ------------------------------------------------------------------ the 3DS
W, D = 15.0, 9.0                 # width, depth
TB, TL = 1.5, 1.1                # base / lid thickness
TILT = math.radians(26)          # device tipped toward the camera
OPEN = math.radians(-108)        # lid angle when open


def build_3ds(mat, scr_top, scr_bot, parent):
    hx, hy = W / 2, D / 2
    base = [((-hx, -hy, 0), (hx, hy, TB), 'body')]
    base.append(((-hx + 0.3, -hy - 0.05, 0.25), (hx - 0.3, -hy + 0.2, TB - 0.25), 'body2'))    # front lip
    base.append(((-hx - 0.05, -hy + 0.3, 0.3), (-hx + 0.1, hy - 0.3, TB - 0.3), 'edge'))         # side stripes
    base.append(((hx - 0.1, -hy + 0.3, 0.3), (hx + 0.05, hy - 0.3, TB - 0.3), 'edge'))
    base.append(((-hx + 0.6, hy - 0.5, TB), (hx - 0.6, hy, TB + 0.55), 'hinge'))                   # hinge bar
    # bottom screen bezel
    base.append(((-3.4, -2.9, TB), (3.4, 2.6, TB + 0.06), 'bezel'))
    # d-pad + circle pad
    cx, cy = -5.4, -1.6
    base.append(((cx - 1.05, cy - 0.32, TB), (cx + 1.05, cy + 0.32, TB + 0.28), 'dpad'))
    base.append(((cx - 0.32, cy - 1.05, TB), (cx + 0.32, cy + 1.05, TB + 0.28), 'dpad'))
    base.append(((cx - 0.75, cy + 1.6, TB), (cx + 0.75, cy + 3.0, TB + 0.35), 'grey'))
    # ABXY
    bx, by = 5.4, -1.2
    for (dx, dy, c) in ((0.8, 0, 'red'), (0, -0.8, 'yellow'), (0, 0.8, 'blue'), (-0.8, 0, 'green')):
        base.append(((bx + dx - 0.33, by + dy - 0.33, TB), (bx + dx + 0.33, by + dy + 0.33, TB + 0.3), c))
    # start/select + power LED
    for k in range(3):
        base.append(((-1.2 + k * 0.9, -3.8, TB), (-0.7 + k * 0.9, -3.4, TB + 0.12), 'white'))
    base.append(((hx - 1.2, -hy - 0.06, 0.6), (hx - 0.6, -hy + 0.1, 0.9), 'led'))
    boxes_object('base', base, mat, parent)
    # bottom screen (320x240), facing up
    sx, sy, z = 3.1, 2.325, TB + 0.07
    yc = -0.15
    quad_object('screen_bottom', ((-sx, yc - sy, z), (sx, yc - sy, z), (sx, yc + sy, z), (-sx, yc + sy, z)), scr_bot, parent)

    hinge = empty('lid_hinge', parent, (0, hy - 0.25, TB + 0.3))
    # lid geometry relative to the hinge: closed it lies on the base pointing to -Y, top screen on its underside
    L = D - 0.25
    lid = [((-hx, -L, 0), (hx, 0, TL), 'body')]
    lid.append(((-hx + 0.3, -L - 0.05, 0.2), (hx - 0.3, -L + 0.2, TL - 0.2), 'body2'))
    lid.append(((-hx + 1.0, -L + 1.0, TL), (hx - 1.0, -1.0, TL + 0.08), 'body2'))                 # outer panel
    lid.append(((-4.9, -L + 1.0, -0.06), (4.9, -1.0, 0), 'bezel'))                               # inner bezel
    # little heart decal on the lid
    heart = ['.pp.pp.', 'ppppppp', 'ppppppp', '.ppppp.', '..ppp..', '...p...']
    for (a, b, c) in sprite_boxes(heart, 0.32, 0.1, {'p': 'white'}):
        lid.append(((a[0] + 4.6, -L / 2 + a[2] - 0.0, TL + 0.08), (b[0] + 4.6, -L / 2 + b[2], TL + 0.16), c))
    boxes_object('lid', lid, mat, hinge)
    # top screen (400x240) on the underside, facing -Z when closed
    tx, ty, tz = 4.55, 2.73, -0.07
    yc = -L / 2 - 0.1
    quad_object('screen_top', ((-tx, yc + ty, tz), (tx, yc + ty, tz), (tx, yc - ty, tz), (-tx, yc - ty, tz)), scr_top, hinge)
    return hinge


# ------------------------------------------------------------------ animation helpers
def ease_out(t):
    return 1 - (1 - t) ** 3


def ease_in_out(t):
    return 3 * t * t - 2 * t * t * t


def back_out(t, s=1.9):
    t -= 1
    return t * t * ((s + 1) * t + s) + 1


def lid_angle(f):
    if f < 40:
        return 0
    if f < 64:
        return OPEN * back_out((f - 40) / 24, 1.4)
    if f < 172:
        return OPEN
    if f < 194:
        return OPEN * (1 - ease_in_out((f - 172) / 22))
    return 0


def bake(obj, fn, frames=None):
    """fn(f) -> dict(location=..., rotation_euler=..., scale=...); keys every KEY_STEP frames (+ the last)."""
    frames = frames or sorted(set(list(range(0, LOOP + 1, KEY_STEP)) + [LOOP]))
    for f in frames:
        vals = fn(f)
        for path, v in vals.items():
            setattr(obj, path, v)
            obj.keyframe_insert(path, frame=f)
    act = obj.animation_data.action
    fcs = act.fcurves if hasattr(act, 'fcurves') else act.layers[0].strips[0].channelbags[0].fcurves
    for c in fcs:
        for k in c.keyframe_points:
            k.interpolation = 'LINEAR'


SPRITES = {
    'heart': (['.rr.rr.', 'rrrrrrr', 'rrwrrrr', 'rrrrrrr', '.rrrrr.', '..rrr..', '...r...'], {'r': 'red', 'w': 'white'}),
    'pheart': (['.pp.pp.', 'ppppppp', 'ppwpppp', 'ppppppp', '.ppppp.', '..ppp..', '...p...'], {'p': 'pink', 'w': 'white'}),
    'star': (['...y...', '..yyy..', 'yyyyyyy', '.yyyyy.', '..yyy..', '.yy.yy.', 'yy...yy'], {'y': 'yellow'}),
    'spark': (['..w..', '..w..', 'wwcww', '..w..', '..w..'], {'w': 'white', 'c': 'cyan'}),
    'gem': (['..c..', '.ccc.', 'ccwcc', '.ccc.', '..c..'], {'c': 'cyan', 'w': 'white'}),
    'note': (['...gg.', '...g.g', '...g..', '...g..', '.ggg..', 'gggg..', '.gg...'], {'g': 'green'}),
    'badge': (['..vvv..', '.vlllv.', 'vlywylv', 'vlwwwlv', 'vlywylv', '.vlllv.', '..vvv..'], {'v': 'violet', 'l': 'lav', 'y': 'yellow', 'w': 'white'}),
    'mint': (['.m.m.', 'mmmmm', 'mmmmm', '.mmm.', '..m..'], {'m': 'mint'}),
}

# (sprite, spawn frame, end offset dx, up, toward camera, size, roll speed)
PARTICLES = [
    ('heart', 62, -9.0, 9.0, 6.0, 0.55, 1.0), ('star', 66, 8.5, 10.0, 5.0, 0.6, -1.3),
    ('note', 72, -5.0, 12.5, 7.0, 0.55, 0.8), ('spark', 70, 4.0, 13.0, 8.0, 0.6, 2.0),
    ('badge', 78, 11.0, 6.5, 6.0, 0.55, -0.7), ('pheart', 82, -12.0, 5.5, 5.0, 0.5, 1.2),
    ('gem', 88, 1.5, 14.0, 9.0, 0.5, -1.5), ('mint', 92, -2.5, 8.0, 10.0, 0.6, 1.1),
    ('star', 112, -10.0, 11.0, 6.0, 0.5, 1.4), ('heart', 116, 9.5, 12.0, 6.5, 0.55, -1.0),
    ('spark', 120, -6.0, 14.0, 9.0, 0.55, -2.0), ('note', 124, 6.5, 8.5, 7.0, 0.5, 0.9),
    ('pheart', 128, 0.5, 12.0, 11.0, 0.5, 1.2), ('badge', 132, -12.5, 8.5, 5.5, 0.5, 0.7),
]
LIFE = 46


def particle_fn(start, end_off, size, roll, f0):
    def fn(f):
        t = (f - f0) / LIFE
        if t <= 0 or t >= 1:
            return {'location': start, 'scale': (0.001, 0.001, 0.001), 'rotation_euler': (0, 0, 0)}
        e = ease_out(t)
        loc = (start[0] + end_off[0] * e, start[1] - end_off[2] * e, start[2] + end_off[1] * e + 1.5 * math.sin(t * math.pi))
        if t < 0.18:
            s = back_out(t / 0.18, 2.2)
        elif t > 0.78:
            s = 1 - ease_in_out((t - 0.78) / 0.22)
        else:
            s = 1 + 0.06 * math.sin(t * 40)
        s = max(0.001, s * size)
        r = math.radians(30) * math.sin(t * 6 * roll)
        return {'location': loc, 'scale': (s, s, s), 'rotation_euler': (0, r, 0)}
    return fn


def world_point_on_base(x, y, z):
    """device-local (tilted) -> world, for the static tilt frame (bob ignored)"""
    c, s = math.cos(TILT), math.sin(TILT)
    x, y, z = x * DEV_S, y * DEV_S, z * DEV_S
    return (x, y * c - z * s, y * s + z * c + DEV_Z)


DEV_Z = -8.0
DEV_S = 1.3


def main():
    bpy.ops.wm.read_factory_settings(use_empty=True)
    scn = bpy.context.scene
    scn.render.fps = FPS
    scn.frame_start, scn.frame_end = 0, LOOP
    pal = palette_image()
    mat = material('pal_mat', pal)
    top_img = bpy.data.images.load(cfg['top_png']); top_img.pack()
    bot_img = bpy.data.images.load(cfg['bottom_png']); bot_img.pack()
    mtop = material('screen_top_mat', top_img)
    mbot = material('screen_bot_mat', bot_img)

    common = empty('COMMON')
    S = cfg.get('scale', 1.0)
    stage = empty('stage', common, (0, 0, cfg.get('stage_z', 0.0)))    # everything that moves, scaled down together
    stage.scale = (S, S, S)
    bob = empty('device_bob', stage, (0, 0, DEV_Z))
    tilt = empty('device_tilt', bob, (0, 0, 0), (TILT, 0, 0))
    tilt.scale = (DEV_S, DEV_S, DEV_S)
    hinge = build_3ds(mat, mtop, mbot, tilt)

    bake(bob, lambda f: {'location': (0, 0, DEV_Z + 0.35 * math.sin(f / LOOP * 4 * math.pi)),
                         'rotation_euler': (0, 0, math.radians(9) * math.sin(f / LOOP * 2 * math.pi))})
    bake(hinge, lambda f: {'rotation_euler': (lid_angle(f), 0, 0)},
         frames=sorted(set(list(range(0, LOOP + 1, KEY_STEP)) + list(range(40, 66)) + list(range(172, 196, 2)) + [LOOP])))

    # particles puff out of the bottom screen
    src = world_point_on_base(0, 0, TB + 0.3)
    for i, (kind, f0, dx, up, toward, size, roll) in enumerate(PARTICLES):
        rows, cmap = SPRITES[kind]
        holder = empty('fx%02d' % i, stage, src)
        boxes_object('fx%02d_mesh' % i, sprite_boxes(rows, 1.0, 0.8, cmap), mat, holder)
        bake(holder, particle_fn(src, (dx, up, toward), size, roll, f0))

    # the app logo pops out of the top screen and hovers while the lid is open
    import blender_banner as bb
    rgba = bb.load_rgba(cfg['logo_png'])
    logo_img, _ = bb.split_logo_text(rgba)
    lmask, lcol = bb.voxelize(logo_img, 30)
    lp = empty('logo_pop', stage, (0, 0, 0))
    lobj, _ = bb.voxel_object('logo', [(lmask, lcol, 5.2, 4, 0.0)])
    lobj.parent = lp
    top_c = (0, -1.0, 4.5)

    def logo_fn(f):
        if f < 70 or f > 176:
            return {'location': top_c, 'scale': (0.001, 0.001, 0.001), 'rotation_euler': (0, 0, 0)}
        t = f - 70
        if t < 16:
            k = back_out(t / 16, 1.6)
        elif f > 164:
            k = 1 - ease_in_out((f - 164) / 12)
        else:
            k = 1
        k = max(0.001, k)
        loc = (14.0 * min(1, t / 16), top_c[1] - 4 * min(1, t / 16), top_c[2] + 3.5 * min(1, t / 16) + 0.5 * math.sin(t / 9))
        return {'location': loc, 'scale': (k, k, k), 'rotation_euler': (0, math.radians(8) * math.sin(t / 7), math.radians(14) * math.sin(t / 13))}
    bake(lp, logo_fn)

    # fixed title at the top (not animated, outside the stage)
    import blender_banner as bb2
    parts = []
    for t in cfg.get('title_pngs', []):
        rgba = bb2.load_rgba(t['png'])
        ys, xs = np.nonzero(rgba[..., 3] > 16)
        rgba = rgba[ys.min():ys.max() + 1, xs.min():xs.max() + 1]
        m, c = bb2.voxelize(rgba, t['voxels'])
        parts.append((m, c, t['width'], t['depth'], t['z']))
    if parts:
        title, _ = bb2.voxel_object('title', parts)
        # The title gets its own animation track that holds it still. Without a track the 3DS HOME Menu
        # moved it along with the animated parts; an explicit "stand here" track pins it in place.
        hold = empty('title_hold', common, (0, 0, 0))
        title.parent = hold
        bake(hold, lambda f: {'location': (0, 0, 0.0001 * (f // KEY_STEP % 2)), 'rotation_euler': (0, 0, 0),
                              'scale': (1, 1, 1)})

    bpy.ops.export_scene.gltf(filepath=cfg['out_glb'], export_format='GLB', export_yup=True,
                              export_animations=True, export_cameras=False, export_lights=False,
                              export_apply=False, export_extras=False, export_force_sampling=False)
    # previews from the banner camera
    bpy.ops.import_scene.gltf(filepath=cfg['camera_gltf'])
    cam = next(o for o in scn.objects if o.type == 'CAMERA')
    scn.camera = cam
    scn.render.engine = 'BLENDER_WORKBENCH'
    scn.display.shading.light = 'STUDIO'
    scn.display.shading.color_type = 'TEXTURE'
    scn.render.resolution_x, scn.render.resolution_y = 400, 240
    scn.world = bpy.data.worlds.new('bg')
    paths = []
    for f in cfg['preview_frames']:
        scn.frame_set(f)
        scn.render.filepath = '%s/frame_%03d.png' % (cfg['preview_dir'], f)
        bpy.ops.render.render(write_still=True)
        paths.append(scn.render.filepath)
    print('BANNER_OK glb=%s previews=%s' % (cfg['out_glb'], ','.join(paths)))


main()
