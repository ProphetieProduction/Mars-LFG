"""MegaJam2026 - shared Blender helpers: materials, procedural mesh primitives,
UVs, joining, GLB export and preview rendering. Blender 5.2 headless.
Units = metres, +X forward, +Z up.
"""
import bpy, bmesh, os, sys, math, json
import numpy as np
from mathutils import Vector, Matrix, Euler

HERE = os.path.dirname(os.path.abspath(__file__))
if HERE not in sys.path:
    sys.path.insert(0, HERE)
import mjtex

ROOT = os.path.normpath(os.path.join(HERE, "..", "..", ".."))
CAT_DIR = os.path.join(ROOT, "Catalogue_GameJam")
PREV_DIR = os.path.join(HERE, "previews")
TEX_DIR = mjtex.TEX_DIR

# material name -> (texture set, tile size in metres, extra)
MATS = {
    "M_PaintWhite": ("T_PaintWhite", 2.0, {}),
    "M_PaintGrey": ("T_PaintGrey", 2.0, {}),
    "M_PaintOrange": ("T_PaintOrange", 1.5, {}),
    "M_DarkMetal": ("T_DarkMetal", 1.0, {}),
    "M_Steel": ("T_Steel", 1.0, {}),
    "M_Regolith": ("T_Regolith", 6.0, {}),
    "M_Rock": ("T_Rock", 2.0, {}),
    "M_Foil": ("T_Foil", 1.0, {}),
    "M_Fabric": ("T_Fabric", 1.0, {}),
    "M_Strap": ("T_Strap", 0.5, {}),
    "M_CratePlastic": ("T_CratePlastic", 1.0, {}),
    "M_Scorched": ("T_Scorched", 1.5, {}),
    "M_Padding": ("T_Padding", 1.2, {}),
    "M_SolarCell": ("T_SolarCell", 1.0, {}),
    "M_Glass": ("T_Glass", 1.0, {"alpha": 0.32}),
    "M_Hazard": ("T_Hazard", 0.6, {}),
    "M_Rubber": ("T_Rubber", 0.5, {}),
    "M_TreadPlate": ("T_TreadPlate", 0.5, {}),
    "M_Screen": ("T_Screen", 1.0, {"emit": 1.0}),
    "M_Lamp": ("T_Lamp", 0.2, {"emit": 1.0}),
}


# ------------------------------------------------------------------ materials
def _gltf_group():
    ng = bpy.data.node_groups.get("glTF Material Output")
    if ng is None:
        ng = bpy.data.node_groups.new("glTF Material Output", "ShaderNodeTree")
        ng.interface.new_socket("Occlusion", in_out="INPUT", socket_type="NodeSocketFloat")
        ng.nodes.new("NodeGroupInput")
    return ng


def _img(name, noncolor):
    path = os.path.join(TEX_DIR, name + ".png")
    im = bpy.data.images.get(name + ".png")
    if im is None:
        im = bpy.data.images.load(path)
        im.name = name + ".png"
    if noncolor:
        im.colorspace_settings.name = "Non-Color"
    return im


