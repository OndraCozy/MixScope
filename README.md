# MixScope Monitor (VST3 / AU)

Metering + monitor-control plugin na master nebo monitorovací sběrnici: VU, PPM / True Peak,
LUFS (M / S / I / LRA), crest factor, korelace, goniometr, balance, stereo šíře a poslechové
pomůcky MONO / DIM / MUTE / LOW / SIDE / REF A/B s gain matchem. Latence 0 vzorků.

## Build přes GitHub

1. Nahraj obsah této složky do nového GitHub repozitáře (včetně skryté složky `.github`).
2. Záložka **Actions** → workflow *Build MixScope Monitor* se spustí sám (nebo *Run workflow*).
3. Po doběhnutí stáhni artefakt **MixScope-Monitor-macOS** (VST3 + AU, Apple Silicon i Intel).

## Instalace (Mac)

```
cp -R "MixScope Monitor.vst3"      ~/Library/Audio/Plug-Ins/VST3/
cp -R "MixScope Monitor.component" ~/Library/Audio/Plug-Ins/Components/
xattr -cr ~/Library/Audio/Plug-Ins/VST3/"MixScope Monitor.vst3"
xattr -cr ~/Library/Audio/Plug-Ins/Components/"MixScope Monitor.component"
```

Ve Studio One 6: *Options → Locations → VST Plug-ins → Rescan*. Plugin je v kategorii Analyzer.

## Ovládání

| Sekce | Co dělá |
|---|---|
| **VU (L/R)** | Klasická VU balistika (~300 ms do 99 %). 0 VU = sinus na nastavené referenci (výchozí −18 dBFS). |
| **PPM** | Sample peak s okamžitým náběhem, peak hold (bílá čárka), release v dB/s, tyrkysová čárka = true peak. CLIP LED se zamkne při dosažení stropu. **Klik do PPM oblasti = reset** max / clip. |
| **LUFS** | EBU R128: Momentary 400 ms, Short-term 3 s, Integrated (gating −70 / −10), LRA, PLR. Tlačítko RESET nuluje Integrated / LRA. |
| **Crest (3 s)** | Peak − RMS za poslední 3 s. Pod 6 dB = mix je hodně zploštělý. |
| **Korelace** | −1 … +1. Výchozí vzorec dle zadání `2ΣLR / (ΣL² + ΣR²)` (přímo odpovídá úbytku při součtu do mono); v nastavení lze přepnout na Pearson. Pod −70 dBFS se gatuje na 0. Upozornění při korelaci < 0 déle než ~1 s. |
| **Goniometr** | Svisle = mono, vodorovně = side / protifáze. Automatický zoom (číslo vpravo dole). |
| **Balance / Šíře** | Energetický rozdíl L/R v dB, podíl side energie (0 % mono, ~50 % nekorelované, 100 % jen side). |
| **MONO** | (L+R)/2 — mono materiál zůstane beze změny, protifáze se vyruší. |
| **DIM / MUTE** | Útlum −6/−10/−20/−30 dB (nastavení), resp. ticho. Plynulé 20ms přechody bez lupnutí. |
| **LOW** | Low-end check: Linkwitz-Riley 24 dB/okt dolní propust 60–250 Hz (výchozí 120 Hz). |
| **SIDE** | Poslech jen (L−R)/2 na oba kanály. |
| **REF / MATCH** | Poslech sidechain vstupu *Reference*. MATCH srovná hlasitost reference na short-term LUFS mixu (±24 dB), TRIM dolaďuje ručně. |

### Reference ve Studio One
Na stopě s referenční skladbou vypni výstup do masteru (nebo ji pošli jen jako send) a v plugin
okně MixScope otevři **Sidechain** → zaškrtni referenční stopu. Pak REF přepíná mix ↔ referenci.

## Bezpečnost exportu

* Měřicí větev je pasivní; když je monitor sekce vypnutá, výstup je **bit-identický** se vstupem.
* **Bypass monitor on render** (výchozí zapnuto): při offline exportu se MONO/DIM/MUTE/LOW/SIDE/REF
  ignorují. Pozor — při *real-time* exportu to host nehlásí, proto je aktivní monitor sekce
  vždy signalizovaná oranžovým rámečkem a bannerem.
* Monitor přepínače se při otevření projektu vždy resetují na vypnuto.
* Měření je vždy z mixu (před monitor sekcí), takže MONO/DIM neovlivní čísla.

## Testy DSP

```
c++ -std=c++17 -O2 -I Source tests/test_dsp.cpp -o dsp_tests && ./dsp_tests
```

Pokrývá edge casy ze zadání: ticho / denormály (bez NaN, korelace gatovaná), čisté mono (+1.0,
MONO bit-identické), protifáze (−1.0, MONO = ticho), jednosamplová špička (PPM ji chytí, VU zůstane
klidné), kalibraci VU a balistiku, LUFS −23 referenci, LRA dle EBU 3342, true peak, monitor sekci.
