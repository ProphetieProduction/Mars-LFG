"""MegaJam2026 - procedural audio generator.

Every sound of the game is synthesised here from scratch (no samples, no
third-party audio): shaped noise, modal (decaying partial) impacts, additive
pads, noise-impulse-response reverbs, soft saturation.

Run (deterministic, regenerates every file, then prints a verification table):
    uv run --with numpy --with scipy Project/Outils/Audio/make_audio.py
Options:
    --verify      only analyse the existing files
    --only NAME   only regenerate files whose name contains NAME

Output: Catalogue_GameJam/Audio/*.wav  (PCM 16-bit, 44.1 kHz)
"""
import os
import sys
import numpy as np
from scipy import signal
from scipy.io import wavfile

SR = 44100
ROOT = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", ".."))
OUT = os.path.join(ROOT, "Catalogue_GameJam", "Audio")
TAU = 2 * np.pi


# ----------------------------------------------------------------- helpers
def n_of(d, sr=SR):
    return int(round(d * sr))


def tt(n, sr=SR):
    return np.arange(n) / sr


def midi(m):
    return 440.0 * 2 ** ((m - 69) / 12.0)


def _freqs(n, sr=SR):
    f = np.fft.rfftfreq(n, 1.0 / sr)
    f[0] = 1e-6
    return f


def band(lo=None, hi=None, order=2):
    """Butterworth-like magnitude shape (zero phase when used in FFT domain)."""
    def s(f):
        g = np.ones_like(f)
        if lo:
            g = g / np.sqrt(1 + (lo / f) ** (2 * order))
        if hi:
            g = g / np.sqrt(1 + (f / hi) ** (2 * order))
        return g
    return s


def reson(f0, q):
    """Resonant peak, unit gain at f0."""
    def s(f):
        return (1.0 / q) / np.sqrt((1 - (f / f0) ** 2) ** 2 + (f / (f0 * q)) ** 2)
    return s


def tilt(p):
    """Spectral tilt f^-p (p=0.5 pink, p=1 brown)."""
    def s(f):
        return (np.maximum(f, 20.0) / 1000.0) ** (-p)
    return s


def pnoise(n, rng, shape=None, sr=SR):
    """Periodic (perfectly loopable) gaussian noise with a magnitude shape, unit RMS."""
    f = _freqs(n, sr)
    mag = np.ones_like(f) if shape is None else shape(f)
    mag[0] = 0.0
    x = np.fft.irfft(mag * np.exp(1j * rng.uniform(0, TAU, len(f))), n)
    return x / (np.sqrt(np.mean(x ** 2)) + 1e-20)


def cfilt(x, shape):
    """Circular zero-phase filter (keeps loops seamless)."""
    n = x.shape[0]
    g = shape(_freqs(n))
    g[0] = 0.0
    if x.ndim == 2:
        return np.stack([np.fft.irfft(np.fft.rfft(x[:, c]) * g, n) for c in range(x.shape[1])], axis=1)
    return np.fft.irfft(np.fft.rfft(x) * g, n)


def ctrl(n, rng, fmax, lo=0.0, hi=1.0):
    """Slow periodic random control signal in [lo, hi]."""
    x = pnoise(n, rng, band(None, fmax, 3))
    x = (x - x.min()) / (x.max() - x.min())
    return lo + (hi - lo) * x


def lp(x, fc, order=2):
    return signal.sosfilt(signal.butter(order, fc, "low", fs=SR, output="sos"), x, axis=0)


def hp(x, fc, order=2):
    return signal.sosfilt(signal.butter(order, fc, "high", fs=SR, output="sos"), x, axis=0)


def bp(x, lo, hi, order=2):
    return signal.sosfilt(signal.butter(order, [lo, hi], "band", fs=SR, output="sos"), x, axis=0)


def sat(x, d=1.5):
    return np.tanh(d * x) / np.tanh(d)


def unit(x):
    return x / (np.max(np.abs(x)) + 1e-20)


def rms(x):
    return float(np.sqrt(np.mean(np.square(x))))


def fade(x, fin=0.002, fout=0.02):
    x = x.copy()
    a, b = max(1, n_of(fin)), max(1, n_of(fout))
    wi = 0.5 - 0.5 * np.cos(np.pi * np.arange(a) / a)
    wo = 0.5 + 0.5 * np.cos(np.pi * (np.arange(b) + 1) / b)
    if x.ndim == 2:
        wi, wo = wi[:, None], wo[:, None]
    x[:a] *= wi
    x[-b:] *= wo
    return x


def perc(n, a, tau):
    t = tt(n)
    att = np.clip(t / a, 0, 1)
    return (0.5 - 0.5 * np.cos(np.pi * att)) * np.exp(-t / tau)


def hump(n, p=1.0):
    return np.sin(np.pi * (np.arange(n) + 0.5) / n) ** p


def modal(dur, parts, a=0.0008):
    """Struck object: sum of exponentially decaying partials (f, amp, tau)."""
    n = n_of(dur)
    t = tt(n)
    y = np.zeros(n)
    for f, amp, tau in parts:
        y += amp * np.exp(-t / tau) * np.sin(TAU * f * t)
    att = np.clip(t / a, 0, 1)
    return fade(y * (0.5 - 0.5 * np.cos(np.pi * att)), 0.0002, min(0.01, dur / 4))


def burst(dur, rng, lo, hi, a, tau, order=2):
    n = n_of(dur)
    return fade(pnoise(n, rng, band(lo, hi, order)) * perc(n, a, tau), 0.0002, min(0.005, dur / 4))


def place(buf, sig, t0, gain=1.0, wrap=False):
    i = int(round(t0 * SR))
    n = buf.shape[0]
    if wrap:
        np.add.at(buf, (i + np.arange(sig.shape[0])) % n, gain * sig)
    elif i < n:
        j = min(n, i + sig.shape[0])
        buf[i:j] += gain * sig[: j - i]


def pan(x, p):
    """Equal-power pan of a mono signal, p in [0,1]."""
    return np.stack([x * np.cos(p * np.pi / 2), x * np.sin(p * np.pi / 2)], axis=1)


def make_ir(rt, rng, lo=200, hi=6000, pre=0.008):
    """Reverb impulse response: exponentially decaying filtered noise,
    high band decaying faster than the low band."""
    n = n_of(rt * 1.25)
    t = tt(n)
    xo = min(hi, max(lo * 2, 1500.0))
    a = pnoise(n, rng, band(lo, xo, 1)) * np.exp(-6.9 * t / rt)
    b = pnoise(n, rng, band(xo, hi, 1)) * np.exp(-6.9 * t / (rt * 0.45)) * 0.7
    ir = fade(a + b, 0.003, rt * 0.2)
    ir = np.concatenate([np.zeros(n_of(pre)), ir])
    return ir / np.sqrt(np.sum(ir ** 2))


def reverb(x, rt, rng, lo=200, hi=6000, pre=0.008, wrap=False):
    """Wet signal only. Stereo input gets decorrelated IRs per channel."""
    def one(v):
        y = signal.fftconvolve(v, make_ir(rt, rng, lo, hi, pre))
        if wrap:
            out = np.zeros(len(v))
            np.add.at(out, np.arange(len(y)) % len(v), y)
            return out
        return y[: len(v)]
    if x.ndim == 2:
        return np.stack([one(x[:, c]) for c in range(x.shape[1])], axis=1)
    return one(x)


def pulse_train(n, f_curve, rng):
    ph = np.cumsum(f_curve) / SR
    idx = np.nonzero(np.diff(np.floor(ph)) > 0)[0] + 1
    imp = np.zeros(n)
    imp[idx] = rng.uniform(0.5, 1.0, len(idx))
    return imp


def sparse(n, rng, density, power=3.0):
    """Sparse heavy-tailed impulses (grit, crackle)."""
    imp = np.zeros(n)
    k = rng.poisson(density * n / SR)
    idx = rng.integers(0, n, k)
    imp[idx] = rng.uniform(0, 1, k) ** power * rng.choice([-1.0, 1.0], k)
    return imp


def finish(x, peak_db, loop=False, fin=0.002, fout=0.02):
    if loop:
        x = x - x.mean(axis=0)
    else:
        x = hp(x, 20.0, 2)
        x = fade(x, fin, fout)
    return x / np.max(np.abs(x)) * 10 ** (peak_db / 20.0)


def _fal_names():
    """Cues replaced by recorded fal takes (pass 3.3, Catalogue_GameJam/Audio/FAL.txt): never overwritten here."""
    path = os.path.join(OUT, "FAL.txt")
    if not os.path.exists(path):
        return set()
    with open(path, encoding="utf-8") as f:
        return {line.strip() for line in f if line.strip()}


FAL = _fal_names()


def save(name, x):
    if os.path.splitext(name)[0] in FAL and "--force" not in sys.argv:
        print(f"kept the fal take of {name} (FAL.txt; --force to overwrite)")
        return
    os.makedirs(OUT, exist_ok=True)
    wavfile.write(os.path.join(OUT, name), SR, np.round(np.clip(x, -1, 1) * 32767).astype(np.int16))


# ------------------------------------------------------------------- music
def bell(f, vel, rng):
    """Soft felt-struck bell/piano-like tone."""
    dur = 8.0
    n = n_of(dur)
    t = tt(n)
    parts = [(1.0, 1.0, 2.6), (1.0025, 0.55, 2.9), (2.0, 0.30 * vel, 1.5), (3.01, 0.11 * vel, 0.85),
             (4.07, 0.06 * vel, 0.5), (5.23, 0.03 * vel, 0.3)]
    y = np.zeros(n)
    for r, a, tau in parts:
        y += a * np.exp(-t / (tau * (440.0 / f) ** 0.3)) * np.sin(TAU * f * r * t + rng.uniform(0, 0.3))
    att = np.clip(t / 0.006, 0, 1)
    y *= 0.5 - 0.5 * np.cos(np.pi * att)
    m = n_of(0.05)
    y[:m] += 0.25 * vel * pnoise(m, rng, band(300, 1800, 2)) * perc(m, 0.002, 0.008)
    return fade(y, 0.001, 2.5) * vel


def make_music():
    L = 80.0
    n = n_of(L)
    rng = np.random.default_rng(101)
    srh = SR // 2
    chords = [
        ([38, 45, 50, 53, 57, 60, 64], 38),   # Dm9
        ([34, 41, 46, 50, 53, 57, 62], 34),   # Bbmaj7
        ([41, 48, 53, 57, 60, 64, 67], 41),   # Fmaj9
        ([36, 43, 48, 52, 55, 62, 64], 36),   # Cadd9
    ]
    step, xf = 20.0, 7.0
    W = step + xf
    wn = n_of(W, srh)
    tl = tt(wn, srh)
    env = np.ones(wn)
    k = n_of(xf, srh)
    env[:k] = np.sin(0.5 * np.pi * np.arange(k) / k) ** 2
    env[-k:] = np.cos(0.5 * np.pi * np.arange(k) / k) ** 2

    pad = np.zeros((n, 2))
    for ci, (notes, root) in enumerate(chords):
        start = ci * step - xf / 2
        tg = start + tl
        fc = 700.0 * 2 ** (0.9 * np.sin(TAU * 3 * tg / L + 0.5) + 0.35 * np.sin(TAU * 7 * tg / L + 1.3))
        buf = np.zeros((wn, 2))
        for ni, m in enumerate(notes):
            f0 = midi(m)
            na = 1.0 if ni < 2 else (0.75 if ni < 5 else 0.5)
            for det, p in ((-4.0, 0.2), (4.0, 0.8)):
                f = f0 * 2 ** ((det + rng.uniform(-1, 1)) / 1200.0)
                v = np.zeros(wn)
                for h in range(1, 13):
                    if h * f > 2600:
                        break
                    g = (1.0 / h) / np.sqrt(1 + (h * f / fc) ** 4)
                    sh = 1 + 0.25 * np.sin(TAU * rng.uniform(0.07, 0.4) * tl + rng.uniform(0, TAU))
                    v += g * sh * np.sin(TAU * h * f * tl + rng.uniform(0, TAU))
                buf += pan(v * na, p)
        buf /= rms(buf)
        # tuned air: noise through narrow resonances on the upper chord tones
        fs_air = [midi(m + 12) for m in notes[3:]] + [midi(m + 24) for m in notes[4:]]

        def air_shape(f, fs_air=fs_air):
            g = np.zeros_like(f)
            for fa in fs_air:
                g += reson(fa, 70)(f)
            return g
        air = np.stack([pnoise(wn, rng, air_shape, srh), pnoise(wn, rng, air_shape, srh)], axis=1)
        swell = 0.6 + 0.4 * np.sin(TAU * tl / W * 2 + rng.uniform(0, TAU))
        buf += 0.45 * air * swell[:, None]
        # sub drone
        sub = np.sin(TAU * midi(root) * tl) * (0.85 + 0.15 * np.sin(TAU * 0.13 * tl))
        sub += 0.2 * np.sin(TAU * 2 * midi(root) * tl + 0.7)
        buf += 0.55 * sub[:, None]
        buf *= env[:, None]
        up = signal.resample_poly(buf, 2, 1, axis=0)
        place(pad, up, start % L, 1.0, wrap=True)
    pad /= rms(pad)

    motif = [(2.0, 69, .9), (5.0, 74, 1.0), (6.5, 72, .7), (10.0, 57, .45), (12.0, 76, .8), (15.5, 74, .5),
             (22.0, 77, .9), (24.5, 74, .8), (29.0, 69, .7), (30.5, 58, .45), (34.0, 70, .5),
             (42.0, 72, .9), (45.0, 69, .8), (46.5, 67, .7), (50.0, 53, .45), (52.0, 76, .8), (55.0, 72, .5),
             (62.0, 67, .8), (65.0, 74, .9), (67.0, 76, .8), (70.0, 55, .45), (73.0, 72, .6), (76.5, 67, .6)]
    bells = np.zeros((n, 2))
    for i, (t0, m, vel) in enumerate(motif):
        place(bells, pan(bell(midi(m), vel, rng), 0.35 + 0.3 * ((i * 7) % 5) / 4.0), t0, 1.0, wrap=True)
    dry = bells.copy()
    for e in range(1, 4):                       # ping-pong echoes
        sh = np.roll(dry, n_of(0.66 * e), axis=0) * (0.38 ** e)
        if e % 2:
            sh = sh[:, ::-1] * np.array([1.0, 0.6])
        else:
            sh = sh * np.array([1.0, 0.6])
        bells += sh
    bells /= np.max(np.abs(bells))

    wet = reverb(bells + 0.12 * pad, 6.0, rng, lo=150, hi=5000, pre=0.03, wrap=True)
    wet /= rms(wet)
    airn = np.stack([pnoise(n, rng, lambda f: band(2500, 9000, 1)(f) * tilt(0.5)(f)) for _ in range(2)], axis=1)
    airn *= (0.6 + 0.4 * ctrl(n, rng, 0.1))[:, None]
    mix = 0.10 * pad + 0.19 * bells + 0.06 * wet + 0.010 * airn
    mix = sat(mix / np.max(np.abs(mix)) * 0.8, 1.0)
    save("A_Music_Menu.wav", finish(mix, -9, loop=True))