def get_mat(name):
    m = bpy.data.materials.get(name)
    if m is not None:
        return m
    tex, tile, ex = MATS[name]
    m = bpy.data.materials.new(name)
    m.use_nodes = True
    nt = m.node_tree
    bsdf = next(n for n in nt.nodes if n.type == "BSDF_PRINCIPLED")
    bc = nt.nodes.new("ShaderNodeTexImage"); bc.image = _img(tex + "_BC", False)
    nrm = nt.nodes.new("ShaderNodeTexImage"); nrm.image = _img(tex + "_N", True)
    orm = nt.nodes.new("ShaderNodeTexImage"); orm.image = _img(tex + "_ORM", True)
    nm = nt.nodes.new("ShaderNodeNormalMap")
    sep = nt.nodes.new("ShaderNodeSeparateColor")
    grp = nt.nodes.new("ShaderNodeGroup"); grp.node_tree = _gltf_group()
    L = nt.links
    L.new(bc.outputs["Color"], bsdf.inputs["Base Color"])
    L.new(nrm.outputs["Color"], nm.inputs["Color"])
    L.new(nm.outputs["Normal"], bsdf.inputs["Normal"])
    L.new(orm.outputs["Color"], sep.inputs["Color"])
    L.new(sep.outputs["Green"], bsdf.inputs["Roughness"])
    L.new(sep.outputs["Blue"], bsdf.inputs["Metallic"])
    L.new(sep.outputs["Red"], grp.inputs["Occlusion"])
    if "alpha" in ex:
        bsdf.inputs["Alpha"].default_value = ex["alpha"]
        try:
            m.surface_render_method = "BLENDED"
        except Exception:
            pass
    if "emit" in ex:
        L.new(bc.outputs["Color"], bsdf.inputs["Emission Color"])
        bsdf.inputs["Emission Strength"].default_value = ex["emit"]
    return m


# ------------------------------------------------------------------ Geo
def _rotm(rot):
    return Euler([math.radians(a) for a in rot], "XYZ").to_matrix().to_4x4()


class Geo:
    """A bmesh chunk. UVs (if present, flag .uv) are stored in metres."""

    def __init__(self, bm=None):
        self.bm = bm if bm is not None else bmesh.new()
        self.uv = False

    def uvl(self):
        return self.bm.loops.layers.uv.verify()

    def tf(self, loc=(0, 0, 0), rot=(0, 0, 0), scale=None):
        M = Matrix.Translation(Vector(loc)) @ _rotm(rot)
        if scale is not None:
            if not hasattr(scale, "__len__"):
                scale = (scale,) * 3
            M = M @ Matrix.Diagonal((scale[0], scale[1], scale[2], 1.0))
        bmesh.ops.transform(self.bm, matrix=M, verts=self.bm.verts)
        if scale is not None and scale[0] * scale[1] * scale[2] < 0:
            bmesh.ops.reverse_faces(self.bm, faces=self.bm.faces)
        return self

    def matrix(self, M):
        bmesh.ops.transform(self.bm, matrix=M, verts=self.bm.verts)
        return self

    def bevel(self, w, segs=1, angle=30.0):
        self.bm.normal_update()
        ed = [e for e in self.bm.edges if len(e.link_faces) == 2 and e.calc_face_angle(0) > math.radians(angle)]
        if ed:
            bmesh.ops.bevel(self.bm, geom=ed, offset=w, segments=segs, affect="EDGES", profile=0.5, clamp_overlap=True)
        return self

    def box_uv(self):
        uv = self.uvl()
        self.bm.normal_update()
        for f in self.bm.faces:
            n = f.normal
            ax, ay, az = abs(n.x), abs(n.y), abs(n.z)
            for l in f.loops:
                c = l.vert.co
                if az >= ax and az >= ay:
                    l[uv].uv = (c.x, c.y)
                elif ax >= ay:
                    l[uv].uv = (c.y, c.z)
                else:
                    l[uv].uv = (c.x, c.z)
        self.uv = True
        return self

    def fit_uv(self):
        """Map every face's verts to 0..1 over the Geo bbox on its dominant plane (for screens)."""
        uv = self.uvl()
        self.bm.normal_update()
        cos = [v.co for v in self.bm.verts]
        mn = Vector((min(c.x for c in cos), min(c.y for c in cos), min(c.z for c in cos)))
        mx = Vector((max(c.x for c in cos), max(c.y for c in cos), max(c.z for c in cos)))
        d = mx - mn
        for f in self.bm.faces:
            n = f.normal
            ax, ay, az = abs(n.x), abs(n.y), abs(n.z)
            for l in f.loops:
                c = l.vert.co - mn
                if az >= ax and az >= ay:
                    l[uv].uv = (c.x / max(d.x, 1e-6), c.y / max(d.y, 1e-6))
                elif ax >= ay:
                    l[uv].uv = (c.y / max(d.y, 1e-6), c.z / max(d.z, 1e-6))
                else:
                    l[uv].uv = (c.x / max(d.x, 1e-6), c.z / max(d.z, 1e-6))
        self.uv = "fit"
        return self

    def copy(self):
        g = Geo(self.bm.copy())
        g.uv = self.uv
        return g

    def join(self, other):
        if self.uv is False and len(self.bm.faces):
            self.box_uv()
        if other.uv is False:
            other.box_uv()
        me = bpy.data.meshes.new("tmpj")
        other.bm.to_mesh(me)
        self.bm.from_mesh(me)
        bpy.data.meshes.remove(me)
        self.uv = True
        return self

    def recalc(self):
        bmesh.ops.recalc_face_normals(self.bm, faces=self.bm.faces)
        return self

    def flip(self):
        bmesh.ops.reverse_faces(self.bm, faces=self.bm.faces)
        return self

    def weld(self, d=1e-4):
        bmesh.ops.remove_doubles(self.bm, verts=self.bm.verts, dist=d)
        return self

    def subdiv(self, cuts=1):
        bmesh.ops.subdivide_edges(self.bm, edges=self.bm.edges, cuts=cuts, use_grid_fill=True)
        return self

    def deform(self, fn):
        """fn(Vector)->Vector applied to every vertex."""
        for v in self.bm.verts:
            v.co = Vector(fn(v.co))
        return self

    def bounds(self):
        cos = [v.co for v in self.bm.verts]
        return (Vector((min(c.x for c in cos), min(c.y for c in cos), min(c.z for c in cos))),
                Vector((max(c.x for c in cos), max(c.y for c in cos), max(c.z for c in cos))))


