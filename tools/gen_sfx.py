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


def thud(f, dur, grit_lo, grit_hi, grit, body=1.0):
    t = np.arange(int(dur * SR)) / SR
    low = np.sin(2 * np.pi * f * (t - t * t * 2)) * np.exp(-t * 38)
    return low * body + grit * noise(dur, grit_lo, grit_hi, 0.002, 7)


def step_grass():
    out = buf(0.24)
    put(out, 0, thud(90, 0.14, 500, 3500, 0.35))
    for _ in range(14):                     # шорох травы
        put(out, rng.uniform(0.01, 0.14), noise(0.03, 1800, 6500, 0.002, 6), rng.uniform(0.05, 0.22))
    return out


def step_stone():
    out = buf(0.22)
    put(out, 0, thud(120, 0.12, 900, 4200, 0.8, 0.7))
    put(out, 0.035, noise(0.07, 600, 2500, 0.003, 7), 0.3)
    return out


def swim():
    out = buf(0.8)
    put(out, 0, noise(0.6, 250, 2200, 0.18, 4), 0.6)
    for _ in range(16):
        put(out, rng.uniform(0.08, 0.5), bubble(rng.uniform(300, 1300), rng.uniform(0.03, 0.08)), rng.uniform(0.05, 0.2))
    return out


def hoof(strength=1.0):
    t = np.arange(int(0.12 * SR)) / SR
    knock = sum(a * np.sin(2 * np.pi * f * t) * np.exp(-t * d) for f, a, d in ((165, 1.0, 45), (430, 0.35, 80), (910, 0.18, 120)))
    return (knock + 0.5 * noise(0.12, 300, 3000, 0.001, 9)) * strength


def gallop():
    out = buf(0.55)
    for at, g in ((0.0, 0.8), (0.085, 0.65), (0.19, 1.0), (0.275, 0.7)):
        put(out, at, hoof(g))
    return out


def paw():
    out = buf(0.3)
    put(out, 0, thud(62, 0.22, 150, 1400, 0.45, 1.2))
    return out


def wing():
    """Взмах крыла льва: волна воздуха и шелест перьев."""
    out = buf(0.75)
    n = len(out)
    x = rng.normal(0, 1, n)
    k = np.linspace(0, 1, n)
    shape = np.sin(np.pi * np.minimum(1, k * 1.25)) ** 3
    out += (filt(x, 60, 450) * 1.6 + filt(x, 900, 3200) * 0.22 * (0.6 + 0.4 * np.sin(2 * np.pi * 23 * k * 0.75))) * shape
    return out


def bones():
    """Костяные крылья: несколько сухих щелчков и тихий взмах."""
    out = buf(0.6)
    for _ in range(9):
        t = np.arange(int(0.05 * SR)) / SR
        f = rng.uniform(620, 1500)
        knock = (np.sin(2 * np.pi * f * t) + 0.5 * np.sin(2 * np.pi * f * 2.76 * t)) * np.exp(-t * 120)
        put(out, rng.beta(2, 3) * 0.42, knock, rng.uniform(0.15, 0.6))
    put(out, 0, noise(0.5, 150, 1100, 0.2, 4), 0.5)
    return out


def jump():
    out = buf(0.35)
    put(out, 0, noise(0.3, 350, 2400, 0.09, 4), 0.6)
    put(out, 0, thud(95, 0.1, 500, 2500, 0.3), 0.5)
    return out


def land():
    out = buf(0.4)
    put(out, 0, thud(70, 0.3, 200, 2800, 0.6, 1.3))
    put(out, 0.04, noise(0.2, 900, 4500, 0.005, 6), 0.25)
    return out


def roar():
    """Рык льва: рваные голосовые импульсы через резонансы пасти."""
    n = int(1.8 * SR)
    t = np.arange(n) / SR
    f = np.interp(t, [0, 0.25, 0.9, 1.8], [75, 125, 105, 62]) * (1 + filt(rng.normal(0, 1, n), None, 30) * 1.2)
    ph = np.cumsum(f) / SR
    src = (2 * (ph % 1) - 1) + 0.9 * rng.normal(0, 1, n) * (0.3 + 0.7 * (1 - ph % 1))
    src *= 1 + 0.55 * np.sin(2 * np.pi * np.cumsum(27 + filt(rng.normal(0, 1, n), None, 8) * 20) / SR)
    y = filt(src, 180, 420) * 1.4 + filt(src, 500, 900) + filt(src, 1100, 1900) * 0.35 + filt(src, 60, 160) * 0.8
    y = np.tanh(y / np.std(y) * 0.8)
    return y * np.interp(t, [0, 0.18, 0.75, 1.2, 1.8], [0, 1, 0.9, 0.45, 0])


