# Evo-Lab

A **virtual evolutionary laboratory** in a procedural **3D tidal world**. Watch **campers** swim, eat, starve, die, and begin to **exchange wiring** in an early-Earth-style shallow sea.

Public **work-in-progress**: experimental, fun to run, behaviour and APIs will change. See [docs/MARKETING-COMMS.md](docs/MARKETING-COMMS.md) for visual language and [docs/HGT-INSERTION.md](docs/HGT-INSERTION.md) for the latest evolution mechanics.

## What are campers?

| Term | What it is |
|------|------------|
| **Camper** | A **CAMP** organism (Perceptor, Mouth, Computer, Actuator) on a kite (diamond) skeleton: mouth forward, perceptor and computer either side, actuator behind; 12 neural axons, each a bone |
| **Energon** | Byte-string food — sunfall rain, cloaca trails, corpse fragments |

## Current snapshot (Phase 2.x)

- Procedural heightmap terrain with **global tides**, hydrology, and water-column bands (dry → open deep)
- **CAMP camper** — P scans, M feeds (with postingestive diet / gag reflex), C hub digests & dispatches, A propels; universal **0–7 confidence** bytes on neural axons (64 levels planned)
- **Gen-0 morphology** — the **kite** (diamond, 2026-11-27): mouth forward, perceptor and computer on either side, actuator behind; every pair wired one axon each way (12 axons, each a bone), every bone held (sides 1.26, diagonals 1.78), the computer's bud site and the actuator's flagellum on their outer sockets. Built from its genome in build order M, A, P, C. The torpedo chain M—P—C—A is retired. A child grows back from its mouth (D88, 2026-11-27 (j)): its frame follows the cord, its mouth faces the placenta and its body grows away from the placenta and the parent; the placenta feeds only the child's first cell (D89: one feed axon, no return axon). 1,919 of 2,000 gen-0 bud plans now complete. **Known issues:** a build order whose first cell is not the mouth puts the placenta inside the child; a born kite is not an exact diamond (the copy jitters each of its six held bones on its own); in gestation the perceptor and actuator, fed only by the mouth, starve if the computer's step waits long (see the research log, 2026-11-27 (j))
- **Horizontal gene transfer (R0)** — death leaves **partial topology** (dangling axons); rare **uncapped-end INSERTION** when another camper brushes the open stub at a corpse (**death feast**)
- **Register push (D57, 2026-11-26)** — every cell matches a heritable stack of templates against its own state byte and the bytes on its 8 sockets; the best match's routing vector sets a drive per socket, and each axon in a socket carries drive × its learned bandwidth (no gradient, no pump; 3% lost per hop on an axon of nominal length 1.26, proportionally more on a longer one, D86). Every axon end sits in a socket of its cell
- **Socket types (D71, D72, 2026-11-27)** — every socket of every cell carries a heritable type: **junction** (a bone and axon to a neighbour), **vent** (emits into the water; not built yet, moves nothing), **bud site** (the only socket where a sac forms and a cord leaves) or **flagellum** (thrust; semantics pending, moves nothing). An axon carries its socket's drive whatever the type; an empty junction (a neighbour not built yet, a broken bond) moves nothing. Gen-0: every bonded socket is a junction, the computer's socket 2 is its bud site, the actuator's socket 4 its flagellum, the rest are vents. A type copies exactly unless a rare event fires (3% per socket per copy; then one of the other three). A planned bond whose junction mutated migrates to the nearest socket with room, of any type (bud site included), around the clock in the child's hand (D83, 2026-11-27 (g), (h)): the types swap, so that socket becomes a junction and the vacated one takes its old type (the mutation is discarded; the cell keeps its multiset of types). The bond fails (the child is built without it) only if no socket has room. In 2,000 gen-0 (kite) bud copies 2 bonds fail. **Known issue:** `push 8` and two fruiting tests still reach no birth (gestation starvation, above). Building the computer last does stop the nested bud (D85: checked in a probe with a smaller computer store, 2026-11-27 (j))
- **Fruiting (budding v1)** — a push into an empty bud site fills a bud sac; at the placenta's build cost the placenta and its cord are built there and the cell's drive on that socket feeds it; the placenta builds the child from the parent's genome copied with entropy; the genome builds its own factory (cord, placenta, build order and starting stores are genes); a failed cut leaves a colony. Any live cell may fruit, placentas and bud cells included, and the only site condition is water (plus room and the cell ceiling); a child without all four types is non-viable (D65, 2026-11-27). Gen-0 does not fruit (its bud-site drives are 0). Drives copy exactly unless a rare mutation event fires (3% per drive per copy; then ±0.03, reflected at 0 and 1; 2026-11-27), so a closed socket is inherited closed. **Known issue:** with 25 closed valves per gen-0 body, about half of children still open at least one a little (≤ 0.03) and can fruit there; no lasting lineage yet. The placenta's socket toward the child's first cell is a junction of its plan, seeded at drive 1.0 (2026-11-27 (e), D89 (j)): it carries nothing until that cell exists, then feeds it, and the child's own axons push the energy on; the placenta has no bud site, so it no longer fruits
- **Excluded volume** — no two cells closer than one cell diameter, within a body (solved with the bones) and between bodies (spatial-hash broad phase, rigid shove); energon is not a body (2026-11-26). Detection is the engine's `engine::core::collision` module, continuous over each tick's motion; the viewer draws cells at their true size (2026-11-26). A new cell (placenta, build step, graft) is placed only where the collision physics leaves room, and bones end every tick at rest length (2026-11-27). A duplicated or inserted locus is seated by the genome copy at the nearest socket of its attach cell with room in the child's planned layout, searched clockwise for a right-handed genome and anticlockwise for a left-handed one; with no room the copy error is lost. Handedness is a heritable organism-wide gene (gen-0 right, flips at 3% per copy) that also breaks every socket tie (D67, 2026-11-27). The child's planned layout includes the placenta when its bud site is known, and seating uses the child's hand (2026-11-27 (e)): no gen-0 bud plan seats a locus on the placenta's spot any more (was 28 of 2,000). **Known issues:** a jam the solver cannot untangle stays as overlap; crowds can still overlap
- **Axon bones** — every axon is both a wire and a structural bone (rest length, direction and muscle flag are axon genes); the body is one graph, the kinematic edge of a pair of cells is the mean of its bones and the solver's tree is their minimum spanning tree; every bone is held (D79, 2026-11-27): a loop-closing bone is a distance constraint in the same solve and a capsule collider (0.06 thick) like a tree bone; bones of one body pass over each other (D80) but are solid against cells and other bodies. **Known issue:** a duplicate of a kite cell is never seated (its held bones would cross a cell), so only insertions add loci; an open axon keeps its bone, and a dock or graft needs contact with the last third of an open bone (2026-11-26; approved 2026-11-27). A free-tipped stick ignores its own body: provisional, deferred to the contraction and geometry work
- **Dead cells are deleted** (D55, 2026-11-26) — a dying cell recycles its store along its axons (D35), and at the end of the tick it died in it is removed: its shell (the structural mass its build cost, held in the cell since it was built; gen-0 cells are endowed with one build step's 8 units) goes into the water as energon less the world entropy rate, its axons with a live end dangle as free sticks from their live cells (dockable at the tip; an axon out of a dead cell carries 0 from the tick it dies, D66, 2026-11-27), axons with no live end are deleted (releasing what they cost), and a body left in pieces splits where it is. Corpse grafts and internal docks are possible again (counts vary with the latest physics). Every tick a world ledger of the living balances to the unit
- **Body continuity** — a released child keeps the bud's pose (no re-layout), and so does a piece that splits off; a body whose root cell dies is re-rooted with a small jump (about a third of a cell) (2026-11-26)
- **Axon transit basal** — idle/dangling wires still drain fuel from survivors
- **Passive stem taste** — every cell but the perceptor and actuator tastes dissolved energon within a heritable per-cell radius (seed 2/3 of a bone), paid as upkeep (2026-11-25)
- **Perceptor cone** (D94, 2026-11-27 (m)) — the perceptor is a reshaped taste: it senses energon in a cone fixed to the body (no gaze, no activation gate), so a turning body sweeps it and the reading gives direction. Direction, half-angle and range are heritable per-cell genes; every sense pays the same price per area (taste's base × area / taste's seed disc). Gen-0 seed: a 90° cone reaching 1.68 (twice the taste radius) at a cost of 1 per tick, pointing at where the placenta is built
- **Energon ligation** (D75, 2026-11-27) — free grounded wet strings join end to end when one's head touches another's tail (within one byte pitch), up to 32 B, at no cost; mouth-anchored, falling and cornucopia strings don't join. Origin doesn't matter: mixed strings join and take their origin (decay, stickiness) from the part with more bytes, and the longer time-to-live (D75a, 2026-11-27 (k))
- **Re-dock** (D76, 2026-11-27 (l)) — a loose axon tip touching another cell of its own body re-docks at 3% per tick, only into an empty junction with room, its bone seated at the cells' real distance; 3% of re-docks are autapses. **Known issue:** on a gen-0 kite every junction holds a bond, so nothing re-docks in today's worlds
- **Paying for length and membrane** (D84, D86, D93, D95, D96, 2026-11-27 (n)) — bones and axons cost 8 × length / 1.26 to build, axon rent is 1 × length / 1.26 per tick, hop loss 3% × length / 1.26; every socket pays 0.03 per tick as part of basal upkeep (wired or sealed); an axon's grace before pruning scales with its length and a heritable gene. Fractions by stochastic rounding (exact in the mean). A gen-0 kite pays about 21 per tick, 14% more than with flat prices
- Interactive **SDL + OpenGL** viewer (default ~60 CAMP campers on wet terrain)
- **Catch2** unit tests (225 cases; 9 fail, all known and deferred: six gestation and held-diamond cases, 2026-11-27 (j), and three surfaced when today's parallel work merged, 2026-11-27 (o)). The test protocol is [tests/TEST_PLAN.md](tests/TEST_PLAN.md) (D87); its gate tags are not applied yet, and CLAUDE.md's tier-2/3 filters still match no tests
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