# ------------------------------------------------------------------ primitives
def box(sx, sy, sz, bevel=0.0, base=False, segs=1):
    g = Geo()
    bmesh.ops.create_cube(g.bm, size=1.0)
    bmesh.ops.scale(g.bm, vec=(sx, sy, sz), verts=g.bm.verts)
    if base:
        bmesh.ops.translate(g.bm, vec=(0, 0, sz / 2), verts=g.bm.verts)
    if bevel > 0:
        g.bevel(min(bevel, 0.45 * min(sx, sy, sz)), segs)
    return g


def lathe(profile, segs=24, a0=0.0, a1=360.0, closed=True, r_ref=None, recalc=True, u_repeat=None):
    """Revolve profile [(r, z), ...] around Z. closed=True joins last->first point
    (solid cross-section). Partial sweeps get end caps. UVs in metres."""
    g = Geo()
    bm = g.bm
    uv = g.uvl()
    full = abs((a1 - a0) - 360.0) < 1e-6
    na = segs if full else segs + 1
    prof = [(float(r), float(z)) for r, z in profile]
    if r_ref is None:
        rs = [abs(r) for r, z in prof if abs(r) > 1e-6]
        r_ref = sum(rs) / max(1, len(rs))
    if u_repeat:
        r_ref = u_repeat / (2 * math.pi)
    rings = []
    for (r, z) in prof:
        if abs(r) < 1e-6:
            rings.append([bm.verts.new((0, 0, z))])
        else:
            ring = []
            for i in range(na):
                a = math.radians(a0 + (a1 - a0) * i / segs)
                ring.append(bm.verts.new((r * math.cos(a), r * math.sin(a), z)))
            rings.append(ring)
    # arc length along profile
    sl = [0.0]
    for i in range(1, len(prof)):
        sl.append(sl[-1] + math.hypot(prof[i][0] - prof[i - 1][0], prof[i][1] - prof[i - 1][1]))
    npf = len(prof)
    pairs = [(i, i + 1) for i in range(npf - 1)]
    if closed:
        pairs.append((npf - 1, 0))
    for (i, j) in pairs:
        A, Bq = rings[i], rings[j]
        if len(A) == 1 and len(Bq) == 1:
            continue
        s0 = sl[i]
        s1 = sl[j] if j > i else sl[i] + math.hypot(prof[j][0] - prof[i][0], prof[j][1] - prof[i][1])
        flat = abs(prof[i][1] - prof[j][1]) < 0.35 * abs(prof[i][0] - prof[j][0])
        for k in range(segs):
            k2 = (k + 1) % na if full else k + 1
            if len(A) == 1:
                vs = [A[0], Bq[k2], Bq[k]]
                uvd = [(k + 0.5, s0), (k + 1, s1), (k, s1)]
            elif len(Bq) == 1:
                vs = [A[k], A[k2], Bq[0]]
                uvd = [(k, s0), (k + 1, s0), (k + 0.5, s1)]
            else:
                vs = [A[k], A[k2], Bq[k2], Bq[k]]
                uvd = [(k, s0), (k + 1, s0), (k + 1, s1), (k, s1)]
            try:
                f = bm.faces.new(vs)
            except ValueError:
                continue
            for l, (uu, vv) in zip(f.loops, uvd):
                if flat:
                    l[uv].uv = (l.vert.co.x, l.vert.co.y)
                else:
                    l[uv].uv = (math.radians((a1 - a0) * uu / segs) * r_ref, vv)
    if not full and closed:
        for idx in (0, na - 1):
            vs = []
            for ring in rings:
                v = ring[0] if len(ring) == 1 else ring[idx]
                if not vs or vs[-1] is not v:
                    vs.append(v)
            if len(vs) >= 3 and vs[0] is vs[-1]:
                vs = vs[:-1]
            if len(vs) >= 3:
                try:
                    f = bm.faces.new(vs)
                    for l, (r, z) in zip(f.loops, [(math.hypot(v.co.x, v.co.y), v.co.z) for v in vs]):
                        l[uv].uv = (r, z)
                except ValueError:
                    pass
    if recalc:
        if full:
            # winding is consistent by construction; orient by signed volume so nested
            # (hollow) profiles keep their inner surface facing the cavity
            bm.normal_update()
            if bm.calc_volume(signed=True) < 0:
                bmesh.ops.reverse_faces(bm, faces=bm.faces)
        else:
            bmesh.ops.recalc_face_normals(bm, faces=bm.faces)
    g.uv = True
    return g