def loop_noise(sec, lo, hi):
    """Шум без стыка: фильтр прогоняется с предысторией из конца петли."""
    n = int(sec * SR)
    x = rng.normal(0, 1, n)
    y = filt(np.concatenate([x[-SR:], x]), lo, hi)[SR:]
    return y / np.std(y)


def swell(sec, cycles, depth, phase=0.0):
    t = np.arange(int(sec * SR)) / SR
    return 1 - depth + depth * np.sin(2 * np.pi * cycles * t / sec + phase)


def wind():
    sec = 14.0
    return (loop_noise(sec, 90, 450) * swell(sec, 2, 0.35) * swell(sec, 5, 0.2, 1.0)
            + loop_noise(sec, 500, 1100) * 0.25 * np.clip(swell(sec, 3, 0.9, 2.0), 0, None) ** 2)


def shore():
    sec = 12.0
    out = loop_noise(sec, 200, 900) * 0.25
    for i in range(5):                      # накаты волны
        at = i * sec / 5 + rng.uniform(-0.3, 0.3)
        put(out, at, noise(2.2, 250, 2800, 0.9, 4), rng.uniform(2.0, 3.2), True)
        for _ in range(22):
            put(out, at + rng.uniform(0.6, 1.8), bubble(rng.uniform(500, 2000), rng.uniform(0.02, 0.06)), rng.uniform(0.1, 0.45), True)
    return out


def birds():
    sec = 18.0
    out = loop_noise(sec, 2000, 5000) * 0.004
    for at in (0.8, 3.1, 4.0, 7.4, 10.2, 11.0, 14.5, 16.3):
        base, level = rng.uniform(2300, 4200), rng.uniform(0.2, 0.7)
        step = rng.uniform(0.1, 0.17)
        slope = rng.choice([-0.25, 0.3, 0.45])
        for k in range(rng.integers(2, 6)):
            t = np.arange(int(0.085 * SR)) / SR
            f = base * (1 + slope * t / t[-1] + 0.04 * np.sin(2 * np.pi * 34 * t))
            note = np.sin(2 * np.pi * np.cumsum(f) / SR) * np.sin(np.pi * t / t[-1]) ** 2
            put(out, at + k * step, note, level, True)
            put(out, at + k * step + 0.09, note, level * 0.18, True)   # эхо
    return out


def drone():
    sec = 12.0
    t = np.arange(int(sec * SR)) / SR
    out = sum(a * np.sin(2 * np.pi * round(f * sec) / sec * t) for f, a in ((55, 1.0), (82.4, 0.6), (116.5, 0.35), (58.3, 0.5)))
    out *= swell(sec, 2, 0.3)
    out += loop_noise(sec, 300, 700) * 0.18 * np.clip(swell(sec, 3, 0.9), 0, None) ** 3   # дальние стоны
    return out


def sanctuary():
    sec = 16.0
    t = np.arange(int(sec * SR)) / SR
    out = sum(a * np.sin(2 * np.pi * round(f * sec) / sec * t) * swell(sec, c, 0.45, p)
              for f, a, c, p in ((293.7, 0.25, 2, 0), (440.0, 0.16, 3, 2), (587.3, 0.08, 4, 4)))
    for at, f in ((1.5, 1174.7), (6.4, 880.0), (11.8, 1318.5)):
        put(out, at, chime(f, 3.0), 0.22, True)
    return out + loop_noise(sec, 150, 600) * 0.03


def portal():
    sec = 3.0
    t = np.arange(int(sec * SR)) / SR
    out = sum(np.sin(2 * np.pi * round(f * sec) / sec * t) * a for f, a in ((110, 0.8), (165, 0.5), (220.7, 0.4), (331, 0.2)))
    out *= swell(sec, 12, 0.3)
    out += loop_noise(sec, 700, 3000) * 0.3 * swell(sec, 6, 0.5)
    return out


