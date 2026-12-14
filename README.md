# Evo-Lab

A **virtual evolutionary laboratory** in a procedural **3D tidal world**. Watch **campers** swim, eat, starve, die, and begin to **exchange wiring** in an early-Earth-style shallow sea.

Public **work-in-progress**: experimental, fun to run, behaviour and APIs will change. See [docs/MARKETING-COMMS.md](docs/MARKETING-COMMS.md) for visual language and [docs/HGT-INSERTION.md](docs/HGT-INSERTION.md) for the latest evolution mechanics.

## What are campers?

| Term | What it is |
|------|------------|
| **Camper** | A **CAMP** organism (Perceptor, Mouth, Computer, Actuator) on a kite (diamond) skeleton: mouth forward, perceptor and computer either side, actuator behind; 12 neural axons, each a bone |
| **Energon** | Byte-string food — sea-vent strings, waste pellets, corpse fragments |

## Current snapshot (2026-12-13)

Physics first, evolution tunes: no fitness function in the world, every operation paid for, entropy on everything. Details and decision numbers: [docs/RESEARCH-LOG.md](docs/RESEARCH-LOG.md).

- **World:** procedural heightmap terrain with global tides; the shore is a collision boundary that only blocks (D97); tide drag per wet cell. A day is 24 hours of 1,800 ticks (D142). Sea vents are the only input (D244): every pit of the heightmap under water extrudes energon strings (up to 64 bytes, then they break off and drift), a constant flux set by the world's supply dial (D141; seed 408,000 / pi value units a tick, D243) shared equally among the open vents, day and night; each open vent pushes water outward as a plume (`EVOLAB_VENT_PLUME=0` turns it off). Free energon (food) rots on land and in water, whatever made it, by its own first-order decay: a half-life of 1 day at the default entropy rate, scaled by the entropy dial (food-economy-v1 step 1, 2026-12-12: each unit of a byte has an entropy rate x kFoodRotShare chance a tick of going, no floor); a byte that rots to 0 splits its string, touching strings ligate (up to 64 bytes). Earlier rules stay selectable by `EVOLAB_ROT_RULE`, all at the entropy rate itself (`floor`: each byte loses max(1, the entropy rate's share of its worth), D139; `unit`: each byte loses a binomial share; `string`: values never cool, a string loses one whole byte at a random place).
- **Campers (CAMP):** four specialised stem cells (Mouth, Actuator, Perceptor, Computer). Gen-0 is the **kite** (D79): mouth north, perceptor west, computer east, actuator south; every pair wired one axon each way (12 axons, each a bone), built from its genome in order M, A, P, C. A camper is a body with all four cell types alive.
- **Local frames (D98):** every cell counts its sockets from the cell it grew from, in its handedness; sockets sit 360/n apart and their count is heritable (D92, D100). Socket types: junction, vent, bud site, flagellum (D71).
- **Energy:** one ledger per body, exact every tick. Every cost and every conversion's dial loss is entropy (D107). Building costs days of maintenance, by Dynamic Energy Budget theory: a cell 6,600 (3.67 days of its upkeep, Daphnia magna), every frame (bones, axons, the mouth's gape of cartilage) by its volume against a cell's (D143, D147); frames rent the entropy rate's share of a cell's basal per cell's worth of volume. A cell or axon may run up debt to a heritable multiple of its upkeep (D133, D134). Gen-0 is endowed as if born (D117).
- **Signals and the register:** a cell's signal is 6 bit wires, one per sense (fill, taste, touch, acting, solid, light; D165), priced per bit flipped (D69); each flipping bit faults at the entropy rate, fails to flip and is still paid. Every cell matches a heritable template stack bit by bit (pattern and care mask per input) and the best template's 6-bit valves (D116) set its pushes (D57). Axons deliver the bits intact; change is loud and steady is quiet through each bit's recent mean, on the axon and in the cell for its own signal (D148, D166).
- **Senses:** stem taste and the perceptor's cone sense the worth of nearby energon (D127), paid per area (D94); the cone also reads solid ahead, and the perceptor has a light meter (D162); every cell feels touch, yes or no (D169); the actuator's resistance is its sense of being stuck (D163).
- **Movement:** the actuator's flagellum (cheap to build and keep, D136; 2% thrust, wet only, an equal and opposite wake parcel, D74, D103); contraction by energy flow on every fibre (D77, D115); bones flex to 9% strain, past that a bone under tension can break, the risk shared across its fibres (D124, D234); excluded volume between all cells (D47, D109). Overdamped body physics: per-cell water drag (D160), 12x on land (D161); the body moves by net force over drag and turns by torque about its drag centre (D159); the shore stops the body as a whole (D163); bones creep back to their rest angle (D156).
- **Death (D236):** a cell past its grace dies in stages, pushing its store out by its last drives before its structure goes to the water; an axon its maker stops paying withers back into the maker, refunding its structure at up to 3x its bandwidth a tick, and stops if paid again; at birth the parent withdraws the cord and placenta and gets them back; a broken axon sprays into the water.
- **Waste:** vents shed pellets on a heritable schedule; open axons bleed; the sac leaks; all as compact pellets (D110, D118). Nothing the body takes in is destroyed: a bite is cut to the mouth's room (D131).
- **Reproduction:** a push into a bud site lays a placenta down as tissue as it arrives; the sac's inflow pays the tissue's upkeep first and any shortfall is digested out of the tissue (D146). A placenta builds the child from the budding cell's own plan copied with entropy (every cell carries its plan, D123); the child grows back from its mouth (D88). Grafts build their bone at contact, paid by the receiving cell (D145). **Births and a second generation (2026-12-09/10):** in the clean room a fed parent births children whose own four cell types are still alive 3 days later, unfed. In the second-generation test (`life 4c`: the parent and its children wear the harness feed bag, grandchildren do not) 12 genomes over 8 rooms gave 24 grandchildren; of the 22 judged, 2 were healthy at 3 days (one on a large endowment without budding, one by a 24-tick margin) and neither reproduced. In the open world (no fitness function) ind536 neither reproduces nor survives unfed past day 4. Copy errors at 3% stall the first bud in half or more of rooms (research log 2026-12-09, 2026-12-10).
- **Seed search, stage 1 (D106):** `evo-lab-search` runs NSGA-II over the gen-0 genome's searchable genes (`data/search/stage1-genes.json`) on two homeostasis objectives (values only: the search never changes architecture, D167) in a clean room with budding blocked: life 1 (fed every tick) and life 2 (fed half the time), each the worst of three clean rooms (D130, D135). The search is method only: it chooses starting values and is not part of the world. Homeostasis is defined in D137 (research log 2026-11-30 (a)). Pass 3's best (`data/genomes/library/stage1-pass3-ind1578.json`) was homeostatic on seven random rooms; pass 4 rebuilt that floor on today's physics: its best, `stage1-pass4-ind1349.json`, keeps every cell alive on seven fresh worlds at 1%, 3% and 6% entropy, fed and fed half the time (research log 2026-11-30 (b)).
- **Seed search, stage 3 (reproduction):** two objectives, birth progress (D211: half the child's build following the parent's plan, half the share of the 3 days after birth that the child's own four cell types are alive, unfed, D229) and the parent's homeostasis. Because half of it rewards a faithful copy, the objective works against heritable variation; this is stated as method. Rooms are drawn fresh every generation from operating-system entropy (`--fresh-rooms N`, D226): fixed rooms replay the same copy errors and the search overfits them. Baseline 3 fresh rooms x 8 generations (D228). Breeder 5 raised the median birth score from 0.05 to 0.40 with parent health improving alongside; Breeder 6 and 7 ran on the 3-day bar (Breeder 7: 65 room-evaluations with a 3-day child, from 46 distinct genomes, in 22 of 39 rooms). Room noise is large: the same genome re-scored on fresh rooms correlates only r = 0.26-0.54, so 3 rooms a generation select mostly on luck. Winners in `data/genomes/library/stage3-breeder*-*.json`; a shortlist of 13, the coven, in the library README.
- **Scoring panel (2026-12-11, panel/2 after QA qa6):** `evo-lab-panel` measures complexity three ways, each reported on its own, never blended: Kolmogorov (compressed size of a canonical byte encoding of the genome, alone and given the seed or the founders; the minimum over xz and zstd for the conditional, bzip2 only for C(x)), placed between its own layout's all-zero and random-value controls; Adami physical complexity of a population by site group ((a) the searchable genes, aligned by path; (b) the other heritable sites; (c) structure fixed by construction, a constant), plug-in and Miller-Madow, with a random-genome control and the real-gene bin sensitivity; MODES knockout complexity (searchable sites whose null lowers repro progress or homeostasis, each on its own, in a majority of the genome's selection rooms plus held-out rooms, by more than a delta reported as a sweep). `neutral` builds no-selection control runs from a search's gen 0 (the world's copy, or the search's own operators with random selection) for side-by-side histories; the history also reports each generation's nearest founder and how many fixed sites the founders already shared. Persistence counts descendants only. Every scorecard row carries `panel_version` and `encoding_version` and the build stamp. Research log 2026-12-11 (b) and (d).
- **Two world dials:** entropy (`--entropy-rate`, default 3%: every conversion loss, entropy-priced cost, rot and the chaos of copying, D138) and supply (`--supply`: the sea vents' flux, D141), both per world and swept between worlds; the thesis question is the impact of entropy on evolutionary systems. Each cell's activation reads its own state byte through a heritable weight (D148).
- **Tests:** Catch2, three gates (tests/TEST_PLAN.md): gate1 parts and fast laws, gate2 life rungs, gate3 world laws, plus hidden measurement runs and the hidden aspirational reproduction suite `[aspire]` (D170). Known failures are listed in the research log.
- Interactive SDL + OpenGL viewer (about 60 campers on wet terrain; inspector shows cell ids, origin and generation); a drawn legend at the top left (each row is the world's own drawing of a cell, bone, overlay, energon string or sea vent); each sea vent drawn as a small volcano; energon coloured by the mean worth of its bytes; headless smoke test; genome files `evolab.genome/8` (JSON, bit-exact; older formats convert; SEP needs /8).

**Not yet:** a self-sustaining population (life 6); foraging (food eaten, D168; the behaviour that would free campers from the feed bag): with food straight ahead 8 of the 12 distinct shortlist genomes swim to it and bite but none stops, four do not move, and a one-template actuator cannot stop its flagellum (research log 2026-12-10 (b)); steering; a held-out test set of rooms for stage 3; sexual reproduction.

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

## Credits

The vents feed the organisms poems from Francis Turner Palgrave's *The Golden Treasury* (1861), from the Project Gutenberg edition, eBook #19221 (public domain; produced by James Tenison). With thanks to the poets, to Palgrave, and to Project Gutenberg's volunteers. See `data/corpus/poems/README.md`.

## License

No `LICENSE` file yet — treat code as **all rights reserved** until a license is added. Open an issue before redistributing.

## Stack

C++ · CMake · SDL2 · OpenGL · Catch2