def cyl(r, h, segs=20, r2=None, bevel=0.0, base=True):
    """Solid cylinder/cone along Z (base at z=0 by default) with optional chamfer."""
    r2 = r if r2 is None else r2
    b = min(bevel, 0.45 * min(r, max(r2, 1e-3), h)) if bevel > 0 else 0
    p = [(0, 0)]
    if b:
        p += [(r - b, 0), (r, b), (r2, h - b), (r2 - b, h)]
    else:
        p += [(r, 0), (r2, h)]
    p += [(0, h)]
    g = lathe(p, segs, closed=False)
    if not base:
        g.tf(loc=(0, 0, -h / 2))
    return g


def ring(r_out, r_in, h, segs=24, bevel=0.0):
    """Hollow tube section along Z, base z=0."""
    b = bevel
    if b:
        p = [(r_in, 0), (r_out - b, 0), (r_out, b), (r_out, h - b), (r_out - b, h), (r_in, h)]
    else:
        p = [(r_in, 0), (r_out, 0), (r_out, h), (r_in, h)]
    return lathe(p, segs, closed=True)


def torus(R, r, segs=24, psegs=8, a0=0.0, a1=360.0):
    p = [(R + r * math.cos(2 * math.pi * i / psegs), r * math.sin(2 * math.pi * i / psegs)) for i in range(psegs)]
    return lathe(p, segs, a0, a1, closed=True)


def circle_profile(r, n=8):
    return [(r * math.cos(2 * math.pi * i / n), r * math.sin(2 * math.pi * i / n)) for i in range(n)]