def portal_out():
    out = buf(1.6)
    put(out, 0, noise(0.9, 200, 4000, 0.25, 4), 0.8)
    for i, f in enumerate((587.3, 880.0, 1174.7, 1760.0)):
        put(out, 0.18 + i * 0.07, chime(f, 1.1), 0.3)
    return out


def boom(f, dur=0.18, grit=0.5):
    """Глухой удар: низкий падающий тон и шум."""
    t = np.arange(int(dur * SR)) / SR
    x = np.sin(2 * np.pi * f * (t - 0.25 * t * t / dur)) * np.exp(-t * 6 / dur) * np.minimum(1, t / 0.004)
    return x + noise(dur, 80, 900, 0.003, 9) * grit


def coin(f, dur=0.35):
    """Монета: негармоничные металлические призвуки."""
    t = np.arange(int(dur * SR)) / SR
    return sum(a * np.sin(2 * np.pi * f * r * t) * np.exp(-t * d) for r, a, d in ((1, 1, 16), (1.52, 0.6, 20), (2.37, 0.35, 26))) * np.minimum(1, t / 0.001)


def voices(freqs, sec, attack=0.25):
    """Мягкий хор: расстроенные голоса с вибрато."""
    t = np.arange(int(sec * SR)) / SR
    out = 0
    for f in freqs:
        for det in (0.996, 1.004):
            ph = 2 * np.pi * f * det * t + 0.004 * f / 5 * np.sin(2 * np.pi * 5 * t + rng.uniform(0, 6))
            out = out + np.sin(ph) + 0.35 * np.sin(2 * ph) + 0.12 * np.sin(3 * ph)
    return out / len(freqs) * np.minimum(1, t / attack) * np.minimum(1, (sec - t) / (sec * 0.5))


def ui_click():
    out = buf(0.09)
    put(out, 0, boom(320, 0.05, 0.3), 0.8)
    put(out, 0, noise(0.03, 1200, 3500, 0.002, 7), 0.25)
    return out


def paper(a, b):
    out = buf(0.4)
    put(out, 0, noise(0.3, a, b, 0.07, 5), 0.6)
    for _ in range(14):
        put(out, rng.uniform(0.02, 0.22), noise(0.015, 1500, 5000, 0.001, 6), rng.uniform(0.1, 0.35))
    return out


def ui_open():
    out = paper(500, 3500)
    put(out, 0.02, boom(150, 0.12, 0.2), 0.35)
    return out


def ui_close():
    out = paper(300, 2200)
    put(out, 0.14, boom(110, 0.14, 0.4), 0.6)
    return out


def coins():
    out = buf(0.7)
    for i in range(7):
        put(out, i * 0.045 + rng.uniform(0, 0.02), coin(rng.uniform(1900, 3300)), rng.uniform(0.3, 0.8))
    put(out, 0.0, noise(0.35, 2500, 7000, 0.02, 4), 0.12)
    return out


def loot():
    out = buf(1.0)
    put(out, 0, noise(0.28, 250, 1800, 0.05, 5), 0.7)
    put(out, 0.06, coin(2500), 0.15)
    put(out, 0.1, chime(880.0, 0.8), 0.25)
    put(out, 0.2, chime(1174.7, 0.8), 0.2)
    return out


def equip():
    out = buf(0.55)
    put(out, 0, noise(0.22, 300, 2500, 0.06, 4), 0.7)
    put(out, 0.14, boom(170, 0.14, 0.4), 0.7)
    for f, g in ((1240, 0.22), (1870, 0.14)):
        put(out, 0.15, coin(f, 0.3), g)
    return out


def unequip():
    out = buf(0.4)
    put(out, 0, coin(1050, 0.2), 0.15)
    put(out, 0.02, noise(0.3, 250, 1800, 0.08, 4), 0.8)
    return out


