"""Vérifie le plan de ville (Site.json, clé cityPlan) : chevauchements, sortie du site, distances de sécurité.
Usage : python check_plan.py [Site.json]
Le plan cible (disposition « target ») doit passer : 0 problème bloquant.
La disposition actuelle (lieux déjà dans le jeu, à leur place de Site.json) est seulement signalée : elle attend « avancer la ville »."""
import math, itertools, sys
import cityplan
SITE = sys.argv[1] if len(sys.argv) > 1 else None
def corners(p):
    hw, hh = p["w"] / 2, p["h"] / 2
    if p["shape"] in ("circle", "octagon", "pad"):
        r = max(hw, hh); n = 16
        return [(p["x"] + r * math.cos(2 * math.pi * k / n), p["y"] + r * math.sin(2 * math.pi * k / n)) for k in range(n)]
    a = math.radians(p["rotation"]); out = []
    for ly, lx in ((-hw, -hh), (hw, -hh), (hw, hh), (-hw, hh)):   # ly = est local, lx = nord local
        out.append((p["x"] + lx * math.cos(a) - ly * math.sin(a), p["y"] + lx * math.sin(a) + ly * math.cos(a)))
    return out
def sat(A, B):
    for poly in (A, B):
        for i in range(len(poly)):
            x1, y1 = poly[i]; x2, y2 = poly[(i + 1) % len(poly)]
            nx, ny = y2 - y1, x1 - x2
            pa = [nx * x + ny * y for x, y in A]; pb = [nx * x + ny * y for x, y in B]
            if max(pa) < min(pb) or max(pb) < min(pa): return False
    return True
def check(plan):
    P = plan["parcels"]; skip = {"PZ"}; bad = 0
    for p in P:
        r = max(math.hypot(x, y) for x, y in corners(p))
        if r > plan["frame"]["site_radius"]: print("HORS SITE", p["id"], round(r)); bad += 1
    for a, b in itertools.combinations(P, 2):
        if a["id"] in skip or b["id"] in skip or a["underground"] != b["underground"]: continue
        if sat(corners(a), corners(b)): print("CHEVAUCHE", a["id"], b["id"]); bad += 1
    pads = [p for p in P if p["type"] == "pad"]
    housing = [p for p in P if p["type"] in ("quarters", "civic", "hub", "greenhouse")]
    for pad in pads:
        for h in housing:
            d = math.hypot(pad["x"] - h["x"], pad["y"] - h["y"])
            if d < 150: print("PAD PROCHE", pad["id"], h["id"], round(d))
    for f in [p for p in P if p["type"] in ("fuel_farm", "refinery", "reactor")]:
        for h in housing:
            d = math.hypot(f["x"] - h["x"], f["y"] - h["y"])
            if d < plan["safety"]["fuel_to_housing_min_m"]: print("CARBURANT PROCHE", f["id"], h["id"], round(d))
    return bad

bad = check(cityplan.load(SITE, "target"))
print("plan cible : problèmes bloquants :", bad)
print("--- disposition actuelle (lieux du jeu à leur place de Site.json), pour information :")
check(cityplan.load(SITE, "now"))
sys.exit(1 if bad else 0)
