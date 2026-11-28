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
- **Local frames** (D98, 2026-11-28 (b)) — no global compass inside a body: every cell counts its sockets from the cell it grew from (socket 0 faces its build attachment; the first cell's faces the placenta, the placenta's its cord, a grafted cell's its graft bond), clockwise if right-handed (clockwise runs right: north → east on the body's own compass), anticlockwise if left-handed, and holds its socket types, register, axon sockets, bone turns and sense cone in that count. A handedness flip builds the mirror-image body. A bond that migrates at a cell's attachment socket swings the whole limb by the socket step (2026-11-28 (c)). A moved bud site keeps the placenta's feed (its feed is its socket opposite the cord, socket 4 of 8, the nearest one to it at another count; QA M1 fixed). The gen-0 kite is geometrically unchanged; its genome's numbers are now per cell
- **Heritable socket count** (D92, D100, 2026-11-28 (g)) — 8 sockets per cell is the base (gen-0 unchanged); a copy duplicates, inserts or deletes a socket at the structural rate (3% per socket per copy, the structural op mix), and each socket pays its 0.03 a tick. A cell's n sockets sit 360/n apart, counted from its attachment in its hand, so a count change moves every socket's angle and swings the limbs hanging off it (room judged at placement). Socket 0 and held sockets are never deleted; no maximum. In 2,000 gen-0 bud copies 1,215 children have a cell (or placenta) not at 8; 792 of those plans build, 423 have a step that waits for room (at 8 everywhere: 630 build, 155 wait)
- **Horizontal gene transfer (R0)** — death leaves **partial topology** (dangling axons); rare **uncapped-end INSERTION** when another camper brushes the open stub at a corpse (**death feast**)
- **Register push (D57, 2026-11-26)** — every cell matches a heritable stack of templates against its own state byte and the bytes on its sockets; the best match's routing vector sets a drive per socket, and each axon in a socket carries drive × its learned bandwidth (no gradient, no pump; 3% lost per hop on an axon of nominal length 1.26, proportionally more on a longer one, D86). Every axon end sits in a socket of its cell
- **Socket types (D71, D72, 2026-11-27)** — every socket of every cell carries a heritable type: **junction** (a bone and axon to a neighbour), **vent** (emits into the water; not built yet, moves nothing), **bud site** (the only socket where a sac forms and a cord leaves) or **flagellum** (thrust; semantics pending, moves nothing). An axon carries its socket's drive whatever the type; an empty junction (a neighbour not built yet, a broken bond) moves nothing. Gen-0: every bonded socket is a junction, the computer's east socket is its bud site, the actuator's back socket its flagellum, the rest are vents. A type copies exactly unless a rare event fires (3% per socket per copy; then one of the other three). A planned bond whose junction mutated migrates to the first empty socket, of any type (bud site included), around the clock in the child's hand (D83, 2026-11-27 (g), (h); room is judged at placement since 2026-11-28 (c), where a blocked step waits): the types swap, so that socket becomes a junction and the vacated one takes its old type (the mutation is discarded; the cell keeps its multiset of types). At a cell's attachment the cell and everything downstream swing with it. The bond fails (the child is built without it) only if no socket is empty. **Known issue:** `push 8` and two fruiting tests still reach no birth (gestation starvation, above). Building the computer last does stop the nested bud (D85: checked in a probe with a smaller computer store, 2026-11-27 (j))
- **Fruiting (budding v1)** — a push into an empty bud site fills a bud sac; at the placenta's build cost the placenta and its cord are built there and the cell's drive on that socket feeds it; the placenta builds the child from the parent's genome copied with entropy; the genome builds its own factory (cord, placenta, build order and starting stores are genes); a failed cut leaves a colony. Any live cell may fruit, placentas and bud cells included, and the only site condition is water (plus room and the cell ceiling); a child without all four types is non-viable (D65, 2026-11-27). Gen-0 does not fruit (its bud-site drives are 0). Drives copy exactly unless a rare mutation event fires (3% per drive per copy; then ±0.03, reflected at 0 and 1; 2026-11-27), so a closed socket is inherited closed. **Known issue:** with 25 closed valves per gen-0 body, about half of children still open at least one a little (≤ 0.03) and can fruit there; no lasting lineage yet. The placenta's socket toward the child's first cell is a junction of its plan, seeded at drive 1.0 (2026-11-27 (e), D89 (j)): it carries nothing until that cell exists, then feeds it, and the child's own axons push the energy on; the placenta has no bud site, so it no longer fruits
- **Excluded volume** — no two cells closer than one cell diameter, within a body (solved with the bones) and between bodies (spatial-hash broad phase, rigid shove); energon is not a body (2026-11-26). Detection is the engine's `engine::core::collision` module, continuous over each tick's motion; the viewer draws cells at their true size (2026-11-26). A new cell (placenta, build step, graft) is placed only where the collision physics leaves room, and bones end every tick at rest length (2026-11-27). A duplicated or inserted locus is seated by the genome copy at the nearest socket of its attach cell with room for the cell and its seat bone in the child's planned layout, searched along the cell's count (clockwise for a right-handed genome, anticlockwise for a left-handed one); its other axons grow by ray cast when placed. With no room the duplication fails and the bud dies (D67, D99, 2026-11-28 (c)). Handedness is a heritable organism-wide gene (gen-0 right, flips at 3% per copy) that sets every cell's counting direction, so it breaks every socket tie and a flip gives the mirror body (D67, 2026-11-27; D98, 2026-11-28). The child's planned layout includes the placenta when its bud site is known, and seating uses the child's hand (2026-11-27 (e)): no gen-0 bud plan seats a locus on the placenta's spot any more (was 28 of 2,000). **Known issues:** a jam the solver cannot untangle stays as overlap; crowds can still overlap
- **Axon bones** — every axon is both a wire and a structural bone (rest length, direction and muscle flag are axon genes; a muscle bone contracts, above); the body is one graph, the kinematic edge of a pair of cells is the mean of its bones and the solver's tree is their minimum spanning tree; every bone is held (D79, 2026-11-27): a loop-closing bone is a distance constraint in the same solve and a capsule collider (0.06 thick) like a tree bone; bones of one body pass over each other (D80) but are solid against cells and other bodies. **Known issue:** an open axon keeps its bone, and a dock or graft needs contact with the last third of an open bone (2026-11-26; approved 2026-11-27). A free-tipped stick ignores its own body: provisional, deferred to the contraction and geometry work
- **Contraction** (D77, D60, 2026-11-28 (i)) — every axon is a fibre of its bone: its drive is the energy it carried in the push over its bandwidth, and it shortens its bone by up to a third (1/3 × a sigmoid of the drive, centre 0.5, steepness 10, normalised so zero flow gives zero; world constants). A bone pair averages its fibres; a bone whose muscle gene is off never contracts; a bone never shortens past its two cells' contact (on the kite only the diagonals have room, about a third; a side 2–6%). Contraction is free (its price is the 3% hop loss on the flow). The joint-bending muscle (±0.38 rad) is retired; joints are free and the shape is held by the bones. The body's own solve turns it by nothing and runs in an order derived from ids, so reversing a body's cells and axons gives the identical body (law 5). In the seed-42 world kites change shape all the time (diagonal skew ×9) and travel 38% and turn 55% less per tick. **Known issues:** the over-held kite reaches about two thirds of a diagonal's commanded shortening and barely skews from one side; shore jams rose about 31×; the whole tick is not yet order-independent within a body (upkeep and learning draw in list order, `law 5b`)
- **Dead cells are deleted** (D55, 2026-11-26) — a dying cell recycles its store along its axons (D35), and at the end of the tick it died in it is removed: its shell (the structural mass its build cost, held in the cell since it was built; gen-0 cells are endowed with one build step's 8 units) goes into the water as energon less the world entropy rate, its axons with a live end dangle as free sticks from their live cells (dockable at the tip; an axon out of a dead cell carries 0 from the tick it dies, D66, 2026-11-27), axons with no live end are deleted (releasing what they cost), and a body left in pieces splits where it is. Corpse grafts and internal docks are possible again (counts vary with the latest physics). Every tick a world ledger of the living balances to the unit
- **Body continuity** — a released child keeps the bud's pose (no re-layout), and so does a piece that splits off; a body whose root cell dies is re-rooted with a small jump (about a third of a cell) (2026-11-26)
- **Axon transit basal** — idle/dangling wires still drain fuel from survivors
- **Passive stem taste** — every cell but the perceptor and actuator tastes dissolved energon within a heritable per-cell radius (seed 2/3 of a bone), paid as upkeep (2026-11-25)
- **Perceptor cone** (D94, 2026-11-27 (m)) — the perceptor is a reshaped taste: it senses energon in a cone fixed to the body (no gaze, no activation gate), so a turning body sweeps it and the reading gives direction. Direction, half-angle and range are heritable per-cell genes; every sense pays the same price per area (taste's base × area / taste's seed disc). Gen-0 seed: a 90° cone reaching 1.68 (twice the taste radius) at a cost of 1 per tick, pointing at where the placenta is built
- **Energon ligation** (D75, 2026-11-27) — free grounded wet strings join end to end when one's head touches another's tail (within one byte pitch), up to 32 B, at no cost; mouth-anchored, falling and cornucopia strings don't join. Origin doesn't matter: mixed strings join and take their origin (decay, stickiness) from the part with more bytes, and the longer time-to-live (D75a, 2026-11-27 (k))
- **Axons grow by ray cast** (D99, D102, 2026-11-28 (c)) — an axon is placed by growing from its source along its bone gene up to its bone length (its reach), swept as its bone's capsule against the live cells of its own body: its target gives a bond as planned; another cell gives a bond there if that cell's socket facing the ray is a free junction with room, else a loose axon stopped at its surface; nothing gives a loose axon of its full reach. A build step pays for the length grown; a loose axon pays rent by length and is pruned past its grace (its structure goes into the water). Axon genes may have no target (unended) and are inherited, copied and regrown like any other; the bleed at an open tip is not built yet. Gen-0 is unchanged (every kite axon reaches its target). In 2,000 gen-0 bud copies 74 now seat a duplicate (was 0) and 22 buds die for want of room; a duplicate's wires into the diamond end loose at a cell's surface (no kite junction is free), none wired into its original. **Known issue:** headless seed 42 at 6,000 ticks crashes at tick 2,580 (NaN cell position from a folded grafted body; the shore boundary's distance-field sample recurses on it)
- **Re-dock** (D76, 2026-11-27 (l)) — a loose axon tip touching another cell of its own body re-docks at 3% per tick, only into an empty junction with room, its bone seated at the cells' real distance; 3% of re-docks are autapses. **Known issue:** on a gen-0 kite every junction holds a bond, so nothing re-docks in today's worlds
- **Paying for length and membrane** (D84, D86, D93, D95, D96, 2026-11-27 (n)) — bones and axons cost 8 × length / 1.26 to build, axon rent is 1 × length / 1.26 per tick, hop loss 3% × length / 1.26; every socket pays 0.03 per tick as part of basal upkeep (wired or sealed); an axon's grace before pruning scales with its length and a heritable gene. Fractions by stochastic rounding (exact in the mean). A gen-0 kite pays about 21 per tick, 14% more than with flat prices
- **Genome save and load** (D59, 2026-11-28 (h)) — a genome is a human-readable JSON file (`evolab.genome/1`: loci, axons, organism and fruiting sections, each locus and axon split into its assembly and its component; every value in its cell's local frame) that loads back bit for bit. The gen-0 kite is `data/genomes/gen0-kite.json` (spawn seed 42). Headless runs can start from a genome (`--genome <file>`) and save every live organism's genome at the end (`--save-genomes <dir>`); a body spawned from a file is built by the gen-0 factory and carries the file's genes exactly
- **Life rungs 1 and 4** (tests/TEST_PLAN.md; H1, D104) — `life 1` (cornucopia, 3 days): the fed gen-0 kite keeps all four cells alive, debt-free and paying their own rent, with no cell trending toward empty: **rung 1 is met** under the written definition (the unfed control is not: its computer drains toward empty). The perceptor is at an empty store on a quarter of the ticks and the computer keeps filling (+20 k a window). `life 4` (fruiting): **gen-0 reaches stage 0** (no sac: its bud-site drives are 0); a mutant driving its bud site at 1.0 reaches stage 2 (a placenta, 3 cells built, 2 of them starved, the computer's step waiting for its 172 k starting store). The H1 objectives (a rung-1 regulation score per cell and a graded rung-4 stage) are computed by `harness/LifeObjectives`
- Interactive **SDL + OpenGL** viewer (default ~60 CAMP campers on wet terrain)
- **Catch2** unit tests (cases in three gates, per [tests/TEST_PLAN.md](tests/TEST_PLAN.md) (D87): gate1 248, gate2 22, gate3 5, plus the hidden measurement runs; 11 fail, all reported (unchanged by contraction, 2026-11-28 (i)): the gestation and held-diamond cases, 2026-11-27 (j), claims made honest on 2026-11-28 (a), `steric 8`, `budding 2`, which depends on the seed, 2026-11-28 (b); 2026-11-28 (c), (g); and `life 4`, a measurement: gen-0 does not fruit, 2026-11-28 (h))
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