def drink():
    out = buf(1.1)
    put(out, 0, coin(2900, 0.12), 0.15)
    for i in range(3):
        put(out, 0.12 + i * 0.17, bubble(260 - i * 25, 0.11, 0.9), 0.8)
        put(out, 0.12 + i * 0.17, noise(0.08, 200, 900, 0.01, 4), 0.25)
    for i, f in enumerate((587.3, 740.0, 880.0)):
        put(out, 0.55 + i * 0.06, chime(f, 0.45), 0.2)
    return out


def scroll():
    out = buf(1.2)
    put(out, 0, paper(700, 4500), 0.8)
    put(out, 0.18, voices((220.0, 329.6, 440.0), 0.95), 0.18)
    return out


def discard():
    out = buf(0.35)
    put(out, 0, noise(0.15, 300, 2000, 0.03, 4), 0.4)
    put(out, 0.09, boom(95, 0.2, 0.7), 1.0)
    return out


def anvil():
    out = buf(1.3)
    for at, g in ((0.0, 0.7), (0.26, 1.0)):
        t = np.arange(int(0.9 * SR)) / SR
        ring = sum(a * np.sin(2 * np.pi * 620 * r * t) * np.exp(-t * d) for r, a, d in ((1, 1, 7), (2.76, 0.5, 10), (5.4, 0.25, 18)))
        put(out, at, ring, 0.35 * g)
        put(out, at, boom(140, 0.1, 0.9), 0.6 * g)
    put(out, 0.45, chime(1318.5, 0.8), 0.2)
    return out


def level_up():
    out = buf(2.6)
    put(out, 0, voices((146.8, 220.0, 293.7, 370.0, 440.0), 2.4, 0.5), 0.35)
    for i, f in enumerate((587.3, 740.0, 880.0, 1174.7)):
        put(out, 0.25 + i * 0.16, chime(f, 1.6), 0.3)
    put(out, 0, boom(75, 0.5, 0.3), 0.7)
    return out


def talent():
    out = buf(1.1)
    put(out, 0, voices((220.0, 329.6), 0.9, 0.15), 0.2)
    put(out, 0.05, chime(659.3, 0.9), 0.4)
    put(out, 0.13, chime(987.8, 0.9), 0.25)
    return out


def quest_accept():
    out = buf(1.2)
    put(out, 0, paper(600, 3800), 0.6)
    put(out, 0.2, chime(440.0, 0.9), 0.4)
    put(out, 0.34, chime(587.3, 0.8), 0.35)
    return out


def quest_ready():
    out = buf(1.2)
    for i, f in enumerate((880.0, 1108.7, 1318.5)):
        put(out, i * 0.1, chime(f, 0.95), 0.35)
    return out


def quest_done():
    out = buf(2.0)
    put(out, 0, voices((196.0, 246.9, 293.7), 1.8, 0.35), 0.25)
    for i, f in enumerate((587.3, 784.0, 987.8)):
        put(out, 0.12 + i * 0.13, chime(f, 1.4), 0.3)
    put(out, 0.5, coins(), 0.35)
    return out


def hurt():
    out = buf(0.35)
    put(out, 0, boom(120, 0.22, 0.9), 1.0)
    put(out, 0, noise(0.06, 900, 3000, 0.002, 6), 0.35)
    return out


def death():
    out = buf(3.2)
    t = np.arange(int(2.6 * SR)) / SR
    f = 220 - 130 * t / t[-1]
    ph = 2 * np.pi * np.cumsum(f) / SR
    fade = np.minimum(1, t / 0.1) * (1 - t / t[-1])
    put(out, 0, (np.sin(ph) + 0.5 * np.sin(1.5 * ph) + 0.3 * np.sin(2.01 * ph)) * fade, 0.4)
    put(out, 0, boom(60, 0.7, 0.5), 1.0)
    for at in (0.1, 1.4):
        put(out, at, chime(146.8, 1.7), 0.45)
    put(out, 0.3, noise(2.4, 150, 900, 0.9, 3), 0.25)
    return out


def heartbeat():
    out = buf(1.1)
    put(out, 0.0, boom(58, 0.2, 0.15), 1.0, True)
    put(out, 0.27, boom(50, 0.2, 0.1), 0.7, True)
    return out


