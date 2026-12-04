# Pass 3.35 sounds (P5): imports the fal WAVs of Docs/Art/Import/3.35/sons-3.35/ over the cue of the same name.
# The previous asset of each cue is first duplicated to A_<Cue>_synth (kept, nothing is deleted); then the new WAV is
# imported over A_<Cue> (same package, so every reference in the game follows). Loops are re-flagged from the README.
# Run in the open editor: import sys; sys.path.insert(0, "<Project>/Outils/Audio"); import import_fal_335; import_fal_335.run()
import os
import re
import unreal

PROJECT = unreal.Paths.convert_relative_path_to_full(unreal.Paths.project_dir())
SRC = os.path.normpath(os.path.join(PROJECT, "..", "Docs", "Art", "Import", "3.35", "sons-3.35"))
DEST = "/Game/Audio"
eal = unreal.EditorAssetLibrary
tools = unreal.AssetToolsHelpers.get_asset_tools()


def loops():
    out = set()
    for line in open(os.path.join(SRC, "README.md"), encoding="utf-8"):
        m = re.match(r"\| `[a-z]+/(A_\w+)_fal\.wav` .*\| (oui|non) \|", line)
        if m and m.group(2) == "oui":
            out.add(m.group(1))
    return out


def run(only=None):
    looping = loops()
    done = []
    for sub in sorted(os.listdir(SRC)):
        d = os.path.join(SRC, sub)
        if not os.path.isdir(d):
            continue
        for fn in sorted(os.listdir(d)):
            if not fn.endswith("_fal.wav"):
                continue
            cue = fn[:-8]
            if only and cue not in only:
                continue
            target = DEST + "/" + cue
            if eal.does_asset_exist(target):
                keep = DEST + "/" + cue + "_synth"
                if not eal.does_asset_exist(keep):
                    eal.duplicate_asset(target, keep)
                    eal.save_asset(keep)
            t = unreal.AssetImportTask()
            t.filename = os.path.join(d, fn)
            t.destination_path = DEST
            t.destination_name = cue
            t.automated = True
            t.replace_existing = True
            t.replace_existing_settings = False
            t.save = False
            tools.import_asset_tasks([t])
            w = unreal.load_asset(target)
            w.set_editor_property("looping", cue in looping)
            eal.save_asset(target)
            done.append(cue)
    unreal.log("[MJ 3.35 sounds] imported %d" % len(done))
    return done
