"""Reduce the Car Concept glTF exterior to the indexed mesh used on the panel.

Pass the directory containing CarConcept.gltf and its .bin buffer. The project
ships the result, so this offline authoring step is optional. Requires NumPy
and fast-simplification. See main/assets/CarConcept-LICENSE.md.
"""
import json
import sys
from pathlib import Path
import numpy as np
import fast_simplification

folder = Path(sys.argv[1])
out = Path(__file__).resolve().parents[1] / "main" / "assets"
out.mkdir(exist_ok=True)
g = json.loads((folder / "CarConcept.gltf").read_bytes())
buffers = [(folder / b["uri"]).read_bytes() for b in g["buffers"]]
types = {5120: "i1", 5121: "u1", 5122: "<i2", 5123: "<u2", 5125: "<u4", 5126: "<f4"}
dimensions = {"SCALAR": 1, "VEC3": 3, "VEC2": 2, "VEC4": 4}


def accessor(index):
    a = g["accessors"][index]
    v = g["bufferViews"][a["bufferView"]]
    dtype = np.dtype(types[a["componentType"]])
    count = dimensions[a["type"]]
    return np.ndarray((a["count"], count), dtype=dtype, buffer=buffers[v["buffer"]],
                      offset=v.get("byteOffset", 0) + a.get("byteOffset", 0),
                      strides=(v.get("byteStride", dtype.itemsize*count), dtype.itemsize))


def transform(n):
    if "matrix" in n:
        return np.array(n["matrix"]).reshape(4, 4, order="F")
    a, b, c, w = n.get("rotation", [0, 0, 0, 1])
    m = np.eye(4)
    m[:3, :3] = np.array([[1-2*(b*b+c*c), 2*(a*b-c*w), 2*(a*c+b*w)],
                          [2*(a*b+c*w), 1-2*(a*a+c*c), 2*(b*c-a*w)],
                          [2*(a*c-b*w), 2*(b*c+a*w), 1-2*(a*a+b*b)]]) @ np.diag(n.get("scale", [1,1,1]))
    m[:3, 3] = n.get("translation", [0,0,0])
    return m


groups = [[] for _ in range(8)]
landmarks = {}


def visit(i, parent, parent_name=""):
    n = g["nodes"][i]
    name = n.get("name") or parent_name
    m = parent @ transform(n)
    if "mesh" in n and not any(s in name for s in ("Interior", "Emblem", "License", "Engine", "Axles")):
        for prim in g["meshes"][n["mesh"]]["primitives"]:
            material = prim.get("material", 0)
            if material in (9, 16) or "Interior" in name:
                continue
            mat = {1:1, 10:7, 11:0, 12:6, 13:6, 14:5, 15:3, 17:2, 18:4, 19:4,
                   20:3, 21:3, 22:0, 23:0, 24:7, 25:7}.get(material, 2)
            p = accessor(prim["attributes"]["POSITION"]).astype(float) @ m[:3,:3].T + m[:3,3]
            tri = accessor(prim["indices"]).reshape(-1,3).astype(np.int32)
            if np.linalg.det(m[:3,:3]) < 0:
                tri = tri[:, [0,2,1]]
            groups[mat].append((p, tri))
            if name in ("BodyHeadlights", "BodyTaillights"):
                landmarks[name] = p.mean(axis=0)
    for child in n.get("children", []):
        visit(child, m, name)


for root in g["scenes"][g.get("scene", 0)]["nodes"]:
    visit(root, np.eye(4))
all_points = np.vstack([p for group in groups for p, _ in group])
lo, hi = all_points.min(axis=0), all_points.max(axis=0)
long_axis = int(np.argmax(hi-lo))
assert long_axis != 1
lateral = 2-long_axis
front = -np.sign(landmarks["BodyHeadlights"][long_axis] - landmarks["BodyTaillights"][long_axis])
basis = np.zeros((3,3))
basis[0,long_axis] = front
basis[1,lateral] = 1
basis[2,1] = 1
if np.linalg.det(basis) < 0:
    basis[1,lateral] *= -1
