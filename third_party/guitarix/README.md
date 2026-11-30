# Guitarix DSP subset

Vendored from **Guitarix** (`https://github.com/brummer10/guitarix`, `master`)
for amp-dsp's tube-stage, tone-stack and power-amp foundation.

## Licence

Most files are GPL-2.0-or-later; some Guitarix files are GPL-3.0-or-later, so
the combined work is GPL-3.0-or-later. The original copyright headers are
preserved. See `COPYING`.

## Included

| Path | Use |
|---|---|
| `DSP/valve.h` | table lookup / interpolation, `Ftube`, `Ranode` |
| `DSP/tube_tables/*.cc` | 12AX7, 12AT7, 12AU7, 12AY7, 6V6, 6L6GC, EL34, EL84, EF86, etc. |
| `DSP/plexipowerampel34_table.h` | Plexi EL34 power-amp transfer table |

The tone-stack values originate from CAPS (Tim Goetze), based on D. T. Yeh's
work. Preserve that attribution.

## Integration

- `src/guitarix_tables.cpp` includes `valve.h` exactly once and defines
  `__rt_data` empty. `valve.h` includes the generated `.cc` tables, so
  `third_party/guitarix/DSP/tube_tables` is on the include path.
- `include/amp/tube_stage.hpp` is the C++ port of `tubestageF/P`.
- `include/amp/tone_stack.hpp` is the C++ port of the Guitarix/CAPS tone-stack
  filter; the component values live in `include/amp/recipe.hpp`.
- `src/power_table.cpp` bridges the Plexi EL34 table.

The Guitarix UI, build system, Faust sources and IR packs are not vendored.
No reference IR or commercial cab content is included here.