# ---------------------------------------------------------------- ambience
def bank_sweep(w, centers, q, pos):
    """Moving band-pass: crossfade between resonant-filtered copies of one noise."""
    out = np.zeros(len(w))
    for i, c in enumerate(centers):
        wgt = np.clip(1 - np.abs(pos - i), 0, 1)
        out += cfilt(w, reson(c, q)) * wgt
    return out


def make_amb():
    L = 50.0
    n = n_of(L)
    rng = np.random.default_rng(202)
    t = tt(n)
    common = rng.standard_normal(n)
    gust = ctrl(n, rng, 0.22)
    gust2 = ctrl(n, rng, 0.5)
    g = 0.25 + 0.75 * (0.7 * gust + 0.3 * gust2) ** 1.6
    rum_e = ctrl(n, rng, 0.08, 0.45, 1.0)
    pos_b = ctrl(n, rng, 0.12) * 3
    pos_w = ctrl(n, rng, 0.17) * 3
    chans = []
    for c in range(2):
        w = np.sqrt(0.55) * common + np.sqrt(0.45) * rng.standard_normal(n)
        rumble = cfilt(w, band(25, 110, 2))
        rumble /= rms(rumble)
        body = bank_sweep(w, [190, 310, 500, 800], 1.4, pos_b)
        body /= rms(body)
        whistle = bank_sweep(w, [900, 1150, 1450, 1850], 14, pos_w)
        whistle /= rms(whistle)
        hiss = cfilt(w, band(1800, 5500, 2))
        hiss /= rms(hiss)
        chans.append(0.5 * rumble * rum_e + 0.8 * body * g + 0.2 * whistle * g ** 2.5 + 0.12 * hiss * g ** 3)
    wind = np.stack(chans, axis=1)
    # dust grains ticking on the visor during gusts
    grains = sparse(n, rng, 25, 4.0) * g ** 3
    grains = cfilt(grains, band(1500, 5000, 2))
    wind += pan(grains * 6.0, 0.5) * 0.5
    wind /= rms(wind)

    # suit life support: low pump hum + narrow fan noise (mono, centre)
    hum = (0.5 * np.sin(TAU * 58 * t) + 0.35 * np.sin(TAU * 116 * t + 1.0) + 0.3 * np.sin(TAU * 116.06 * t)
           + 0.16 * np.sin(TAU * 174 * t + 2.1) + 0.10 * np.sin(TAU * 232 * t + 0.4))
    hum *= 0.85 + 0.15 * np.sin(TAU * 0.1 * t)
    fan = pnoise(n, rng, lambda f: reson(410, 9)(f) + 0.3 * band(300, 1200, 2)(f))
    suit = hum / rms(hum) * 0.8 + fan * 0.5
    suit /= rms(suit)

    # suit creaks / ticks
    ev = np.zeros(n)
    res_ir = modal(0.03, [(820, 1, .006), (1730, .6, .004), (2600, .3, .003)])
    for t0, f1, f2 in ((9.3, 48, 26), (31.8, 30, 52)):
        m = n_of(0.3)
        fcv = np.linspace(f1, f2, m) * (1 + 0.15 * ctrl(m, rng, 20, -1, 1))
        cr = signal.fftconvolve(pulse_train(m, fcv, rng), res_ir)[:m] * hump(m, 0.7)
        place(ev, fade(cr, 0.005, 0.02), t0, 1.0, wrap=True)
    for t0, u in ((17.6, 1.0), (24.1, 1.25), (43.5, 0.85)):
        place(ev, modal(0.06, [(1300 * u, 1, .006), (2900 * u, .5, .004), (400 * u, .6, .012)]), t0, 0.8, wrap=True)
    ev = lp(ev, 3500)
    ev = ev + 0.6 * reverb(ev, 0.22, rng, 300, 3000, 0.004, wrap=True)
    ev /= np.max(np.abs(ev))

    mix = wind + pan(suit, 0.5)[:, :] * 0.16 * np.sqrt(2) + np.stack([ev * 0.9, ev * 0.6], axis=1) * 0.55
    mix = cfilt(mix, lambda f: band(22, 6500, 2)(f))
    save("A_Amb_Mars.wav", finish(mix, -9, loop=True))


# ------------------------------------------------------------------- steps
def make_step(seed):
    rng = np.random.default_rng(seed)
    n = n_of(rng.uniform(0.27, 0.34))
    y = np.zeros(n)

    def crunch(d, lo, hi, tau, density):
        m = n_of(d)
        gr = pnoise(m, rng, band(lo, hi, 2))
        imp = (rng.random(m) < density / SR) * rng.uniform(0.3, 1.0, m)
        ge = np.convolve(imp, np.exp(-tt(n_of(0.005)) / 0.0012))[:m]
        return gr * (0.2 + ge) * perc(m, 0.004, tau)

    place(y, crunch(0.16, 250, 2600, rng.uniform(0.03, 0.04), 900), 0.0, 1.0)
    place(y, crunch(0.2, 400, 3400, rng.uniform(0.04, 0.055), 1400), rng.uniform(0.06, 0.10), rng.uniform(0.55, 0.8))
    m = n_of(0.2)
    t = tt(m)
    f0 = rng.uniform(62, 78)
    thud = np.sin(TAU * np.cumsum(f0 * (1 + 0.9 * np.exp(-t / 0.018))) / SR) * perc(m, 0.003, 0.045)
    place(y, thud, 0.002, 0.9)
    place(y, pnoise(m, rng, band(50, 220, 2)) * perc(m, 0.004, 0.04), 0.0, 0.6)
    y = lp(y, rng.uniform(2400, 3000), 2)
    return sat(unit(y), 1.5)


# ---------------------------------------------------------------------- UI
def make_ui():
    rng = np.random.default_rng(303)
    n = n_of(0.06)
    y = pnoise(n, rng, band(1800, 6000, 2)) * perc(n, 0.0015, 0.007) * 0.6
    y += modal(0.06, [(2350, 0.5, 0.008), (3900, 0.25, 0.005), (640, 0.3, 0.01)])
    save("A_UI_Hover.wav", finish(lp(y, 7000), -14, fout=0.02))

    def thock(scale, bright, dur, rng):
        n = n_of(dur)
        y = modal(dur, [(410 * scale, 0.8, 0.020), (433 * scale, 0.45, 0.013), (905 * scale, 0.7, 0.020), (1630 * scale, 0.45, 0.014),
                        (2890 * scale, 0.25 * bright, 0.011), (4350 * scale, 0.12 * bright, 0.03),
                        (170 * scale, 0.6, 0.016)])
        y += pnoise(n, rng, band(700, 5500, 2)) * perc(n, 0.0005, 0.004) * 0.9 * bright
        y += 0.2 * reverb(y, 0.12, rng, 300, 5000, 0.002)
        return y
    save("A_UI_Click.wav", finish(thock(1.0, 1.0, 0.15, rng), -8, fout=0.04))
    save("A_UI_Back.wav", finish(lp(thock(0.72, 0.45, 0.17, rng), 3500), -10, fout=0.05))


# -------------------------------------------------------------------- Comp
def mallet(f, dur, rng, bright=1.0):
    y = modal(dur, [(f, 1, 0.16), (f * 1.003, 0.5, 0.19), (f * 2.0, 0.22, 0.09),
                    (f * 3.98, 0.16 * bright, 0.05), (f * 6.3, 0.05 * bright, 0.03)], a=0.003)
    n = len(y)
    return y + 0.15 * pnoise(n, rng, band(2000, 7000, 2)) * perc(n, 0.001, 0.006)


def make_comp():
    rng = np.random.default_rng(404)
    n = n_of(0.58)
    y = np.zeros(n)
    place(y, mallet(659.3, 0.45, rng), 0.005, 1.0)
    place(y, mallet(987.8, 0.42, rng), 0.135, 0.85)
    sh = pnoise(n, rng, lambda f: reson(2637, 35)(f) + 0.8 * reson(3951, 35)(f) + 0.15 * band(5000, 11000, 1)(f))
    y += 0.10 * sh * hump(n, 1.5)
    y = y + 0.45 * reverb(y, 0.5, rng, 400, 8000, 0.006)
    save("A_Comp_Open.wav", finish(y, -6, fout=0.15))

    n = n_of(0.3)
    y = np.zeros(n)

    def blip(f, d, tau):
        m = n_of(d)
        t = tt(m)
        ph = TAU * np.cumsum(f * (1 + 0.30 * (1 - np.exp(-t / 0.018)))) / SR
        b = np.sin(ph) * perc(m, 0.004, tau) + 0.22 * np.sin(2 * ph) * perc(m, 0.004, tau * 0.5)
        b += 0.07 * np.sin(3.02 * ph) * perc(m, 0.003, tau * 0.3)
        return b + 0.12 * pnoise(m, rng, band(1500, 5000, 2)) * perc(m, 0.003, 0.02)
    place(y, blip(700, 0.2, 0.045), 0.004, 1.0)
    place(y, blip(940, 0.16, 0.035), 0.09, 0.55)
    y = lp(y, 5000)
    y = y + 0.3 * reverb(y, 0.25, rng, 400, 6000, 0.004)
    save("A_Comp_Line.wav", finish(y, -9, fout=0.08))


# ----------------------------------------------------------- small actions
def make_pickup():
    rng = np.random.default_rng(505)
    n = n_of(0.42)
    y = np.zeros(n)
    m = n_of(0.16)
    place(y, pnoise(m, rng, band(180, 1400, 2)) * hump(m, 2) * (0.6 + 0.4 * ctrl(m, rng, 60)), 0.0, 0.45)
    latch = modal(0.12, [(1750, 1, 0.018), (2930, 0.7, 0.014), (4410, 0.45, 0.010), (6240, 0.25, 0.007),
                         (240, 0.9, 0.02)])
    place(y, latch, 0.13, 1.0)
    place(y, burst(0.03, rng, 1500, 8000, 0.0004, 0.003), 0.13, 0.8)
    t0 = 0.19
    for i in range(5):
        tick = modal(0.06, [(rng.uniform(2800, 3600), 1, 0.012), (rng.uniform(4800, 6500), 0.6, 0.008),
                            (rng.uniform(7500, 9000), 0.3, 0.005)])
        place(y, tick, t0, 0.5 * 0.72 ** i)
        t0 += rng.uniform(0.025, 0.05)
    y = y + 0.18 * reverb(y, 0.15, rng, 300, 7000, 0.003)
    save("A_Pickup.wav", finish(y, -4, fout=0.05))


