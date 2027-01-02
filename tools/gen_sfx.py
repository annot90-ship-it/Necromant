#!/usr/bin/env python3
"""Эффекты игры (22050 Гц, моно, 16 бит): вода из пузырьков и шума, катушка, дерево.

Пример:  python3 tools/gen_sfx.py assets/audio/sfx
"""
import sys, wave
import numpy as np
from scipy.signal import butter, sosfilt

SR = 22050
rng = np.random.default_rng(11)


def filt(x, lo=None, hi=None, order=2):
    if lo and hi:
        return sosfilt(butter(order, [lo, hi], 'bandpass', fs=SR, output='sos'), x)
    return sosfilt(butter(order, lo or hi, 'highpass' if lo else 'lowpass', fs=SR, output='sos'), x)


def buf(sec):
    return np.zeros(int(sec * SR))


def put(out, at, sig, gain=1.0, loop=False):
    i = int(at * SR) + np.arange(len(sig))
    if loop:
        i %= len(out)
    else:
        sig, i = sig[i < len(out)], i[i < len(out)]
    np.add.at(out, i, sig * gain)


def bubble(f, dur=0.09, rise=0.5):
    """Пузырёк: затухающий тон с растущей высотой."""
    t = np.arange(int(dur * SR)) / SR
    ph = 2 * np.pi * f * (t + rise * t * t / (2 * dur))
    return np.sin(ph) * np.exp(-t * 5 / dur) * np.minimum(1, t / 0.003)


def noise(dur, lo, hi, attack=0.005, decay=5.0):
    t = np.arange(int(dur * SR)) / SR
    return filt(rng.normal(0, 1, len(t)), lo, hi) * np.minimum(1, t / attack) * np.exp(-t * decay / dur)


def splash(size=1.0):
    out = buf(0.35 + 0.45 * size)
    put(out, 0, noise(0.25 + 0.3 * size, 300, 5000, 0.008, 5), 0.5)
    put(out, 0, noise(0.2, 90, 600, 0.004, 5), 0.8 * size)
    for _ in range(int(25 * size)):
        put(out, rng.beta(1.3, 4) * (0.2 + 0.4 * size), bubble(rng.uniform(350, 2200), rng.uniform(0.025, 0.08)), rng.uniform(0.05, 0.25))
    return out


def click(f):
    t = np.arange(int(0.022 * SR)) / SR
    return (np.sin(2 * np.pi * f * t) + 0.6 * np.sin(2 * np.pi * f * 1.73 * t) + filt(rng.normal(0, 1, len(t)), 2500, None)) * np.exp(-t * 260)


def chime(f, dur=1.2):
    t = np.arange(int(dur * SR)) / SR
    return sum(a * np.sin(2 * np.pi * f * r * t) * np.exp(-t * d) for r, a, d in ((1, 1, 3.5), (2, 0.25, 5), (3.01, 0.08, 8))) * np.minimum(1, t / 0.008)


def creak(dur, f):
    """Скрип дерева: «прилипание-скольжение» — редкие импульсы через резонансы."""
    n = int(dur * SR)
    x = np.zeros(n)
    i = 0.0
    while i < n:
        x[int(i)] = rng.uniform(0.5, 1.0)
        i += SR / (f * (1 + 0.5 * np.sin(np.pi * i / n)) * rng.uniform(0.92, 1.08))
    y = filt(x, 280, 480) + 0.6 * filt(x, 800, 1200) + 0.25 * filt(x, 1900, 2500)
    return y * np.sin(np.pi * np.arange(n) / n) ** 2


def cast():
    out = buf(0.55)
    t = np.arange(int(0.34 * SR)) / SR
    x = rng.normal(0, 1, len(t))
    k = t / t[-1]
    swish = (filt(x, 350, 900) * (1 - k) + filt(x, 1200, 3800) * k) * np.sin(np.pi * k ** 0.8) ** 2
    put(out, 0, swish, 1.0)
    at = 0.12
    while at < 0.46:                      # леска сходит с катушки
        put(out, at, click(rng.uniform(3200, 3800)), 0.09)
        at += 0.018 + (at - 0.12) * 0.05
    return out


