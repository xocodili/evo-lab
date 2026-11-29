# Evo-Lab

A **virtual evolutionary laboratory** in a procedural **3D tidal world**. Watch **campers** swim, eat, starve, die, and begin to **exchange wiring** in an early-Earth-style shallow sea.

Public **work-in-progress**: experimental, fun to run, behaviour and APIs will change. See [docs/MARKETING-COMMS.md](docs/MARKETING-COMMS.md) for visual language and [docs/HGT-INSERTION.md](docs/HGT-INSERTION.md) for the latest evolution mechanics.

## What are campers?

| Term | What it is |
|------|------------|
| **Camper** | A **CAMP** organism (Perceptor, Mouth, Computer, Actuator) on a kite (diamond) skeleton: mouth forward, perceptor and computer either side, actuator behind; 12 neural axons, each a bone |
| **Energon** | Byte-string food — sunfall rain, cloaca trails, corpse fragments |

## Current snapshot (2026-11-29)

Physics first, evolution tunes: no fitness function in the world, every operation paid for, entropy on everything. Details and decision numbers: [docs/RESEARCH-LOG.md](docs/RESEARCH-LOG.md).

- **World:** procedural heightmap terrain with global tides; the shore is a collision boundary that only blocks (D97); tide drag per wet cell. Sunfall is the only input. Free energon decays at one rate in water whatever made it (D108); a byte that rots to 0 splits its string, touching strings ligate (up to 64 bytes, the world's string cap).
- **Campers (CAMP):** four specialised stem cells (Mouth, Actuator, Perceptor, Computer). Gen-0 is the **kite** (D79): mouth north, perceptor west, computer east, actuator south; every pair wired one axon each way (12 axons, each a bone), built from its genome in order M, A, P, C. A camper is a body with all four cell types alive.
- **Local frames (D98):** every cell counts its sockets from the cell it grew from, in its handedness; sockets sit 360/n apart and their count is heritable (D92, D100). Socket types: junction, vent, bud site, flagellum (D71).
- **Energy:** one ledger per body, exact every tick. Every cost and every conversion's 3% dial loss is entropy (D107). Every structure has a build price and an upkeep in proportion to its size (bones and axons by length; the mouth's gape, senses, flagellum, register slots and sockets by size, D84, D86, D112, D125, D126); gen-0 is endowed as if born (D117).
- **Signals and the register:** 64-level signals priced per bit flipped (D60, D69); every cell matches a heritable template stack against what it receives and the best template's 6-bit valves (D116) set its pushes (D57). Receivers read signals as deviations from their own recent mean.
- **Senses:** stem taste and the perceptor's cone sense the worth of nearby energon (D127), paid per area (D94).
- **Movement:** the actuator's flagellum (2% thrust, wet only, an equal and opposite wake parcel, D74, D103); contraction by energy flow on every fibre (D77, D115); bones under tension can break (D124); excluded volume between all cells (D47, D109).
- **Waste:** vents shed pellets on a heritable schedule; open axons bleed; the sac leaks; all as compact pellets (D110, D118). Nothing the body takes in is destroyed: a bite is cut to the mouth's room (D131).
- **Reproduction:** a push into a bud site fills a leaky sac; a placenta builds the child from the budding cell's own plan copied with entropy (every cell carries its plan, D123; nothing is read off a body, D53); the child grows back from its mouth (D88) and is fed by its plan's feed socket (D122). Generations, plan ids and lineage are recorded (D129). **Gen-0 does not fruit on its own; no unassisted birth yet.**
- **Seed search, stage 1 (D106):** `evo-lab-search` runs NSGA-II over the gen-0 genome's searchable genes (`data/search/stage1-genes.json`) on two homeostasis objectives in a clean room with budding blocked: life 1 (fed every tick) and life 2 (fed half the time). Each genome is scored on the worst of three clean rooms with a graded rent share (D130). Gen-0 scores 0.65 / 0.62 on that bar; a first pass (one room) reached 1.0 / 0.75 but did not hold across rooms.
- **Tests:** Catch2, three gates (tests/TEST_PLAN.md): gate1 parts and fast laws, gate2 life rungs, gate3 world laws, plus hidden measurement runs. Known failures are listed in the research log.
- Interactive SDL + OpenGL viewer (about 60 campers on wet terrain; inspector shows cell ids, origin and generation); headless smoke test; genome files `evolab.genome/2` (JSON, bit-exact).

