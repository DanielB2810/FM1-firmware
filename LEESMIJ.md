# CZ-101 voor de M-VAVE FM-1

`app/` is een fm1-base-app (C11). Basis: https://github.com/charlesvestal/fm1-base (getest met commit 7bc43d4).

## Bouwen (Linux x86-64; op macOS gaat de toolchain via Docker/podman)

    git clone --recursive https://github.com/charlesvestal/fm1-base
    cp -r app fm1-base/czfm1
    cd fm1-base
    tools/setup_toolchain.sh              # JieLi-toolchain en SDK-bestanden, met hashcontrole
    python3 tools/build.py czfm1          # -> czfm1/build/CZFM1-*.fwsc
    python3 tools/fm1_install.py --info   # FM-1 gevonden?
    python3 tools/fm1_install.py czfm1/build/<bestand>.fwsc

Zonder hardware:  `python3 tools/build.py czfm1 --host` (simulator) of `--web` (browser, vereist Zig).
Simulator-test:   `czfm1/build/host/czfm1_host smoke.txt uitvoermap`   (kopieer test/smoke.txt)

Lees vóór het flashen in de fm1-base README het deel over herstel. Deze firmware is nog nooit op een FM-1 gestart.

## Bediening

PRESET: 1-32 fabriek, 33-40 eigen slots. MASTER: volume. OCT-/OCT+: octaaf. REC: alle noten uit.
SELECT: pagina bladeren (op ENVELOPE: stap). ALGO: line 1/2 (op ENVELOPE: DCA/DCW/DCO per line).
Onderaan elke pagina staat welke knop wat doet; de vakjes 1-4 zijn K1-K4.

| Knop | Pagina | K1 | K2 | K3 | K4 |
|---|---|---|---|---|---|
| HOME | Play | timbre | vibrato-diepte | delay-mix | reverb-mix |
| EDIT (nogmaals: line 1/2) | Line/wave | line select | wave A | wave B | ring/noise |
| SEL | Detune | octaaf | halve tonen | fine | line select |
| ENV (nogmaals: DCA/DCW/DCO) | Envelope | rate | level | sustain | end |
| SEL nogmaals | Key follow | L1 DCW | L1 DCA | L2 DCW | L2 DCA |
| LFO | Vibrato | vorm | delay | rate | depth |
| FX | Delay | tijd of verdeling | feedback | damping | mix |
| FX nogmaals | Reverb (hall) | size | damping | mix | |
| ARP | Randomize | osc/wave | alle envelopes | hele patch | undo |
| GLO | Global | bend range | porta-tijd | portamento | solo |
| SAVE | Opslaan | slot | | | |

Op de effectpagina's: PLAY = effect aan/uit, SEQ (delay) = vrij / 1/4 / 1/8. / 1/8 / 1/16 op MIDI-clock.
SAVE opent de slotkeuze, nogmaals SAVE schrijft patch en instellingen.

### Randomizer

- ARP opent RANDOMIZE; elke draaistap aan K1-K3 is een nieuwe worp.
- SEQ op LINE/WAVE of DETUNE: nieuwe oscillators (line, wave A/B, detune, ring/noise).
- SEQ op ENVELOPE: alleen de getoonde envelope van de getoonde line.
- Undo (K4) gaat terug naar de patch van vóór de laatste reeks worpen. Na een handmatige patchwijziging,
  presetwissel of SAVE begint een nieuwe reeks.
- Een worp breekt klinkende noten af. Delay, reverb, timbre en global blijven staan.

Delay en reverb staan uit bij het opstarten en na elke presetwissel. Het droge signaal blijft altijd op 100 %.
Key follow werkt vanaf de volgende noot. Zet je vibrato-diepte aan terwijl rate 0 is, dan wordt rate 55.

## MIDI

Note on/off (velocity genegeerd), pitch bend, Program Change 1-40, clock.
CC1 vibrato aan/uit (0 = uit), CC5 porta-tijd, CC65 portamento, CC64 sustain, CC71 timbre, CC91 reverb-mix,
CC94 delay-mix, CC120/123 alles uit.
CZ-101 SysEx-toondumps: alleen via USB, als één bericht (F0 44 00 00 7n ... 256 nibbles F7). De handshake
die sommige librarians verwachten is er niet.

## Patches

1-16 (A-1..B-8): bytes uit de ROM. 17-32 (C-1..D-8): omgezet uit de CZ V-bank:

    python3 tools/convert_bank.py bank.czvx preset_patch_rom.bin app/cz_bank.h

## Tests

    gcc -std=c11 -O2 -Iapp test/random_test.c app/dsp/{upd933,cz_synth,cz_params}.c -o rnd && ./rnd
    czfm1/build/host/czfm1_host test/ui_test.txt uitvoermap    # schermen en bediening, in de simulator
    gcc -std=c11 -O1 -fsanitize=address,undefined test/engine_test.c app/dsp/{upd933,cz_synth,cz_params,fx_engine}.c -lm -o engine && ./engine
    gcc -std=c11 -O2 test/fx_test.c app/dsp/fx_engine.c -lm -o fx && ./fx
    python3 test/make_ref.py upd933.cpp test/ref.h
    gcc -std=c99 -O2 -c app/dsp/upd933.c -o upd933.o
    g++ -std=c++20 -O2 test/compare.cpp upd933.o -o compare && ./compare

## Licenties

dsp/upd933.* en cz_tables.h: afgeleid van MAME (BSD-3-Clause, Devin Acker). cz_bank.h bevat data van Casio en
uit de Arturia-bank: houd dat privé. fm1-base: MPL-2.0.
