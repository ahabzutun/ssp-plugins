# Synthesizes two small starter kits for Surge (our own sounds, no third-party samples).
# Box layout as the kit maker uses: 1 kick, 2 rim, 3 snare, 4 clap, 5 perc, 6 tom, 7 closed hat, 8 open hat.
import numpy as np, wave, os, sys
SR = 48000
rng = np.random.default_rng(7)

def env(n, decay, attack=0.0005):
    t = np.arange(n) / SR
    a = np.minimum(1.0, t / attack) if attack > 0 else 1.0
    return a * np.exp(-t / decay)

def noise(n): return rng.uniform(-1, 1, n)

def hp(x, a=0.95):  # one-pole highpass
    y = np.zeros_like(x); prev_x = prev_y = 0.0
    for i, v in enumerate(x):
        prev_y = a * (prev_y + v - prev_x); prev_x = v; y[i] = prev_y
    return y

def lp(x, a=0.2):
    y = np.zeros_like(x); s = 0.0
    for i, v in enumerate(x):
        s += a * (v - s); y[i] = s
    return y

def sine_sweep(n, f0, f1, k):
    t = np.arange(n) / SR
    f = f1 + (f0 - f1) * np.exp(-t * k)
    return np.sin(2 * np.pi * np.cumsum(f) / SR)

def write(path, x, peak=0.9):
    x = x / (np.max(np.abs(x)) + 1e-9) * peak
    with wave.open(path, 'wb') as w:
        w.setnchannels(1); w.setsampwidth(2); w.setframerate(SR)
        w.writeframes((x * 32767).astype('<i2').tobytes())

def kit_clean(d):
    n = lambda s: int(SR * s)
    write(f"{d}/1-kick.wav", sine_sweep(n(.6), 160, 48, 35) * env(n(.6), .18) + 0.15 * lp(noise(n(.6)), .3) * env(n(.6), .004))
    write(f"{d}/3-snare.wav", 0.6 * hp(noise(n(.4)), .9) * env(n(.4), .07) + 0.5 * sine_sweep(n(.4), 260, 180, 40) * env(n(.4), .05))
    write(f"{d}/7-hat-closed.wav", hp(noise(n(.12)), .7) * env(n(.12), .015), .6)
    write(f"{d}/8-hat-open.wav", hp(noise(n(.6)), .7) * env(n(.6), .15), .5)
    write(f"{d}/2-rim.wav", (sine_sweep(n(.08), 1800, 900, 80) + 0.5 * hp(noise(n(.08)))) * env(n(.08), .01), .7)
    write(f"{d}/6-tom.wav", sine_sweep(n(.5), 220, 110, 12) * env(n(.5), .14))
    write(f"{d}/4-clap.wav", np.concatenate([hp(noise(n(.012))) * env(n(.012), .004)] * 3 + [hp(noise(n(.3)), .85) * env(n(.3), .06)]), .7)
    write(f"{d}/5-blip.wav", np.sin(2 * np.pi * 1320 * np.arange(n(.15)) / SR) * env(n(.15), .03), .5)

def kit_damaged(d):
    n = lambda s: int(SR * s)
    crush = lambda x, b=4: np.round(x * (2 ** b)) / (2 ** b)
    write(f"{d}/1-kick-dirty.wav", np.tanh(4 * sine_sweep(n(.5), 220, 50, 45) * env(n(.5), .12)))
    write(f"{d}/3-snare-crushed.wav", crush(0.7 * noise(n(.3)) * env(n(.3), .05) + 0.6 * sine_sweep(n(.3), 330, 200, 50) * env(n(.3), .04), 3))
    write(f"{d}/7-tick.wav", hp(noise(n(.03)), .5) * env(n(.03), .004), .6)
    write(f"{d}/8-metal.wav", sum(np.sin(2 * np.pi * f * np.arange(n(.4)) / SR) for f in (540, 800, 1170, 1630)) * env(n(.4), .08), .5)
    write(f"{d}/5-zap.wav", sine_sweep(n(.2), 4000, 200, 30) * env(n(.2), .05), .6)
    write(f"{d}/6-sub.wav", np.sin(2 * np.pi * 45 * np.arange(n(.8)) / SR) * env(n(.8), .3))
    write(f"{d}/2-glitch.wav", crush(np.sign(np.sin(2 * np.pi * 90 * np.arange(n(.12)) / SR)) * env(n(.12), .03), 2), .5)
    write(f"{d}/4-noise-burst.wav", lp(noise(n(.25)), .05) * env(n(.25), .06))

out = sys.argv[1]
for name, fn in (("surge-clean", kit_clean), ("surge-damaged", kit_damaged)):
    d = os.path.join(out, name); os.makedirs(d, exist_ok=True); fn(d)
print("ok")
