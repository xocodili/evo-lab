# evo-lab — notes for coding agents

Current work plan: [docs/UPLIFT-2026-10-20-CAPACITIES-AND-SCAFFOLDING.md](docs/UPLIFT-2026-10-20-CAPACITIES-AND-SCAFFOLDING.md).
Phases there are approved one at a time by Paul. Do not start a phase without that approval.

## Ground rules (non-negotiable)

1. **Do not tune constants.** Do not change values in `src/sim/CellConstants.hpp`,
   `src/sim/WorldConstants.hpp`, `src/sim/Chaos.hpp`, `src/sim/WorldBinding.hpp` or
   `src/sim/StemPhysicsConstants.hpp` without Paul's explicit approval in the conversation.
   If a test fails, report it. Do not "fix" it by retuning.
2. **No hand-authored behaviour.** No reflexes, thresholds, bias terms or special cases added to
   make organisms behave. Behaviour comes from evolution plus lifetime plasticity. If a behaviour
   seems to need authoring, stop and ask.
3. **Physics vs genome.** World physics (which capacities exist, what they cost, socket and
   binding grammar) is authored. How an organism uses that physics is inherited and evolved.
4. **Small, tested changes.** Run the test gates below before declaring work done.
5. **Keep docs honest.** When something ships, add a dated entry to `docs/RESEARCH-LOG.md` and
   update the README "Current snapshot". Docs must not claim something is or isn't shipped when
   the code disagrees.

## Build and test (Windows, PowerShell)

```powershell
cmake -B build -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=Release
cmake --build build --target evo-lab evo-lab-tests evo-lab-search
cd build
.\tests\evo-lab-tests.exe "[gate1]"      # fast parts and laws: every agent, every change (~15 s)
.\tests\evo-lab-tests.exe "[gate2]"      # clean-room life-scale runs: once per wave of merges
.\tests\evo-lab-tests.exe "[gate3]"      # world-scale runs and laws: before the end-of-day commit
.\tests\evo-lab-tests.exe "[measure]"    # hidden long measurement runs, on request only
.\tests\evo-lab-tests.exe "[aspire]"     # reproduction, aspirational, on request
ctest                                      # gate1-3 once each, the gate-not-empty checks, smoke
.\src\evo-lab.exe --headless --frames 120 --seed 42 --exit   # smoke
```

Every test case has one layer tag (`[law]`, `[part]` or `[life1]`..`[life7]`) and one gate tag
(`[gate1]`, `[gate2]`, `[gate3]`, or the hidden `[.measure]` or `[.aspire]`); the gates are disjoint. A ctest
check fails if a gate matches no test. Run tests from `build/`: life-category tests write their
CSVs to the working directory. Protocol and gate table: [tests/TEST_PLAN.md](tests/TEST_PLAN.md).

## Layout

| Path | Role |
|------|------|
| `src/sim/` | Simulation: world, tides, energon, organisms, neurons, HGT, parthenogenesis |
| `src/game/` | Viewer: terrain, renderer, HUD, inspector |
| `src/app/` | App entry, visual app, headless smoke |
| `engine/core/<module>/` | Reusable game engine, one target per module mirroring the C++ namespace `engine::core::<module>`: `collision` (circle and capsule colliders, spatial-hash broad phase, discrete and continuous narrow phase, contact list, resolution helpers; std only), `kinematics` (articulated bodies, FK; std only, links `collision`), `time` (fixed-step clock), `random` (world seed -> tick seed -> keyed streams; std only), `gfx` (OpenGL, camera, text, sprites). `engine::core` = umbrella. No simulation code. |
| `platform/` | SDL window/input layer (used by `engine::core::gfx` and the app) |
| `tests/unit/` | Catch2 tests (`evo-lab-tests`); layers and gates in `tests/TEST_PLAN.md` |
| `src/harness/` | Test and search harnesses: clean rooms, life rungs, the stage-1 seed search (`evo-lab-search`, D106, D130) |
| `tests/support/` | Test-only helpers (world state hashes, sockets derived from the genome) |
| `tools/bench/` | Ad-hoc benchmark and probe sources (not built by CMake) |
| `docs/` | Design notes, specs, research log |
| `scripts/` | Asset generation scripts |

## Terminology

- **Camper**: the CAMP organism (Perceptor, Mouth, Computer, Actuator). This is the only name for
  organisms; the old name was retired on 2026-10-20, so don't reintroduce it in code, tests or docs.
  A camper is a body with all four cell types alive. The placenta is a fifth, temporary type
  (`NeuronType::Placenta`, Paul 2026-12-24): it carries a bud and is never part of a body plan. Energon is food, not a camper.
- **Gen-0 morphology** is the **kite** (diamond, D79, 2026-11-27): mouth forward (north),
  perceptor west, computer east, actuator south; every pair wired one axon each way (12 axons, each
  a bone), every bone held (four sides 1.26, diagonals M–A and P–C 1.78); built from its genome
  (`gen0KiteGenome`, `src/sim/StemBinding.hpp`) in build order M, A, P, C (locus ids 1–4). The
  torpedo chain M—P—C—A (gen-0 until 2026-11-27) and the Y-star / hub-star skeleton are legacy and
  only used by some test morphologies.
- **Sockets are counted in local frames** (D98, 2026-11-28, `src/sim/LocalFrames.hpp`): there is no
  body-wide socket numbering. A cell's socket 0 faces the cell it grew from (its build attachment;
  the first cell's faces the placenta, the placenta's its join;
  gen-0's mouth faces the body's forward), and it counts clockwise if right-handed, anticlockwise
  (widdershins) if left-handed; clockwise runs right, north -> east as the body's own compass shows
  it (a positive link-frame turn; `countSign`). A cell's socket count is its own heritable gene (D92,
  the length of its `socketTypes`; 8 at gen-0, `kRegisterSocketCount` is only that base): its n
  sockets sit 360/n apart from socket 0 (D100), so a socket's direction needs the cell's count (it
  is in `SocketFrame::count`; `socketLocalTurn(s, n)`). Socket types, register slots and drives, axon end sockets, bone turns (from the
  source cell's socket 0) and the sense cone are all in that count. Turn a socket or bone into a
  direction only through `localToLinkTurn` (`socketLinkTurn`, `axonBoneLinkTurn`); never write a
  body-frame socket literal in code or tests (derive it: `tests/support/GenomeDerived.hpp`). In the
  kite's own counts: M: C 3, A 4, P 5; A: M 0, C 1, vents 3 and 5, flagellum 4, P 7; P: M 0, C 1, A 2; C: M 0,
  bud site 3, A 6, P 7 (derived by `gen0KiteGenome` from its body-frame authoring table; the
  tests derive them too, never pin them).
- **Energon**: the byte-string food substrate.
