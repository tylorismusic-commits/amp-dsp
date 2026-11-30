# amp-dsp

Three-amp guitar DSP for Tre Suite: **Twin** (blackface clean), **Deux**
(Super Lead) and **Block 120** (5150), with a Fender/Marshall/Peavey passive
tone stack, an EL34/6L6-style power stage, 2x/4x oversampling and a two-slot
cab IR section.

GPL-3.0-or-later. Header-only DSP plus two translation units for the Guitarix
tube and power-amp tables.

## Signal path

```
input trim → pre high-pass → pre focus → bright cap → gain
  → tube stages (3 / 4 / 6) → tone stack → makeup → post body/focus
  → DC block → power amp (2x or 4x) → presence/resonance → master
  → air → DC block → two-slot cab → output
```

The suite adds pitch, gate, boost, wah, delay and reverb around this block;
`amp-dsp` deliberately stops at the cab.

## Build

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
ctest --test-dir build --output-on-failure
```

The test takes an optional IR directory. Without one it still runs the amp
checks and skips the cab checks:

```sh
./build/amp_dsp_test ../tre-suite/assets/irs
./build/amp_dsp_test ../tre-suite/assets/irs --render /tmp/amp-renders
```

`--render` writes 24-bit 48 kHz WAVs for Twin, Deux, Block 120 and a Deux HQ
pass.

## Use

```cpp
amp::Engine engine;
engine.prepare(48000.0);
engine.loadCabs("/path/to/assets/irs");   // cab_<name>_{57,121,blend}.wav

amp::Controls c;
c.amp = amp::AmpId::Twin;
c.gain = 0.5f;  c.bass = 0.5f;  c.mid = 0.6f;  c.treble = 0.6f;
c.cab[0] = {engine.cabLibrary().find("twin"), amp::CabLibrary::k57,
            0.0f, 0.0f, false, false};
c.cab[1].set = -1;
engine.setControls(c);

engine.process(left, right, frames);      // in place, stereo
```

`CabSlotConfig` is `{set, mic, levelDb, pan, phase, bypass}`.  There is no
blend knob: the two slot levels set the balance.  The cab page in the suite
maps directly onto the two slots.

## Contents

| Path | Purpose |
|---|---|
| `include/amp/tube_stage.hpp` | Guitarix-derived common-cathode stage |
| `include/amp/tone_stack.hpp` | passive Bassman/JTM45/JCM800/AC30/Peavey/... stack |
| `include/amp/power_amp.hpp` | feedback, sag, presence/resonance, Plexi table |
| `include/amp/recipe.hpp` | Twin, Deux and Block 120 voicings |
| `include/amp/engine.hpp` | the three-amp block |
| `include/amp/cab_section.hpp` | factory library and the two-slot cab |
| `include/amp/oversample.hpp` | 2x half-band pair |
| `include/amp/wav.hpp` | minimal WAV reader for IRs |

## Tuning

The recipes are first-pass voicings: the structure is production, the numbers
are not final.  The Twin cab is the generated CC0 2x12 in
`tre-suite/assets/irs/twin`; Deux uses the Hot Rod 4x12 and Block 120 the
Peavey 4x12 by default.  Reference captures are analysis-only and live outside
this repository.

## Licence

GPL-3.0-or-later.  The tube tables, tone-stack topology and Plexi power-amp
table are derived from Guitarix (GPL-2.0-or-later), so the combined work is
GPL-3.0-or-later.  See `NOTICE.md` and `third_party/guitarix/COPYING`.
