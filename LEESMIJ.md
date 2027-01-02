# CZ-101 voor de M-VAVE FM-1

`app/` is een fm1-base-app (C11). Basis: https://github.com/charlesvestal/fm1-base (getest met commit 7bc43d4).

Engelstalige quick start: `FM1-CZ101-QuickStart.pdf`.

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

Lees vóór het flashen in de fm1-base README het deel over herstel. v2.1.2 draait op een FM-1; de chorus van v2.2.0 is alleen in de simulator getest.

## Bediening

PRESET: 1-32 fabriek, 33-40 eigen slots (40 = INIT PATCH zolang je daar niets bewaart). MASTER: volume. OCT-/OCT+: octaaf.
REC: opname en metronoom aan/uit op elke pagina behalve TRACKS (zie v2.2.1).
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
| FX nog eens | Stereo chorus | rate | depth | tone | mix |
| ARP | Randomize | osc/wave | alle envelopes | hele patch | undo |
| GLO | Global | bend range | porta-tijd | portamento | solo |
| SAVE | Opslaan | slot | | | |

FX bladert DELAY > REVERB > CHORUS. Op de effectpagina's: PLAY = effect aan/uit, SEQ (delay) = vrij / 1/4 / 1/8. / 1/8 / 1/16 op MIDI-clock.
SAVE opent de slotkeuze, nogmaals SAVE schrijft patch en instellingen.

### Randomizer

- ARP opent RANDOMIZE; elke draaistap aan K1-K3 is een nieuwe worp.
- SEQ op LINE/WAVE of DETUNE: nieuwe oscillators (line, wave A/B, detune, ring/noise).
- SEQ op ENVELOPE: alleen de getoonde envelope van de getoonde line.
- Undo (K4) gaat terug naar de patch van vóór de laatste reeks worpen. Na een handmatige patchwijziging,
  presetwissel of SAVE begint een nieuwe reeks.
- Een worp breekt klinkende noten af. Delay, reverb, timbre en global blijven staan.

Delay en reverb staan uit bij het opstarten en na elke presetwissel. Bij delay en reverb blijft het droge signaal
op 100 %. De chorus werkt anders, zie hieronder.
Key follow werkt vanaf de volgende noot. Zet je vibrato-diepte aan terwijl rate 0 is, dan wordt rate 55.

## v2.0.0: sequencer en synthetische drums

8 sporen van 16 stappen: spoor 1 = drums (BD SD CP CH OH TM), spoor 2 t/m 8 = zeven monofone CZ-101-sporen met elk een eigen preset (1-40).
Alle v1.1.0-pagina's en knoppen werken als voorheen.

| Knop | Werking |
|---|---|
| SEQ | sequencer openen, daarna TRACKS > DRUMS > SYNTH. Op DELAY, ENVELOPE, LINE/WAVE en DETUNE houdt SEQ zijn oude functie: eerst HOME |
| PLAY | start/stop, overal behalve op DELAY, REVERB en CHORUS (daar: effect aan/uit voor het live geluid) |
| REC | overal: opname aan/uit. Op TRACKS: pattern kopiëren |
| SAVE | in de sequencerschermen: alle 8 patterns, chain, mixer, drumklank en spoorklanken bewaren |
| OCT-/OCT+ | op TRACKS: CHAIN lager/hoger (OFF, 1-8); elders octaaf |
| een synthknop (HOME, EDIT, ...) | terug naar die pagina; de sequencer speelt door |

| Scherm | Toetsen | K1-K4 | ALGO / SELECT |
|---|---|---|---|
| TRACKS | witte 1-8: spoor mute | BPM, TRK LEVEL, DLY SEND, REV SEND | ALGO: spoor / SELECT: pattern |
| DRUMS | witte 1-16: stappen; zwarte 1-6: BD..TM mute | zie hieronder | instrument / stap |
| SYNTH | witte 1-16: stap aan/uit | preset, noot (-, HOLD, C1-C7), level, stap | spoor / stap |