def plop():
    out = buf(0.6)
    put(out, 0, bubble(320, 0.14, 0.9), 0.9)
    put(out, 0, noise(0.12, 600, 4000, 0.003, 6), 0.25)
    for at, f in ((0.09, 900), (0.15, 1300), (0.24, 1100)):
        put(out, at, bubble(f, 0.05), 0.15)
    return out


def bite():
    out = buf(1.7)
    for at, f, g in ((0.0, 260, 1.0), (0.23, 330, 0.8), (0.52, 220, 1.1)):  # поплавок дёргают
        put(out, at, bubble(f, 0.16, 1.1), g)
        put(out, at, splash(0.5), 0.55 * g)
    put(out, 0.02, chime(880), 0.16)
    put(out, 0.16, chime(1318.5), 0.14)
    return out


def pull():
    out = buf(1.9)
    at = 0.0
    while at < 1.1:                       # катушка: щелчки ускоряются
        put(out, at, click(rng.uniform(1900, 2300)), 0.32)
        at += 0.062 - 0.030 * min(1, at)
    put(out, 0.05, splash(0.8), 0.6)
    put(out, 0.9, splash(1.3), 0.9)       # рыба вылетает из воды
    for i in range(5):                    # бьётся
        put(out, 1.25 + i * 0.11 + rng.uniform(0, 0.02), noise(0.07, 200, 2500, 0.003, 6), 0.4 * (1 - i * 0.15))
    return out


def catch():
    out = buf(2.7)
    for i, f in enumerate((587.33, 880.0, 1174.66)):
        put(out, 1.35 + i * 0.11, chime(f), 0.4)
    return out


def lost():
    out = buf(1.2)
    put(out, 0, noise(0.06, 1500, 6000, 0.001, 6), 0.7)   # леска ослабла
    put(out, 0.07, splash(0.9), 0.6)
    put(out, 0.28, chime(392.0, 0.9), 0.22)
    put(out, 0.46, chime(311.13, 0.7), 0.2)
    return out


def raft():
    """Петля 8 с: плеск у брёвен и скрип."""
    sec = 8.0
    out = buf(sec)
    n = len(out)
    t = np.arange(n) / SR
    base = rng.normal(0, 1, n)
    base = filt(np.concatenate([base[-SR:], base]), 150, 1300)[SR:]
    out += base * 0.10 * (1 + 0.45 * np.sin(2 * np.pi * t * 5 / sec) + 0.25 * np.sin(2 * np.pi * t * 11 / sec))
    for i in range(11):                   # волны бьют в плот
        at = i * sec / 11 + rng.uniform(-0.15, 0.15)
        put(out, at, noise(0.55, 250, 2600, 0.16, 4), rng.uniform(0.18, 0.34), True)
        put(out, at + 0.05, noise(0.3, 80, 420, 0.04, 4), 0.35, True)
        for _ in range(9):
            put(out, at + rng.uniform(0, 0.4), bubble(rng.uniform(280, 1400), rng.uniform(0.03, 0.09)), rng.uniform(0.03, 0.14), True)
    for at, dur, f in ((0.9, 0.7, 38), (3.6, 0.5, 55), (6.1, 0.85, 32)):
        c = creak(dur, f)
        put(out, at, c / np.abs(c).max(), 0.22, True)
    return out


for name, fn, peak in (('fish_cast', cast, 0.5), ('fish_plop', plop, 0.6), ('fish_bite', bite, 0.85), ('fish_pull', pull, 0.8),
                       ('fish_catch', catch, 0.45), ('fish_lost', lost, 0.6), ('raft_loop', raft, 0.6)):
    x = fn()
    x *= peak / np.abs(x).max()
    with wave.open(f'{sys.argv[1]}/{name}.wav', 'wb') as w:
        w.setnchannels(1); w.setsampwidth(2); w.setframerate(SR)
        w.writeframes((x * 32767).astype('<i2').tobytes())
    print(name, round(len(x) / SR, 2), 'rms', round(float(20 * np.log10(np.sqrt(np.mean(x ** 2)))), 1))
