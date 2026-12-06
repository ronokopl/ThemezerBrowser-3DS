"""glTF -> CGFX for the HOME Menu banner: pycgfx, plus one fix-up.

pycgfx only writes animation tracks for the nodes that move, in glTF node order. Here every bone of the
skeleton gets a track, in skeleton order, and the ones that don't move get a constant "stay put" track.
That way the animation lines up with the bones whether the HOME Menu matches them by name or by position,
so still parts (the title) can't pick up another part's motion.

  python tools/cgfx_convert.py <pycgfx dir> in.glb out.cgfx
"""
import sys

PYCGFX, IN, OUT = sys.argv[1:4]
sys.path.insert(0, PYCGFX)
import gltflib
import main as pc
from cgfx.canm import CANMBoneTransform
from cgfx.dict import DictInfo

gltf = gltflib.GLTF.load(IN, load_file_resources=True)
cgfx = pc.convert_gltf(gltf)
cmdl = cgfx.data.models['COMMON']
anims = cgfx.data.skeletal_animations
canm = anims['COMMON'] if anims.len() else None
if canm is not None:
    old = canm.member_animations_data
    new = DictInfo()
    added = 0
    for name in cmdl.skeleton.bones:
        tr = old[name]
        if tr is None:
            b = cmdl.skeleton.bones[name]
            tr = CANMBoneTransform()
            tr.bone_path = name
            tr.scale_x, tr.scale_y, tr.scale_z = (float(b.scale.x), float(b.scale.y), float(b.scale.z))
            tr.rot_x, tr.rot_y, tr.rot_z = (float(b.rotation.x), float(b.rotation.y), float(b.rotation.z))
            tr.pos_x, tr.pos_y, tr.pos_z = (float(b.position.x), float(b.position.y), float(b.position.z))
            added += 1
        new.add(name, tr)
    canm.member_animations_data = new
    print('animation tracks: %d (%d constant)' % (new.len(), added))
open(OUT, 'wb').write(pc.write(cgfx))