K1-K4 per drum: BD tune, punch, decay, level. SD tune, tone, snappy, level. CP tone, decay, spread, level.
CH/OH (gedeeld) tone, CH decay, OH decay, level. TM tune, decay, pitch, level (decay onder 15 = rimshot).

Opnemen: zie v2.2.1. In SYNTH speelt elke toets een noot in (gestopt: stap voor stap).
In DRUMS slaan de zwarte toetsen dan aan en nemen op. Toetsen die de sequencer niet gebruikt, spelen de live patch.

Goed om te weten:

- Sporen en live toetsenbord delen **8 stemmen als delay en reverb helemaal uit staan, en 6 stemmen zodra er een in
  gebruik is** (een spoor-send boven 0 of live DELAY/REVERB MIX). Een preset met twee lines (1+1', 1+2') kost er 2.
  Live noten gaan voor op de sporen. Met een effect aan vervalt bij een 7e live stem de oudste, ook als je de toets
  nog indrukt.
- SAVE schrijft naar flash en onderbreekt het geluid heel even.
- Op TRACKS staan CPU-belasting en gemiste blokken (X). Komt een blok boven 90 %, dan geven de sporen tijdelijk
  stemmen op (minimaal 4); dat vangnet beperkt het live spelen niet.
- v1.1.0-userpresets en instellingen blijven; de patterns hebben een eigen opslagplek (OBJ_SEQ, 0xDA000).

## v2.2.0: stereo chorus

- FX bladert nu DELAY > REVERB > CHORUS. PLAY op de chorus-pagina zet hem aan of uit (eerste keer met MIX 50).
- K1 RATE (ongeveer 0,1-6 Hz), K2 DEPTH (tot +-4 ms rond 8 ms), K3 TONE (laag = warm en donker), K4 MIX
  (0 = droog, 50 = klassieke chorus, 100 = alleen het bewerkte signaal, een vibrato).
- De chorus ligt over de hele mix: live spel, synthsporen, drums, delay en reverb. De metronoom blijft erbuiten.
- Hij is globaal: een presetwissel laat hem staan en zijn stand (ook aan/uit) blijft bewaard. Bewaren gebeurt met
  SAVE in een sequencerscherm, of samen met een patch (SAVE, SAVE op een synthpagina).
- De chorus telt niet mee voor de stemmengrens: die hangt alleen af van delay en reverb.
- Uit = de chorus raakt het geluid niet aan.
- Instellingen van v2.1.2 en ouder worden gewoon ingeladen, met de chorus uit.
- Buffer: 2 x 1024 samples (4 KB) in PLAT_POOL. Geen float of malloc.
- Getest in de simulator, niet op een FM-1. Extra CPU, geteld op x86: ongeveer 3 % van het totaal
  (bij 49 % dus ongeveer 50-51 %).

## v2.1.2

### Sends per spoor
- Op TRACKS: K3 = DLY SEND, K4 = REV SEND van het gekozen spoor (OFF, 1-100 %). D en R in de lijst tonen wat aanstaat.
- Eén delay en één reverb voor alles. Een send boven 0 zet het effect vanzelf aan; tijd, feedback, size en damping
  stel je in op de FX-pagina's.
- HOME K3/K4 (DELAY/REVERB MIX) en PLAY op de FX-pagina's gelden voor het live toetsenbord. "FX: TRACKS" betekent:
  live uit, maar sporen gebruiken het effect.
- Verschil met v2.0.0: de synthsporen volgen HOME K3/K4 niet meer; ze zijn droog tot je hun send opendraait.
- Staat REVERB MIX (live) aan, dan gaan de echo's van de delay ook in de reverb, net als in v2.0.0.
- Zolang geen spoor naar een effect stuurt, klinkt het live geluid (tot 6 stemmen) sample voor sample als v2.0.0.