def mount_call():
    out = buf(1.1)
    put(out, 0, noise(0.9, 150, 1400, 0.45, 4), 0.8)
    put(out, 0.1, voices((146.8, 220.0), 0.9, 0.3), 0.18)
    put(out, 0.45, boom(90, 0.3, 0.6), 0.5)
    return out


def whoosh(dur, lo, hi):
    t = np.arange(int(dur * SR)) / SR
    return filt(rng.normal(0, 1, len(t)), lo, hi) * np.sin(np.pi * t / t[-1]) ** 2


def rattle(dur, n, f=900):
    """Стук костей: россыпь коротких деревянных щелчков."""
    out = buf(dur + 0.05)
    for _ in range(n):
        g = rng.uniform(f * 0.7, f * 1.9)
        t = np.arange(int(0.035 * SR)) / SR
        x = (np.sin(2 * np.pi * g * t) + filt(rng.normal(0, 1, len(t)), g * 0.8, g * 2.2)) * np.exp(-t * 150)
        put(out, rng.uniform(0, dur), x, rng.uniform(0.3, 1.0))
    return out


def vocal(dur, f0, f1, formants, rough=0.08, breath=0.25):
    """Голос существа: неровные импульсы связок через резонансы глотки."""
    n = int(dur * SR)
    t = np.arange(n) / SR
    f = np.linspace(f0, f1, n) * (1 + rough * filt(rng.normal(0, 1, n), None, 40) * 5)
    saw = 2 * ((np.cumsum(f) / SR) % 1) - 1
    x = saw + breath * rng.normal(0, 1, n)
    y = sum(filt(x, fc * 0.8, fc * 1.2) * g for fc, g in formants)
    y = np.tanh(2.5 * y / np.abs(y).max())
    return y * np.minimum(1, t / (dur * 0.15)) * np.clip((dur - t) / (dur * 0.4), 0, 1)


def voice_small():
    return vocal(0.22, 520, 380, ((900, 1), (2400, 0.5)), 0.05, 0.15)


def voice_wet():
    out = buf(0.35)
    put(out, 0, vocal(0.28, 150, 95, ((500, 1), (1300, 0.4)), 0.2, 0.3))
    for _ in range(8):
        put(out, rng.uniform(0, 0.22), bubble(rng.uniform(250, 900), 0.05), 0.25)
    return out


def voice_grunt():
    return vocal(0.34, 135, 85, ((550, 1), (1000, 0.6), (2300, 0.2)), 0.12, 0.3)


def voice_beast():
    return vocal(0.65, 95, 62, ((350, 1), (750, 0.7), (1700, 0.2)), 0.22, 0.5)


def voice_demon():
    out = buf(0.7)
    put(out, 0, vocal(0.6, 105, 70, ((450, 1), (850, 0.6), (2600, 0.25)), 0.18, 0.4))
    put(out, 0, vocal(0.6, 71, 49, ((300, 1), (650, 0.5)), 0.2, 0.3), 0.7)
    return out


def body_fall():
    out = buf(0.55)
    put(out, 0, boom(85, 0.22, 0.8), 1.0)
    put(out, 0.13, boom(70, 0.16, 0.6), 0.45)
    put(out, 0.02, noise(0.35, 300, 1800, 0.03, 5), 0.2)
    return out


def boss_death():
    out = buf(3.0)
    put(out, 0, vocal(1.9, 110, 38, ((320, 1), (700, 0.7), (1600, 0.2)), 0.2, 0.5), 0.8)
    put(out, 1.3, boom(48, 0.9, 0.9), 1.0)
    put(out, 1.35, noise(1.4, 100, 900, 0.02, 5), 0.4)
    put(out, 1.5, voices((146.8, 220.0, 293.7), 1.4, 0.4), 0.2)
    return out


def staff_hit():
    out = buf(0.35)
    put(out, 0, whoosh(0.1, 500, 2500), 0.5)
    put(out, 0.07, boom(140, 0.16, 0.7), 1.0)
    put(out, 0.07, rattle(0.01, 2, 500), 0.4)
    return out


def bolt_shot():
    out = buf(0.35)
    t = np.arange(int(0.16 * SR)) / SR
    put(out, 0, np.sin(2 * np.pi * 180 * t * (1 - 0.6 * t)) * np.exp(-t * 35), 0.8)
    put(out, 0, noise(0.04, 1200, 4000, 0.001, 6), 0.5)
    put(out, 0.03, whoosh(0.2, 1500, 5000), 0.35)
    return out


