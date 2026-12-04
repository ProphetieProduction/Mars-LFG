"""Brief 3.3, section 42: the tier-1 city in place ("avancer la ville"), written into Content/Data/Site.json.

    uv run --no-project python Project/Outils/City/place_city.py

- Every tier-1 parcel with 'things' and a 'target' moves to its target: its things move with it as one rigid group
  (offsets from the parcel centre turned by the change of yaw), then the parcel's x/y/yaw become the target.
  Robots and cameras standing in such a parcel move with it.
- The depot charger CH2 receives the field charger and its two panels (a real asset, moved from the old refinery yard).
- A tier-1 parcel without an asset receives stand-ins made of the old models, at the parcel's scale, never a grey box:
  ids 'City_<parcel>_<n>', marked "standIn": true. The plaza PZ stays open ground (its pad is flattened by the terrain).
- The habitable cabin (section 35) is placed near the capsule (the plan has no parcel for it).
- drillHeadZ = 6.0 (concept 3 drill).
Idempotent: a parcel already at its target does not move again; stand-ins are rebuilt each run.
Tiers 2-4 are not touched (gold blueprints only).
"""
import json, math, os

HERE = os.path.dirname(os.path.abspath(__file__))
SITE = os.path.normpath(os.path.join(HERE, "..", "..", "Content", "Data", "Site.json"))


def turn(dx, dy, deg):
    """Turns an offset (dx north, dy east) by deg degrees, clockwise seen from above (north towards east)."""
    a = math.radians(deg)
    return dx * math.cos(a) - dy * math.sin(a), dx * math.sin(a) + dy * math.cos(a)


def r1(v):
    return round(v, 1)


def write(site):
    """Writes Site.json back in its hand-made layout (one object a line, groups kept): only the lines of what
    changed are replaced; new things go in one block before the hub kits (PortableA)."""
    lines = open(SITE, encoding="utf-8").read().split("\n")
    things = {t["id"]: t for t in site["things"]}
    parcels = {p["id"]: p for p in site["cityPlan"]["parcels"]}
    out, seen, robot = [], set(), 0

    def thing_line(t, indent, comma):
        return indent + "{ " + json.dumps(t, ensure_ascii=False)[1:-1] + " }" + comma

    section = None
    for line in lines:
        s = line.strip()
        if s.startswith('"things"'):
            section = "things"
        elif s.startswith('"robots"'):
            section = "robots"
        elif s.startswith('"parcels"'):
            section = "parcels"
        elif s.startswith('"lines"') or s.startswith('"player"'):
            section = None
        indent = line[:len(line) - len(line.lstrip())]
        comma = "," if s.endswith(",") else ""
        if s.startswith('"drillHeadZ"'):
            out.append(indent + '"drillHeadZ": %s,' % site["drillHeadZ"])
            continue
        for cam in ("menuCamera", "cineCamera"):
            if s.startswith('"%s"' % cam):
                line = indent + '"%s": { %s },' % (cam, json.dumps(site[cam])[1:-1])
        if section in ("things", "parcels") and s.startswith("{") and '"id"' in s:
            obj = json.loads(s.rstrip(","))
            if section == "things":
                if obj["id"] == "PortableA":
                    new = [t for t in site["things"] if t["id"] not in seen and t["id"] not in ("PortableA", "PortableB")
                           and not any(('"id": "%s"' % t["id"]) in l for l in lines)]
                    for t in new:
                        out.append(thing_line(t, indent, ","))
                    if new:
                        out.append("")
                if obj["id"] not in things:
                    continue            # removed (an old stand-in)
                seen.add(obj["id"])
                if things[obj["id"]] != obj:
                    line = thing_line(things[obj["id"]], indent, comma)
            elif parcels[obj["id"]] != obj:
                line = indent + json.dumps(parcels[obj["id"]]) + comma
        elif section == "robots" and s.startswith("{"):
            if json.loads(s.rstrip(",")) != site["robots"][robot]:
                    line = indent + "{ " + json.dumps(site["robots"][robot])[1:-1] + " }" + comma
            robot += 1
        out.append(line)
    open(SITE, "w", encoding="utf-8", newline="\n").write("\n".join(out))
    json.load(open(SITE, encoding="utf-8"))      # still valid JSON