### Patterns en chain
- 8 patterns (P1-P8) met drumstappen en noten. Mute, level, sends en presets gelden voor alle patterns.
- SELECT op TRACKS kiest. Tijdens het spelen gaat het nieuwe pattern in na stap 16 (P1->P2).
- REC op TRACKS kopieert naar het volgende pattern en gaat ernaartoe (spelend: na stap 16; tot dan bewerk je
  nog het oude). Staat daar al iets anders, druk dan binnen 2 seconden nog eens.
- CHAIN N (OCT-/OCT+ op TRACKS): P1 t/m PN achter elkaar. Een eigen keuze met SELECT gaat voor.

### Een lopend spoor tweaken
- Speelt de sequencer, kies dan spoor 2-8 en druk op HOME, ENV, EDIT, SEL of LFO. Bovenin staat T2..T8: de knoppen
  werken op dat spoor. HOME K3/K4 zijn daar de sends van het spoor.
- De PRESET-knop wisselt dan de preset van het spoor (bewerkingen vervallen). SAVE, SAVE bewaart de klank in een
  eigen slot voor dit spoor. Zonder slot: SAVE in de sequencer bewaart de klank bij het patroon.
- De toetsen blijven de live patch spelen. Terug naar de live patch: SEQ, spoor 1 kiezen, HOME.

### Metronoom
Klinkt zolang REC aanstaat (sinds v2.2.1 ook gestopt en op elke pagina): 1200 Hz op stap 1, 800 Hz op 5, 9 en 13,
buiten delay, reverb en chorus.

### MIDI-sync
- Start, Stop, Continue en Clock (USB, TRS, Bluetooth) sturen de sequencer; 6 clocks per stap. Bovenin staat EXT.
  In Ableton: Sync aanzetten op de uitgang naar de FM-1. Start begint vooraan (bij CHAIN op P1).
- Valt de clock een halve seconde weg, dan stopt de sequencer.
- Start je zelf met PLAY zonder binnenkomende clock, dan stuurt de FM-1 Start, Clock en Stop over USB en Bluetooth.
  Gebruik in de DAW één richting tegelijk (FM-1 als master of als volger).
- Een clock wordt per audioblok verwerkt: tot ongeveer 6 ms speling. Uitgaande clock idem.

### CPU
v2.1.2 op een FM-1: ongeveer 49 % met X = 0 (gemeten door de gebruiker). Het vangnet (sporen geven stemmen op
boven 90 %) werkt zoals voorheen.

### Opslag
Een patroon van v2.0.0 wordt P1. Een zelf ingestelde DRUM REV SEND wordt de REV SEND van spoor 1 (de oude
standaard 15 niet). Na SAVE in v2.1.2 kan v2.0.0 het patroon niet meer lezen.

## v2.2.1: opnemen vanaf elke pagina, count-in, INIT PATCH

### REC
- REC zet de opname aan of uit op elke pagina behalve TRACKS (daar blijft het pattern kopiëren). Een rode **REC**
  staat dan in de bovenste balk. REC blijft aan als je van pagina wisselt, ook over TRACKS heen.
- De metronoom begint meteen op het ingestelde BPM. Zolang de sequencer stilstaat wordt er niets opgenomen: vrij
  oefenen. Uitzondering: op SYNTH en DRUMS werkt de stap-voor-stap invoer zoals in v2.2.0.
- Druk je op een synthpagina op REC terwijl spoor 1 (DRUMS) gekozen is, dan wordt dat het laatst gekozen synthspoor
  (standaard 2).
- **Alle noten uit** (was: REC buiten de sequencer): druk gestopt op een synthpagina twee keer op REC (aan en weer
  uit). Bij het uitzetten gaan alle noten uit. Stoppen tijdens het spelen doe je met PLAY.

### PLAY met REC aan: 2 maten aftellen
- 8 tikken (hoog op tel 1 van elke maat), bovenin **CNT 1** en **CNT 2**. Daarna begint de sequencer op stap 1, de
  metronoom loopt door en alles wat je op de toetsen speelt wordt opgenomen, op elke pagina.
