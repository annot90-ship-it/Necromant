#!/usr/bin/env python3
"""Фоновая тема некроманта: ре минор, 24 такта по кругу без стыка (22050 Гц, стерео, 16 бит).

Пример:  python3 tools/gen_music.py assets/audio/music_necro.wav
"""
import sys, wave
import numpy as np
from scipy.signal import butter, sosfilt

SR, BPM = 22050, 72
BEAT = int(SR * 60 / BPM)
BAR = BEAT * 4
N = BAR * 24
rng = np.random.default_rng(7)
hz = lambda m: 440.0 * 2 ** ((m - 69) / 12)


def add(bus, start, sig, pan=0.0, gain=1.0):
    """Пишет голос по кругу: хвост с конца переходит в начало."""
    idx = (start + np.arange(len(sig))) % N
    for ch, g in enumerate((np.cos((pan + 1) * np.pi / 4), np.sin((pan + 1) * np.pi / 4))):
        np.add.at(bus[ch], idx, sig * g * gain)


def env(n, attack, release):
    e = np.ones(n)
    a, r = min(n, int(attack * SR)), min(n, int(release * SR))
    e[:a] *= np.sin(np.linspace(0, np.pi / 2, a)) ** 2
    e[n - r:] *= np.cos(np.linspace(0, np.pi / 2, r)) ** 2
    return e


def bowed(m, sec, harmonics=14, vib=0.004, detune=0.0035):
    """Мягкие струнные: три слегка расстроенных голоса с вибрато."""
    t = np.arange(int(sec * SR)) / SR
    out = np.zeros_like(t)
    for d in (-detune, 0.0, detune):
        f = hz(m) * (1 + d)
        ph = 2 * np.pi * f * t + vib * f / 5.0 * np.sin(2 * np.pi * (4.6 + d * 100) * t + rng.uniform(0, 6))
        ph0 = rng.uniform(0, 6)
        for k in range(1, harmonics + 1):
            if k * f > SR * 0.42:
                break
            out += np.sin(k * (ph + ph0)) / k ** 1.5 / (1 + (k * f / 1800) ** 2)
    return out / 3


def choir(m, sec):
    """Хор «а-а»: гармоники, взвешенные формантами гласной."""
    t = np.arange(int(sec * SR)) / SR
    out = np.zeros_like(t)
    for _ in range(5):
        f = hz(m) * (1 + rng.normal(0, 0.004))
        ph = 2 * np.pi * f * t + 0.9 * f / 220 * np.sin(2 * np.pi * rng.uniform(4.2, 5.4) * t + rng.uniform(0, 6))
        ph0 = rng.uniform(0, 6)
        for k in range(1, 22):
            fk = k * f
            if fk > 4000:
                break
            amp = sum(g * np.exp(-((fk - c) / w) ** 2) for c, w, g in ((650, 140, 1.0), (1080, 170, 0.5), (2650, 260, 0.12))) + 0.04
            out += amp / k ** 0.5 * np.sin(k * (ph + ph0))
    return out / 8


def harp(m, sec=2.8):
    """Щипок струны (Карплус — Стронг) с мягкой атакой."""
    f = hz(m)
    p = int(SR / f - 0.5)
    buf = sosfilt(butter(2, 2600, fs=SR, output='sos'), rng.uniform(-1, 1, p))
    buf -= buf.mean()
    out = np.empty(int(sec * SR))
    for i in range(len(out)):
        j = i % p
        out[i] = buf[j]
        buf[j] = 0.4985 * (buf[j] + buf[(j + 1) % p])
    return out * env(len(out), 0.004, 0.8)


def bell(m, sec=4.5):
    """Тихая челеста/колокольчик."""
    t = np.arange(int(sec * SR)) / SR
    f = hz(m)
    out = sum(a * np.sin(2 * np.pi * f * r * t) * np.exp(-t * d)
              for r, a, d in ((1, 1.0, 1.1), (2.0, 0.28, 1.8), (3.01, 0.12, 2.8), (4.2, 0.05, 4.0)) if f * r < SR * 0.45)
    return out * env(len(t), 0.006, 0.5)


def drum(sec=1.6):
    t = np.arange(int(sec * SR)) / SR
    body = np.sin(2 * np.pi * (52 * t + 30 * (1 - np.exp(-t * 18)) / 18)) * np.exp(-t * 4.5)
    skin = sosfilt(butter(2, 320, fs=SR, output='sos'), rng.normal(0, 1, len(t))) * np.exp(-t * 16)
    return (body + 0.6 * skin) * env(len(t), 0.005, 0.3)


# Аккорды: бас, голоса струнных, ноты арфы.
CH = {'Dm': (38, [57, 62, 65], [62, 65, 69, 74]), 'Bb': (34, [58, 62, 65], [58, 65, 70, 74]),
      'F': (41, [57, 60, 65], [60, 65, 69, 72]), 'C': (36, [55, 60, 64], [60, 64, 67, 72]),
      'Gm': (43, [55, 58, 62], [55, 62, 67, 70]), 'A': (33, [57, 61, 64], [57, 61, 64, 69])}
PROG = 'Dm Bb F C Dm Gm Bb A'.split()
# Мелодии по 8 тактов: (такт, доля, нота, длина в долях).
BELLS = [(0, 0, 81, 2), (0, 2, 77, 2), (1, 0, 74, 3), (2, 0, 77, 1), (2, 1, 79, 1), (2, 2, 81, 2), (3, 0, 79, 4),
         (4, 0, 81, 2), (4, 2, 86, 2), (5, 0, 82, 3), (5, 3, 81, 1), (6, 0, 77, 2), (6, 2, 74, 2), (7, 0, 76, 4)]
