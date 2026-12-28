# Orthographic passes of a scan: depth, colour, shading normal, all in the camera frame.
import bpy, sys, os, math
import numpy as np
from mathutils import Vector, Matrix
argv = sys.argv[sys.argv.index('--') + 1:]
src, out, pitch, yaw, res = argv[0], argv[1], float(argv[2]), float(argv[3]), float(argv[4])  # degrees, degrees, pixels per metre
os.makedirs(out, exist_ok=True)
bpy.ops.wm.read_factory_settings(use_empty=True)
bpy.ops.import_scene.gltf(filepath=src)
obs = [o for o in bpy.data.objects if o.type == 'MESH']
pts = []
for o in obs:
    m = o.data
    co = np.empty(len(m.vertices) * 3, np.float32); m.vertices.foreach_get('co', co); co = co.reshape(-1, 3)
    M = np.array(o.matrix_world); pts.append(co @ M[:3, :3].T + M[:3, 3])
w = np.concatenate(pts)
# view direction: horizontal along +y, turned by yaw, tilted down by pitch
p, y = math.radians(pitch), math.radians(yaw)
d = Vector((math.sin(y) * math.cos(p), math.cos(y) * math.cos(p), -math.sin(p)))
right = Vector((math.cos(y), -math.sin(y), 0)); up = right.cross(d)
R = np.array([right, up, -d])
q = w @ R.T
lo, hi = q.min(0), q.max(0)
W, H = hi[0] - lo[0], hi[1] - lo[1]
sc = bpy.context.scene
cam = bpy.data.objects.new('cam', bpy.data.cameras.new('cam')); sc.collection.objects.link(cam); sc.camera = cam
cam.data.type = 'ORTHO'; cam.data.ortho_scale = max(W, H); cam.data.clip_start = 0.1; cam.data.clip_end = 200
c = (lo + hi) / 2
eye = Vector((c[0] * R[0] + c[1] * R[1] + (hi[2] + 5) * R[2]).tolist())
cam.matrix_world = Matrix(((right.x, up.x, -d.x, eye.x), (right.y, up.y, -d.y, eye.y), (right.z, up.z, -d.z, eye.z), (0, 0, 0, 1)))
sc.render.engine = 'CYCLES'
sc.cycles.samples = 1; sc.cycles.use_denoising = False; sc.cycles.pixel_filter_type = 'BOX'; sc.cycles.filter_width = 0.01
sc.render.film_transparent = True
sc.render.resolution_x = int(round(W * res)); sc.render.resolution_y = int(round(H * res)); sc.render.resolution_percentage = 100
sc.world = bpy.data.worlds.new('w')
vl = sc.view_layers[0]; vl.use_pass_z = True; vl.use_pass_normal = True; vl.use_pass_diffuse_color = True
sc.use_nodes = True; t = sc.node_tree
for n in list(t.nodes): t.nodes.remove(n)
rl = t.nodes.new('CompositorNodeRLayers'); fo = t.nodes.new('CompositorNodeOutputFile')
fo.base_path = out; fo.format.file_format = 'OPEN_EXR'; fo.format.color_mode = 'RGBA'; fo.format.color_depth = '32'; fo.format.exr_codec = 'NONE'
fo.file_slots.clear()
for name, sock in (('depth', 'Depth'), ('normal', 'Normal'), ('color', 'DiffCol'), ('alpha', 'Alpha')):
    fo.file_slots.new(name); t.links.new(rl.outputs[sock], fo.inputs[name])
sc.render.filepath = os.path.join(out, 'unused')
bpy.ops.render.render(write_still=False)
import OpenImageIO as oiio
def load(n, k):
    f = [x for x in os.listdir(out) if x.startswith(n) and x.endswith('.exr')][0]
    b = oiio.ImageBuf(os.path.join(out, f)); a = b.get_pixels(oiio.FLOAT)[::-1]   # row 0 becomes the bottom
    return a[..., :k]
dep = load('depth', 1)[..., 0]; al = load('alpha', 1)[..., 0] > 0.5
nor = load('normal', 3); col = load('color', 3)
h = (hi[2] + 5) - dep; h[~al] = np.nan
nl = nor @ R.T.astype(np.float32)
np.save(os.path.join(out, 'h.npy'), h.astype(np.float32)); np.save(os.path.join(out, 'n.npy'), nl.astype(np.float16))
np.save(os.path.join(out, 'c.npy'), col.astype(np.float16)); np.save(os.path.join(out, 'a.npy'), al)
print('SIZE', h.shape, 'metres', W, H, 'depth', np.nanpercentile(h, [0, 1, 50, 99, 100]).round(2), 'covered', al.mean().round(3))
for f in os.listdir(out):
    if f.endswith('.exr'): os.remove(os.path.join(out, f))