def make_hold():
    rng = np.random.default_rng(606)
    n = n_of(2.0)
    t = tt(n)
    ph = TAU * 96 * t + 0.5 * np.sin(TAU * 3 * t)
    motor = np.zeros(n)
    for k in range(1, 12):
        motor += k ** -0.8 * np.sin(k * ph + rng.uniform(0, TAU))
    motor = cfilt(motor, lambda f: band(150, 1800, 2)(f) * (1 + 2 * reson(620, 3)(f)))
    motor /= rms(motor)
    whine = pnoise(n, rng, reson(1240, 70)) * (0.7 + 0.3 * np.sin(TAU * 6 * t))
    whirr = pnoise(n, rng, band(500, 3500, 2)) * (0.6 + 0.4 * np.sin(TAU * 24 * t + 0.3))
    ratch = np.zeros(n)
    for i in range(28):
        u = rng.uniform(0.93, 1.07)
        c = modal(0.03, [(2100 * u, 1, 0.004), (3300 * u, 0.6, 0.003), (700 * u, 0.5, 0.006)])
        c[: n_of(0.02)] += 0.7 * burst(0.02, rng, 1500, 6000, 0.0004, 0.003)
        place(ratch, c, i / 14.0 + 0.01 + rng.uniform(-0.002, 0.002), (1.0 if i % 2 == 0 else 0.65) * rng.uniform(0.85, 1.0),
              wrap=True)
    ratch /= np.max(np.abs(ratch))
    y = 0.22 * motor + 0.10 * whine + 0.10 * whirr + 0.5 * ratch
    y *= 1 + 0.1 * np.sin(TAU * 1.0 * t)
    y = cfilt(y, band(60, 7000, 2))
    save("A_Hold_Loop.wav", finish(y, -10, loop=True))


def make_done():
    rng = np.random.default_rng(707)
    n = n_of(1.25)
    y = np.zeros(n)
    lock = modal(0.25, [(112, 1.0, 0.05), (690, 0.5, 0.03), (1340, 0.4, 0.022), (2150, 0.25, 0.015),
                        (3400, 0.12, 0.01)])
    place(y, lock, 0.0, 1.0)
    place(y, burst(0.03, rng, 800, 6000, 0.0004, 0.004), 0.0, 0.7)
    place(y, modal(0.15, [(880, .5, .02), (1900, .4, .014), (3100, .2, .01), (180, .5, .03)]), 0.085, 0.6)
    place(y, burst(0.02, rng, 1500, 7000, 0.0004, 0.003), 0.085, 0.35)
    bloom = np.zeros(n)
    t = tt(n)
    for i, (f, a) in enumerate(zip([220, 330, 440, 660, 880, 1320], [.8, .7, .6, .4, .25, .12])):
        on = 0.10 + 0.07 * i
        tl = np.clip(t - on, 0, None)
        e = np.where(t >= on, (0.5 - 0.5 * np.cos(np.pi * np.clip(tl / 0.35, 0, 1))) * np.exp(-np.clip(tl - 0.3, 0, None) / 0.3), 0)
        for det in (-4, 4):
            fi = f * 2 ** (det / 1200.0) * 2 ** (-45 / 1200.0 * np.exp(-tl / 0.15))
            bloom += a * e * np.sin(TAU * np.cumsum(fi) / SR + rng.uniform(0, TAU)) * (1 + 0.15 * np.sin(TAU * rng.uniform(3, 6) * t))
    air = pnoise(n, rng, lambda f: sum(reson(x, 45)(f) for x in (880, 1320, 1760, 2640)))
    e = np.clip((t - 0.1) / 0.5, 0, 1)
    bloom = lp(unit(bloom) + 0.35 * air * np.sin(np.pi * e) ** 1.2 * (t > 0.1), 4500)
    y = unit(y) + 0.42 * bloom
    y = y + 0.3 * reverb(y, 0.6, rng, 250, 6000, 0.008)
    save("A_Done.wav", finish(y, -3, fout=0.3))


def make_warn():
    rng = np.random.default_rng(808)
    n = n_of(0.82)
    y = np.zeros(n)
    m = n_of(0.24)
    t = tt(m)
    e = perc(m, 0.014, 0.07)
    f = 370.0
    p = np.zeros(m)
    for k, a in ((1, 1.0), (2, 0.6), (3, 0.3)):
        p += a * (np.sin(TAU * k * f * t) + 0.8 * np.sin(TAU * k * f * 1.012 * t + 0.5))
    p += 0.3 * np.sin(TAU * f * 1.06 * t + 1.0)
    p = p * e + 1.6 * pnoise(m, rng, band(250, 900, 2)) * e
    p = fade(p, 0.002, 0.03)
    place(y, p, 0.02, 1.0)
    place(y, p, 0.34, 0.9)
    y = lp(y, 1100, 2)
    y = y + 0.5 * reverb(y, 0.25, rng, 250, 1800, 0.003)
    save("A_Warn.wav", finish(y, -5, fout=0.12))


def make_hatch():
    rng = np.random.default_rng(909)
    n = n_of(1.55)
    y = np.zeros(n)
    m = n_of(0.8)
    w = rng.standard_normal(m)
    x = np.linspace(0, 1, m)
    hiss = (bp(w, 3500, 10000) * (1 - x) + 1.3 * bp(w, 1200, 4000) * x) * perc(m, 0.012, 0.22)
    hiss *= 0.8 + 0.2 * ctrl(m, rng, 40)
    place(y, hiss / np.max(np.abs(hiss)), 0.0, 0.75)
    place(y, burst(0.03, rng, 300, 3000, 0.0005, 0.006), 0.0, 0.5)
    clunk = modal(0.35, [(68, 1.0, 0.07), (137, 0.7, 0.05), (385, 0.45, 0.035), (612, 0.35, 0.03),
                         (1130, 0.22, 0.02), (1870, .12, .012)])
    place(y, clunk, 0.55, 1.0)
    place(y, burst(0.04, rng, 300, 5000, 0.0005, 0.006), 0.55, 0.6)
    m = n_of(0.68)
    x = np.linspace(0, 1, m)
    fcv = (84 - 26 * x + 10 * np.sin(TAU * 2.2 * x)) * (1 + 0.10 * ctrl(m, rng, 25, -1, 1))
    ir = modal(0.08, [(310, 1, .012), (760, .7, .01), (1480, .4, .007), (2300, .2, .005)])
    groan = signal.fftconvolve(pulse_train(m, fcv, rng), ir)[:m] * hump(m, 0.6)
    place(y, fade(groan / np.max(np.abs(groan)), 0.01, 0.05), 0.80, 0.5)
    y = y + 0.22 * reverb(y, 0.5, rng, 200, 5000, 0.006)
    save("A_Hatch.wav", finish(y, -3, fout=0.12))


# ------------------------------------------------------------------- truck
def make_truck():
    rng = np.random.default_rng(1010)
    n = n_of(4.0)
    t = tt(n)
    ph = TAU * 110 * t + 0.6 * np.sin(TAU * 0.5 * t)
    hum = np.zeros(n)
    for k, a in ((1, 1), (2, .5), (3, .35), (4, .2), (6, .12), (8, .06)):
        hum += a * np.sin(k * ph + rng.uniform(0, TAU))
    hum *= 0.85 + 0.15 * ctrl(n, rng, 4)
    whine = 0.5 * pnoise(n, rng, reson(1320, 90)) + 0.2 * pnoise(n, rng, reson(2640, 70)) + 0.05 * np.sin(12 * ph)
    rumble = pnoise(n, rng, lambda f: band(35, 260, 2)(f) * tilt(0.5)(f)) * (0.7 + 0.3 * ctrl(n, rng, 8))
    grit = cfilt(sparse(n, rng, 160, 1.5), band(700, 3800, 2))
    grit = grit / rms(grit) + 0.6 * pnoise(n, rng, band(500, 3000, 2)) * ctrl(n, rng, 10)
    y = 0.5 * hum / rms(hum) + 0.14 * whine / rms(whine) + 0.75 * rumble + 0.16 * grit
    y = cfilt(y, band(30, 6000, 2))
    save("A_Truck_Loop.wav", finish(sat(y / np.max(np.abs(y)) * 0.9, 1.2), -9, loop=True))

    # start-up
    n = n_of(1.5)
    t = tt(n)
    y = np.zeros(n)

    def relay(u):
        r = modal(0.08, [(1450 * u, 1, .012), (2600 * u, .6, .009), (3900 * u, .35, .006), (310 * u, .8, .018)])
        r[: n_of(0.02)] += 0.7 * burst(0.02, rng, 1500, 7000, .0003, .003)
        return r
    fcv = 40 + 70 * (1 - np.exp(-t / 0.35))
    ph = TAU * np.cumsum(fcv) / SR
    rise = 0.5 - 0.5 * np.cos(np.pi * np.clip((t - 0.06) / 0.8, 0, 1))
    hum = sum(a * np.sin(k * ph + 0.7 * k) for k, a in ((1, 1), (2, .5), (3, .35), (4, .2), (6, .12)))
    phw = TAU * np.cumsum(500 + 2100 * (1 - np.exp(-t / 0.32))) / SR
    wenv = rise * np.exp(-np.clip(t - 0.7, 0, None) / 0.35)
    whine = (0.25 + pnoise(n, rng, band(15, 300, 2))) * np.sin(phw) * wenv
    fan = pnoise(n, rng, band(400, 3000, 2)) * rise
    y += 0.45 * hum * rise + 0.16 * whine + 0.10 * fan
    place(y, relay(1.0), 0.03, 0.9)
    place(y, relay(1.15), 0.16, 0.55)
    place(y, relay(0.9), 0.95, 0.7)
    y = y + 0.15 * reverb(y, 0.3, rng, 250, 5000, 0.004)
    save("A_Truck_Start.wav", finish(y, -4, fout=0.35))


# ------------------------------------------------------------------- drill
def drill(n, r, rng, wrap):
    rot = np.cumsum(r) * 6.0 / SR
    lump = 0.6 + 0.25 * np.sin(TAU * rot) + 0.15 * np.sin(TAU * 2 * rot + 1.1) + 0.1 * np.sin(TAU * 5 * rot + 0.4)
    grind = pnoise(n, rng, lambda f: band(70, 1100, 2)(f) * tilt(0.5)(f)) * lump * r ** 1.2
    mph = TAU * np.cumsum(310.0 * r) / SR
    motor = np.zeros(n)
    for k, a in ((1, 1), (2, .6), (3, .45), (4, .25), (5, .15), (6, .1)):
        motor += a * np.sin(k * mph + 1.3 * k)
    motor *= (1 + 0.15 * np.sin(TAU * rot)) * r ** 0.8
    gear = (0.2 + pnoise(n, rng, band(20, 150, 2))) * np.sin(6 * mph) * r
    sub = np.sin(TAU * np.cumsum(46.0 * r) / SR) * r
    clat = np.zeros(n)
    cph = np.cumsum(r) * 12.0 / SR
    targets = np.arange(0.5, cph[-1], 1.0)
    idx = np.searchsorted(cph, targets)
    for j, i in enumerate(idx):
        if i >= n:
            break
        u = rng.uniform(0.94, 1.06)
        hit = modal(0.07, [(540 * u, 1, .014), (1210 * u, .7, .011), (2380 * u, .45, .008), (3900 * u, .2, .005)])
        hit[: n_of(0.025)] += 0.6 * burst(0.025, rng, 600, 5000, 0.0004, 0.004)
        gain = (1.0, .55, .75, .5)[j % 4] * rng.uniform(0.85, 1.15) * r[i] ** 0.7
        place(clat, hit, i / SR + rng.uniform(-0.003, 0.003), gain, wrap=wrap)
    return 0.8 * grind + 0.13 * motor + 0.12 * gear + 0.35 * sub + 0.45 * clat


def make_drill():
    rng = np.random.default_rng(1111)
    n = n_of(5.0)
    raw = cfilt(drill(n, np.ones(n), rng, True), band(30, 7000, 2))
    raw = raw - raw.mean()
    g = 10 ** (-8 / 20.0) / np.max(np.abs(raw))
    save("A_Drill_Loop.wav", raw * g)

    rng = np.random.default_rng(1112)
    n = n_of(2.5)
    t = tt(n)
    x = np.clip(t / 2.0, 0, 1)
    r = (x * x * (3 - 2 * x)) ** 1.3
    y = lp(drill(n, r, rng, False), 7000)
    steady = rms(y[n_of(2.05):n_of(2.3)])
    y *= rms(raw) / steady                       # steady part matches the loop level
    strain = sum(np.sin(TAU * 100 * k * t + k) / k for k in range(1, 6)) * (1 - r) * perc(n, 0.02, 0.6)
    y += 0.25 * rms(raw) / 0.5 * lp(strain, 900)
    clack = modal(0.1, [(1250, 1, .014), (2300, .6, .01), (3500, .3, .007), (260, .9, .02)])
    clack[: n_of(0.02)] += 0.7 * burst(0.02, rng, 1200, 7000, .0003, .003)
    place(y, clack, 0.03, rms(raw) * 2.0)
    y = fade(hp(y, 20.0), 0.002, 0.3) * g
    pk = np.max(np.abs(y))
    lim = 10 ** (-3 / 20.0)
    if pk > lim:
        y *= lim / pk
    save("A_Drill_Start.wav", y)


