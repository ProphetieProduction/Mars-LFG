"""Dessine le plan directeur en blueprint doré depuis Site.json (clé cityPlan).
Usage : python render_blueprint.py [Site.json] [blueprint_plan.png] [target|now]
target (défaut) = la ville cible 2050, comme Docs/Art/Carte/blueprint_plan.png ; now = lieux du jeu à leur place actuelle.
Polices : Rajdhani et Barlow Condensed (dossier FD ci-dessous, à adapter sur une autre machine)."""
import json, math, os, sys
import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt
from matplotlib import patches, patheffects
from matplotlib.font_manager import FontProperties
import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
import cityplan
SRC = sys.argv[1] if len(sys.argv) > 1 else cityplan.SITE
OUT = sys.argv[2] if len(sys.argv) > 2 else os.path.join(HERE, "blueprint_plan.png")
plan = cityplan.load(SRC, sys.argv[3] if len(sys.argv) > 3 else "target")

FD = "/usr/share/fonts/truetype/sand-box/google/"
def font(name, size):
    return FontProperties(fname=FD + name, size=size)
F_TITLE = "Rajdhani/Rajdhani-Bold.ttf"; F_SEMI = "Rajdhani/Rajdhani-Medium.ttf"
F_LAB = "Barlow Condensed/BarlowCondensed-Medium.ttf"; F_LIGHT = "Barlow Condensed/BarlowCondensed-Light.ttf"
F_BOLD = "Barlow Condensed/BarlowCondensed-Bold.ttf"

BG = "#081120"; BG2 = "#0d1b33"; GOLD = "#e2b858"; HOT = "#ffe3a0"; DIM = "#8a7240"
# intensité de l'or par palier (1 = mission 1, la plus vive)
ALPHA = {1: 1.0, 2: 0.80, 3: 0.58, 4: 0.40}
FILL = {1: 0.20, 2: 0.08, 3: 0.04, 4: 0.0}
LW = {1: 1.9, 2: 1.4, 3: 1.1, 4: 0.9}

W_IN, H_IN, DPI = 16.0, 11.25, 200                      # 3200 x 2250 px
fig = plt.figure(figsize=(W_IN, H_IN), dpi=DPI, facecolor=BG)
MAP = fig.add_axes([0.0, 0.0, H_IN / W_IN, 1.0])       # carte carrée à gauche
SIDE = fig.add_axes([H_IN / W_IN, 0.0, 1 - H_IN / W_IN, 1.0])
for ax in (MAP, SIDE):
    ax.set_facecolor(BG); ax.set_xticks([]); ax.set_yticks([])
    for s in ax.spines.values(): s.set_visible(False)
EXT = 520
MAP.set_xlim(-EXT, EXT); MAP.set_ylim(-EXT, EXT); MAP.set_aspect("equal")
SIDE.set_xlim(0, 100); SIDE.set_ylim(0, 225)

# ---------- fond : halo, quadrillage ----------
yy, xx = np.mgrid[-1:1:600j, -1:1:600j]
glow = np.clip(1 - np.sqrt(xx ** 2 + yy ** 2) / 1.25, 0, 1) ** 1.6
img = np.zeros((600, 600, 4)); c2 = matplotlib.colors.to_rgb(BG2)
img[..., :3] = c2; img[..., 3] = glow * 0.9
MAP.imshow(img, extent=(-EXT, EXT, -EXT, EXT), zorder=0, interpolation="bicubic")
for v in range(-500, 501, 10):
    major = v % 50 == 0; huge = v % 100 == 0
    a = 0.16 if huge else (0.09 if major else 0.035)
    lw = 0.55 if huge else (0.4 if major else 0.25)
    MAP.plot([v, v], [-EXT, EXT], color=GOLD, alpha=a, lw=lw, zorder=1)
    MAP.plot([-EXT, EXT], [v, v], color=GOLD, alpha=a, lw=lw, zorder=1)
for v in range(-400, 401, 100):
    MAP.text(v, -EXT + 8, f"{v:+d}" if v else "0", color=GOLD, alpha=0.55, ha="center", va="bottom", fontproperties=font(F_LIGHT, 7))
    MAP.text(-EXT + 8, v, f"{v:+d}" if v else "0", color=GOLD, alpha=0.55, ha="left", va="center", fontproperties=font(F_LIGHT, 7))
MAP.text(EXT - 10, -EXT + 8, "y  est (m)  ▶", color=GOLD, alpha=0.6, ha="right", va="bottom", fontsize=6.5, family="DejaVu Sans")
MAP.text(-EXT + 8, EXT - 10, "▲  x  nord (m)", color=GOLD, alpha=0.6, ha="left", va="top", fontsize=6.5, family="DejaVu Sans")

