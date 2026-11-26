# Evo-Lab

A **virtual evolutionary laboratory** in a procedural **3D tidal world**. Watch **campers** swim, eat, starve, die, and begin to **exchange wiring** in an early-Earth-style shallow sea.

Public **work-in-progress**: experimental, fun to run, behaviour and APIs will change. See [docs/MARKETING-COMMS.md](docs/MARKETING-COMMS.md) for visual language and [docs/HGT-INSERTION.md](docs/HGT-INSERTION.md) for the latest evolution mechanics.

## What are campers?

| Term | What it is |
|------|------------|
| **Camper** | A **CAMP** organism (Perceptor, Mouth, Computer, Actuator) on a torpedo chain skeleton (M—P—C—A, mouth first), 12 neural axons |
| **Energon** | Byte-string food — sunfall rain, cloaca trails, corpse fragments |

## Current snapshot (Phase 2.x)

- Procedural heightmap terrain with **global tides**, hydrology, and water-column bands (dry → open deep)
- **CAMP camper** — P scans, M feeds (with postingestive diet / gag reflex), C hub digests & dispatches, A propels; universal **0–7 confidence** bytes on neural axons (64 levels planned)
- **Gen-0 morphology** — colinear **torpedo chain** M—P—C—A (ram-nose mouth, actuator at the tail), grown from a stem assembly plan
- **Horizontal gene transfer (R0)** — death leaves **partial topology** (dangling axons); rare **uncapped-end INSERTION** when another camper brushes the open stub at a corpse (**death feast**)
- **Register push (D57, 2026-11-26)** — every cell matches a heritable stack of templates against its own state byte and the bytes on its 8 sockets; the best match's routing vector sets a drive per socket, and each axon in a socket carries drive × its learned bandwidth (no gradient, no pump; 3% lost per hop). Every axon end sits in a socket of its cell
- **Fruiting (budding v1)** — a push into an empty socket fills a bud sac; at the placenta's build cost the placenta and its cord are built there and the cell's drive on that socket feeds it; the placenta builds the child from the parent's genome copied with entropy; the genome builds its own factory (cord, placenta, build order and starting stores are genes); a failed cut leaves a colony. Gen-0 does not fruit (its empty-socket drives are 0). **Known issue (2026-11-26 review):** copy errors make every child's empty-socket drives positive, so children fruit from birth; no lasting lineage yet
- **Excluded volume** — no two cells closer than one cell diameter, within a body (solved with the bones) and between bodies (spatial-hash broad phase, rigid shove); energon is not a body (2026-11-26). Detection is the engine's `engine::core::collision` module, continuous over each tick's motion; the viewer draws cells at their true size (2026-11-26). **Known issue:** cells added to a body (bud, placenta, graft) can be placed inside existing cells, which tears bones and makes grown bodies thrash; crowds can still overlap
- **Axon bones** — every axon is both a wire and a structural bone (rest length, direction and muscle flag are axon genes); the body is one graph, the kinematic edge of a pair of cells is the mean of its bones and the solver's tree is their minimum spanning tree; bones in the kinematic tree are capsule colliders (0.06 thick); loop-closing bones (e.g. the torpedo's long wires) are slack, with no hold and no collider yet; an open axon keeps its bone, and a dock or graft needs contact with the last third of an open bone (2026-11-26)
- **Dead cells are deleted** (D55, 2026-11-26) — a dying cell recycles its store along its axons (D35), and at the end of the tick it died in it is removed: its shell (the structural mass its build cost, held in the cell since it was built; gen-0 cells are endowed with one build step's 8 units) goes into the water as energon less the world entropy rate, its axons with a live end dangle as free sticks from their live cells (dockable at the tip), axons with no live end are deleted (releasing what they cost), and a body left in pieces splits where it is. Corpse grafts and internal docks are possible again (counts vary with the latest physics). Every tick a world ledger of the living balances to the unit
- **Body continuity** — a released child keeps the bud's pose (no re-layout), and so does a piece that splits off; a body whose root cell dies is re-rooted with a small jump (about a third of a cell) (2026-11-26)
- **Axon transit basal** — idle/dangling wires still drain fuel from survivors
- **Passive stem taste** — every cell but the perceptor and actuator tastes dissolved energon within a heritable per-cell radius (seed 2/3 of a bone), paid as upkeep (2026-11-25)
- Interactive **SDL + OpenGL** viewer (default ~60 CAMP campers on wet terrain)
- **Catch2** unit tests (168 cases). The tier gates in [tests/TEST_PLAN.md](tests/TEST_PLAN.md) and CLAUDE.md are out of date (the tier-2/3 filters match no tests)
- Headless smoke test

**Not yet:** Grover birth floor, mating (R2), geography curriculum, full genotype string evolution. Planned next: [docs/UPLIFT-2026-10-20-CAPACITIES-AND-SCAFFOLDING.md](docs/UPLIFT-2026-10-20-CAPACITIES-AND-SCAFFOLDING.md).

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

## Project layout

| Path | Role |
|------|------|
| `src/sim/` | World, tides, campers, energon, HGT, parthenogenesis, organisms |
| `src/game/` | Terrain, renderer, HUD, inspector |
| `src/app/` | App entry, visual app, headless smoke |
| `engine/core/<module>/` | Reusable game engine, one target per module mirroring the C++ namespace `engine::core::<module>`: `kinematics` (articulated bodies, FK; std only), `time` (fixed-step clock), `gfx` (OpenGL, camera, text, sprites). `engine::core` = umbrella. No simulation code. |
| `platform/` | SDL window/input layer (used by `engine::core::gfx` and the app) |
| `assets/`, `resources/` | Fonts, public diagrams, neuron sprites |
| `tests/` | Catch2 unit tests and tier plan |
| `tools/bench/` | Ad-hoc benchmark/probe sources (not built by CMake) |
| `scripts/` | Asset generation scripts |
| `docs/` | Design notes, specs, research log |

## Contributing

Issues and PRs welcome. Prefer small, tested changes — run `ctest` before opening a PR. Do not commit secrets or machine-specific paths.

## License

No `LICENSE` file yet — treat code as **all rights reserved** until a license is added. Open an issue before redistributing.

## Stack

C++ · CMake · SDL2 · OpenGL · Catch2