# ---------------------------------------------------------------- assemble
def make_assemble():
    rng = np.random.default_rng(1212)
    n = n_of(3.5)
    y = np.zeros(n)
    m = n_of(2.45)
    w = rng.standard_normal(m)
    x = np.linspace(0, 1, m)
    tm = tt(m)
    env = (0.5 - 0.5 * np.cos(np.pi * np.clip(tm / 0.2, 0, 1))) * (0.5 + 0.5 * x) * (1 + 0.25 * ctrl(m, rng, 12, -1, 1))
    env *= 0.5 + 0.5 * np.cos(np.pi * np.clip((tm - 2.25) / 0.2, 0, 1))
    hiss = (bp(w, 900, 3000) * (1 - x) + bp(w, 2500, 8000) * x * 1.4) * env
    fabric = pnoise(m, rng, band(60, 300, 2)) * env * x * (0.6 + 0.4 * ctrl(m, rng, 7))
    place(y, hiss / np.max(np.abs(hiss)), 0.0, 0.8)
    place(y, fabric / np.max(np.abs(fabric)), 0.0, 0.3)

    def click(u):
        c = modal(0.05, [(1900 * u, 1, .008), (3100 * u, .7, .006), (5200 * u, .3, .004), (420, .5, .012)])
        c[: n_of(0.015)] += 0.6 * burst(0.015, rng, 2000, 8000, .0003, .002)
        return c
    for t0, cnt, gap, shrink in ((0.45, 9, 0.085, 0.93), (1.45, 7, 0.07, 0.96)):
        for i in range(cnt):
            place(y, click(rng.uniform(0.92, 1.08)), t0, 0.42 * rng.uniform(0.8, 1.0))
            t0 += gap
            gap *= shrink
    place(y, burst(0.08, rng, 1500, 7000, 0.001, 0.015), 2.36, 0.35)        # valve shut
    for t0, v in ((2.47, 1.0), (2.72, 1.12), (2.95, 0.9)):
        pl = modal(0.2, [(230 * v, 1, .04), (640 * v, .6, .03), (1180 * v, .45, .022), (2050 * v, .3, .015),
                         (3300 * v, .15, .01)])
        place(y, pl, t0, 0.65)
        place(y, burst(0.03, rng, 800, 6000, .0004, .004), t0, 0.4)
    clunk = modal(0.38, [(58, 1, .09), (118, .8, .07), (290, .5, .05), (520, .35, .035), (940, .2, .025)])
    place(y, clunk, 3.12, 1.0)
    place(y, burst(0.05, rng, 200, 4000, .0005, .008), 3.12, 0.6)
    y = y + 0.2 * reverb(y, 0.5, rng, 200, 5000, 0.006)
    save("A_Assemble.wav", finish(y, -3, fout=0.1))


# -------------------------------------------------------------------- fuel
def make_fuel():
    rng = np.random.default_rng(1313)
    n = n_of(4.0)
    t = tt(n)
    shape = (0.5 + 0.5 * np.sin(TAU * 6 * t)) ** 2
    pump = (np.sin(TAU * 55 * t) + 0.5 * np.sin(TAU * 110 * t + .5) + .25 * np.sin(TAU * 165 * t + 1.2)) * (0.55 + 0.45 * shape)
    thump = pnoise(n, rng, band(40, 180, 2)) * shape ** 2
    flow = pnoise(n, rng, lambda f: band(250, 3000, 2)(f) * tilt(0.4)(f)) * (0.75 + 0.25 * ctrl(n, rng, 5))
    pipe = pnoise(n, rng, lambda f: reson(430, 25)(f) + 0.6 * reson(1130, 30)(f) + 0.4 * reson(1890, 35)(f))
    pipe *= 0.7 + 0.3 * ctrl(n, rng, 2)
    hiss = pnoise(n, rng, band(5000, 12000, 2)) * (0.8 + 0.2 * ctrl(n, rng, 3))
    bub = np.zeros(n)
    for i in range(7):
        m = n_of(0.09)
        tb = tt(m)
        f = rng.uniform(220, 420)
        b = np.sin(TAU * np.cumsum(f * (1 + 0.5 * tb / 0.09)) / SR) * perc(m, 0.004, 0.02)
        place(bub, b, rng.uniform(0, 4.0), rng.uniform(0.4, 1.0), wrap=True)
    y = (0.42 * pump / rms(pump) + 0.4 * thump / rms(thump) + 0.5 * flow / rms(flow) + 0.4 * pipe / rms(pipe)
         + 0.07 * hiss + 0.12 * bub)
    y = cfilt(y, band(30, 12000, 2))
    save("A_Fuel_Loop.wav", finish(y, -9, loop=True))


# ------------------------------------------------------------------ launch
def make_launch():
    rng = np.random.default_rng(1414)
    n = n_of(14.0)
    t = tt(n)
    ign = 0.45
    tl = np.clip(t - ign, 0, None)
    build = np.where(t >= ign, 0.18 + 0.82 * (1 - np.exp(-tl / 1.3)), 0.0)
    build *= np.clip(tl / 0.02, 0, 1)
    rec = np.clip(t - 8.0, 0, None)
    recede = np.exp(-rec / 2.0) * (0.5 + 0.5 * np.cos(np.pi * np.clip(rec / 6.0, 0, 1)))
    dark = np.clip(rec / 5.0, 0, 1) ** 0.7
    wob = ctrl(n, rng, 0.7, 0.85, 1.0)

    rumble = pnoise(n, rng, lambda f: band(18, 110, 2)(f) * tilt(0.5)(f))
    rumble *= 0.75 + 0.25 * ctrl(n, rng, 3)
    chans = []
    for c in range(2):
        roar = pnoise(n, rng, lambda f: band(90, 1600, 2)(f) * tilt(0.5)(f)) * (0.7 + 0.3 * ctrl(n, rng, 6))
        ck = pnoise(n, rng, band(600, 5500, 2)) * ctrl(n, rng, 45) ** 4
        ck = ck / rms(ck)
        shocks = cfilt(sparse(n, rng, 140, 4.0), band(300, 4000, 1))
        shocks = shocks / rms(shocks)
        hiss = pnoise(n, rng, band(3000, 9000, 2))
        bright = 0.8 * roar + 0.33 * ck + 0.3 * shocks + 0.10 * hiss
        dull = cfilt(bright, band(None, 420, 2))
        chans.append(bright * (1 - dark) + 1.6 * dull * dark)
    body = np.stack(chans, axis=1)
    # the rumble lingers longer than the roar while the rocket recedes
    rum_env = build * np.exp(-rec / 3.2) * (0.5 + 0.5 * np.cos(np.pi * np.clip(rec / 6.0, 0, 1)))
    y = body * (build * recede * wob)[:, None] + (1.0 * rumble * rum_env)[:, None]
    # a sub swell that keeps growing for a few seconds after ignition: the power coming up
    swell = np.clip(tl / 3.0, 0, 1) ** 1.5 * rum_env
    sub = np.sin(TAU * np.cumsum(34.0 + 12.0 * np.clip(tl / 4.0, 0, 1)) / SR) * swell
    y += (0.55 * sub / (rms(sub) + 1e-9) * rms(rumble * rum_env))[:, None]

    # pre-ignition valves + ignition crack
    m = n_of(ign)
    pre = pnoise(m, rng, band(2500, 9000, 2)) * np.linspace(0, 1, m) ** 2 * 0.10
    one = np.zeros(n)
    place(one, pre, 0.0)
    place(one, modal(0.05, [(1700, 1, .008), (3100, .5, .005), (350, .8, .015)]), 0.12, 0.25)
    place(one, modal(0.05, [(1500, 1, .008), (2800, .5, .005), (300, .8, .015)]), 0.30, 0.25)
    place(one, burst(0.3, rng, 150, 8000, 0.0005, 0.035, 1), ign, 2.2)
    place(one, modal(0.9, [(42, 1, .28), (75, .6, .16), (131, .3, .08)], a=0.002), ign, 1.6)
    place(one, burst(0.2, rng, 200, 5000, 0.0005, 0.025, 1), ign + 0.13, 1.0)
    y += pan(one, 0.5) * np.sqrt(2)
    y = sat(y / np.percentile(np.abs(y), 99.9) * 0.9, 1.3)
    wet = reverb(y, 1.2, rng, 100, 2500, 0.02)
    y = lp(y + 0.15 * wet / (rms(wet) + 1e-9) * rms(y), 6500, 1)
    save("A_Launch.wav", finish(y, -3, fin=0.005, fout=0.6))


def make_breath():
    """Breathing inside the helmet, one calm cycle, seamless: in through the nose, out a little longer.
    The game raises its pitch and level with effort."""
    rng = np.random.default_rng(4242)
    n = n_of(4.0)
    t = tt(n)
    def hump_at(t0, t1, power):
        x = np.clip((t - t0) / (t1 - t0), 0, 1)
        return np.sin(np.pi * x) ** power
    inhale = pnoise(n, rng, band(450, 2600, 2)) * hump_at(0.15, 1.45, 1.6)
    exhale = pnoise(n, rng, band(220, 1500, 2)) * hump_at(1.75, 3.65, 1.3)
    y = 0.8 * inhale / (rms(inhale) + 1e-9) + 1.0 * exhale / (rms(exhale) + 1e-9)
    y = y + 0.12 * reverb(y, 0.25, rng, 300, 4000, 0.004, wrap=True)  # the small space inside the helmet
    save("A_Breath_Loop.wav", finish(y, -12, loop=True, fin=0.0, fout=0.0))


def make_handoff():
    """Development only: the test run is over, the game is yours. Three soft pops, then a rising three-note chime."""
    rng = np.random.default_rng(3141)
    n = n_of(2.4)
    y = np.zeros(n)
    for k, t0 in enumerate((0.0, 0.12, 0.26)):
        place(y, burst(0.08, rng, 700, 6000, 0.0005, 0.02, 1), t0, 0.35)
        place(y, modal(0.25, [(900 + 260 * k, 1.0, 0.05), (2300 + 400 * k, 0.4, 0.03)]), t0, 0.2)
    for k, f in enumerate((midi(76), midi(80), midi(83))):
        place(y, bell(f, 0.8, rng)[:n_of(1.8)], 0.35 + 0.16 * k, 0.5)
    y = y + 0.2 * reverb(y, 0.9, rng, 300, 8000, 0.01)
    save("A_Handoff.wav", finish(y, -8, fout=0.4))


def make_clang():
    """A piece of the ship landing on the sand: a dull thump, a short metal ring, one small bounce, sand."""
    rng = np.random.default_rng(2211)
    n = n_of(1.3)
    y = np.zeros(n)
    place(y, modal(0.5, [(58, 1.0, 0.09), (97, 0.6, 0.06), (171, 0.35, 0.04)], a=0.002), 0.0, 1.0)
    ring = modal(0.9, [(412, 1.0, 0.28), (987, 0.7, 0.2), (1633, 0.45, 0.14), (2471, 0.3, 0.09), (3390, 0.15, 0.05)])
    place(y, ring, 0.004, 0.45)
    place(y, burst(0.35, rng, 400, 7000, 0.001, 0.09), 0.0, 0.35)
    bounce = modal(0.5, [(455, 1.0, 0.12), (1090, 0.6, 0.08), (1790, 0.35, 0.05)])
    place(y, bounce, 0.21, 0.22)
    place(y, modal(0.2, [(66, 1.0, 0.05), (120, 0.5, 0.03)], a=0.002), 0.21, 0.35)
    place(y, burst(0.2, rng, 600, 6000, 0.001, 0.05), 0.21, 0.15)
    y = y + 0.2 * reverb(y, 0.6, rng, 150, 4000, 0.01)
    save("A_Clang.wav", finish(y, -5, fout=0.15))


# ------------------------------------------------------------------- radio
def make_radio():
    rng = np.random.default_rng(1515)
    n = n_of(6.0)
    hiss = pnoise(n, rng, lambda f: band(350, 3200, 3)(f) * (1 + 2 * reson(1800, 4)(f)))
    env = 0.55 + 0.45 * ctrl(n, rng, 3)
    s = ctrl(n, rng, 1.2)
    gate = np.clip((s - 0.72) / 0.1, 0, 1)
    gate = gate * gate * (3 - 2 * gate)
    env *= 1 + 0.8 * gate
    crackle = cfilt(sparse(n, rng, 18, 3.0), band(600, 3000, 2))
    crackle /= np.max(np.abs(crackle))
    warble = pnoise(n, rng, reson(2350, 120)) * ctrl(n, rng, 0.8) ** 2
    y = hiss * env + 1.2 * crackle + 0.25 * warble
    for t0, u in ((1.3, 1.0), (3.7, 0.8), (4.9, 1.2)):
        c = modal(0.03, [(900 * u, 1, .004), (1900 * u, .5, .003)])
        place(y, c, t0, 2.5, wrap=True)
    y = cfilt(y, band(300, 3400, 3))
    save("A_Radio_Static.wav", finish(y, -14, loop=True))


