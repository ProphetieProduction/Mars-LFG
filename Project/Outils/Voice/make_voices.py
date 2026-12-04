"""Mars LFG - spoken lines, made once, outside the game (Docs/BANDE-SON.md, section 8).

Each character has one fixed voice in Project/Content/Data/Voices.json. This tool finds every line
(Radio.json exchanges, their no-reply lines, and the extra lines of Voices.json), reads its text in
Lang/<lang>.json, and makes a WAV for it with that character's voice. It remembers what it made
(Catalogue_GameJam/Voice/manifest.json): a line is made again only if its text or its character's
voice settings changed. The game plays A_Voice_<lang>_<key> when it exists, the text alone otherwise.

Run (from the repo root):
    uv run --with numpy --with scipy Project/Outils/Voice/make_voices.py --list            # what would be made, and the cost
    uv run --with numpy --with scipy Project/Outils/Voice/make_voices.py --only dlg.welcome  # make the lines whose key contains this
    uv run --with numpy --with scipy Project/Outils/Voice/make_voices.py                    # make everything new or changed
Options: --lang en (default), --budget 2.0 (dollars, refuses to go above), --force (make again even if unchanged).
Then import the new WAVs (OUTILS.md, "Import models and sounds", with MJ_ONLY set to the printed cues).

The key of the voice generator is read from the FAL_KEY user variable. It is never printed or written.
"""
import hashlib
import json
import os
import subprocess
import sys
import tempfile
import urllib.request

import numpy as np
from scipy import signal
from scipy.io import wavfile

ROOT = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", ".."))
DATA = os.path.join(ROOT, "Project", "Content", "Data")
OUT = os.path.join(ROOT, "Catalogue_GameJam", "Audio")
MANIFEST = os.path.join(ROOT, "Catalogue_GameJam", "Voice", "manifest.json")
FFMPEG = r"C:\Program Files\Reallusion\iClone 8\Bin64\ffmpeg.exe"
PRICE_PER_1000 = 0.10  # dollars per 1000 characters (the generator's page, 13 Nov 2026)
SR = 44100


def load(path):
    with open(path, encoding="utf-8-sig") as f:
        return json.load(f)


def fal_key():
    key = os.environ.get("FAL_KEY")
    if not key and sys.platform == "win32":
        import winreg
        with winreg.OpenKey(winreg.HKEY_CURRENT_USER, "Environment") as k:
            key = winreg.QueryValueEx(k, "FAL_KEY")[0]
    if not key:
        sys.exit("FAL_KEY is not set (user environment variable).")
    return key


# The sex of each preset voice of the generator (ElevenLabs names). A character's "sex" in Voices.json must match its voice.
VOICE_SEX = {
    "Matilda": "female", "Jessica": "female", "Sarah": "female", "Rachel": "female", "Aria": "female", "Laura": "female",
    "Charlotte": "female", "Alice": "female", "Lily": "female", "Domi": "female", "Bella": "female", "Elli": "female",
    "Chris": "male", "Eric": "male", "Daniel": "male", "Roger": "male", "Charlie": "male", "George": "male", "Callum": "male",
    "Liam": "male", "Will": "male", "Bill": "male", "Brian": "male", "Adam": "male", "Antoni": "male", "Josh": "male",
    "Arnold": "male", "Sam": "male", "Clyde": "male", "Dave": "male", "Fin": "male",
}


def check_cast(voices):
    """Brief 3.35, P1.13: each character has a sex, and its voice must be of that sex. Stops the run on any mismatch."""
    bad = []
    for who, cast in voices["cast"].items():
        sex = cast.get("sex")
        voice = cast.get("voice")
        if sex not in ("male", "female"):
            bad.append("%s: 'sex' must be male or female (it is %r)" % (who, sex))
        elif voice not in VOICE_SEX:
            bad.append("%s: voice %r is not in VOICE_SEX; add it with its sex before using it" % (who, voice))
        elif VOICE_SEX[voice] != sex:
            bad.append("%s is %s but the voice %s is %s" % (who, sex, voice, VOICE_SEX[voice]))
    if bad:
        sys.exit("Voices.json refused:\n  " + "\n  ".join(bad))
    print("cast checked: " + ", ".join("%s %s (%s)" % (w, c["voice"], c["sex"]) for w, c in voices["cast"].items()))


def cue_for(lang, key):
    return "A_Voice_%s_%s" % (lang, key.replace(".", "_"))


def all_lines(voices, texts=None):
    """(who, key) for every line that can be spoken whole (no {0} values filled in at run time), with each line's
    versions for a mode (<key>.exploration, .survival, .extreme; brief 3.2, 24g) when the texts have them."""
    out = []
    radio = load(os.path.join(DATA, "Radio.json"))
    for ex in radio.get("exchanges", []):
        last = None
        for line in ex.get("lines", []):
            out.append((line["who"], line["text"]))
            if line.get("noreply") and last:
                out.append((last, line["noreply"]))  # said by the other side when Elias does not answer
            last = line["who"] if line["who"] != "elias" else last
    for line in voices.get("lines", []):
        out.append((line["who"], line["text"]))
    if texts:
        out = [(who, k) for who, key in out for k in [key] + [key + "." + m for m in ("exploration", "survival", "extreme") if texts.get(key + "." + m)]]
    seen, unique = set(), []
    for who, key in out:
        if key not in seen:
            seen.add(key)
            unique.append((who, key))
    return unique