- Een noot tot een halve stap vóór de eerste tel komt op stap 1.
- Aangehouden noten worden HOLD-stappen (hooguit 16 stappen in totaal). Sporen zijn monofoon: de laatste toets telt.
- PLAY of REC tijdens het aftellen breekt af.
- Speelt de sequencer al, dan start REC de opname meteen (punch-in) en stopt REC hem weer (punch-out).
- Geen count-in als er een externe MIDI clock loopt of als de DAW start: dan volgt de FM-1 de DAW.
- Op DELAY, REVERB en CHORUS blijft PLAY het effect schakelen. Start of stop op een andere pagina.

### Goed om te weten
- Op de synthpagina's hoor je tijdens het inspelen je live-geluid, maar het pattern speelt later af met de **preset van
  het spoor**. Kies die op SYNTH met K1.
- In het standaardpattern staat op spoor 2 al een baslijn; wat je inspeelt komt daar doorheen.
- Noten van een extern MIDI-keyboard worden niet opgenomen, alleen de toetsen van de FM-1.
- Bewaren: SAVE in een sequencerscherm (SEQ). SAVE op een synthpagina bewaart de patch, niet het pattern.

### INIT PATCH (slot 40)
Line 1, zaagtand, geen detune, vibrato, ring/noise of effecten; de toon houdt aan zolang je de toets indrukt.
Heb je in slot 40 al iets bewaard, dan blijft dat gewoon staan. Bewaar je zelf iets in slot 40, dan is INIT PATCH daar
weg. Druk je vanuit INIT PATCH op SAVE, dan wordt het eerste lege slot voorgesteld.

### CZ-101-patches (.syx) via USB inladen en opslaan
1. Sluit de FM-1 met USB aan en zet hem op HOME (of een andere synthpagina).
2. Stuur het `.syx`-bestand met een SysEx-programma (bv. SysEx Librarian op macOS, MIDI-OX op Windows) naar de poort
   van de FM-1. Eén klank per keer.
3. Op het scherm verschijnt **SYSEX GELADEN**. Speel om te proberen.
4. **SAVE**, kies met K1 slot 33-40 (1-8), nogmaals **SAVE**.

Werkt met CZ-101-toondumps van één klank (256 nibbles, 263 of 264 bytes). Andere formaten en banken in één bericht
worden genegeerd. Tot je SAVE doet is de klank weg na een presetwissel of uitzetten.

### Getest
In de simulator, niet op een FM-1. Zonder REC is de audio in de simulator bit-gelijk aan v2.2.0.
Geen wijzigingen aan de synth-, drum- en effectcode; opslagindeling gelijk, dus slots en patterns blijven.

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

    gcc -std=c11 -O2 -D_DEFAULT_SOURCE -Iapp test/seq_test.c app/seq_engine.c app/dsp/{upd933,cz_synth,cz_params,cz_multi,drum_synth}.c -o seq && ./seq
    czfm1/build/host/czfm1_host test/seq_ui_test.txt uitvoermap   # sequencerschermen en bediening
    czfm1/build/host/czfm1_host test/v21_ui_test.txt uitvoermap   # sends, patterns, spoor tweaken, metronoom, sync
    gcc -std=c11 -O2 -Iapp test/chorus_test.c app/dsp/fx_engine.c -lm -o chorus && ./chorus
    czfm1/build/host/czfm1_host test/chorus_ui_test.txt uitvoermap   # chorus-pagina
    gcc -std=c11 -O2 -Iapp test/countin_test.c app/seq_engine.c app/dsp/{upd933,cz_synth,cz_params,cz_multi,drum_synth}.c -o countin && ./countin
    czfm1/build/host/czfm1_host test/v221_ui_test.txt uitvoermap     # REC, count-in, HOLD, INIT PATCH, SysEx

## Licenties

dsp/upd933.* en cz_tables.h: afgeleid van MAME (BSD-3-Clause, Devin Acker). cz_bank.h bevat data van Casio en
uit de Arturia-bank: houd dat privé. fm1-base: MPL-2.0.