def make_ops():
    """Robots, storm, landing, digging, hitching, the voice links, the lamp, placing, the refinery."""
    rng = np.random.default_rng(2033)

    # Robot on the move: electric drive whine over track rumble (loop).
    n = n_of(3.0)
    t = tt(n)
    whine = np.sin(TAU * 310 * t + 2.0 * np.sin(TAU * 3 * t)) + 0.5 * np.sin(TAU * 620 * t + 1.0) + 0.25 * np.sin(TAU * 930 * t)
    whine *= 0.75 + 0.25 * np.sin(TAU * 9 * t) ** 2
    rumble = pnoise(n, rng, band(50, 300, 2)) * (0.7 + 0.3 * np.sin(TAU * 12 * t) ** 2)
    clat = cfilt(sparse(n, rng, 40, 2.0), band(900, 4000, 2))
    y = 0.35 * whine / rms(whine) + 0.5 * rumble + 0.6 * clat / (np.max(np.abs(clat)) + 1e-9)
    save("A_Robot_Loop.wav", finish(cfilt(y, band(60, 9000, 2)), -12, loop=True))

    # Robot at work: a ratchet, servo moves and the hiss of a weld (loop).
    n = n_of(4.0)
    y = np.zeros(n)
    for k in range(14):
        c = modal(0.05, [(1500 + 120 * (k % 3), 1, .008), (3300, .5, .005), (5200, .3, .003)])
        place(y, c, 0.2 + 0.085 * k, 0.6, wrap=True)
    for t0, f0, f1 in ((1.6, 240, 520), (2.2, 520, 300), (3.1, 300, 640)):
        m = n_of(0.45)
        tm = tt(m)
        sweep_f = f0 + (f1 - f0) * (tm / 0.45)
        s = np.sin(TAU * np.cumsum(sweep_f) / SR) * hump(m, 0.6)
        place(y, s + 0.4 * np.sin(2 * TAU * np.cumsum(sweep_f) / SR) * hump(m, 0.6), t0, 0.35, wrap=True)
    weld = pnoise(n, rng, band(2500, 9000, 2)) * np.clip(np.sin(TAU * 0.5 * tt(n) + 2.2), 0, 1) ** 2 * (0.6 + 0.4 * ctrl(n, rng, 30))
    y = y + 0.22 * weld
    save("A_Robot_Work.wav", finish(cfilt(y, band(150, 10000, 2)), -11, loop=True))

    # A robot joins the network: three soft rising mallet notes.
    n = n_of(1.3)
    y = np.zeros(n)
    for i, m_ in enumerate((69, 76, 81)):
        place(y, mallet(midi(m_), 0.9, rng, 0.8), 0.12 * i, 0.8 - 0.1 * i)
    y = y + 0.3 * reverb(y, 0.9, rng, 400, 6000)
    save("A_Robot_Online.wav", finish(y, -6, fout=0.3))

    # Dust storm: wind that swells and thins, grit on the helmet (loop).
    n = n_of(9.0)
    low = pnoise(n, rng, lambda f: band(60, 500, 2)(f) * tilt(0.6)(f)) * (0.55 + 0.45 * ctrl(n, rng, 0.5))
    mid = pnoise(n, rng, lambda f: band(300, 2400, 2)(f) * (1 + 1.5 * reson(700, 3)(f))) * ctrl(n, rng, 0.8, 0.2, 1.0) ** 1.5
    howl = pnoise(n, rng, reson(520, 30)) * ctrl(n, rng, 0.4) ** 3 + pnoise(n, rng, reson(790, 40)) * ctrl(n, rng, 0.3) ** 3
    grit = cfilt(sparse(n, rng, 260, 4.0), band(2500, 9000, 2)) * (0.4 + 0.6 * ctrl(n, rng, 0.7))
    y = 0.8 * low / rms(low) + 0.7 * mid / rms(mid) + 0.35 * howl / rms(howl) + 2.2 * grit
    save("A_Storm_Loop.wav", finish(cfilt(y, band(50, 9000, 2)), -9, loop=True))

    # Landing after a hop: a soft boot thud in sand.
    n = n_of(0.35)
    thud = modal(0.3, [(62, 1, .06), (95, .6, .04), (140, .3, .025)])
    sand = burst(0.3, rng, 500, 3500, 0.004, 0.05)
    y = np.zeros(n)
    place(y, thud, 0.0, 1.0)
    place(y, sand, 0.005, 0.35)
    save("A_Land.wav", finish(y, -7, fout=0.08))

    # Something pulled out of the sand: a scrape, grains falling back.
    n = n_of(1.0)
    scrape = pnoise(n, rng, lambda f: band(700, 5000, 2)(f) * tilt(0.3)(f)) * perc(n, 0.12, 0.28) * (0.6 + 0.4 * ctrl(n, rng, 25))
    fall = cfilt(sparse(n, rng, 500, 3.0), band(1800, 8000, 2)) * perc(n, 0.3, 0.3)
    low = modal(0.5, [(110, 1, .09), (170, .5, .06)])
    y = scrape + 3.0 * fall
    place(y, low, 0.02, 0.9)
    save("A_Unearth.wav", finish(y, -5, fout=0.2))

    # Hitch / coupling: a heavy steel clank and its latch.
    n = n_of(0.9)
    y = np.zeros(n)
    place(y, modal(0.8, [(190, 1, .12), (430, .8, .09), (1120, .5, .05), (2350, .35, .03), (3900, .2, .02)]), 0.0, 1.0)
    place(y, modal(0.3, [(900, 1, .03), (2100, .6, .02), (4300, .3, .012)]), 0.16, 0.55)
    place(y, burst(0.2, rng, 200, 2500, 0.002, 0.03), 0.0, 0.5)
    y = y + 0.15 * reverb(y, 0.5, rng, 300, 5000)
    save("A_Hitch.wav", finish(y, -4, fout=0.2))

    # Radio opening: squelch burst and a short carrier tick.
    n = n_of(0.32)
    sq = pnoise(n, rng, band(500, 3200, 3)) * perc(n, 0.003, 0.07)
    tick = modal(0.08, [(1250, 1, .012), (2500, .4, .008)])
    y = sq.copy()
    place(y, tick, 0.0, 0.9)
    save("A_Radio_In.wav", finish(bp(y, 350, 3400), -9, fout=0.08))

    # Orbit link opening: two clean descending data tones with a little air.
    n = n_of(0.7)
    y = np.zeros(n)
    for i, f in enumerate((1760, 1320)):
        m = n_of(0.22)
        tm = tt(m)
        place(y, (np.sin(TAU * f * tm) + 0.3 * np.sin(TAU * 2 * f * tm)) * hump(m, 0.5) * np.exp(-tm / 0.12), 0.13 * i, 0.7)
    y = y + 0.35 * reverb(y, 0.7, rng, 800, 7000)
    save("A_Orbit_In.wav", finish(y, -10, fout=0.25))

    # Helmet lamp switch: a small firm click.
    n = n_of(0.12)
    y = np.zeros(n)
    place(y, modal(0.06, [(2600, 1, .006), (4700, .6, .004), (880, .5, .012)]), 0.0, 1.0)
    place(y, modal(0.05, [(3100, .7, .005), (1500, .4, .008)]), 0.035, 0.6)
    save("A_Lamp.wav", finish(y, -9, fout=0.03))

    # A place confirmed: a low stamp and a bright rising pair.
    n = n_of(0.9)
    y = np.zeros(n)
    place(y, modal(0.4, [(98, 1, .09), (196, .5, .06)]), 0.0, 0.9)
    place(y, mallet(midi(74), 0.6, rng, 1.0), 0.03, 0.6)
    place(y, mallet(midi(81), 0.7, rng, 1.0), 0.14, 0.6)
    y = y + 0.25 * reverb(y, 0.7, rng, 400, 7000)
    save("A_Place.wav", finish(y, -5, fout=0.25))

    # Refinery at work: compressor hum, a slow pump, gas in pipes (loop).
    n = n_of(5.0)
    t = tt(n)
    hum = np.sin(TAU * 48 * t) + 0.6 * np.sin(TAU * 96 * t + 0.4) + 0.35 * np.sin(TAU * 144 * t + 1.1) + 0.2 * np.sin(TAU * 240 * t)
    pump = pnoise(n, rng, band(60, 400, 2)) * (0.4 + 0.6 * np.sin(TAU * 0.8 * t) ** 4)
    gas = pnoise(n, rng, lambda f: band(900, 6000, 2)(f) * (1 + 2 * reson(2100, 8)(f))) * (0.5 + 0.5 * ctrl(n, rng, 1.5))
    ring_ = pnoise(n, rng, lambda f: reson(310, 40)(f) + 0.6 * reson(745, 50)(f)) * (0.6 + 0.4 * ctrl(n, rng, 1.0))
    y = 0.5 * hum / rms(hum) + 0.5 * pump / rms(pump) + 0.2 * gas / rms(gas) + 0.3 * ring_ / rms(ring_)
    save("A_Refinery_Loop.wav", finish(cfilt(y, band(35, 9000, 2)), -10, loop=True))


# ------------------------------------------------- ambience, layer 2 (Docs/BANDE-SON.md, section 3 and 4)
def make_gusts():
    """Gusts that rise over the constant wind, and sand that hits the visor while they pass (two files each)."""
    for i in range(3):
        rng = np.random.default_rng(5100 + i)
        dur = 5.5 + 1.5 * i
        n = n_of(dur)
        t = tt(n)
        env = np.clip(t / (dur * 0.42), 0, 1) ** 1.8 * np.clip((dur - t) / (dur * 0.5), 0, 1) ** 1.3
        env *= 0.8 + 0.2 * ctrl(n, rng, 3.0)
        pos = ctrl(n, rng, 0.6) * 3
        w = rng.standard_normal(n)
        body = bank_sweep(w, [160, 260, 420, 650], 1.6, pos)
        roar = cfilt(w, lambda f: band(30, 180, 2)(f))
        y = 0.9 * body / rms(body) + 0.6 * roar / rms(roar)
        y = y * env
        save(f"A_Amb_Gust_{i + 1}.wav", finish(y, -8, fin=0.3, fout=0.8))
        # The visor: grains that tick close, louder at the top of the gust.
        grains = sparse(n, rng, 220, 3.5) * env ** 2
        tick_ir = modal(0.012, [(3200, 1, .0015), (5400, .5, .001), (1900, .4, .002)])
        y = signal.fftconvolve(grains, tick_ir)[:n] + 0.15 * pnoise(n, rng, band(2500, 8000, 2)) * env ** 3
        save(f"A_Helmet_Sand_{i + 1}.wav", finish(y, -14, fin=0.3, fout=0.6))


def make_beds():
    """Places that can be heard: the hub hums, the panels and batteries crackle, the tunnel machine works far off."""
    rng = np.random.default_rng(5200)
    n = n_of(12.0)
    t = tt(n)
    # Hub: ventilation, a 50 Hz-ish transformer hum with slow beating, a pump that comes and goes.
    hum = (np.sin(TAU * 50 * t) + 0.7 * np.sin(TAU * 100 * t + 0.5) + 0.25 * np.sin(TAU * 150.5 * t)
           + 0.2 * np.sin(TAU * 200 * t + 1.3) + 0.12 * np.sin(TAU * 300.25 * t))
    vent = pnoise(n, rng, lambda f: band(80, 1400, 2)(f) * (1 + 1.2 * reson(240, 4)(f)))
    pump = pnoise(n, rng, band(60, 300, 2)) * (0.5 + 0.5 * np.sin(TAU * (1.0 / 6.0) * t) ** 2)
    y = 0.6 * hum / rms(hum) + 0.55 * vent / rms(vent) + 0.35 * pump / rms(pump)
    save("A_Amb_Hub.wav", finish(cfilt(y, band(35, 4000, 2)), -12, loop=True))
    # Panels and batteries: a thin inverter whine and a light, irregular crackle.
    whine = np.sin(TAU * 1180 * t + 0.3 * np.sin(TAU * 0.4 * t)) * 0.4 + np.sin(TAU * 2360 * t) * 0.15
    buzz = np.sign(np.sin(TAU * 100 * t)) * 0.5
    buzz = cfilt(buzz, band(200, 3000, 2))
    crackle = cfilt(sparse(n, rng, 40, 5.0) * (0.3 + 0.7 * ctrl(n, rng, 0.5) ** 2), band(1500, 9000, 2))
    y = 0.3 * whine / rms(whine) + 0.4 * buzz / rms(buzz) + 4.0 * crackle
    save("A_Amb_Electric.wav", finish(y, -14, loop=True))
    # Tunnel machine at work, far away: a low grind, slow knocks, a cutter that turns.
    grind = pnoise(n, rng, lambda f: band(40, 600, 2)(f) * tilt(0.7)(f)) * (0.6 + 0.4 * ctrl(n, rng, 0.3))
    turn = pnoise(n, rng, lambda f: reson(85, 12)(f) + 0.5 * reson(170, 15)(f)) * (0.6 + 0.4 * np.sin(TAU * 0.5 * t) ** 2)
    knocks = np.zeros(n)
    for k in range(8):
        place(knocks, modal(0.4, [(70, 1, .12), (190, .4, .06), (410, .2, .03)]), 0.4 + 1.5 * k + 0.2 * rng.uniform(), 0.8, wrap=True)
    y = 0.7 * grind / rms(grind) + 0.5 * turn / rms(turn) + 0.5 * knocks / (rms(knocks) + 1e-9)
    y = y + 0.4 * reverb(y, 1.2, rng, 60, 1500, 0.02, wrap=True)
    save("A_Amb_Machines.wav", finish(cfilt(y, band(30, 2500, 2)), -10, loop=True))


