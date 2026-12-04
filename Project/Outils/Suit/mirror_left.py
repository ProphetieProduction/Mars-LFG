# Elias's step to the left: the template's own left sidestep reads as a step backwards. The right one reads well,
# so the left becomes its mirror image, made here frame by frame. Run with the editor closed:
#   UnrealEditor-Cmd.exe <Project>\MegaJam2026.uproject -run=pythonscript -script=<Project>\Outils\Suit\mirror_left.py
# The mirror: left and right bones swap, and each bone's turn away from its rest pose is reflected across the body's
# middle plane (x = 0 in the suit's mesh space, where the toes point along +y). Working from the turn away from rest
# keeps it right whatever way the suit's bones are oriented (Tripo's bones carry the mannequin's names, not its axes).
# Bone lengths are the suit's own: only the root and the pelvis take mirrored positions.
import unreal

DEST = "/Game/Characters/Suit/Anims"
PAIRS = {"MF_Unarmed_Walk_Right_Suit": "Walk_Left_Mirrored_Suit", "MF_Unarmed_Jog_Right_Suit": "Jog_Left_Mirrored_Suit"}
LEFT_SAMPLES = {300.0: "Walk_Left_Mirrored_Suit", 600.0: "Jog_Left_Mirrored_Suit"}  # speed -> anim, at direction -90
BLEND_SPACE = DEST + "/BS_Idle_Walk_Run_Suit"
MOVED = ("root", "pelvis")

eal = unreal.EditorAssetLibrary
APE = unreal.AnimPoseExtensions
WORLD = unreal.AnimPoseSpaces.WORLD
LOCAL = unreal.AnimPoseSpaces.LOCAL


def log(msg):
    unreal.log_warning("[MJ mirror] " + msg)


def q(t):
    r = t.rotation
    return (r.x, r.y, r.z, r.w)


def mul(a, b):  # Hamilton product, as FQuat: a * b applies b first
    ax, ay, az, aw = a
    bx, by, bz, bw = b
    return (aw * bx + ax * bw + ay * bz - az * by,
            aw * by - ax * bz + ay * bw + az * bx,
            aw * bz + ax * by - ay * bx + az * bw,
            aw * bw - ax * bx - ay * by - az * bz)


def conj(a):
    return (-a[0], -a[1], -a[2], a[3])


def mirror_q(a):  # a rotation seen in the mirror x -> -x
    return (a[0], -a[1], -a[2], a[3])


def rotate(qa, v):  # qa applied to vector v
    x, y, z, _ = mul(mul(qa, (v[0], v[1], v[2], 0.0)), conj(qa))
    return (x, y, z)


def other(bone):
    s = str(bone)
    if s.endswith("_l"):
        return s[:-2] + "_r"
    if s.endswith("_r"):
        return s[:-2] + "_l"
    return s


def mirror(src_name, dst_name):
    src = unreal.load_asset(DEST + "/" + src_name)
    path = DEST + "/" + dst_name
    if eal.does_asset_exist(path):
        eal.delete_asset(path)
    dst = eal.duplicate_asset(DEST + "/" + src_name, path)
    skeleton = src.get_editor_property("skeleton")
    ref = APE.get_reference_pose(skeleton)
    bones = [str(b) for b in APE.get_bone_names(ref)]
    ref_cs = {b: APE.get_ref_bone_pose(ref, b, WORLD) for b in bones}
    ref_local = {b: APE.get_ref_bone_pose(ref, b, LOCAL) for b in bones}
    # Parents, found from the rest pose: the bone whose rest transform, carried by this bone's local one, lands on it.
    parent = {}
    for b in bones:
        best, err = None, 1e9
        want = ref_cs[b].translation
        for p in bones:
            if p == b:
                continue
            got = unreal.MathLibrary.compose_transforms(ref_local[b], ref_cs[p]).translation
            e = (got - want).length()
            if e < err:
                best, err = p, e
        parent[b] = best if err < 0.01 else None
    roots = [b for b in bones if parent[b] is None]
    log("%s: %d bones, roots %s, thigh_l x %.1f thigh_r x %.1f" % (src_name, len(bones), roots, ref_cs.get("thigh_l").translation.x, ref_cs.get("thigh_r").translation.x))

    frames = unreal.AnimationLibrary.get_num_keys(src) if hasattr(unreal.AnimationLibrary, "get_num_keys") else unreal.AnimationLibrary.get_num_frames(src) + 1
    options = unreal.AnimPoseEvaluationOptions()
    keys = {b: ([], [], []) for b in bones}
    for f in range(frames):
        pose = APE.get_anim_pose_at_frame(src, f, options)
        cs = {b: APE.get_bone_pose(pose, b, WORLD) for b in bones}
        local = {b: APE.get_bone_pose(pose, b, LOCAL) for b in bones}
        new_rot, new_pos = {}, {}
        for b in bones:
            o = other(b) if other(b) in cs else b
            delta = mul(q(cs[o]), conj(q(ref_cs[o])))        # how far the other side turned from its rest
            new_rot[b] = mul(mirror_q(delta), q(ref_cs[b]))  # the same turn, in the mirror, on this side
            t = cs[o].translation
            new_pos[b] = (-t.x, t.y, t.z)
        for b in bones:
            p = parent[b]
            rot = new_rot[b] if p is None else mul(conj(new_rot[p]), new_rot[b])
            if p is None:
                pos = new_pos[b]
            elif b in MOVED:
                d = (new_pos[b][0] - new_pos[p][0], new_pos[b][1] - new_pos[p][1], new_pos[b][2] - new_pos[p][2])
                pos = rotate(conj(new_rot[p]), d)
            else:
                t = local[b].translation
                pos = (t.x, t.y, t.z)
            k = keys[b]
            k[0].append(unreal.Vector(*pos))
            k[1].append(unreal.Quat(*rot))
            k[2].append(local[b].scale3d)
    ctrl = dst.get_editor_property("controller")
    ctrl.open_bracket(unreal.Text("Mirror " + src_name), False)
    for b in bones:
        ctrl.set_bone_track_keys(b, keys[b][0], keys[b][1], keys[b][2], False)
    ctrl.close_bracket(False)
    eal.save_asset(path)
    log("%s -> %s, %d keys" % (src_name, dst_name, frames))
    return unreal.load_asset(path)


made = {dst: mirror(src, dst) for src, dst in PAIRS.items()}

bs = unreal.load_asset(BLEND_SPACE)
samples = list(bs.get_editor_property("sample_data"))
for s in samples:
    v = s.get_editor_property("sample_value")
    if abs(v.x + 90.0) < 1.0 and v.y in LEFT_SAMPLES:
        s.set_editor_property("animation", made[LEFT_SAMPLES[v.y]])
        log("sample (%.0f, %.0f) -> %s" % (v.x, v.y, LEFT_SAMPLES[v.y]))
bs.set_editor_property("sample_data", samples)
eal.save_asset(BLEND_SPACE)