**Not yet:** births without help, sexual reproduction, per-cell water drag and a momentum-true body solve (X10), land decay (Q25), foraging and scarcity stages of the search.

## Design documentation

| Doc | Contents |
|-----|----------|
| [docs/UPLIFT-2026-10-20-CAPACITIES-AND-SCAFFOLDING.md](docs/UPLIFT-2026-10-20-CAPACITIES-AND-SCAFFOLDING.md) | Current work plan: capacities, seeds, evolved controllers |
| [docs/RESEARCH-LOG.md](docs/RESEARCH-LOG.md) | Dated observations and shipped changes |
| [docs/DESIGN-NOTES.md](docs/DESIGN-NOTES.md) | Architecture, metabolism, trust/chaos |
| [docs/HGT-INSERTION.md](docs/HGT-INSERTION.md) | HGT + INSERTION spec (R0) |
| [docs/EVOLUTION.md](docs/EVOLUTION.md) | Rollout plan, literature, parthenogenesis economics |
| [docs/PARTHENOGENESIS.md](docs/PARTHENOGENESIS.md) | R1 asexual reproduction — two-layer entropy, energon ledger |
| [docs/WORLD-BINDING-GRAMMAR.md](docs/WORLD-BINDING-GRAMMAR.md) | Socket/binding physics vs inherited assembly plans |
| [docs/KINEMATICS.md](docs/KINEMATICS.md) | Skeleton FK / bundle gaps |
| [docs/KINEMATICS-PHYSICS-DESIGN.md](docs/KINEMATICS-PHYSICS-DESIGN.md) | Articulated body physics design |
| [docs/TESTING-PHASE0.md](docs/TESTING-PHASE0.md) | Verification layers (unit, smoke, visual) |
| [docs/MARKETING-COMMS.md](docs/MARKETING-COMMS.md) | Public visual language & tone |
| [docs/ART-STYLE.md](docs/ART-STYLE.md), [docs/SPRITE-ANIMATION.md](docs/SPRITE-ANIMATION.md) | Art direction and neuron sprites |

## Requirements

### Play a release build (itch.io download)

- **Windows 10/11 (64-bit)** — current public builds are Windows `.exe` only
- **GPU with OpenGL 3.3+** and up-to-date graphics drivers
- **No compiler or CMake required** — extract the zip and run; you do **not** need to build from source unless you want to develop or run tests

### Build from source (developers)

- **CMake** 3.20+
- **C++20** compiler
- Windows build tested with **MinGW** (WinLibs LLVM)

## Play (itch.io / release zip)

**You do not need to build the project to play.** The itch download should be a **zip folder**, not a lone `evo-lab.exe`.

### 1. Extract the whole zip