def rect_profile(w, h):
    return [(-w / 2, -h / 2), (w / 2, -h / 2), (w / 2, h / 2), (-w / 2, h / 2)]


def sweep(path, r=0.03, segs=8, profile=None, closed=False, caps=True, up=(0, 0, 1), scale_fn=None):
    """Sweep a 2D profile (default circle radius r) along a 3D polyline."""
    g = Geo()
    bm = g.bm
    uv = g.uvl()
    pts = [Vector(p) for p in path]
    # drop duplicate points
    cl = [pts[0]]
    for p in pts[1:]:
        if (p - cl[-1]).length > 1e-6:
            cl.append(p)
    pts = cl
    n = len(pts)
    if n < 2:
        return g
    if profile is None:
        profile = circle_profile(r, segs)
    m = len(profile)
    per = [0.0]
    for i in range(m):
        a, b = profile[i], profile[(i + 1) % m]
        per.append(per[-1] + math.hypot(b[0] - a[0], b[1] - a[1]))
    tans = []
    for i in range(n):
        if closed:
            t = pts[(i + 1) % n] - pts[i - 1]
        elif i == 0:
            t = pts[1] - pts[0]
        elif i == n - 1:
            t = pts[-1] - pts[-2]
        else:
            t = (pts[i + 1] - pts[i]).normalized() + (pts[i] - pts[i - 1]).normalized()
        tans.append(t.normalized() if t.length > 1e-9 else Vector((0, 0, 1)))
    upv = Vector(up)
    if abs(tans[0].dot(upv)) > 0.95:
        upv = Vector((1, 0, 0))
    side = tans[0].cross(upv).normalized()
    nrm = side.cross(tans[0]).normalized()
    rings = []
    dist = 0.0
    dists = []
    for i in range(n):
        if i > 0:
            dist += (pts[i] - pts[i - 1]).length
            # parallel transport
            side = (side - tans[i] * side.dot(tans[i]))
            if side.length < 1e-6:
                side = tans[i].cross(nrm)
            side.normalize()
            nrm = side.cross(tans[i]).normalized()
        dists.append(dist)
        s = scale_fn(i / (n - 1)) if scale_fn else 1.0
        rings.append([bm.verts.new(pts[i] + side * (px * s) + nrm * (py * s)) for (px, py) in profile])
    last = n if closed else n - 1
    for i in range(last):
        A, Bq = rings[i], rings[(i + 1) % n]
        d0 = dists[i]
        d1 = dists[i + 1] if i + 1 < n else dists[i] + (pts[0] - pts[i]).length
        for k in range(m):
            k2 = (k + 1) % m
            try:
                f = bm.faces.new([A[k], A[k2], Bq[k2], Bq[k]])
            except ValueError:
                continue
            for l, q in zip(f.loops, [(per[k], d0), (per[k + 1], d0), (per[k + 1], d1), (per[k], d1)]):
                l[uv].uv = q
    if caps and not closed:
        for rg in (rings[0], rings[-1]):
            try:
                f = bm.faces.new(rg)
                for l, q in zip(f.loops, profile):
                    l[uv].uv = q
            except ValueError:
                pass
    bmesh.ops.recalc_face_normals(bm, faces=bm.faces)
    g.uv = True
    return g


def fillet(points, radius=0.05, n=4):
    """Round the interior corners of a polyline."""
    pts = [Vector(p) for p in points]
    out = [pts[0]]
    for i in range(1, len(pts) - 1):
        a, b, c = pts[i - 1], pts[i], pts[i + 1]
        d1 = (a - b); d2 = (c - b)
        rr = min(radius, d1.length * 0.45, d2.length * 0.45)
        p0 = b + d1.normalized() * rr
        p1 = b + d2.normalized() * rr
        for k in range(n + 1):
            t = k / n
            out.append((1 - t) ** 2 * p0 + 2 * t * (1 - t) * b + t * t * p1)
    out.append(pts[-1])
    return out


