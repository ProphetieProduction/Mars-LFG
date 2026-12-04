"""Reads the master city plan from Site.json (key cityPlan), the single source of the gold city.
load(layout="now")    : places that already exist stand where their Site.json things are (what the M map draws).
load(layout="target") : every parcel at its master-plan spot (the 2050 drawing, blueprint_plan.png).
Returns the plan in the drawing tools' shape: parcels with palier/rotation, links, paliers."""
import json, os

HERE = os.path.dirname(os.path.abspath(__file__))
SITE = os.path.normpath(os.path.join(HERE, "..", "..", "Content", "Data", "Site.json"))


def load(site_path=None, layout="now"):
    site = json.load(open(site_path or SITE, encoding="utf-8"))
    cp = site["cityPlan"]
    fr = cp["frame"]
    plan = {
        "frame": {"units": fr["units"], "site_radius": fr["siteRadius"], "mountains_from": fr["mountainsFrom"], "terrain_half": fr["terrainHalf"]},
        "center": cp["center"],
        "octagon": {"radius": cp["octagon"]["radius"], "apothem": cp["octagon"]["apothem"], "first_corner_deg": cp["octagon"]["firstCornerDeg"]},
        "player_tbm": cp["playerTunnelPortals"],
        "wind": {"dominant_from_deg": cp["wind"]["dominantFromDeg"], "storms_from_deg": cp["wind"]["stormsFromDeg"]},
        "safety": {"pad_exclusion_m": cp["safety"]["padExclusionM"], "fuel_to_housing_min_m": cp["safety"]["fuelToHousingMinM"]},
        "paliers": cp["tiers"], "phases": cp["phases"], "parcels": [], "links": [], "version": cp["version"],
    }
    for q in cp["parcels"]:
        p = dict(q)
        if layout == "target" and "target" in q:
            p["x"], p["y"], p["yaw"] = q["target"]["x"], q["target"]["y"], q["target"]["yaw"]
        p["palier"] = q["tier"]; p["rotation"] = p["yaw"]
        if "things" in q: p["asset_existant"] = ", ".join(q["things"])
        if q.get("offMap"): p["hors_champ"] = True
        if "role" in q: p["role"] = {"player": "joueur", "other_astronaut": "autre_astronaute"}[q["role"]]
        plan["parcels"].append(p)
    for l in cp["lines"]:
        k = dict(l); k["palier"] = l["tier"]
        plan["links"].append(k)
    return plan