CELLO = [(0, 0, 50, 3), (0, 3, 52, 1), (1, 0, 53, 4), (2, 0, 57, 2), (2, 2, 60, 2), (3, 0, 55, 4),
         (4, 0, 62, 3), (4, 3, 60, 1), (5, 0, 58, 4), (6, 0, 53, 2), (6, 2, 50, 2), (7, 0, 49, 2), (7, 2, 52, 2)]

dry = {k: np.zeros((2, N)) for k in ('pad', 'bass', 'choir', 'harp', 'bell', 'cello', 'drum')}
bar_sec = BAR / SR
for bar in range(24):
    part = bar // 8            # 0 — вступление, 1 — хор и колокольчики, 2 — виолончель
    root, voices, notes = CH[PROG[bar % 8]]
    s = bar * BAR
    for i, m in enumerate(voices):
        add(dry['pad'], s - int(0.5 * SR), bowed(m, bar_sec + 1.3) * env(int((bar_sec + 1.3) * SR), 1.2, 1.4), (-0.6, 0.1, 0.65)[i])
    low = bowed(root, bar_sec + 0.8, 8, 0.002, 0.002) + 0.5 * bowed(root + 12, bar_sec + 0.8, 5)
    add(dry['bass'], s - int(0.2 * SR), low * env(len(low), 0.7, 0.9))
    pattern = [0, 1, 2, 3, 2, 1] if part != 1 else [0, 2, 1, 3]
    step = BEAT / 2 if part == 2 else BEAT * 4 / len(pattern)
    for i, p in enumerate(pattern):
        jitter = int(rng.normal(0, 0.008) * SR)
        add(dry['harp'], s + int(i * step) + jitter, harp(notes[p]), 0.35 * np.sin(i), rng.uniform(0.7, 1.0) * (1.0 if i == 0 else 0.75))
    if part >= 1:
        for i, m in enumerate(voices[1:]):
            c = choir(m, bar_sec + 1.0)
            add(dry['choir'], s - int(0.4 * SR), c * env(len(c), 1.3, 1.3), (-0.45, 0.45)[i])
    add(dry['drum'], s, drum(), 0.0, 1.0 if bar % 8 == 0 else 0.6)
    if part == 2:
        add(dry['drum'], s + BEAT * 5 // 2, drum(), 0.1, 0.3)
for bar, beat, m, length in BELLS:
    add(dry['bell'], (8 + bar) * BAR + beat * BEAT, bell(m), 0.3)
    if bar % 2 == 0 and beat == 0:
        add(dry['bell'], (16 + bar) * BAR + BEAT, bell(m - 12), -0.35, 0.6)
for bar, beat, m, length in CELLO:
    sec = length * BEAT / SR + 0.35
    c = bowed(m, sec, 18, 0.007, 0.002)
    add(dry['cello'], (16 + bar) * BAR + beat * BEAT, c * env(len(c), 0.25, 0.4), -0.15)

# (уровень RMS в миксе, доля реверберации)
MIX = {'pad': (0.085, 0.5), 'bass': (0.075, 0.2), 'choir': (0.050, 0.9), 'harp': (0.048, 0.5),
       'bell': (0.028, 0.9), 'cello': (0.062, 0.6), 'drum': (0.030, 0.4)}
mix, send = np.zeros((2, N)), np.zeros((2, N))
for name, bus in dry.items():
    level, wet = MIX[name]
    active = np.abs(bus).max(0) > 1e-4
    bus *= level / np.sqrt(np.mean(bus[:, active] ** 2))
    mix += bus
    send += bus * wet
# Зал 3 с; круговая свёртка делает хвост бесшовным.
t = np.arange(int(3.2 * SR)) / SR
for ch in range(2):
    ir = rng.normal(0, 1, len(t)) * np.exp(-t * 2.2)
    ir = sosfilt(butter(2, [180, 4200], 'bandpass', fs=SR, output='sos'), ir)
    ir[:int(0.025 * SR)] = 0
    ir /= np.sqrt(np.sum(ir ** 2))
    mix[ch] += 0.65 * np.fft.irfft(np.fft.rfft(send[ch]) * np.fft.rfft(ir, N), N)
# Срез гула и резкости (фильтр тоже по кругу: прогон с предысторией).
sos = butter(2, [35, 7500], 'bandpass', fs=SR, output='sos')
mix = sosfilt(sos, np.concatenate([mix[:, -SR:], mix], 1), axis=1)[:, SR:]
mix = np.tanh(mix * 1.1)
mix *= 0.80 / np.abs(mix).max()
with wave.open(sys.argv[1], 'wb') as w:
    w.setnchannels(2); w.setsampwidth(2); w.setframerate(SR)
    w.writeframes((mix.T * 32767).astype('<i2').tobytes())
rms = [20 * np.log10(np.sqrt(np.mean(mix[:, i * 8 * BAR:(i + 1) * 8 * BAR] ** 2))) for i in range(3)]
print('сек', round(N / SR, 1), 'RMS по частям, дБ', np.round(rms, 1), 'шов', np.abs(mix[:, 0] - mix[:, -1]).max().round(4),
      'типичный шаг', np.abs(np.diff(mix)).mean().round(4))