def pipe(points, r=0.03, radius=0.08, segs=8, n=4):
    return sweep(fillet(points, radius, n), r=r, segs=segs)


def helix(r, pitch, turns, n_per=16, z0=0.0, r1=None):
    r1 = r if r1 is None else r1
    out = []
    tot = int(turns * n_per)
    for i in range(tot + 1):
        t = i / n_per
        rr = r + (r1 - r) * i / max(1, tot)
        out.append((rr * math.cos(2 * math.pi * t), rr * math.sin(2 * math.pi * t), z0 + pitch * t))
    return out


def prism(outline, depth, bevel=0.0):
    """Extrude a 2D outline [(x,z)...] (CCW seen from -Y) along Y, centred."""
    g = Geo()
    bm = g.bm
    a = [bm.verts.new((x, -depth / 2, z)) for x, z in outline]
    b = [bm.verts.new((x, depth / 2, z)) for x, z in outline]
    n = len(outline)
    bm.faces.new(a)
    bm.faces.new(list(reversed(b)))
    for i in range(n):
        j = (i + 1) % n
        bm.faces.new([a[i], b[i], b[j], a[j]])
    bmesh.ops.recalc_face_normals(bm, faces=bm.faces)
    if bevel > 0:
        g.bevel(bevel)
    return g


def plate(outline, thick, bevel=0.0):
    """Extrude a 2D outline [(x,y)...] along Z from 0..thick."""
    g = prism([(x, y) for x, y in outline], thick, bevel)
    g.tf(rot=(-90, 0, 0)).tf(loc=(0, 0, thick / 2))
    # prism (x, y_depth, z)->rotate so outline lies in XY
    return g


def ico(radius=1.0, sub=3):
    g = Geo()
    bmesh.ops.create_icosphere(g.bm, subdivisions=sub, radius=radius)
    return g


def grid_geo(xs, ys, zfn=None):
    """Tensor grid in XY (xs, ys ascending arrays); z = zfn(x,y)."""
    g = Geo()
    bm = g.bm
    vs = [[bm.verts.new((x, y, zfn(x, y) if zfn else 0.0)) for x in xs] for y in ys]
    for j in range(len(ys) - 1):
        for i in range(len(xs) - 1):
            bm.faces.new([vs[j][i], vs[j][i + 1], vs[j + 1][i + 1], vs[j + 1][i]])
    return g


def boolean(a, b, op="DIFFERENCE"):
    """Exact boolean between two Geo; returns new Geo (UVs kept)."""
    for g in (a, b):
        if g.uv is False:
            g.box_uv()
    objs = []
    for g in (a, b):
        me = bpy.data.meshes.new("tmpb")
        g.bm.to_mesh(me)
        ob = bpy.data.objects.new("tmpb", me)
        bpy.context.scene.collection.objects.link(ob)
        objs.append(ob)
    md = objs[0].modifiers.new("b", "BOOLEAN")
    md.operation = op
    md.object = objs[1]
    md.solver = "EXACT"
    bpy.context.view_layer.update()
    dg = bpy.context.evaluated_depsgraph_get()
    me2 = bpy.data.meshes.new_from_object(objs[0].evaluated_get(dg))
    out = Geo()
    out.bm.from_mesh(me2)
    out.uv = True
    bpy.data.meshes.remove(me2)
    for ob in objs:
        me = ob.data
        bpy.data.objects.remove(ob)
        bpy.data.meshes.remove(me)
    return out