origin = (lo+hi)/2
origin[1] = lo[1]
scale = 281/(hi[long_axis]-lo[long_axis])
vertices, triangles, samples = [], [], []
rng = np.random.default_rng(24811)
wheels = []
goals = [1800,560,680,1350,890,160,190,800]
for mat, group in enumerate(groups):
    if not group:
        continue
    positions, faces, count = [], [], 0
    for p, tri in group:
        positions.append(p)
        faces.append(tri+count)
        count += len(p)
    positions, remap = np.unique(np.round(np.vstack(positions),6),axis=0,return_inverse=True)
    faces = remap[np.vstack(faces)].astype(np.int32)
    original = ((positions-origin) @ basis.T)*scale
    if mat == 4:
        for front_half in (-1,1):
            for side in (-1,1):
                sidewall = original[(original[:,0]*front_half>0) & (original[:,1]*side>0)]
                minimum, maximum = sidewall.min(axis=0), sidewall.max(axis=0)
                cx, _, cz = (minimum+maximum)/2
                edge_y = maximum[1] if side>0 else minimum[1]
                wheels.append((cx,edge_y,cz,(maximum[2]-minimum[2])*.5,side))
    aa, bb, cc = (original[faces[:,j]] for j in range(3))
    areas = np.linalg.norm(np.cross(bb-aa,cc-aa),axis=1)
    chosen = rng.choice(len(faces),size=[2500,800,450,1200,800,250,160,1200][mat],p=areas/areas.sum())
    u = np.sqrt(rng.random((len(chosen),1)))
    v = rng.random((len(chosen),1))
    picked = (1-u)*aa[chosen]+u*(1-v)*bb[chosen]+u*v*cc[chosen]
    samples.extend(np.column_stack((np.rint(picked*16),np.full(len(picked),mat),rng.integers(0,256,len(picked)))).astype(int).tolist())
    if len(faces) > goals[mat]:
        positions, faces = fast_simplification.simplify(positions, faces, target_count=goals[mat], agg=5)
    points = ((positions-origin) @ basis.T)*scale
    norms = np.zeros_like(points)
    v0, v1, v2 = [points[faces[:,i]] for i in range(3)]
    fn = np.cross(v1-v0, v2-v0)
    for j in range(3):
        np.add.at(norms, faces[:,j], fn)
    norms /= np.maximum(1e-10, np.linalg.norm(norms,axis=1,keepdims=True))
    packed = np.column_stack((np.rint(points*16),np.rint(norms*127),np.full(len(points),mat))).astype(int)
    triangles.extend((faces+len(vertices)).tolist())
    vertices.extend(packed.tolist())
assert len(vertices) < 65535
with (out/"concept_mesh.inc").open("w",encoding="ascii") as f:
    f.write("/* Generated by tools/prepare_model.py. See CarConcept-LICENSE.md. */\n")
    f.write("static const model_vertex_t model_vertices[] = {\n")
    for v in vertices:
        f.write("    {"+",".join(map(str,v))+"},\n")
    f.write("};\nstatic const uint16_t model_faces[][3] = {\n")
    for tri in triangles:
        f.write("    {"+",".join(map(str,tri))+"},\n")
    f.write("};\nstatic const surface_sample_t surface_samples[] = {\n")
    for s in samples:
        f.write("    {"+",".join(map(str,s))+"},\n")
    f.write("};\nstatic const wheel_anchor_t wheels[] = {\n")
    for anch in wheels:
        f.write("    {"+",".join(f"{v:.3f}f" for v in anch)+"},\n")
    f.write("};\n")
print("Car span", np.round((hi-lo)*scale,1), "front",landmarks["BodyHeadlights"].round(2),
      "vertices",len(vertices),"triangles",len(triangles))
