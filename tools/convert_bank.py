#!/usr/bin/env python3
"""czvx (Arturia CZ V) -> 128-byte CZ-patches. Gebruik: convert_bank.py bank.czvx preset_patch_rom.bin app/cz_bank.h"""
import sys, pathlib
from czvx import load

KFA = [0x00,0x08,0x11,0x1A,0x24,0x2F,0x3A,0x45,0x52,0x5F]
KFW = [0x00,0x1F,0x2C,0x39,0x46,0x53,0x60,0x6E,0x92,0xFF]
WAVE = [(0,0),(1,0),(2,0),(4,0),(5,0),(6,1),(6,2),(6,3)]     # paneel 1..8 -> (golfvorm, venster)

def v99(x): return int(round(x * 99))
def rate(kind, v):                       # ROM $2D70
    if kind == "dca": return v * 119 // 99
    if kind == "dcw": return v * 119 // 99 + 8
    return v * 127 // 99
def level(kind, v):                      # ROM $2D8E
    if kind == "dca": return v + 28 if v else 0
    if kind == "dcw": return v * 127 // 99
    return v if v < 64 else v + 4
def exp_word(x):                         # ROM $2CED
    c, b = x & 15, x & 0x70
    if not b: return c
    c |= 16
    while b != 16:
        b -= 16; c = (c << 1) | 1
    return c & 0xFFFF

def envelope(P, osc, kind):
    name = {"dca": "AMP", "dcw": "DCW", "dco": "Pitch"}[kind]
    eg = {"dca": "AMPEG", "dcw": "DCWEG", "dco": "PitchEG"}[kind]
    end = int(round(P[f"Osc{osc}_{eg}EndStage"] * 6)) + 1 if True else 0
    sus = int(round(P[f"Osc{osc}_{eg}SustainStage"] * 8))      # 0 = geen
    out, prev = [end], 0
    for i in range(1, 9):
        r = v99(P[f"Osc{osc}_MSEG{name}Stage{i}_Rate"])
        l = v99(P.get(f"Osc{osc}_MSEG{name}Stage{i}_Level", 0.0)) if i < 8 else 0
        rb, lb = rate(kind, r), level(kind, l)
        if l < prev: rb |= 0x80
        if i == sus: lb |= 0x80
        prev = l; out += [rb, lb]
    return out

def wave_bytes(a, b, window_from_a=True):
    wa, wina = WAVE[a - 1]
    w = wa << 13 | wina << 6
    if b:
        wb, winb = WAVE[b - 1]
        w |= wb << 10 | 1 << 9
        if winb and not wina: w |= winb << 6
    return [w >> 8, w & 0xFF]

def patch(P):
    p = bytearray(128)
    mode = int(round(P["LineMode"] * 3))                        # Arturia: 1, 2, 1+2', 1+1'
    octave = int(round((P["OctaveShift"] - 0.5) * 4))
    p[0] = [0,1,3,2][mode] | (4 if octave > 0 else 8 if octave < 0 else 0)
    f = (P["Line2DetuneFine"] - 0.5) * 120
    s = (P["Line2DetuneSemi"] - 0.5) * 22
    o = (P["Line2DetuneOctave"] - 0.5) * 6
    f, s, o = int(round(f)), int(round(s)), int(round(o))
    a = abs(f); a += 0 if a <= 15 else 1 if a <= 30 else 2 if a <= 45 else 3
    p[1] = 1 if (f < 0 or s < 0 or o < 0) else 0
    p[2] = a << 2
    p[3] = abs(o) * 12 + abs(s)
    p[4] = {1: 0x04, 2: 0x08, 3: 0x20, 4: 0x02}[int(round(P["VibratoWave"] * 6))]
    d, r, dp = v99(P["VibratoDelay"]), v99(P["VibratoRate"]), v99(P["VibratoDepth"])
    for at, raw, word in ((5, d, exp_word(d)), (8, r, (exp_word(r + 1) << 5) & 0xFFFF),
                          (11, dp, 0x300 if dp == 99 else exp_word(dp + 1))):
        p[at:at+3] = bytes([raw, word & 0xFF, word >> 8])
    ring = int(round(P["ModMode"] * 2))                         # 0 uit, 1 ring, 2 noise
    for line, osc in enumerate((1, 2)):
        at = 0x0E + 57 * line
        ka_, kb_ = int(round(P[f"Osc{osc}_WaveA"] * 8)), int(round(P[f"Osc{osc}_WaveB"] * 8))
        w = wave_bytes(ka_ + 1, 0 if kb_ == ka_ else kb_ + 1)
        if line == 0: w[1] |= {0: 0, 1: 0x20, 2: 0x18}[ring]
        ka, kw = v99_9(P[f"Osc{osc}_AMPEGKeyFollow"]), v99_9(P[f"Osc{osc}_DCWEGKeyFollow"])
        body = w + [ka, KFA[ka], kw, KFW[kw]]
        for kind in ("dca", "dcw", "dco"): body += envelope(P, osc, kind)
        p[at:at+57] = bytes(body)
    return bytes(p)

def v99_9(x): return int(round(x * 9))

FIELDS = [(0,1,"pflag"),(1,4,"detune"),(4,14,"vibrato")]
for l in range(2):
    b = 0x0E + 57 * l
    FIELDS += [(b,b+2,"wave"),(b+2,b+6,"keyfollow"),(b+6,b+23,"dca"),(b+23,b+40,"dcw"),(b+40,b+57,"dco")]

def audible(p):
    """Alleen wat de klank bepaalt: stappen na het eindpunt tellen niet mee."""
    q = bytearray(p)
    for l in range(2):
        for off in (6, 23, 40):
            at = 0x0E + 57*l + off
            end = q[at] & 7
            q[at + 1 + 2*(end+1): at + 17] = bytes(16 - 2*(end+1))
            q[at + 2 + 2*end] = 0                      # eindniveau: firmware forceert 0
            q[at + 1 + 2*end] &= 0x7F
    return q

if __name__ == "__main__":
    bank = load(sys.argv[1]); rom = pathlib.Path(sys.argv[2]).read_bytes()
    patches = [patch(P) for _, P in bank]
    total = {}
    for i in range(16):
        a, b = audible(patches[i]), audible(rom[i*128:(i+1)*128])
        for lo, hi, n in FIELDS:
            if a[lo:hi] != b[lo:hi]: total.setdefault(n, []).append(i)
    print("velden die afwijken van de ROM (preset-index):", total)
    names = [n.split(" ", 1)[1] for n, _ in bank]
    final = [rom[i*128:(i+1)*128] for i in range(16)] + patches[16:]
    h = "#pragma once\n#include <stdint.h>\n// 1-16: bytes uit de ROM. 17-32: omgezet uit de CZ V-bank.\n"
    h += "static const uint8_t CZ_BANK[32][128] = {\n" + ",\n".join("  {" + ",".join(f"0x{x:02x}" for x in p) + "}" for p in final) + "\n};\n"
    h += "static const char *const CZ_NAME[32] = {\n" + ",\n".join(f'  "{n}"' for n in names) + "\n};\n"
    pathlib.Path(sys.argv[3]).write_text(h)