def make_whistle():
    """Storm: the wind finds the joints of the helmet and whistles there (loop; the game raises it with the storm)."""
    rng = np.random.default_rng(5300)
    n = n_of(10.0)
    a = pnoise(n, rng, reson(1240, 60)) * ctrl(n, rng, 0.5) ** 2
    b = pnoise(n, rng, reson(1870, 80)) * ctrl(n, rng, 0.4) ** 3
    c = pnoise(n, rng, reson(960, 45)) * ctrl(n, rng, 0.3) ** 2
    air = pnoise(n, rng, band(700, 3000, 2)) * ctrl(n, rng, 0.8, 0.2, 1.0)
    y = a / rms(a) + 0.7 * b / rms(b) + 0.6 * c / rms(c) + 0.35 * air / rms(air)
    save("A_Helmet_Whistle.wav", finish(y, -14, loop=True))


def make_breaths():
    """Breaths in the helmet, one-shots so the game sets the pace: three calm and three hard of each, in and out.

    Brief 3.3, section 17: the old ones were coloured noise under a slow sine swell, which reads as surf or steps.
    What makes a breath a breath, and what this builds instead:
    - the shape of the mouth or the nose: air noise through formants (a vocal tract), not one smooth band;
    - the grain of the air: a fast, irregular flutter (turbulence), not a smooth swell;
    - two different gestures: the inhale builds and stops short, the exhale starts at once and dies away;
    - the inside of a closed helmet: a few very early reflections (a bowl) and a close, intimate low end.
    Calm: in through the nose (bright, thin), out through a relaxed mouth (a soft "hhh"). Hard: through the mouth
    both ways, open "haa", a catch at the start of the gasp, a little voice at the end of the push."""
    def formants(parts, lo, hi):
        def s(f):
            g = 0.25 * band(lo, hi, 2)(f)
            for f0, q, a in parts:
                g = g + a * reson(f0, q)(f) * band(lo, hi, 2)(f)
            return g
        return s

    def envelope(t, d, io, hard):
        x = np.clip(t / d, 0, 1)
        if io == "In":
            # the air speeds up as the lungs fill, then the inhale stops short
            rise = np.clip(x / (0.16 if hard else 0.28), 0, 1)
            rise = rise * rise * (3 - 2 * rise)
            fall = np.clip((1 - x) / (0.10 if hard else 0.14), 0, 1)
            return rise * fall * (0.7 + 0.3 * x)
        # the exhale is there at once, then empties
        rise = np.clip(x / (0.05 if hard else 0.08), 0, 1)
        return np.sin(0.5 * np.pi * rise) * (1 - x) ** (1.1 if hard else 1.6)

    shapes = {
        ("", "In"): ([(2400, 3.0, 1.0), (3900, 4.0, 0.8), (6200, 3.0, 0.5)], 900, 9000),     # the nose: thin, bright hiss
        ("", "Out"): ([(520, 4.0, 0.9), (1450, 5.0, 1.0), (2550, 6.0, 0.6)], 180, 6000),     # a relaxed mouth, "hhh"
        ("Hard", "In"): ([(780, 4.0, 0.9), (1250, 5.0, 1.0), (2700, 5.0, 0.8), (4300, 3.0, 0.5)], 250, 9500),
        ("Hard", "Out"): ([(720, 4.5, 1.0), (1200, 5.0, 1.0), (2500, 6.0, 0.7)], 150, 7000),
    }
    for kind, (seed, din, dout) in {"": (5400, 1.15, 1.55), "Hard": (5500, 0.58, 0.72)}.items():
        hard = kind == "Hard"
        for i in range(3):
            rng = np.random.default_rng(seed + i)
            for io, d in (("In", din), ("Out", dout)):
                d = d * (0.92 + 0.16 * rng.uniform())
                n = n_of(d)
                t = tt(n)
                parts, lo, hi = shapes[(kind, io)]
                parts = [(f0 * (0.95 + 0.1 * rng.uniform()), q, a) for f0, q, a in parts]
                y = pnoise(n, rng, formants(parts, lo, hi))
                # the inhale brightens as the air speeds up: a brighter copy faded in
                if io == "In":
                    y = y * (1 - 0.5 * t / d) + 0.5 * (t / d) * pnoise(n, rng, band(2500, hi, 2))
                # the grain of the air: fast, irregular, never a swell
                grain = pnoise(n, rng, band(8, 45, 2))
                y = y * (1 + (0.28 if hard else 0.2) * grain)
                y = y * envelope(t, d, io, hard)
                if hard and io == "In":
                    # the catch at the start of a gasp
                    y = y + place_burst(n, rng)
                if hard and io == "Out":
                    f0 = 125 * (1 + 0.05 * rng.uniform())
                    v = sat(np.sin(TAU * f0 * t + 0.5 * np.sin(TAU * 6 * t)), 3.0)
                    v = cfilt(v, formants(parts, 120, 3000)) / (rms(v) + 1e-9)
                    tail = np.clip((t / d - 0.35) / 0.3, 0, 1) * np.clip((1 - t / d) / 0.15, 0, 1)
                    y = y + 0.1 * v * tail * rms(y)
                # inside the closed helmet: a bowl of early reflections, a close low end, a very short room
                bowl = y.copy()
                for ms, g in ((1.1, 0.35), (2.3, 0.25), (3.7, 0.15)):
                    k = n_of(ms / 1000.0)
                    bowl[k:] += g * y[:-k]
                y = bowl + 0.35 * lp(y, 380, 2)
                y = y + 0.08 * reverb(y, 0.12, rng, 300, 5000, 0.002)
                peak = (-12 if not hard else -9) - (0 if io == "Out" else 1.5)
                save(f"A_Breath_{kind}{io}_{i + 1}.wav", finish(y, peak, fin=0.004, fout=0.05))


def place_burst(n, rng):
    """A short catch of air at the very start of a gasp."""
    y = np.zeros(n)
    place(y, burst(0.035, rng, 1200, 6000, 0.001, 0.009), 0.0)
    return 0.6 * y


# -------------------------------------------- interface and objects, layer 3 (Docs/BANDE-SON.md, sections 4 and 6)
def make_ui3():
    """The same family as the click and the Comp chime: soft mallets and short wooden thocks, nothing harsh."""
    rng = np.random.default_rng(6100)
    # Error: two low, muted thocks going down. Says "not here" without scolding.
    n = n_of(0.34)
    y = np.zeros(n)
    for i, (f, g) in enumerate(((330, 1.0), (262, 0.8))):
        th = modal(0.16, [(f, 0.9, 0.025), (f * 2.2, 0.4, 0.015), (f * 0.5, 0.6, 0.03)])
        th[: n_of(0.01)] += 0.3 * burst(0.01, rng, 600, 3000, 0.0004, 0.002)
        place(y, th, 0.01 + 0.13 * i, g)
    y = lp(y, 2600) + 0.2 * reverb(y, 0.15, rng, 300, 3000, 0.002)
    save("A_UI_Error.wav", finish(y, -10, fout=0.06))
    # Comp close: the opening chime turned around, softer and shorter.
    n = n_of(0.42)
    y = np.zeros(n)
    place(y, mallet(987.8, 0.3, rng, 0.6), 0.005, 0.7)
    place(y, mallet(659.3, 0.34, rng, 0.6), 0.1, 0.6)
    y = lp(y, 5000) + 0.35 * reverb(y, 0.35, rng, 400, 7000, 0.005)
    save("A_Comp_Close.wav", finish(y, -10, fout=0.12))
    # Comp confirm: one bright mallet with its fifth, short.
    n = n_of(0.36)
    y = np.zeros(n)
    place(y, mallet(1318.5, 0.3, rng, 0.8), 0.004, 0.8)
    place(y, mallet(1975.5, 0.25, rng, 0.5), 0.05, 0.35)
    y = y + 0.3 * reverb(y, 0.3, rng, 500, 8000, 0.004)
    save("A_Comp_Confirm.wav", finish(y, -9, fout=0.1))
    # Plug: a connector that seats (two clicks, metal), then a small breath of current.
    n = n_of(0.5)
    y = np.zeros(n)
    place(y, modal(0.06, [(2400, 1, 0.006), (3700, 0.6, 0.004), (5200, 0.3, 0.003), (520, 0.6, 0.012)]), 0.005, 0.8)
    place(y, burst(0.012, rng, 2000, 8000, 0.0003, 0.002), 0.005, 0.5)
    place(y, modal(0.08, [(1650, 1, 0.01), (2950, 0.5, 0.008), (380, 0.9, 0.02)]), 0.06, 1.0)
    m = n_of(0.35)
    t = tt(m)
    zap = pnoise(m, rng, lambda f: band(900, 6000, 2)(f) * (1 + 2 * reson(3100, 6)(f))) * np.exp(-t / 0.08) * (0.5 + 0.5 * np.sin(TAU * 100 * t) ** 2)
    zap += 0.4 * np.sin(TAU * 100 * t) * np.exp(-t / 0.12) + 0.2 * np.sin(TAU * 200 * t) * np.exp(-t / 0.1)
    zap += cfilt(sparse(m, rng, 300, 4.0), band(2000, 9000, 2)) * np.exp(-t / 0.06) * 3
    place(y, zap * perc(m, 0.01, 1.0), 0.09, 0.45)
    y = y + 0.15 * reverb(y, 0.12, rng, 300, 7000, 0.002)
    save("A_Plug.wav", finish(y, -6, fout=0.06))
    # Build done: a short rising motif on the mallets over a soft lock; the same voice as the Comp.
    n = n_of(1.4)
    y = np.zeros(n)
    place(y, modal(0.25, [(112, 1.0, 0.05), (690, 0.4, 0.03), (1340, 0.3, 0.02)]), 0.0, 0.6)
    for i, (f, g) in enumerate(((523.3, 0.8), (659.3, 0.8), (784.0, 0.85), (1046.5, 0.9))):
        place(y, mallet(f, 0.9 if i == 3 else 0.5, rng, 0.8), 0.08 + 0.11 * i, g)
    y = y + 0.45 * reverb(y, 0.8, rng, 300, 7000, 0.008)
    save("A_Build_Done.wav", finish(y, -5, fout=0.35))
    # Suit low: a discreet pair of soft beeps, rounded, under the voice of the Comp.
    n = n_of(0.6)
    y = np.zeros(n)
    for i in range(2):
        m = n_of(0.16)
        t = tt(m)
        b = (np.sin(TAU * 988 * t) + 0.25 * np.sin(TAU * 1976 * t)) * np.sin(np.pi * np.clip(t / 0.16, 0, 1)) ** 2
        place(y, b, 0.02 + 0.22 * i, 1.0 - 0.15 * i)
    y = lp(y, 3500) + 0.25 * reverb(y, 0.2, rng, 400, 4000, 0.003)
    save("A_Suit_Low.wav", finish(y, -14, fout=0.08))
    # Visor: lock (latch, then the seal hisses shut) and open (unlatch, the air goes out, then quiet).
    for name, rev in (("A_Visor_Lock", False), ("A_Visor_Open", True)):
        n = n_of(0.9)
        y = np.zeros(n)
        m = n_of(0.5)
        t = tt(m)
        hiss_env = (np.exp(-t / 0.12) if rev else np.clip(t / 0.25, 0, 1) ** 2 * np.exp(-np.clip(t - 0.25, 0, None) / 0.05))
        hiss = pnoise(m, rng, lambda f: band(1500, 9000, 2)(f) * (1 + reson(4200, 4)(f))) * hiss_env
        latch = modal(0.12, [(1450, 1, 0.012), (2600, 0.6, 0.009), (310, 0.9, 0.025), (4100, 0.3, 0.005)])
        servo = np.sin(TAU * np.cumsum(np.linspace(380, 520, n_of(0.18)) if not rev else np.linspace(520, 380, n_of(0.18))) / SR)
        servo = cfilt(sat(servo, 2.0), band(300, 3000, 2)) * hump(n_of(0.18), 0.8)
        if rev:
            place(y, latch, 0.0, 0.9)
            place(y, servo, 0.04, 0.25)
            place(y, hiss, 0.08, 0.6)
        else:
            place(y, servo, 0.0, 0.25)
            place(y, hiss, 0.05, 0.5)
            place(y, latch, 0.3, 1.0)
        y = y + 0.15 * reverb(y, 0.15, rng, 300, 6000, 0.002)
        save(name + ".wav", finish(y, -9, fout=0.1))