Unzip into a normal folder (e.g. `C:\Games\evo-lab\`). Do **not** copy only `evo-lab.exe` to the Desktop — the game looks for data files **next to the executable**.

### 2. Folder layout (must look like this)

```text
evo-lab/
  evo-lab.exe
  assets/
    fonts/
      LexendDeca-Regular.ttf
  resources/
    sprites/
      mouth_sprites.json
      mouth_sprites.png
      perceptor_sprites.json
      perceptor_sprites.png
      actuator_sprites.json
      actuator_sprites.png
```

If `assets/` or `resources/` is missing, the sim may still open but the HUD font and neuron sprites will not load correctly. Re-download the **full** zip from itch, or build locally (below) — CMake copies these files beside the exe automatically.

### 3. Run

**Double-click** `evo-lab.exe`, or from PowerShell in that folder:

```powershell
cd path\to\evo-lab
.\evo-lab.exe
```

Optional flags:

```powershell
.\evo-lab.exe --seed 42 --resolution 128 --camper-count 60
.\evo-lab.exe --help
```

**Controls:** drag = orbit · scroll = zoom · **Space** = pause · **R** = regenerate world · **Esc** = quit

Hover a camper for the live inspector (P/M/C/A stores, axon signals, focus).

### Troubleshooting (Windows)

| Symptom | What to try |
|---------|-------------|
| Nothing happens / window flashes | Run from PowerShell in the `evo-lab` folder and read stderr. Check OpenGL 3.3+ drivers. |
| Windows SmartScreen blocks the exe | **More info → Run anyway** (unsigned indie build). |
| No HUD text / plain circles instead of sprites | Exe was moved without `assets/` and `resources/` — use the full zip layout above. |
| Black screen after load | Update GPU drivers; check `startup.trace` in the same folder as the exe for the last startup step. |

Headless smoke (no window):

```powershell
.\evo-lab.exe --headless --frames 120 --seed 42 --exit
```

## Build from source

For contributors, testers, or if the itch zip is incomplete.

```powershell
git clone <repo-url> evo-lab
cd evo-lab
cmake -B build -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=Release
cmake --build build --target evo-lab evo-lab-tests
ctest --test-dir build --output-on-failure
```

Run the built game (assets are copied next to the exe by CMake):

```powershell
.\build\src\evo-lab.exe
# optional: --seed 42 --resolution 128 --archetype camper --camper-count 60
```

**Archetypes:** `camper` (default CAMP), `stem`, `actuator`

**Packaging for itch:** zip everything under `build\src\` (exe + `assets\` + `resources\`), not the exe alone.

## Tests

Requires a local build (`evo-lab-tests` target):

```powershell
.\build\tests\evo-lab-tests.exe "[hgt]"
.\build\tests\evo-lab-tests.exe "[death_feast]"   # rub-until-fire INSERTION calibration
.\build\tests\evo-lab-tests.exe "[camper]"
.\build\tests\evo-lab-tests.exe "[water]"
```

Headless (no GPU), from a build tree:

```powershell
.\build\src\evo-lab.exe --headless --frames 120 --seed 42 --exit
```

Start a headless run from a saved genome and save every live organism's genome at the end (D59):

```powershell
.\build\src\evo-lab.exe --headless --frames 5400 --camper-count 12 --genome data\genomes\gen0-kite.json --save-genomes out\genomes
.\build\src\evo-lab.exe --save-gen0-genome data\genomes\gen0-kite.json --seed 42   # regenerate the gen-0 file
```

## Project layout

| Path | Role |
|------|------|
| `src/sim/` | World, tides, campers, energon, HGT, parthenogenesis, organisms |
| `src/game/` | Terrain, renderer, HUD, inspector |
| `src/app/` | App entry, visual app, headless smoke |
| `engine/core/<module>/` | Reusable game engine, one target per module mirroring the C++ namespace `engine::core::<module>`: `kinematics` (articulated bodies, FK; std only), `time` (fixed-step clock), `gfx` (OpenGL, camera, text, sprites). `engine::core` = umbrella. No simulation code. |
| `platform/` | SDL window/input layer (used by `engine::core::gfx` and the app) |
| `assets/`, `resources/` | Fonts, public diagrams, neuron sprites |
| `tests/` | Catch2 unit tests and the test protocol (layers, gates) |
| `tools/bench/` | Ad-hoc benchmark/probe sources (not built by CMake) |
| `scripts/` | Asset generation scripts |
| `docs/` | Design notes, specs, research log |

## Contributing

Issues and PRs welcome. Prefer small, tested changes — run `ctest` before opening a PR. Do not commit secrets or machine-specific paths.

## License

No `LICENSE` file yet — treat code as **all rights reserved** until a license is added. Open an issue before redistributing.

## Stack

C++ · CMake · SDL2 · OpenGL · Catch2