# ---------- terrain : limite du site et montagnes ----------
fr = plan["frame"]; th = np.linspace(0, 2 * np.pi, 720)
MAP.plot(fr["site_radius"] * np.sin(th), fr["site_radius"] * np.cos(th), color=GOLD, alpha=0.45, lw=0.8, ls=(0, (6, 4)), zorder=2)
rng = np.random.default_rng(7)
for i, r0 in enumerate(np.arange(fr["mountains_from"], 760, 11)):
    wob = 6 * np.sin(3 * th + i * 0.7) + 4 * np.sin(7 * th + i * 1.3) + 2.5 * np.sin(13 * th + i)
    r = r0 + wob
    MAP.plot(r * np.sin(th), r * np.cos(th), color=GOLD, alpha=max(0.05, 0.22 - i * 0.012), lw=0.5, zorder=2)
MAP.text(0, -fr["site_radius"] - 6, "LIMITE PRATICABLE  R 460 m", color=GOLD, alpha=0.6, ha="center", va="top",
         fontproperties=font(F_LAB, 7.5), zorder=3)
MAP.text(-330, -395, "MONTAGNES", color=GOLD, alpha=0.35, rotation=40, ha="center", fontproperties=font(F_LIGHT, 10))

def P(x, y):           # repère du jeu (x nord, y est) -> carte (est, nord)
    return (y, x)
def corners(p, inset=0.0):
    hw, hh = p["w"] / 2 - inset, p["h"] / 2 - inset; a = math.radians(p["rotation"])
    pts = []
    for le, ln in ((-hw, -hh), (hw, -hh), (hw, hh), (-hw, hh)):
        pts.append(local(p, le, ln))
    return pts
def local(p, le, ln):  # coordonnées locales (est, nord) -> carte
    a = math.radians(p["rotation"])
    e = p["y"] + ln * math.sin(a) + le * math.cos(a)
    n = p["x"] + ln * math.cos(a) - le * math.sin(a)
    return (e, n)
def poly(pts, **kw):
    MAP.add_patch(patches.Polygon(pts, closed=True, **kw))
def seg(p, a, b, **kw):
    (e1, n1), (e2, n2) = local(p, *a), local(p, *b)
    MAP.plot([e1, e2], [n1, n2], **kw)

# ---------- zones (grandes étiquettes espacées) ----------
zones = [("LA ROSACE", -60, 20, 0, 0), ("CEINTURE VERTE", -275, -10, 0, 0), ("CHAMPS SOLAIRES", -140, -415, 0, 0),
         ("CHAMP DE GLACE", 430, -255, 0, 0), ("INDUSTRIE", 360, 215, 0, 0), ("PORT SPATIAL", -400, 330, 0, 0),
         ("SERVICES", 140, 60, 0, 0), ("MÉMORIAL DU RÉVEIL", 102, -175, 0, 0)]
for name, x, y, *_ in zones:
    if name == "LA ROSACE": continue
    t = MAP.text(*P(x, y), " ".join(name), color=GOLD, alpha=0.55, ha="center", va="center",
                 fontproperties=font(F_SEMI, 10.5), zorder=9)

# ---------- octogone de construction ----------
C = plan["center"]; oc = plan["octagon"]; R = oc["radius"]
cx, cy = P(C["x"], C["y"])
ang = [math.radians(oc["first_corner_deg"] + 45 * k) for k in range(8)]
cor = [(cx + R * math.sin(a), cy + R * math.cos(a)) for a in ang]
for (e, n) in cor:
    MAP.plot([cx, e], [cy, n], color=GOLD, alpha=0.13, lw=0.5, ls=(0, (2, 3)), zorder=3)
for rr in (R + 40,):
    MAP.add_patch(patches.Circle((cx, cy), rr, fill=False, ec=GOLD, alpha=0.08, lw=0.5, zorder=3))
# cote du rayon
a0 = ang[1]; MAP.annotate("", xy=cor[1], xytext=(cx, cy), arrowprops=dict(arrowstyle="<->", color=GOLD, alpha=0.5, lw=0.6), zorder=4)
mx, my = (cx + cor[1][0]) / 2, (cy + cor[1][1]) / 2
MAP.text(mx + 6, my + 8, "R 290 m", color=GOLD, alpha=0.7, rotation=90 - 67.5, ha="center", fontproperties=font(F_LIGHT, 7), zorder=4)