def radio_effect(x, rng):
    """The channel: narrow band, a little grain and saturation, a short beep before and after."""
    y = signal.sosfilt(signal.butter(4, [320, 3300], "band", fs=SR, output="sos"), x)
    y = np.tanh(2.2 * y) / np.tanh(2.2)
    y = y + 0.012 * rng.standard_normal(len(y)) * (np.abs(y) > 0.002)
    def beep(f, d):
        t = np.arange(int(d * SR)) / SR
        return 0.25 * np.sin(2 * np.pi * f * t) * np.clip(t / 0.005, 0, 1) * np.clip((d - t) / 0.01, 0, 1)
    gap = np.zeros(int(0.08 * SR))
    hiss = 0.01 * rng.standard_normal(int(0.12 * SR))
    return np.concatenate([beep(1500, 0.07), gap, y, hiss, beep(1100, 0.06)])


def make(lang, who, key, text, cast, model, rng):
    body = {
        "text": text,
        "voice": cast["voice"],
        "stability": cast.get("stability", 0.5),
        "similarity_boost": cast.get("similarity", 0.75),
        "style": cast.get("style", 0.0),
        "speed": cast.get("speed", 1.0),
        "language_code": lang,
    }
    req = urllib.request.Request("https://fal.run/" + model, data=json.dumps(body).encode("utf-8"),
                                 headers={"Authorization": "Key " + fal_key(), "Content-Type": "application/json"})
    with urllib.request.urlopen(req, timeout=120) as r:
        result = json.load(r)
    url = result["audio"]["url"]
    with tempfile.TemporaryDirectory() as tmp:
        mp3 = os.path.join(tmp, "line.mp3")
        wav = os.path.join(tmp, "line.wav")
        urllib.request.urlretrieve(url, mp3)
        subprocess.run([FFMPEG, "-y", "-loglevel", "error", "-i", mp3, "-ac", "1", "-ar", str(SR), wav], check=True)
        sr, x = wavfile.read(wav)
    x = x.astype(np.float64) / 32768.0
    if cast.get("radio"):
        x = radio_effect(x, rng)
    x = x / (np.max(np.abs(x)) + 1e-9) * 10 ** (-3 / 20)
    os.makedirs(OUT, exist_ok=True)
    wavfile.write(os.path.join(OUT, cue_for(lang, key) + ".wav"), SR, np.round(x * 32767).astype(np.int16))


def main():
    args = sys.argv[1:]
    lang = args[args.index("--lang") + 1] if "--lang" in args else "en"
    only = args[args.index("--only") + 1] if "--only" in args else ""
    budget = float(args[args.index("--budget") + 1]) if "--budget" in args else 2.0
    force = "--force" in args
    voices = load(os.path.join(DATA, "Voices.json"))
    check_cast(voices)
    texts = load(os.path.join(DATA, "Lang", lang + ".json"))
    manifest = load(MANIFEST) if os.path.exists(MANIFEST) else {}
    todo = []
    for who, key in all_lines(voices, texts):
        if only and not any(o in key for o in only.split(",")):
            continue
        cast = voices["cast"].get(who)
        text = texts.get(key)
        if not cast or not text or "{" in text:
            continue
        # "sex" is a check, not a voice setting: left out of the stamp so adding it does not make every line again.
        stamp = hashlib.sha1(json.dumps([lang, text, {k: v for k, v in cast.items() if k != "sex"}, voices["model"]], sort_keys=True).encode("utf-8")).hexdigest()
        cue = cue_for(lang, key)
        if force or manifest.get(cue) != stamp or not os.path.exists(os.path.join(OUT, cue + ".wav")):
            todo.append((who, key, text, cast, stamp, cue))
    chars = sum(len(t[2]) for t in todo)
    cost = chars / 1000.0 * PRICE_PER_1000
    print("%d line(s) to make, %d characters, about $%.2f" % (len(todo), chars, cost))
    for who, key, text, _, _, cue in todo:
        print("  %-7s %-26s %s" % (who, cue, text[:70]))
    if "--list" in args or not todo:
        return
    if cost > budget:
        sys.exit("Above the budget ($%.2f). Pass --budget to allow more." % budget)
    rng = np.random.default_rng(9000)
    made = []
    for who, key, text, cast, stamp, cue in todo:
        make(lang, who, key, text, cast, voices["model"], rng)
        manifest[cue] = stamp
        os.makedirs(os.path.dirname(MANIFEST), exist_ok=True)
        with open(MANIFEST, "w", encoding="utf-8", newline="\n") as f:
            json.dump(manifest, f, indent=1, sort_keys=True)
        made.append(cue)
        print("made", cue, flush=True)
    print("MJ_ONLY=" + ",".join(made))


if __name__ == "__main__":
    main()
