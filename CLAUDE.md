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
4. **Small, tested changes.** Run the tier gates below before declaring work done.
5. **Keep docs honest.** When something ships, add a dated entry to `docs/RESEARCH-LOG.md` and
   update the README "Current snapshot". Docs must not claim something is or isn't shipped when
   the code disagrees.

## Build and test (Windows, PowerShell)

```powershell
cmake -B build -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=Release
cmake --build build --target evo-lab evo-lab-tests
cd build
.\tests\evo-lab-tests.exe "[tier3][marathon]"     # primary gate (6000 ticks)
.\tests\evo-lab-tests.exe "[nursery]"              # tier 2
ctest -R tier1_diagnostic                          # tier 1
.\src\evo-lab.exe --headless --frames 120 --seed 42 --exit   # smoke
```

Run tests from `build/`: the marathon tests write their fuel logs to the working directory.
Tier decision flow: [tests/TEST_PLAN.md](tests/TEST_PLAN.md).

## Layout

| Path | Role |
|------|------|
| `src/sim/` | Simulation: world, tides, energon, organisms, neurons, HGT, parthenogenesis |
| `src/game/` | Viewer: terrain, renderer, HUD, inspector |
| `src/app/` | App entry, visual app, headless smoke |
| `engine/core/<module>/` | Reusable game engine, one target per module mirroring the C++ namespace `engine::core::<module>`: `collision` (circle and capsule colliders, spatial-hash broad phase, discrete and continuous narrow phase, contact list, resolution helpers; std only), `kinematics` (articulated bodies, FK; std only, links `collision`), `time` (fixed-step clock), `random` (world seed -> tick seed -> keyed streams; std only), `gfx` (OpenGL, camera, text, sprites). `engine::core` = umbrella. No simulation code. |
| `platform/` | SDL window/input layer (used by `engine::core::gfx` and the app) |
| `tests/unit/` | Catch2 tests (`evo-lab-tests`); tiers in `tests/TEST_PLAN.md` |
| `tools/bench/` | Ad-hoc benchmark and probe sources (not built by CMake) |
| `docs/` | Design notes, specs, research log |
| `scripts/` | Asset generation scripts |

## Terminology

- **Camper**: the CAMP organism (Perceptor, Mouth, Computer, Actuator). This is the only name for
  organisms; the old name was retired on 2026-10-20, so don't reintroduce it in code, tests or docs.
  Energon is food, not a camper.
- **Gen-0 morphology** is the **kite** (diamond, D79, 2026-11-27): mouth forward (north),
  perceptor west, computer east, actuator south; every pair wired one axon each way (12 axons, each
  a bone), every bone held (four sides 1.26, diagonals M–A and P–C 1.78); built from its genome
  (`gen0KiteGenome`, `src/sim/StemBinding.hpp`) in build order M, A, P, C (locus ids 1–4). The
  torpedo chain M—P—C—A (gen-0 until 2026-11-27) and the Y-star / hub-star skeleton are legacy and
  only used by some test morphologies.
- **Energon**: the byte-string food substrate.