# ---------- liens ----------
LS = {
 "road": None, "robot": dict(ls=(0, (1, 2.2)), lw_k=0.7, a_k=0.85),
 "pipe": dict(ls=(0, (7, 2, 1.5, 2)), lw_k=0.7, a_k=0.7),
 "tunnel_ring": dict(ls=(0, (7, 3)), lw_k=2.4, a_k=1.0), "tunnel_spoke": dict(ls=(0, (5, 3)), lw_k=1.4, a_k=0.95),
 "tunnel_ring2": dict(ls=(0, (5, 3)), lw_k=1.2, a_k=0.9), "tunnel_branch": dict(ls=(0, (2.5, 2.5)), lw_k=1.1, a_k=0.9),
 "convoy": dict(ls=(0, (9, 3)), lw_k=1.6, a_k=1.0, color=HOT, halo=True),
 "convoy_other": dict(ls=(0, (2, 4)), lw_k=0.8, a_k=0.45, color=HOT),
 "aqueduct": dict(ls=(0, (6, 2, 1, 2, 1, 2)), lw_k=0.8, a_k=0.95, color=HOT)}
for lk in plan["links"]:
    pts = np.array([P(*p) for p in lk["points"]]); pal = lk["palier"]; a = ALPHA[pal]
    if lk["kind"] == "road":
        w = 7.0 if lk["id"].startswith("AV") or lk["id"] in ("RI",) else 5.0
        if lk["id"] == "BGR": w = 4.0
        MAP.plot(pts[:, 0], pts[:, 1], color=GOLD, alpha=a * 0.75, lw=w, solid_capstyle="round", zorder=5)
        MAP.plot(pts[:, 0], pts[:, 1], color=BG, lw=w - 1.6, solid_capstyle="round", zorder=5.1)
        MAP.plot(pts[:, 0], pts[:, 1], color=GOLD, alpha=a * 0.35, lw=0.35, ls=(0, (6, 6)), zorder=5.2)
    else:
        st = LS[lk["kind"]]
        col = st.get("color", GOLD)
        if st.get("halo"):
            MAP.plot(pts[:, 0], pts[:, 1], color=HOT, alpha=0.18, lw=7, solid_capstyle="round", zorder=6.4)
        if lk["kind"] == "tunnel_ring":       # halo du Grand Rond
            MAP.plot(pts[:, 0], pts[:, 1], color=HOT, alpha=0.12, lw=9, solid_capstyle="round", zorder=6)
        MAP.plot(pts[:, 0], pts[:, 1], color=col, alpha=a * st["a_k"], lw=LW[pal] * st["lw_k"], ls=st["ls"], zorder=6.5)