# ------------------------------------------------------------------ noise for geometry
def vnoise2(x, y, seed=0):
    """Smooth value noise on arbitrary numpy coords, range 0..1."""
    x = np.asarray(x, float); y = np.asarray(y, float)
    xi = np.floor(x).astype(np.int64); yi = np.floor(y).astype(np.int64)
    xf = x - xi; yf = y - yi
    u = xf * xf * (3 - 2 * xf); v = yf * yf * (3 - 2 * yf)

    def hsh(i, j):
        h = (i * 374761393 + j * 668265263 + seed * 1442695041) & 0xFFFFFFFF
        h = ((h ^ (h >> 13)) * 1274126177) & 0xFFFFFFFF
        h = h ^ (h >> 16)
        return (h & 0xFFFFFF) / float(0xFFFFFF)

    a = hsh(xi, yi); b = hsh(xi + 1, yi); c = hsh(xi, yi + 1); d = hsh(xi + 1, yi + 1)
    return a + (b - a) * u + (c - a) * v + (a - b - c + d) * u * v


def fbm2(x, y, seed=0, octaves=5, lac=2.0, gain=0.5):
    tot = 0.0; amp = 1.0; f = 1.0; nrm = 0.0
    for o in range(octaves):
        tot = tot + amp * vnoise2(x * f, y * f, seed + o * 17)
        nrm += amp; amp *= gain; f *= lac
    return tot / nrm


def vnoise3(p, seed=0):
    """Cheap smooth 3D noise for a Vector: sum of sines with seeded directions (-1..1)."""
    rng = np.random.default_rng(seed)
    d = rng.normal(size=(6, 3)); ph = rng.random(6) * 6.28
    v = np.array([p[0], p[1], p[2]])
    return float(np.sum(np.sin(d @ v + ph)) / 6.0)


# ------------------------------------------------------------------ Asset
class Asset:
    def __init__(self, name, category):
        self.name = name
        self.category = category
        self.parts = []
        clear_scene()

    def add(self, g, mat, loc=(0, 0, 0), rot=(0, 0, 0), uvs=1.0, uvrot=False):
        if len(g.bm.faces) == 0:
            return g
        if g.uv is False:
            g.box_uv()
        tile = MATS[mat][1]
        if g.uv != "fit":
            uv = g.uvl()
            s = uvs / tile
            for f in g.bm.faces:
                for l in f.loops:
                    q = l[uv].uv
                    l[uv].uv = (q.y * s, q.x * s) if uvrot else (q.x * s, q.y * s)
        if tuple(loc) != (0, 0, 0) or tuple(rot) != (0, 0, 0):
            g.tf(loc, rot)
        me = bpy.data.meshes.new("part")
        g.bm.to_mesh(me)
        g.bm.free()
        me.materials.append(get_mat(mat))
        ob = bpy.data.objects.new("part", me)
        bpy.context.scene.collection.objects.link(ob)
        self.parts.append(ob)
        return None

    def finish(self, sharp=40.0, views=None, export=True):
        objs = self.parts
        bpy.context.view_layer.update()
        if len(objs) > 1:
            with bpy.context.temp_override(active_object=objs[0], object=objs[0], selected_objects=objs,
                                           selected_editable_objects=objs):
                bpy.ops.object.join()
        ob = objs[0]
        ob.name = self.name
        ob.data.name = self.name
        me = ob.data
        for m in list(bpy.data.meshes):
            if m.users == 0:
                bpy.data.meshes.remove(m)
        me.polygons.foreach_set("use_smooth", [True] * len(me.polygons))
        me.set_sharp_from_angle(angle=math.radians(sharp))
        me.update()
        me.calc_loop_triangles()
        tris = len(me.loop_triangles)
        co = np.empty(len(me.vertices) * 3); me.vertices.foreach_get("co", co); co = co.reshape(-1, 3)
        mn = co.min(0); mx = co.max(0)
        mats = [m.name for m in me.materials]
        info = {"name": self.name, "category": self.category, "tris": tris,
                "min": [round(float(v), 3) for v in mn], "max": [round(float(v), 3) for v in mx],
                "size": [round(float(v), 3) for v in (mx - mn)], "materials": mats}
        os.makedirs(PREV_DIR, exist_ok=True)
        if export:
            d = os.path.join(CAT_DIR, self.category)
            os.makedirs(d, exist_ok=True)
            for o in bpy.context.scene.objects:
                o.select_set(o is ob)
            bpy.context.view_layer.objects.active = ob
            path = os.path.join(d, self.name + ".glb")
            bpy.ops.export_scene.gltf(filepath=path, export_format="GLB", use_selection=True, export_apply=True,
                                      export_yup=True, export_image_format="JPEG", export_jpeg_quality=88,
                                      export_materials="EXPORT", export_animations=False)
            info["glb_mb"] = round(os.path.getsize(path) / 1e6, 2)
        with open(os.path.join(PREV_DIR, self.name + ".json"), "w") as f:
            json.dump(info, f)
        print("ASSET", json.dumps(info))
        render_previews(ob, self.name, mn, mx, views)
        return info