def minion_hit():
    out = buf(0.3)
    put(out, 0, rattle(0.03, 4), 0.7)
    put(out, 0, boom(190, 0.09, 0.9), 0.7)
    put(out, 0, coin(1500, 0.18), 0.12)
    return out


def minion_magic():
    out = buf(0.5)
    put(out, 0, whoosh(0.35, 900, 4500), 0.6)
    for i, f in enumerate((1318.5, 1760.0)):
        put(out, 0.03 + i * 0.05, chime(f, 0.35), 0.15)
    return out


def enemy_hit():
    out = buf(0.22)
    put(out, 0, boom(115, 0.13, 1.0), 1.0)
    put(out, 0, noise(0.07, 700, 2600, 0.002, 6), 0.4)
    return out


def swing():
    return whoosh(0.22, 250, 1800)


def crit():
    out = buf(0.8)
    put(out, 0, boom(70, 0.3, 0.4), 0.9)
    put(out, 0, noise(0.12, 2000, 7000, 0.001, 6), 0.4)
    put(out, 0.01, coin(880, 0.6), 0.25)
    put(out, 0.01, chime(1760.0, 0.7), 0.12)
    return out


def skull_cast():
    out = buf(0.7)
    put(out, 0, whoosh(0.4, 300, 2600), 0.8)
    put(out, 0.02, voices((293.7, 440.0), 0.55, 0.08), 0.2)
    put(out, 0.05, chime(1174.7, 0.5), 0.12)
    return out


def skull_impact():
    out = buf(0.7)
    put(out, 0, boom(100, 0.25, 0.8), 1.0)
    put(out, 0, rattle(0.08, 9, 700), 0.4)
    for _ in range(18):
        put(out, rng.beta(1.2, 4) * 0.4, coin(rng.uniform(1800, 4200), 0.15), rng.uniform(0.03, 0.12))
    return out


def bone_blast():
    out = buf(1.2)
    put(out, 0, boom(55, 0.6, 0.8), 1.0)
    put(out, 0, noise(0.7, 200, 2500, 0.004, 5), 0.6)
    put(out, 0.02, rattle(0.5, 45, 800), 0.5)
    return out


def curse():
    out = buf(1.4)
    put(out, 0, voices((138.6, 196.0, 207.7), 1.35, 0.2), 0.5)
    put(out, 0, whoosh(1.1, 150, 900), 0.6)
    for _ in range(10):
        put(out, rng.uniform(0.1, 0.9), whoosh(0.16, 2500, 5500), 0.08)
    return out


def corpse_boom():
    out = buf(1.4)
    put(out, 0, boom(48, 0.7, 1.0), 1.0)
    put(out, 0, noise(0.9, 120, 1600, 0.004, 5), 0.8)
    for _ in range(30):
        put(out, rng.beta(1.3, 3) * 0.6, bubble(rng.uniform(120, 600), rng.uniform(0.04, 0.1)), rng.uniform(0.08, 0.3))
    put(out, 0.08, rattle(0.4, 16), 0.3)
    return out


def death_grip():
    out = buf(1.0)
    for i in range(12):
        put(out, i * 0.028, coin(rng.uniform(700, 1300), 0.14), 0.25)
    put(out, 0.05, whoosh(0.6, 150, 1200), 0.9)
    put(out, 0.5, boom(75, 0.35, 0.7), 0.9)
    return out


def blood_frenzy():
    out = buf(1.5)
    for at in (0.0, 0.24, 0.6, 0.84):
        put(out, at, boom(62, 0.22, 0.3), 1.0)
    put(out, 0, voices((110.0, 164.8, 220.0), 1.45, 0.35), 0.45)
    return out


def dark_heal():
    out = buf(1.4)
    put(out, 0, voices((220.0, 277.2, 329.6, 440.0), 1.3, 0.3), 0.3)
    for i, f in enumerate((659.3, 880.0, 1108.7, 1318.5)):
        put(out, 0.1 + i * 0.12, chime(f, 0.8), 0.18)
    put(out, 0, whoosh(0.8, 1200, 5000), 0.15)
    return out