# ---------- parcelles ----------
def draw(p):
    pal = p["palier"]; a = ALPHA[pal]; lw = LW[pal]; t = p["type"]; under = p["underground"]
    ec = GOLD; z = 8 if not under else 7
    kw = dict(ec=ec, lw=lw, alpha=a, zorder=z)
    fillkw = dict(fc=GOLD, alpha=FILL[pal], lw=0, zorder=z - 0.1)
    if t == "reserve":
        poly(corners(p), fill=False, ec=GOLD, lw=0.8, ls=(0, (1, 3)), alpha=0.5, zorder=z)
        # hachures
        hw, hh = p["w"] / 2, p["h"] / 2
        for k in np.arange(-hw - hh, hw + hh, 10):
            pts = []
            for le in (k, k + 2 * hh):
                pass
        poly(corners(p, 2), fill=False, hatch="////", ec=GOLD, lw=0, alpha=0.18, zorder=z)
        return
    if under:
        poly(corners(p), fill=False, ec=HOT, lw=0.9, ls=(0, (3, 2)), alpha=a * 0.95, zorder=z)
        poly(corners(p, 3), fill=False, ec=HOT, lw=0.4, ls=(0, (1, 2)), alpha=a * 0.6, zorder=z)
        return
    shape = p["shape"]; r = max(p["w"], p["h"]) / 2; e, n = P(p["x"], p["y"])
    if t == "plaza":
        MAP.add_patch(patches.Circle((e, n), r, fill=False, ec=GOLD, lw=0.8, alpha=0.7, zorder=z))
        MAP.add_patch(patches.Circle((e, n), r + 4, fill=False, ec=GOLD, lw=0.4, alpha=0.4, ls=(0, (2, 2)), zorder=z))
        for k in range(24):
            q = 2 * math.pi * k / 24
            MAP.plot([e + (r - 3) * math.sin(q), e + r * math.sin(q)], [n + (r - 3) * math.cos(q), n + r * math.cos(q)], color=GOLD, lw=0.5, alpha=0.6, zorder=z)
        return
    if t == "pad":
        excl = plan["safety"]["pad_exclusion_m"]
        MAP.add_patch(patches.Circle((e, n), excl, fill=False, ec=GOLD, lw=0.5, alpha=0.25 * a + 0.05, ls=(0, (4, 4)), zorder=4))
        MAP.add_patch(patches.Rectangle((e - r, n - r), 2 * r, 2 * r, fill=False, **kw))
        MAP.add_patch(patches.Circle((e, n), r * 0.82, fill=True, fc=GOLD, alpha=FILL[pal], lw=0, zorder=z))
        MAP.add_patch(patches.Circle((e, n), r * 0.82, fill=False, **kw))
        MAP.add_patch(patches.Circle((e, n), r * 0.55, fill=False, ec=GOLD, lw=lw * 0.6, alpha=a, zorder=z))
        for q in range(8):
            qq = math.pi * q / 4
            MAP.plot([e + r * 0.55 * math.sin(qq), e + r * 0.82 * math.sin(qq)], [n + r * 0.55 * math.cos(qq), n + r * 0.82 * math.cos(qq)], color=GOLD, lw=0.5, alpha=a, zorder=z)
        MAP.plot([e - r * 0.25, e + r * 0.25], [n, n], color=GOLD, lw=lw, alpha=a, zorder=z)
        MAP.plot([e, e], [n - r * 0.25, n + r * 0.25], color=GOLD, lw=lw, alpha=a, zorder=z)
        return
    if shape == "circle":
        MAP.add_patch(patches.Circle((e, n), r, fc=GOLD, alpha=FILL[pal], lw=0, zorder=z - 0.1))
        MAP.add_patch(patches.Circle((e, n), r, fill=False, **kw))
        if t == "drill":
            MAP.add_patch(patches.Circle((e, n), r * 0.45, fill=False, ec=GOLD, lw=lw * 0.7, alpha=a, zorder=z))
            for q in range(3):
                qq = math.radians(90 + 120 * q)
                MAP.plot([e, e + r * math.cos(qq)], [n, n + r * math.sin(qq)], color=GOLD, lw=lw * 0.6, alpha=a, zorder=z)
        elif t == "charge":
            MAP.plot([e - r * .2, e + r * .1, e - r * .1, e + r * .2], [n + r * .5, n + r * .05, n - r * .05, n - r * .5], color=GOLD, lw=lw * .8, alpha=a, zorder=z)
        elif t in ("dome", "civic"):
            for k in (0.33, 0.66):
                MAP.add_patch(patches.Circle((e, n), r * k, fill=False, ec=GOLD, lw=0.5, alpha=a, zorder=z))
            for q in range(6):
                qq = math.pi * q / 3
                MAP.plot([e, e + r * math.cos(qq)], [n, n + r * math.sin(qq)], color=GOLD, lw=0.4, alpha=a * 0.8, zorder=z)
        return
    if shape == "octagon":
        pts = [(e + r * math.cos(math.radians(22.5 + 45 * k)), n + r * math.sin(math.radians(22.5 + 45 * k))) for k in range(8)]
        poly(pts, fc=GOLD, alpha=FILL[pal] + 0.05, lw=0, zorder=z - 0.1); poly(pts, fill=False, **kw)
        pts2 = [(e + r * 0.7 * math.cos(math.radians(22.5 + 45 * k)), n + r * 0.7 * math.sin(math.radians(22.5 + 45 * k))) for k in range(8)]
        poly(pts2, fill=False, ec=GOLD, lw=lw * 0.6, alpha=a, zorder=z)
        if t == "hub":
            MAP.add_patch(patches.Circle((e, n), r * 0.3, fill=True, fc=GOLD, alpha=0.7, lw=0, zorder=z))
        return
    # rectangles
    poly(corners(p), **fillkw); poly(corners(p), fill=False, **kw)
    hw, hh = p["w"] / 2, p["h"] / 2
    if t == "solar":
        rows = int(p["h"] // 6)
        for k in range(1, rows):
            ln = -hh + k * p["h"] / rows
            seg(p, (-hw + 3, ln), (hw - 3, ln), color=GOLD, lw=0.45, alpha=a * 0.85, zorder=z)
        for k in range(1, max(2, int(p["w"] // 28))):
            le = -hw + k * p["w"] / max(2, int(p["w"] // 28))
            seg(p, (le, -hh), (le, hh), color=BG, lw=1.6, zorder=z + 0.05)
    elif t == "greenhouse":
        for k in range(1, 10):
            ln = -hh + k * p["h"] / 10
            seg(p, (-hw, ln), (hw, ln), color=GOLD, lw=0.4, alpha=a * 0.8, zorder=z)
        seg(p, (0, -hh), (0, hh), color=GOLD, lw=0.6, alpha=a, zorder=z)
    elif t == "quarters":
        poly(corners(p, 9), fill=False, ec=GOLD, lw=lw * 0.6, alpha=a, zorder=z)
        poly(corners(p, 16), fc=BG, ec=GOLD, lw=0.4, alpha=a, zorder=z)
    elif t == "tbm_portal":
        # chevrons de la rampe + disque du tunnelier
        for k in range(4):
            ln = -hh + 6 + k * 5
            seg(p, (-hw + 5, ln), (0, ln + 4), color=HOT, lw=0.7, alpha=a, zorder=z)
            seg(p, (0, ln + 4), (hw - 5, ln), color=HOT, lw=0.7, alpha=a, zorder=z)
        MAP.add_patch(patches.Circle(local(p, 0, hh * 0.45), 5.5, fill=False, ec=HOT, lw=1.3, alpha=a, zorder=z))
        MAP.add_patch(patches.Circle(local(p, 0, hh * 0.45), 1.6, fc=HOT, alpha=a, lw=0, zorder=z))
    elif t in ("refinery", "fuel_farm"):
        nx = 2 if t == "refinery" else 3
        for i in range(nx):
            for j in range(2):
                e2, n2 = local(p, -hw + (i + 0.5) * p["w"] / nx, -hh + (j + 0.5) * p["h"] / 2)
                MAP.add_patch(patches.Circle((e2, n2), min(p["w"] / nx, p["h"] / 2) * 0.36, fill=False, ec=GOLD, lw=0.6, alpha=a, zorder=z))
    elif t in ("robot_depot", "tbm_yard", "recycling", "ice_station", "comms", "battery", "terminal"):
        k = 4
        for i in range(1, k):
            le = -hw + i * p["w"] / k
            seg(p, (le, -hh + 2), (le, hh - 2), color=GOLD, lw=0.35, alpha=a * 0.7, zorder=z)
    elif t == "tbm_arrival":
        for i in range(4):
            for j in range(2):
                c0 = local(p, -hw + 4 + i * (p["w"] - 8) / 4 + (p["w"] - 8) / 8, -hh + 6 + j * (p["h"] - 12) / 2 + (p["h"] - 12) / 4)
                MAP.add_patch(patches.Circle(c0, 4.2, fill=False, ec=HOT, lw=0.9, alpha=a, zorder=z))
                MAP.add_patch(patches.Circle(c0, 1.2, fc=HOT, alpha=a, lw=0, zorder=z))
    elif t == "memorial":
        poly(corners(p), fill=False, ec=GOLD, lw=0.5, ls=(0, (1, 2)), alpha=a, zorder=z)

for p in plan["parcels"]:
    if p["underground"]: draw(p)
for p in plan["parcels"]:
    if not p["underground"]: draw(p)

# mémorial : capsule et vaisseau couché esquissés
m = next(p for p in plan["parcels"] if p["id"] == "M1")
e, n = P(40, -210); MAP.add_patch(patches.Circle((e, n), 5, fill=False, ec=GOLD, lw=0.8, alpha=0.9, zorder=9))
e, n = P(46, -150); MAP.add_patch(patches.Ellipse((e, n), 46, 13, angle=-10, fill=False, ec=GOLD, lw=0.9, alpha=0.9, zorder=9))

# ---------- étiquettes ----------
stroke = [patheffects.withStroke(linewidth=2.4, foreground=BG)]
LABEL_OFF = {"PZ": None, "BK1": (0, -30), "B1": None, "CH1": None, "H1": (0, 0), "AG": None, "PK3": None}
for p in plan["parcels"]:
    if p["id"] in ("PZ",): continue
    e, n = P(p["x"], p["y"]); pal = p["palier"]
    if p["type"] == "tbm_portal":
        ang_c = math.atan2(e - cx, n - cy)
        e2, n2 = e + 30 * math.sin(ang_c), n + 30 * math.cos(ang_c)
        mine = p.get("role") == "joueur"
        MAP.text(e2, n2, p["id"], color=HOT, alpha=1.0 if mine else 0.6, ha="center", va="center",
                 fontproperties=font(F_BOLD if mine else F_LAB, 9 if mine else 7.5), zorder=12, path_effects=stroke)
        if mine:
            MAP.add_patch(patches.Circle((e, n), 26, fill=False, ec=HOT, lw=1.1, alpha=0.9, zorder=11))
            MAP.add_patch(patches.Circle((e, n), 31, fill=False, ec=HOT, lw=0.5, alpha=0.6, ls=(0, (2, 2)), zorder=11))
            MAP.text(e2, n2 + 13, "★ ELIAS", color=HOT, ha="center", va="center", fontsize=6.5, family="DejaVu Sans", zorder=12, path_effects=stroke)
        continue
    off = {"BK1": (0, -31), "BK2": (0, 0), "BK3": (0, 0), "B1": (-14, 0), "CH1": (14, 0), "AG": (0, 0),
           "PK3": (16, -26), "TV": (-4, 20), "CI1": (0, 0), "M1": (0, 34), "IG": (0, 0)}.get(p["id"], (0, 0))
    col = HOT if p["underground"] else GOLD
    size = 7.8 if pal <= 2 else 7
    if p["type"] in ("charge",): size = 6
    MAP.text(e + off[0], n + off[1], p["id"], color=col, alpha=max(0.65, ALPHA[pal]), ha="center", va="center",
             fontproperties=font(F_BOLD if pal == 1 else F_LAB, size), zorder=12, path_effects=stroke)
# noms des tunnels
MAP.text(cx + 248 * math.sin(math.radians(0)), cy + 268 + 12, "G R A N D   R O N D", color=HOT, ha="center", va="center",
         fontproperties=font(F_SEMI, 8.5), zorder=12, path_effects=stroke, rotation=0)
MAP.text(cx, cy - 268 - 12, "G R A N D   R O N D", color=HOT, ha="center", va="center", fontproperties=font(F_SEMI, 8.5), zorder=12, path_effects=stroke)
MAP.text(cx, cy + 61, "PLACE DU HUB", color=GOLD, ha="center", fontproperties=font(F_LAB, 6.5), alpha=0.9, zorder=12, path_effects=stroke)

# flèche du vent sur la carte
wd = math.radians(plan["wind"]["dominant_from_deg"])
for off in (-26, 0, 26):
    sx, sy = -470 + off * math.cos(wd), 230 + off * math.sin(wd)
    MAP.annotate("", xy=(sx + 60 * -math.sin(wd), sy + 60 * -math.cos(wd)), xytext=(sx, sy),
                 arrowprops=dict(arrowstyle="-|>", color=GOLD, alpha=0.55, lw=0.9, mutation_scale=9), zorder=10)
MAP.text(-445, 268, "VENT DOMINANT", color=GOLD, alpha=0.65, ha="center", fontproperties=font(F_LAB, 7), zorder=10)

# ================= COLONNE DE DROITE =================
S = SIDE
S.plot([1.2, 1.2], [3, 222], color=GOLD, lw=1.2, alpha=0.8)
def box(x, y, w, h, lw=0.8, a=0.7):
    S.add_patch(patches.Rectangle((x, y), w, h, fill=False, ec=GOLD, lw=lw, alpha=a))
box(5, 3, 92, 219, 1.2, 0.85); box(6.2, 4.2, 89.6, 216.6, 0.4, 0.5)
# cartouche
S.text(51, 212.5, "GARFIELD", color=HOT, ha="center", va="center", fontproperties=font(F_TITLE, 30))
S.text(51, 203.5, "PLAN DIRECTEUR  AP-1", color=GOLD, ha="center", va="center", fontproperties=font(F_TITLE, 17))
S.text(51, 197.2, "2030 — 2050", color=GOLD, ha="center", va="center", fontproperties=font(F_SEMI, 13))
S.plot([10, 92], [192.8, 192.8], color=GOLD, lw=0.6, alpha=0.7)
S.text(51, 189.2, "Ville martienne de la Garfield · Site AP-1 · Mars", color=GOLD, alpha=0.85, ha="center", fontproperties=font(F_LAB, 9))
S.text(51, 185.0, "Repère du jeu : x = nord, y = est · mètres · centre de l'octogone (-60, 20)", color=GOLD, alpha=0.7, ha="center", fontproperties=font(F_LIGHT, 8))

# légende des parcelles
y0 = 178
S.text(10, y0, "LÉGENDE", color=HOT, fontproperties=font(F_SEMI, 11))
items = [("hub", "Hub · centre de commande (H1)"), ("quarters", "Quartier d'habitation (Q1–Q8)"), ("greenhouse", "Serre (G1–G6)"),
         ("solar", "Champ solaire, rangées (S-…)"), ("battery", "Batteries (B1, B2) · recharge (CH)"), ("drill", "Foreuse à glace (D1–D8)"),
         ("refinery", "Raffinerie · ergols (R, P1)"), ("pad", "Aire d'atterrissage · zone de souffle"), ("tbm", "Case dorée de tunnelier (TB-…), cerclée = Elias"), ("za", "Zone d'arrivée des tunneliers (ZA)"),
         ("under", "Souterrain : bunker, entrepôt, stationnement"), ("reserve", "Réserve d'expansion (RX)")]
for i, (k, label) in enumerate(items):
    yy_ = y0 - 6.2 - i * 4.4; ix = 13
    if k == "hub":
        pts = [(ix + 2.2 * math.cos(math.radians(22.5 + 45 * j)), yy_ + 2.2 * math.sin(math.radians(22.5 + 45 * j))) for j in range(8)]
        S.add_patch(patches.Polygon(pts, fill=False, ec=GOLD, lw=1.2))
    elif k == "pad":
        S.add_patch(patches.Circle((ix, yy_), 2.0, fill=False, ec=GOLD, lw=1.0)); S.add_patch(patches.Circle((ix, yy_), 3.2, fill=False, ec=GOLD, lw=0.5, ls=(0, (2, 2))))
    elif k == "drill":
        S.add_patch(patches.Circle((ix, yy_), 2.0, fill=False, ec=GOLD, lw=1.0)); S.add_patch(patches.Circle((ix, yy_), 0.8, fill=False, ec=GOLD, lw=0.6))
    elif k == "tbm":
        S.add_patch(patches.Rectangle((ix - 2.2, yy_ - 2), 4.4, 4, fill=False, ec=HOT, lw=1.0))
        S.plot([ix - 1.6, ix, ix + 1.6], [yy_ - 1.2, yy_ + 0.2, yy_ - 1.2], color=HOT, lw=0.8)
    elif k == "za":
        S.add_patch(patches.Rectangle((ix - 2.4, yy_ - 1.8), 4.8, 3.6, fill=False, ec=GOLD, lw=1.0))
        for dx in (-1.2, 1.2): S.add_patch(patches.Circle((ix + dx, yy_), 0.8, fill=False, ec=HOT, lw=0.7))
    elif k == "under":
        S.add_patch(patches.Rectangle((ix - 2.4, yy_ - 1.8), 4.8, 3.6, fill=False, ec=HOT, lw=0.9, ls=(0, (3, 2))))
    elif k == "reserve":
        S.add_patch(patches.Rectangle((ix - 2.4, yy_ - 1.8), 4.8, 3.6, fill=False, ec=GOLD, lw=0.8, ls=(0, (1, 2)), hatch="////", alpha=0.6))
    else:
        S.add_patch(patches.Rectangle((ix - 2.4, yy_ - 1.8), 4.8, 3.6, fc=GOLD, alpha=0.15, lw=0))
        S.add_patch(patches.Rectangle((ix - 2.4, yy_ - 1.8), 4.8, 3.6, fill=False, ec=GOLD, lw=1.0))
        if k in ("solar", "greenhouse"):
            for j in (-0.9, 0, 0.9): S.plot([ix - 2.1, ix + 2.1], [yy_ + j, yy_ + j], color=GOLD, lw=0.4)
    S.text(19, yy_, label, color=GOLD, va="center", fontproperties=font(F_LAB, 8.6))

# légende des lignes
y1 = y0 - 6.2 - len(items) * 4.4 - 2
S.text(10, y1, "RÉSEAUX", color=HOT, fontproperties=font(F_SEMI, 11))
lines = [("road", "Avenue, boulevard, route industrielle"), ("robot", "Voie des robots"),
         ("tunnel_ring", "Grand Rond (anneau des 8 tunneliers)"), ("tunnel_spoke", "Rayons et anneaux suivants"),
         ("tunnel_branch", "Tunnels secondaires (port, visiteurs)"), ("convoy", "Convoi des tunneliers (Elias)"), ("convoy_other", "Convois hors champ (autres astronautes)"), ("aqueduct", "Aqueduc : eau et glace"), ("pipe", "Conduite d'ergols")]
for i, (k, label) in enumerate(lines):
    yy_ = y1 - 5.5 - i * 4.0; xs = [9.5, 16.5]
    if k == "road":
        S.plot(xs, [yy_] * 2, color=GOLD, lw=4.5, alpha=0.8, solid_capstyle="butt"); S.plot(xs, [yy_] * 2, color=BG, lw=3, solid_capstyle="butt")
    else:
        st = LS[k]
        if k == "tunnel_ring": S.plot(xs, [yy_] * 2, color=HOT, lw=7, alpha=0.12)
        if st.get("halo"): S.plot(xs, [yy_] * 2, color=HOT, lw=6, alpha=0.18)
        S.plot(xs, [yy_] * 2, color=st.get("color", GOLD), lw=1.9 * st["lw_k"], ls=st["ls"])
    S.text(19, yy_, label, color=GOLD, va="center", fontproperties=font(F_LAB, 8.6))

# paliers
y2 = y1 - 5.5 - len(lines) * 4.0 - 2
S.text(10, y2, "PALIERS", color=HOT, fontproperties=font(F_SEMI, 11))
pal_txt = {1: "Palier 1 · 2030–2033 · mission 1 — le jeu", 2: "Palier 2 · 2033–2035 · mission 2 (sur demande)",
           3: "Palier 3 · 2035–2041 · vision", 4: "Palier 4 · 2041–2050 · vision, ville complète"}
for i, k in enumerate((1, 2, 3, 4)):
    yy_ = y2 - 5.5 - i * 4.0
    S.add_patch(patches.Rectangle((10.6, yy_ - 1.7), 5, 3.4, fc=GOLD, alpha=FILL[k] + 0.04, lw=0))
    S.add_patch(patches.Rectangle((10.6, yy_ - 1.7), 5, 3.4, fill=False, ec=GOLD, lw=LW[k] * 0.8, alpha=ALPHA[k]))
    S.text(19, yy_, pal_txt[k], color=GOLD, alpha=max(0.7, ALPHA[k]), va="center", fontproperties=font(F_BOLD if k == 1 else F_LAB, 8.6))

# rose des vents
y3 = y2 - 5.5 - 4 * 4.0 - 12
rx, ry, rr = 27, y3, 8.0
for rad, a in ((rr, 0.7), (rr * 0.72, 0.4), (rr * 0.42, 0.3)):
    S.add_patch(patches.Circle((rx, ry), rad, fill=False, ec=GOLD, lw=0.6, alpha=a))
for k in range(16):
    q = math.radians(22.5 * k); l1 = rr * (1.0 if k % 4 == 0 else (0.82 if k % 2 == 0 else 0.68))
    S.plot([rx, rx + l1 * math.sin(q)], [ry, ry + l1 * math.cos(q)], color=GOLD, lw=0.9 if k % 4 == 0 else 0.4, alpha=0.8)
S.add_patch(patches.Polygon([(rx, ry + rr * 1.15), (rx - 1.4, ry), (rx + 1.4, ry)], fc=HOT, ec=HOT, lw=0.5))
S.add_patch(patches.Polygon([(rx, ry - rr), (rx - 1.4, ry), (rx + 1.4, ry)], fill=False, ec=GOLD, lw=0.6))
for lab, q in (("N", 0), ("E", 90), ("S", 180), ("O", 270)):
    S.text(rx + (rr + 3.2) * math.sin(math.radians(q)), ry + (rr + 3.2) * math.cos(math.radians(q)), lab, color=HOT if lab == "N" else GOLD,
           ha="center", va="center", fontproperties=font(F_BOLD, 10))
q = math.radians(plan["wind"]["dominant_from_deg"])
S.annotate("", xy=(rx + 2.5 * math.sin(q), ry + 2.5 * math.cos(q)), xytext=(rx + rr * 1.05 * math.sin(q), ry + rr * 1.05 * math.cos(q)),
           arrowprops=dict(arrowstyle="-|>", color=HOT, lw=1.3, mutation_scale=10))
S.text(50, y3 + 7, "Vent dominant : ouest-nord-ouest", color=GOLD, va="center", fontproperties=font(F_LAB, 8.6))
S.text(50, y3 + 2.5, "Tempêtes de poussière : du sud", color=GOLD, alpha=0.8, va="center", fontproperties=font(F_LAB, 8.6))
S.text(50, y3 - 2, "Soleil au sud (hémisphère nord)", color=GOLD, alpha=0.8, va="center", fontproperties=font(F_LAB, 8.6))

# échelle (en unités de la carte : convertit mètres -> unités de la colonne)
y4 = y3 - 13
px_per_m_map = (H_IN * DPI) / (2 * EXT)                       # pixels par mètre sur la carte
side_units_per_px = 100 / ((1 - H_IN / W_IN) * W_IN * DPI)
u = px_per_m_map * side_units_per_px                           # unités de colonne par mètre
x0 = 50
for i in range(4):
    S.add_patch(patches.Rectangle((x0 + i * 50 * u, y4), 50 * u, 1.3, fc=GOLD if i % 2 == 0 else BG, ec=GOLD, lw=0.6))
for i, v in enumerate((0, 50, 100, 150, 200)):
    S.text(x0 + v * u, y4 + 2.6, str(v), color=GOLD, ha="center", fontproperties=font(F_LAB, 7.5))
S.text(x0 + 200 * u + 1.2, y4 + 0.6, "m", color=GOLD, va="center", fontproperties=font(F_LAB, 8))

# pied de cartouche
box(9, 6.5, 84, 13, 0.6, 0.6)
S.plot([51, 51], [6.5, 19.5], color=GOLD, lw=0.5, alpha=0.6)
S.text(11, 15.8, "PROPHETIE PRODUCTION", color=GOLD, fontproperties=font(F_SEMI, 9))
S.text(11, 11.6, "Mars LFG · plan source partagé", color=GOLD, alpha=0.8, fontproperties=font(F_LAB, 8))
S.text(53, 15.8, "RÉV. A — À VALIDER", color=HOT, fontproperties=font(F_SEMI, 9))
S.text(53, 11.6, f"{len(plan['parcels'])} parcelles · {len(plan['links'])} liens", color=GOLD, alpha=0.8, fontproperties=font(F_LAB, 8))
S.text(11, 8.0, "Source : Site.json (cityPlan)", color=GOLD, alpha=0.6, fontproperties=font(F_LIGHT, 7.5))
S.text(53, 8.0, "Feuille 1 / 1", color=GOLD, alpha=0.6, fontproperties=font(F_LIGHT, 7.5))

fig.savefig(OUT, dpi=DPI, facecolor=BG)
print("écrit", OUT)