def main():
    site = json.load(open(SITE, encoding="utf-8"))
    things = {t["id"]: t for t in site["things"]}
    plan = site["cityPlan"]
    parcels = {p["id"]: p for p in plan["parcels"]}
    moved = []

    def move_point(p, x, y, dyaw):
        dx, dy = turn(x - p["x"], y - p["y"], dyaw)
        return p["target"]["x"] + dx, p["target"]["y"] + dy

    movers = [p for p in plan["parcels"] if p.get("tier") == 1 and p.get("things") and p.get("target")
              and not (abs(p["x"] - p["target"]["x"]) < 0.01 and abs(p["y"] - p["target"]["y"]) < 0.01
                       and abs((p["yaw"] - p["target"]["yaw"]) % 360) < 0.01)]

    def owner(x, y):
        """The moving parcel a free point (robot, camera target, loose kit) belongs to: the nearest one whose footprint
        (half its diagonal plus 10 m) holds it, from the positions before anything moves. None if none."""
        best, bd = None, 1e9
        for p in movers:
            d = math.hypot(x - p["x"], y - p["y"])
            if d < math.hypot(p["w"], p["h"]) / 2 + 10 and d < bd:
                best, bd = p, d
        return best

    follow = []
    for rb in site["robots"]:
        follow.append((rb, "robot", owner(rb["x"], rb["y"])))
    for cam in (site["cineCamera"], site["menuCamera"]):
        follow.append((cam, "camera", owner(cam["tx"], cam["ty"])))
    for t in site["things"]:
        if t["id"].startswith("Kit_") and "parent" not in t and "x" in t:
            follow.append((t, "kit", owner(t["x"], t["y"])))
    for obj, kind, p in follow:
        if p is None:
            continue
        dyaw = p["target"]["yaw"] - p["yaw"]
        if kind == "camera":
            obj["x"], obj["y"] = (r1(v) for v in move_point(p, obj["x"], obj["y"], dyaw))
            obj["tx"], obj["ty"] = (r1(v) for v in move_point(p, obj["tx"], obj["ty"], dyaw))
        else:
            obj["x"], obj["y"] = (r1(v) for v in move_point(p, obj["x"], obj["y"], dyaw))
            obj["yaw"] = r1((obj.get("yaw", 0) + dyaw) % 360)

    for p in movers:
        tg = p["target"]
        dyaw = tg["yaw"] - p["yaw"]
        for tid in p["things"]:
            t = things[tid]
            t["x"], t["y"] = (r1(v) for v in move_point(p, t["x"], t["y"], dyaw))
            t["yaw"] = r1((t.get("yaw", 0) + dyaw + 180) % 360 - 180)
        moved.append("%s -> (%g, %g) yaw %g: %s" % (p["id"], tg["x"], tg["y"], tg["yaw"], ", ".join(p["things"])))
        p["x"], p["y"], p["yaw"] = tg["x"], tg["y"], tg["yaw"]

    # CH2, the depot charger: the field charger and its two panels, as one group (charger at the parcel centre).
    ch2 = parcels["CH2"]
    fc = things["FieldCharger"]
    if not ch2.get("things"):
        ox, oy = fc["x"], fc["y"]
        for tid in ("FieldCharger", "FieldPanelA", "FieldPanelB"):
            t = things[tid]
            dx, dy = turn(t["x"] - ox, t["y"] - oy, ch2["yaw"])
            t["x"], t["y"] = r1(ch2["x"] + dx), r1(ch2["y"] + dy)
        ch2["things"] = ["FieldCharger", "FieldPanelA", "FieldPanelB"]
        for rb in site["robots"]:
            if math.hypot(rb["x"] - ox, rb["y"] - oy) < 40:
                rb["x"], rb["y"] = r1(ch2["x"] + rb["x"] - ox), r1(ch2["y"] + rb["y"] - oy)
        moved.append("CH2 -> (%g, %g): FieldCharger, FieldPanelA, FieldPanelB" % (ch2["x"], ch2["y"]))

    # Stand-ins (old models) for the tier-1 parcels that have no asset.
    site["things"] = [t for t in site["things"] if not t["id"].startswith("City_")]
    stand = []

    def add(parcel, mesh, lx, ly, yaw=0.0, scale=1.0):
        p = parcels[parcel]
        dx, dy = turn(lx, ly, p["yaw"])
        n = sum(1 for s in stand if s["id"].startswith("City_%s_" % parcel)) + 1
        t = {"id": "City_%s_%d" % (parcel, n), "mesh": mesh, "x": r1(p["x"] + dx), "y": r1(p["y"] + dy),
             "yaw": r1((p["yaw"] + yaw + 180) % 360 - 180), "standIn": True}
        if scale != 1.0:
            t["scale"] = scale
        stand.append(t)

    # B1, battery bank 14 x 26 m: two rows of six big cells (the power cell, x4: 2.3 x 1.2 x 1.4 m each).
    for col in (-3.0, 3.0):
        for row in range(6):
            add("B1", "SM_PowerCell", -10.0 + row * 4.0, col, 90, 4.0)
    # DR, robot depot 50 x 40 m: the workshop crates and a pile of parts, a parked charge post.
    add("DR", "SM_TunnelCrates", -6.0, -8.0, 0, 1.3)
    add("DR", "SM_HubPile", 10.0, 10.0, 15, 1.0)
    add("DR", "SM_ChargeStation", 12.0, -14.0, 90, 0.8)
    # The 8 tunnel portals, 30 x 30 m: a ramp into the ground, facing out of the city (the parcel's yaw).
    for pid in ("TB-NNO", "TB-NNE", "TB-ENE", "TB-ESE", "TB-SSE", "TB-SSO", "TB-OSO", "TB-ONO"):
        add(pid, "SM_DebrisRamp", 0.0, 0.0, 0, 2.6)
    for s in stand:
        site["things"].append(s)
        pid = s["id"].split("_")[1]
        parcels[pid].setdefault("things", [])
        if s["id"] not in parcels[pid]["things"]:
            parcels[pid]["things"].append(s["id"])
    for pid in ("B1", "DR") + tuple(k for k in parcels if k.startswith("TB-")):
        parcels[pid]["things"] = [i for i in parcels[pid]["things"] if i.startswith("City_") and any(s["id"] == i for s in stand)]
        parcels[pid]["standIn"] = True

    # The habitable cabin (section 35), abandoned near the capsule, door towards it. Parts are modelled in the
    # cabin's own frame, so they all sit at its origin.
    site["things"] = [t for t in site["things"] if not t["id"].startswith("Cabin")
                      or t["id"] in ("CabinLife", "CabinPanel", "CabinCharger")]
    cap = things["Capsule"]
    cx, cy = cap["x"] - 14.0, cap["y"] + 16.0
    yaw = r1(math.degrees(math.atan2(cap["y"] - cy, cap["x"] - cx)))
    site["things"].append({"id": "Cabin", "mesh": "SM_Cabin_Body", "x": cx, "y": cy, "yaw": yaw,
                           "label": "Abandoned cabin"})
    for part in ("Liner", "Glass", "Door", "Bunk", "Chair"):
        site["things"].append({"id": "Cabin" + part, "mesh": "SM_Cabin_" + part, "parent": "Cabin",
                               "lx": 0, "ly": 0, "lz": 0})

    site["drillHeadZ"] = 6.0
    write(site)
    for m in moved:
        print("moved", m)
    print("stand-ins:", len(stand), " cabin at (%.0f, %.0f) yaw %.0f" % (cx, cy, yaw))


if __name__ == "__main__":
    main()