def bone_shield():
    out = buf(0.9)
    put(out, 0, whoosh(0.35, 300, 1600), 0.5)
    put(out, 0.05, rattle(0.28, 22, 650), 0.5)
    put(out, 0.34, boom(130, 0.22, 0.5), 0.9)
    put(out, 0.34, coin(520, 0.5), 0.2)
    return out


def summon():
    out = buf(1.2)
    put(out, 0, whoosh(0.8, 120, 900), 0.8)
    put(out, 0.25, rattle(0.55, 28, 700), 0.45)
    put(out, 0.1, voices((146.8, 174.6), 0.9, 0.3), 0.2)
    put(out, 0.8, boom(80, 0.3, 0.6), 0.7)
    return out


for name, fn, peak in (('fish_cast', cast, 0.5), ('fish_plop', plop, 0.6), ('fish_bite', bite, 0.85), ('fish_pull', pull, 0.8),
                       ('fish_catch', catch, 0.45), ('fish_lost', lost, 0.6), ('raft_loop', raft, 0.6),
                       ('step_grass', step_grass, 0.35), ('step_stone', step_stone, 0.35), ('swim', swim, 0.4),
                       ('hoof', hoof, 0.4), ('gallop', gallop, 0.5), ('paw', paw, 0.4), ('wing', wing, 0.55),
                       ('bone_wings', bones, 0.3), ('jump', jump, 0.35), ('land', land, 0.5), ('lion_roar', roar, 0.55),
                       ('amb_wind', wind, 0.22), ('amb_shore', shore, 0.35), ('amb_birds', birds, 0.18), ('amb_drone', drone, 0.3),
                       ('amb_sanctuary', sanctuary, 0.2), ('amb_portal', portal, 0.4), ('portal_out', portal_out, 0.55),
                       ('ui_click', ui_click, 0.25), ('ui_open', ui_open, 0.35), ('ui_close', ui_close, 0.35),
                       ('coins', coins, 0.45), ('loot', loot, 0.45), ('equip', equip, 0.45), ('unequip', unequip, 0.35),
                       ('drink', drink, 0.6), ('scroll', scroll, 0.5), ('discard', discard, 0.5), ('anvil', anvil, 0.55),
                       ('level_up', level_up, 0.7), ('talent', talent, 0.45), ('quest_accept', quest_accept, 0.5),
                       ('quest_ready', quest_ready, 0.45), ('quest_done', quest_done, 0.6), ('hurt', hurt, 0.5),
                       ('death', death, 0.75), ('amb_heartbeat', heartbeat, 0.6), ('mount_call', mount_call, 0.55),
                       ('staff_hit', staff_hit, 0.5), ('bolt_shot', bolt_shot, 0.35), ('minion_hit', minion_hit, 0.25), ('minion_magic', minion_magic, 0.25), ('enemy_hit', enemy_hit, 0.35), ('swing', swing, 0.2), ('crit', crit, 0.5), ('skull_cast', skull_cast, 0.45), ('skull_impact', skull_impact, 0.55), ('bone_blast', bone_blast, 0.7), ('curse', curse, 0.5), ('corpse_boom', corpse_boom, 0.7), ('death_grip', death_grip, 0.55), ('blood_frenzy', blood_frenzy, 0.65), ('dark_heal', dark_heal, 0.5), ('bone_shield', bone_shield, 0.55), ('summon', summon, 0.5), ('voice_small', voice_small, 0.3), ('voice_wet', voice_wet, 0.35), ('voice_grunt', voice_grunt, 0.4), ('voice_beast', voice_beast, 0.5), ('voice_demon', voice_demon, 0.5), ('body_fall', body_fall, 0.4), ('boss_death', boss_death, 0.8)):
    x = fn()
    x *= peak / np.abs(x).max()
    with wave.open(f'{sys.argv[1]}/{name}.wav', 'wb') as w:
        w.setnchannels(1); w.setsampwidth(2); w.setframerate(SR)
        w.writeframes((x * 32767).astype('<i2').tobytes())
    print(name, round(len(x) / SR, 2), 'rms', round(float(20 * np.log10(np.sqrt(np.mean(x ** 2)))), 1))