def clear_scene():
    for o in list(bpy.data.objects):
        bpy.data.objects.remove(o)
    for m in list(bpy.data.meshes):
        bpy.data.meshes.remove(m)
    for c in list(bpy.data.cameras):
        bpy.data.cameras.remove(c)
    for l in list(bpy.data.lights):
        bpy.data.lights.remove(l)


def render_previews(ob, name, mn, mx, views=None, res=704):
    """views: list of dicts {dir:(x,y,z)} or {pos:(..), target:(..), lens:mm}; default one 3/4 view."""
    sc = bpy.context.scene
    for eng in ("BLENDER_EEVEE", "BLENDER_EEVEE_NEXT"):
        try:
            sc.render.engine = eng
            break
        except Exception:
            continue
    sc.render.resolution_x = res; sc.render.resolution_y = res
    sc.render.image_settings.file_format = "PNG"
    sc.render.film_transparent = False
    try:
        sc.view_settings.view_transform = "Standard"
    except Exception:
        pass
    if sc.world is None:
        sc.world = bpy.data.worlds.new("W")
    sc.world.use_nodes = True
    bg = sc.world.node_tree.nodes.get("Background")
    if bg:
        bg.inputs[0].default_value = (0.80, 0.62, 0.50, 1)
        bg.inputs[1].default_value = 0.9
    sun = bpy.data.lights.new("sun", "SUN"); sun.energy = 3.5
    so = bpy.data.objects.new("sun", sun); sc.collection.objects.link(so)
    so.rotation_euler = (math.radians(50), math.radians(10), math.radians(200))
    cam = bpy.data.cameras.new("cam"); co = bpy.data.objects.new("cam", cam); sc.collection.objects.link(co)
    sc.camera = co
    c = Vector((mn + mx) / 2); rad = float(np.linalg.norm(mx - mn)) / 2
    views = views or [{"dir": (1.0, 0.85, 0.55)}]
    for i, v in enumerate(views):
        cam.lens = v.get("lens", 50)
        cam.clip_start = 0.02; cam.clip_end = 5000
        if "pos" in v:
            pos = Vector(v["pos"]); tgt = Vector(v["target"])
        else:
            d = Vector(v["dir"]).normalized()
            fov = 2 * math.atan(18.0 / cam.lens)
            pos = c + d * (rad / math.sin(fov / 2) * v.get("zoom", 1.0)); tgt = c
        co.location = pos
        co.rotation_euler = (tgt - pos).to_track_quat("-Z", "Y").to_euler()
        sc.render.filepath = os.path.join(PREV_DIR, name + ("" if i == 0 else "_%d" % (i + 1)) + ".png")
        bpy.ops.render.render(write_still=True)


# ------------------------------------------------------------------ registry
REGISTRY = {}


def asset(category):
    def deco(fn):
        REGISTRY[fn.__name__] = (category, fn)
        return fn
    return deco


def run(names=None):
    mjtex.generate_all(False)
    todo = names or list(REGISTRY.keys())
    for n in todo:
        cat, fn = REGISTRY[n]
        print("=== building", n)
        fn(Asset(n, cat))


def cli_names():
    if "--" in sys.argv:
        return [a for a in sys.argv[sys.argv.index("--") + 1:]] or None
    return None
