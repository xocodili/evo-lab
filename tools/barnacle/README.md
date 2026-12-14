# evo-lab-barnacle: the barnacle test

The baseline test of the vent world (Paul, 2026-12-14). One body, from a genome file, is placed alone in an empty world on a given seed, with its mouth on a sea vent. The test asks whether it can live on what the vent ejects.

The world is the one `evo-lab --headless` makes on that seed: terrain, tide, vents and their plumes, rot, and the field's byte cap. Nothing else is seeded: no founders and no feed bag. The tool only reads the sim (its ledgers and the field's probe telemetry), so sim behaviour is unchanged. The one exception is `--pin`, below.

The tool is not tied to one food source. It measures whatever objects the vents eject (today, the poem corpus), names each by its corpus file name, and counts it in bytes and value.

## Build and run (Windows, PowerShell, MinGW)

```powershell
cmake -B build -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=Release
cmake --build build --target evo-lab-barnacle
.\build\tools\barnacle\evo-lab-barnacle.exe --body data\genomes\library\stage3-puberty2-ind607.json `
    --seed 3 --vent deep --pin --out out\ind607_s3_deep_pin
```

Run it from the repository root, or from anywhere below it, so it can find `data/corpus/poems`. You can also point `EVOLAB_POEM_DIR` at the corpus.

```
evo-lab-barnacle --body PATH --seed N [--vent deep|median|INDEX] [--pin] [--ticks N]
                 [--every N] [--out PREFIX] [--supply X] [--entropy-rate X]
```

- `--vent`: which vent the mouth is placed on. A census runs first: the world alone for the run's ticks.
  - `deep` (the default): the always-open vent deepest at low tide (the tick of lowest water).
  - `median`: the median-depth always-open vent. With an even count it takes the shallower of the two middle vents.
  - an index into the field's vent list.

  Vents on the grid edge are excluded from `deep` and `median`.
- `--pin`: **a tool cheat, not physics.** Before every tick the tool moves the whole body back to its start position and heading. It uses the rigid move that best maps the body's start cells onto their start places, applies it to every cell, and zeroes the body's velocities. The body's shape, growth, drives and buds are its own. This gives the upper bound for a "true barnacle". Only the starting body is pinned: children drift freely. Without `--pin` the body is passive: its own genome, free to drift.
- `--ticks`: default 9,000 (5 days). "Late" means after day 1 (tick > 1,800).
- `--every`: the interval between rows of the per-tick CSV. Default 150.
- `--supply`, `--entropy-rate`: the world's dials, with the same defaults as `evo-lab`.

## Output

The console shows the vent census and choice, then the summary. The summary covers:

- net, intake and spend in units a tick, whole run and late;
- the vent's output a tick;
- the share of its own vent's output eaten;
- objects bitten, eaten to the end, and bytes per meal;
- the death tick and which cell died;
- births, each child and whether it is alive at the end;
- any bud still in the body at the end;
- the mouth's distance from the vent;
- ledger drift.

When `--pin` is on, the console and every CSV label the mode `pinned-CHEAT`.

With `--out PREFIX` the tool writes four files:

| File | Contents |
|---|---|
| `PREFIX_summary.csv` | One row: the summary above. |
| `PREFIX_ticks.csv` | One row every `--every` ticks. Organisms and births; the body's cells, store, buds, bud cells built and sac store; mouth–vent distance; whether the vent is open; cumulative intake, spend, entropy, released-to-field and held. Per window: vented, bled and sac-leak units, intake, spend, net and vent output a tick. Also objects bitten so far, and the field's objects and bytes. |
| `PREFIX_meals.csv` | One row per vent object bitten, and per object its own vent ejected (bitten or not). Columns: corpus name, vent, eject tick, bytes and value at ejection, bytes and value eaten, bites, and how it ended: `a` alive, `e` eaten to the end, `r` rotted away, `x` evicted at the field's byte cap. |
| `PREFIX_vents.csv` | The census: every vent with its place, edge flag, ticks open, depth at low tide, and whether it is a candidate or the chosen vent. |

## Definitions

- **Units:** storage units. A field byte of value v gives v × 9 / 127.5 units.
- **Intake:** units the population's mouths took from the field. The ledger covers the whole population, so a child's bites count from its birth on.
- **Spend:** entropy (every cost and conversion loss) plus units released to the field (tape, bleeds, sac leaks, released tissue).
- **Net:** intake minus spend. This equals the change in held energy.
- **Vent output:** the vent's equal share of the supply on each tick it is open, in units.
- **Own-vent share:** the value bitten from objects the body's own vent ejected, divided by the value that vent ejected.
- **Death:** the body is no longer a camper, meaning it has lost a cell type. The run continues after death.