def make_feet():
    """Steps on rock (harder, a click under the crunch) and on metal (a dull ring felt through the boot),
    and the suit moving hard: fabric, a joint that creaks, a small servo."""
    for i in range(3):
        rng = np.random.default_rng(6200 + i)
        n = n_of(0.3)
        y = np.zeros(n)
        place(y, modal(0.1, [(rng.uniform(900, 1300), 0.6, 0.008), (rng.uniform(2100, 2800), 0.4, 0.005), (rng.uniform(140, 200), 1.0, 0.02)]), 0.0, 1.0)
        place(y, burst(0.06, rng, 600, 3500, 0.001, 0.012), 0.0, 0.9)
        place(y, burst(0.05, rng, 800, 4000, 0.001, 0.01), rng.uniform(0.05, 0.08), 0.3)
        m = n_of(0.15)
        place(y, np.sin(TAU * np.cumsum(np.full(m, rng.uniform(70, 85))) / SR) * perc(m, 0.002, 0.035), 0.0, 0.35)
        y = lp(y, 2800)
        save(f"A_StepRock_{i + 1}.wav", finish(y, -7, fout=0.04))
        rng = np.random.default_rng(6300 + i)
        u = rng.uniform(0.94, 1.06)
        y = np.zeros(n)
        place(y, modal(0.28, [(95 * u, 1.0, 0.06), (340 * u, 0.5, 0.05), (612 * u, 0.4, 0.07), (1180 * u, 0.25, 0.05), (2050 * u, 0.12, 0.03)]), 0.0, 1.0)
        place(y, burst(0.03, rng, 500, 3000, 0.0006, 0.006), 0.0, 0.4)
        y = lp(y, 2400)
        save(f"A_StepMetal_{i + 1}.wav", finish(y, -7, fout=0.06))
        rng = np.random.default_rng(6400 + i)
        n = n_of(0.55)
        t = tt(n)
        y = np.zeros(n)
        cloth = pnoise(n, rng, band(600, 5000, 2)) * (0.5 + 0.5 * ctrl(n, rng, 25)) * hump(n, 1.5)
        y += 0.5 * cloth
        m = n_of(0.22)
        fcv = np.linspace(rng.uniform(35, 45), rng.uniform(22, 30), m)
        creak = signal.fftconvolve(pulse_train(m, fcv, rng), modal(0.03, [(780, 1, .006), (1650, .6, .004)]))[:m] * hump(m, 0.7)
        place(y, creak, rng.uniform(0.1, 0.2), 0.8)
        sv = n_of(0.2)
        servo = cfilt(sat(np.sin(TAU * np.cumsum(np.linspace(600, 760, sv)) / SR), 2.0), band(400, 3000, 2)) * hump(sv, 1.0)
        place(y, servo, rng.uniform(0.05, 0.25), 0.15)
        y = lp(y, 4500)
        save(f"A_Suit_Move_{i + 1}.wav", finish(y, -13, fin=0.02, fout=0.08))


# ------------------------------------------------------ truck and machines, layer 4 (Docs/BANDE-SON.md, section 5)
def make_truck2():
    """What the truck does besides its motor: the road under the wheels, the springs, the door, the belt,
    the brake, the reverse beep, the trailer chain."""
    rng = np.random.default_rng(7100)
    # Road: tyres on gravel and the suspension working (loop; the game sets level and pitch from the speed).
    n = n_of(6.0)
    t = tt(n)
    tyre = pnoise(n, rng, lambda f: band(60, 900, 2)(f) * tilt(0.4)(f)) * (0.7 + 0.3 * ctrl(n, rng, 3))
    pebbles = cfilt(sparse(n, rng, 90, 2.5), lambda f: band(500, 4000, 2)(f) * (1 + reson(1400, 3)(f)))
    springs = np.zeros(n)
    for k in range(10):
        u = rng.uniform(0.85, 1.15)
        place(springs, modal(0.2, [(60 * u, 1, 0.05), (140 * u, 0.5, 0.04), (420 * u, 0.2, 0.02)]), rng.uniform(0, 6.0), rng.uniform(0.3, 0.8), wrap=True)
    y = 0.8 * tyre / rms(tyre) + 0.5 * pebbles / (rms(pebbles) + 1e-9) + 0.5 * springs / (rms(springs) + 1e-9)
    save("A_Truck_Road.wav", finish(cfilt(y, band(35, 5000, 2)), -10, loop=True))
    # Bumps: the suspension takes a hole or a rock.
    for i in range(3):
        u = rng.uniform(0.85, 1.15)
        n = n_of(0.6)
        y = modal(0.6, [(48 * u, 1.0, 0.12), (110 * u, 0.6, 0.08), (260 * u, 0.4, 0.05), (900 * u, 0.15, 0.02)])
        y[: n_of(0.08)] += 0.5 * burst(0.08, rng, 200, 2500, 0.001, 0.02)
        m = n_of(0.25)
        place(y, cfilt(sparse(m, rng, 200, 3.0), band(1500, 5000, 2)) * perc(m, 0.01, 0.08) * 4, 0.02, 0.4)
        save(f"A_Truck_Bump_{i + 1}.wav", finish(lp(y, 3000), -5, fout=0.1))
    # Door: the latch, the weight of the door, the seal.
    for name, close in (("A_Truck_Door_Open", False), ("A_Truck_Door_Close", True)):
        n = n_of(0.8)
        y = np.zeros(n)
        latch = modal(0.1, [(1250, 1, 0.01), (2300, 0.6, 0.008), (330, 0.9, 0.02)])
        body = modal(0.5, [(85, 1, 0.09), (190, 0.6, 0.07), (410, 0.4, 0.05), (780, 0.2, 0.03)])
        seal = pnoise(n_of(0.25), rng, band(800, 6000, 2)) * perc(n_of(0.25), 0.02, 0.06)
        if close:
            place(y, seal, 0.0, 0.3)
            place(y, body, 0.04, 1.0)
            place(y, latch, 0.05, 0.8)
        else:
            place(y, latch, 0.0, 0.9)
            place(y, seal, 0.03, 0.4)
            place(y, body, 0.12, 0.35)
        y = y + 0.2 * reverb(y, 0.2, rng, 200, 5000, 0.003)
        save(name + ".wav", finish(lp(y, 6000), -6 if close else -9, fout=0.1))
    # Belt: the strap runs out, the tongue clicks into the buckle.
    n = n_of(0.7)
    y = np.zeros(n)
    m = n_of(0.4)
    place(y, pnoise(m, rng, band(1200, 7000, 2)) * hump(m, 1.2) * (0.6 + 0.4 * ctrl(m, rng, 40)), 0.0, 0.35)
    place(y, modal(0.08, [(2900, 1, 0.006), (4600, 0.6, 0.004), (1300, 0.6, 0.01)]), 0.42, 1.0)
    place(y, modal(0.06, [(3300, 0.6, 0.005), (5200, 0.3, 0.003)]), 0.455, 0.6)
    save("A_Truck_Belt.wav", finish(y, -10, fout=0.08))
    # Brake: an electric truck, so no squeal: a clunk of the callipers and a short grind of the pads.
    n = n_of(0.9)
    y = np.zeros(n)
    place(y, modal(0.2, [(140, 1, 0.04), (520, 0.5, 0.03), (1100, 0.3, 0.02)]), 0.0, 0.8)
    m = n_of(0.8)
    grind = pnoise(m, rng, lambda f: band(150, 2500, 2)(f) * (1 + 1.5 * reson(700, 5)(f))) * np.exp(-tt(m) / 0.3) * perc(m, 0.03, 10)
    place(y, grind, 0.02, 0.6)
    save("A_Truck_Brake.wav", finish(lp(y, 4000), -9, fout=0.15))
    # Reverse: a soft beep, once a second (loop).
    n = n_of(1.0)
    y = np.zeros(n)
    m = n_of(0.35)
    tm = tt(m)
    beep = (np.sin(TAU * 1100 * tm) + 0.2 * np.sin(TAU * 2200 * tm)) * np.clip(tm / 0.01, 0, 1) * np.clip((0.35 - tm) / 0.02, 0, 1)
    place(y, beep, 0.0, 1.0)
    save("A_Truck_Reverse.wav", finish(y, -14, loop=True))


def make_visor_ticks():
    """A grain of gravel on the visor glass: a tiny bright tick, close, felt more than heard (Docs/CIEL-METEO.md, 4)."""
    for i in range(3):
        rng = np.random.default_rng(8100 + i)
        u = rng.uniform(0.9, 1.15)
        y = modal(0.12, [(3900 * u, 1, 0.006), (6100 * u, 0.6, 0.004), (2300 * u, 0.5, 0.01), (850 * u, 0.4, 0.015)])
        y[: n_of(0.006)] += 0.5 * burst(0.006, rng, 3000, 9000, 0.0002, 0.0015)
        y = y + 0.1 * reverb(y, 0.08, rng, 800, 8000, 0.001)
        save("A_Visor_Tick_%d.wav" % (i + 1), finish(y, -12, fout=0.03))


def make_stones():
    """Storm stones (brief 3.2, point 8): pebbles of 3 to 15 cm carried by the wind hit what stands in it.
    Many variants per surface, so minutes of storm never repeat; the game adds pitch and level by stone size."""
    tail = lambda y, n: np.concatenate([y, np.zeros(max(0, n - len(y)))])[:n]
    # The suit: a dull knock on the padded shell, felt through it more than heard, with a scuff of fabric.
    for i in range(6):
        rng = np.random.default_rng(8300 + i)
        u = rng.uniform(0.8, 1.25)
        y = modal(0.25, [(150 * u, 1, 0.035), (290 * u, 0.7, 0.022), (560 * u, 0.4, 0.014), (1250 * u, 0.18, 0.007)], a=0.0015)
        n = len(y)
        y += 0.55 * tail(burst(0.04, rng, 120, 2200, 0.0006, 0.01), n)
        y += rng.uniform(0.06, 0.16) * tail(burst(0.14, rng, 1400, 6000, 0.003, 0.045), n)
        save(f"A_Stone_Suit_{i + 1}.wav", finish(lp(y, 4500), -6, fout=0.06))
    # The helmet: a hard, dead "tok" on the shell, right by the ear. Damped at once: a helmet is padded, it does not ring.
    for i in range(6):
        rng = np.random.default_rng(8400 + i)
        u = rng.uniform(0.85, 1.18)
        y = modal(0.12, [(210 * u, 0.8, 0.018), (720 * u, 1, 0.008), (1350 * u * rng.uniform(0.95, 1.05), 0.5, 0.005),
                         (2600 * u, 0.25, 0.003)], a=0.0004)
        n = len(y)
        y += 0.9 * tail(burst(0.012, rng, 900, 7000, 0.0002, 0.0025), n)
        y += 0.35 * tail(burst(0.03, rng, 100, 900, 0.0006, 0.008), n)
        save(f"A_Stone_Helmet_{i + 1}.wav", finish(lp(y, 7000), -4, fout=0.03))
    # Metal (the hab, the truck, the capsule, the tanks): a stone on a thick, braced, insulated wall. A dull "tonk"
    # that dies at once, with the crack of the hit on top and a few grains: no partial may ring (that is a bell).
    for i in range(6):
        rng = np.random.default_rng(8500 + i)
        low = rng.uniform(90, 160)
        mid = rng.uniform(380, 820)
        parts = [(low, 0.7, rng.uniform(0.02, 0.035)), (mid, 1.0, rng.uniform(0.008, 0.016)),
                 (mid * rng.uniform(1.7, 2.3), 0.45, rng.uniform(0.004, 0.008)), (mid * rng.uniform(3.1, 3.9), 0.2, 0.003)]
        y = modal(0.2, parts, a=0.0003)
        n = len(y)
        y += 1.0 * tail(burst(0.01, rng, 1200, 8000, 0.0001, 0.002), n)       # the crack of stone on metal
        y += 0.4 * tail(burst(0.05, rng, 150, 1500, 0.0005, 0.012), n)       # the wall taking the blow
        y += 0.08 * tail(burst(0.12, rng, 2500, 8000, 0.006, 0.035), n)      # grit sliding off
        save(f"A_Stone_Metal_{i + 1}.wav", finish(lp(y, 6500), -5, fout=0.05))
    # Rock: stone on stone, a dry click and a few grains thrown off.
    for i in range(5):
        rng = np.random.default_rng(8600 + i)
        u = rng.uniform(0.8, 1.25)
        y = modal(0.18, [(1700 * u, 1, 0.006), (2800 * u, 0.7, 0.004), (4200 * u, 0.4, 0.003), (650 * u, 0.45, 0.012)])
        y[: n_of(0.008)] += 0.8 * burst(0.008, rng, 2000, 10000, 0.0001, 0.002)
        y += 0.22 * tail(burst(0.16, rng, 2500, 9000, 0.004, 0.05), len(y))
        save(f"A_Stone_Rock_{i + 1}.wav", finish(y, -7, fout=0.05))
    # Sand: a soft thump and a hiss of grains.
    for i in range(4):
        rng = np.random.default_rng(8700 + i)
        y = burst(0.22, rng, 80, 900, 0.002, 0.03) + 0.3 * burst(0.22, rng, 1500, 7000, 0.004, 0.06)
        save(f"A_Stone_Sand_{i + 1}.wav", finish(y, -10, fout=0.08))


def make_wiper():
    """The truck's windscreen wipers (brief 3.2, point 9), heard from the sealed cab: one stroke up and back.
    A small geared motor through the dashboard, the rubber dragging across dusty glass (a dry rasp, grittier on the
    way up through the dust than on the way back), a soft knock as the arms turn round and as they park."""
    rng = np.random.default_rng(9100)
    dur, up = 1.35, 0.6
    n = n_of(dur)
    t = tt(n)
    run = np.clip(t / 0.05, 0, 1) * np.clip((dur - 0.12 - t) / 0.08, 0, 1)
    sweep_ = np.sin(np.pi * np.clip(t / up, 0, 1)) * (t < up) + 0.8 * np.sin(np.pi * np.clip((t - up - 0.06) / up, 0, 1)) * (t >= up + 0.06)
    # the motor: a low gear hum that bends with the load, more effort on the way up
    f = 95 + 25 * sweep_
    ph = TAU * np.cumsum(f) / SR
    hum = sum(a * np.sin(k * ph + 0.4 * k) for k, a in ((1, 1), (2, .55), (3, .3), (5, .12)))
    gear = pnoise(n, rng, reson(760, 12)) * (0.6 + 0.4 * ctrl(n, rng, 30))
    motor = (0.5 * hum / rms(hum) + 0.25 * gear / rms(gear)) * run
    # the rubber on the glass: dry and gritty, its pitch with the speed of the blade
    rasp = pnoise(n, rng, band(900, 5000, 2)) * (0.55 + 0.45 * sparse(n, rng, 900, 1.2) / 3.0)
    drag = rasp / rms(rasp) * sweep_ ** 1.5 * np.where(t < up, 1.0, 0.7)
    chatter = cfilt(sparse(n, rng, 260, 2.0), band(1500, 4500, 2))
    drag += 0.25 * chatter / rms(chatter) * sweep_
    y = 0.5 * motor + 0.55 * lp(drag, 4200)
    knock = lambda u: modal(0.09, [(180 * u, 1, 0.02), (430 * u, 0.6, 0.01), (1100 * u, 0.25, 0.005)], a=0.0008)
    place(y, knock(1.0), up - 0.02, 0.5)
    place(y, knock(0.85), dur - 0.16, 0.65)
    y = y + 0.12 * reverb(y, 0.18, rng, 300, 5000, 0.003)   # the small cab
    save("A_Wiper.wav", finish(lp(y, 6000), -9, fout=0.08))


def make_glass_break():
    """The truck's windscreen broken by a storm rock (brief 3.2, 24d), heard from the cab: the rock's heavy blow on the
    laminated glass, the crack running through it, a dry crunch as it gives, a fall of small grains of glass on the
    dashboard, then the storm rushing in."""
    rng = np.random.default_rng(9200)
    n = n_of(2.2)
    y = np.zeros(n)
    place(y, modal(0.35, [(70, 1.0, 0.06), (131, 0.7, 0.04), (260, 0.4, 0.025), (610, 0.25, 0.012)], a=0.0008), 0.0, 1.0)   # the blow
    place(y, burst(0.05, rng, 1500, 9000, 0.0002, 0.012), 0.0, 0.9)                                                         # the hit's crack
    # the crack running through the glass: a quick chain of ticks, bright, slowing
    t = 0.02
    for k in range(26):
        place(y, burst(0.012, rng, 2500, 11000, 0.0001, 0.002), t, 0.55 * (1.0 - k / 30.0))
        t += 0.004 + 0.0025 * k
    place(y, burst(0.35, rng, 700, 7000, 0.002, 0.08), 0.03, 0.5)                                                           # the crunch as it gives
    # small grains of glass on the dashboard and the floor
    for k in range(40):
        u = rng.uniform(0.7, 1.4)
        at = 0.18 + rng.exponential(0.32)
        if at < 2.0:
            place(y, modal(0.05, [(3200 * u, 1, 0.006), (5100 * u, 0.6, 0.004), (7600 * u, 0.3, 0.002)], a=0.0002), at, rng.uniform(0.04, 0.14))
    # the storm coming in through the hole
    gust = pnoise(n, rng, band(150, 2500, 2)) * np.clip((tt(n) - 0.15) / 0.5, 0, 1) * np.clip((2.2 - tt(n)) / 0.6, 0, 1)
    y += 0.12 * gust / rms(gust)
    y = y + 0.15 * reverb(y, 0.25, rng, 300, 6000, 0.004)   # the small cab
    save("A_Glass_Break.wav", finish(lp(y, 12000), -3, fout=0.2))


STONES = [f"A_Stone_{k}_{i}.wav" for k, c in (("Suit", 6), ("Helmet", 6), ("Metal", 6), ("Rock", 5), ("Sand", 4)) for i in range(1, c + 1)]


# ------------------------------------------------------------------ verify
LOOPS = {"A_Music_Menu.wav", "A_Amb_Mars.wav", "A_Hold_Loop.wav", "A_Truck_Loop.wav", "A_Drill_Loop.wav",
         "A_Fuel_Loop.wav", "A_Radio_Static.wav", "A_Robot_Loop.wav", "A_Robot_Work.wav", "A_Storm_Loop.wav",
         "A_Refinery_Loop.wav", "A_Breath_Loop.wav", "A_Amb_Hub.wav", "A_Amb_Electric.wav", "A_Amb_Machines.wav",
         "A_Helmet_Whistle.wav", "A_Truck_Road.wav", "A_Truck_Reverse.wav"}
STEREO = {"A_Music_Menu.wav", "A_Amb_Mars.wav", "A_Launch.wav"}
ALL = ["A_Music_Menu.wav", "A_Amb_Mars.wav", "A_Step_1.wav", "A_Step_2.wav", "A_Step_3.wav", "A_Step_4.wav",
       "A_UI_Hover.wav", "A_UI_Click.wav", "A_UI_Back.wav", "A_Comp_Open.wav", "A_Comp_Line.wav", "A_Pickup.wav",
       "A_Hold_Loop.wav", "A_Done.wav", "A_Warn.wav", "A_Hatch.wav", "A_Truck_Loop.wav", "A_Truck_Start.wav",
       "A_Drill_Loop.wav", "A_Drill_Start.wav", "A_Assemble.wav", "A_Fuel_Loop.wav", "A_Launch.wav",
       "A_Radio_Static.wav", "A_Robot_Loop.wav", "A_Robot_Work.wav", "A_Robot_Online.wav", "A_Storm_Loop.wav", "A_Land.wav",
       "A_Unearth.wav", "A_Hitch.wav", "A_Radio_In.wav", "A_Orbit_In.wav", "A_Lamp.wav", "A_Place.wav", "A_Refinery_Loop.wav",
       "A_Clang.wav", "A_Handoff.wav", "A_Breath_Loop.wav",
       "A_Amb_Hub.wav", "A_Amb_Electric.wav", "A_Amb_Machines.wav", "A_Helmet_Whistle.wav"]     + [f"A_Amb_Gust_{i}.wav" for i in (1, 2, 3)] + [f"A_Helmet_Sand_{i}.wav" for i in (1, 2, 3)]     + [f"A_Breath_{k}{io}_{i}.wav" for k in ("", "Hard") for io in ("In", "Out") for i in (1, 2, 3)] \
    + ["A_UI_Error.wav", "A_Comp_Close.wav", "A_Comp_Confirm.wav", "A_Plug.wav", "A_Build_Done.wav", "A_Suit_Low.wav",
       "A_Visor_Lock.wav", "A_Visor_Open.wav"] \
    + [f"A_{k}_{i}.wav" for k in ("StepRock", "StepMetal", "Suit_Move") for i in (1, 2, 3)] \
    + ["A_Truck_Road.wav", "A_Truck_Door_Open.wav", "A_Truck_Door_Close.wav", "A_Truck_Belt.wav", "A_Truck_Brake.wav",
       "A_Truck_Reverse.wav"] + [f"A_Truck_Bump_{i}.wav" for i in (1, 2, 3)]     + [f"A_Visor_Tick_{i}.wav" for i in (1, 2, 3)] + STONES + ["A_Wiper.wav", "A_Glass_Break.wav"]


def verify():
    d = lambda v: 20 * np.log10(max(v, 1e-9))
    print(f"{'file':22s} {'ch':>2s} {'dur_s':>7s} {'peak':>6s} {'rms':>6s} {'dc':>8s} {'seam/typ':>8s} "
          f"{'flat':>6s} {'bands':>5s} {'top%':>5s}  flags")
    bad = 0
    for name in ALL:
        p = os.path.join(OUT, name)
        if not os.path.exists(p):
            print(f"{name:22s} MISSING")
            bad += 1
            continue
        sr, x = wavfile.read(p)
        x = x.astype(np.float64) / 32768.0
        ch = 1 if x.ndim == 1 else x.shape[1]
        xm = x if ch == 1 else x.mean(axis=1)
        x2 = x.reshape(len(x), -1)
        flags = []
        seam_s = "-"
        if name in LOOPS:
            df = np.abs(np.diff(x2, axis=0))
            seam = np.max(np.abs(x2[0] - x2[-1]))
            typ = np.percentile(df, 99.0) + 1e-9
            seam_s = f"{seam / typ:.2f}"
            # slope continuity as well
            sl = np.max(np.abs((x2[0] - x2[-1]) - 0.5 * ((x2[1] - x2[0]) + (x2[-1] - x2[-2]))))
            if seam > df.max() or sl > df.max():
                flags.append("SEAM")
        else:
            if np.max(np.abs(x2[0])) > 2e-3 or np.max(np.abs(x2[-1])) > 2e-3:
                flags.append("EDGE")
        nper = min(4096, len(xm))
        f, P = signal.welch(xm, sr, nperseg=nper)
        sel = (f >= 40) & (f <= 15000)
        flat = np.exp(np.mean(np.log(P[sel] + 1e-20))) / np.mean(P[sel])
        top = np.max(np.convolve(P[sel], np.ones(3), "same")) / np.sum(P[sel])
        edges = 31.5 * 2 ** (np.arange(0, 28) / 3.0)
        be = np.array([P[(f >= a) & (f < b)].sum() for a, b in zip(edges[:-1], edges[1:])])
        nb = int(np.sum(be > be.max() * 1e-3))
        dc = float(np.max(np.abs(x2.mean(axis=0))))
        pk = d(np.max(np.abs(x)))
        if sr != SR:
            flags.append("SR")
        if ch != (2 if name in STEREO else 1):
            flags.append("CH")
        if dc > 1e-3:
            flags.append("DC")
        if pk > -0.5:
            flags.append("HOT")
        if top > 0.6 or nb < 4:
            flags.append("TONAL")
        bad += len(flags)
        print(f"{name:22s} {ch:2d} {len(x) / sr:7.3f} {pk:6.1f} {d(rms(x)):6.1f} {dc:8.5f} {seam_s:>8s} "
              f"{flat:6.3f} {nb:5d} {100 * top:5.1f}  {' '.join(flags)}")
    print("flags:", bad)


def main():
    args = sys.argv[1:]
    only = args[args.index("--only") + 1] if "--only" in args else ""
    if "--verify" not in args:
        jobs = [("Music", make_music), ("Amb", make_amb), ("UI", make_ui), ("Comp", make_comp),
                ("Pickup", make_pickup), ("Hold", make_hold), ("Done", make_done), ("Warn", make_warn),
                ("Hatch", make_hatch), ("Truck", make_truck), ("Drill", make_drill), ("Assemble", make_assemble),
                ("Fuel", make_fuel), ("Launch", make_launch), ("Clang", make_clang), ("Handoff", make_handoff), ("Breath", make_breath), ("Radio", make_radio), ("Ops", make_ops),
                ("Gusts", make_gusts), ("Beds", make_beds), ("Whistle", make_whistle), ("Breaths", make_breaths),
                ("UI3", make_ui3), ("Feet", make_feet), ("Truck2", make_truck2), ("VisorTicks", make_visor_ticks), ("Stones", make_stones), ("Wiper", make_wiper), ("GlassBreak", make_glass_break)]
        for nm, fn in jobs:
            if only and only.lower() not in nm.lower():
                continue
            fn()
            print("made", nm, flush=True)
        if not only or "step" in only.lower():
            for i in range(4):
                save(f"A_Step_{i + 1}.wav", finish(make_step(2000 + i), -6 - 0.5 * (i % 2), fout=0.04))
            print("made Steps", flush=True)
    verify()


if __name__ == "__main__":
    main()
