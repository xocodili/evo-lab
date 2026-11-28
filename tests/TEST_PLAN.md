# EvoLab test protocol

Settled with Paul on 2026-11-27 (D87). This replaces the old tier plan. That plan's marathon and nursery gates matched no tests, and it named files that are now in `tests/retired/`.

## The idea

A test **category** asks one question about life. It fixes the environment, varies one thing, and names what would count as a yes. The **test** inside a category is an instance. It is replaceable: when the topology, the gen-0 body or the physics changes, we rewrite the test, and the category and its bar stay.

There are three layers:

1. **The laws.** These invariants hold in every test of every layer, and they get their own dedicated tests too.
2. **Parts.** Mechanism tests check one piece of physics or one genome operation each. They are fast, and most cases are in this layer (214 of 235 on 2026-11-28; 21 are laws).
3. **The seven life categories.** This is the protocol: a ladder from the tank to the world. How far up the ladder we pass is how warm we are on artificial life.

## Data first, aggregate later

Every life-category test records the raw time series: per cell, per tick.
- **Energy:** the store, intake, rent paid, debt, and bytes pushed in and out on each socket.
- **Control:** the winning template and the signal level.
- **Body:** the position.

The test writes these to CSV in the working directory. Pass bars are checked against the raw series. Summary numbers are derived for reading; they never stand in for the data. While the system is young, the data is the result. Don't collapse it into a score.

## Layer 1: the laws (asserted everywhere)

| Law | Check |
|---|---|
| Energy ledger | World audit drift is 0 on every tick, not just the last one, through birth, death, grafts and splits |
| Determinism | The same seed gives the same world, compared state by state after N ticks |
| Order-independence | Reordering the organisms before a tick gives the same result (law 2); reordering a body's own cells and axons gives the same body through its physics: contraction, the bone solve, the shore (law 5, D105; the whole tick is not there yet: `law 5b`) |
| Type-blind core | The stem core never branches on cell type outside the capacities |
| No oracles | A cell reads only its own state and its own axons |
| Genome only | A child is built only from the copied genome, and no parental state leaks in except its starting stores (D54) |

Every life-category test also asserts the ledger law over its whole run.

## Layer 3: the seven life categories

| # | Category | Fixed | Varies | Yes means | Control |
|---|---|---|---|---|---|
| 1 | **Cornucopia** (metabolism) | Perfect tank: still water, constant sun, feed piped directly into the mouth | Nothing | All cells alive for the whole run, and **every cell is regulated** (see below) | The same body unfed |
| 2 | **Intermittent feeding** (homeostasis) | The cornucopia tank | Feed rate only: on and off periods, or a set fraction of ticks | Survives the off periods, recovers in the on periods, and every cell stays regulated across the cycle | The cornucopia run |
| 3 | **Foraging** (find food) | A clean tank, food placed in the water away from the body, no feed bag | Food position | Intake beats rent, and the body closes on food more often than chance | The same run with sensing blinded |
| 4 | **Fruiting** (reproduction) | A cornucopia parent | Nothing | The parent fills a sac, builds a placenta and builds the child to plan; the cut succeeds; the child is viable (D30) and survives a set horizon | — |
| 5 | **Heredity** (fidelity and variation) | A cornucopia lineage over k generations | Copy rate (the 3% dial against 0) | Measured copy errors match the dial gene by gene; each body matches its genome; nothing but the genome passes on | Copy rate 0 (exact clones) |
| 6 | **Self-sustaining population** (ecology) | The world: sunfall, tides, no help | Seed | The population persists for N days with births ≥ deaths, and the free-energon litmus beats a lifeless tank (D38) | A lifeless tank under the same sunfall |
| 7 | **Selection** (evolution, then speciation) | A long world run | Who reproduces: by physics, or by a random draw (neutral control) | Heritable traits move away from the seeds faster than under the neutral control; genomes form clusters (speciation, the holy grail) | Neutral drift: the same run with parents drawn at random |

**Regulated (categories 1 and 2):** over the steady-state window, each cell:
- pays its own rent from its own inflow, with no debt;
- does not trend toward empty while another cell fills.

A body where one cell hoards and the others starve fails, even if all four are alive.

How the tests read it (2026-11-28 (h), `rung1Regulation` in `src/harness/LifeObjectives.cpp`; the window is the run's second half, a test parameter):
- **Alive:** the cell is alive on every recorded tick of the run.
- **No debt:** its unpaid rent (`debtBytes`) is 0 at the end of every tick of the window.
- **Pays its own rent from its own inflow:** over the window, its rent (everything it spent: basal, upkeep, capacity use, plasticity, debt repaid) is no more than its inflow (eaten plus delivered along axons).
- **Does not trend toward empty while another fills:** fit a least-squares line to its store over the window. It *trends toward empty* if the line falls and, continued one more window, reaches 0 or below. Another cell *fills* if its line rises over the window. A cell fails if it trends toward empty while another fills.
- **Regulated** = all four. The body meets rung 1 when every cell is regulated.
- Nothing else is a criterion: no fill fraction, reserve size or significance threshold (they would be new constants). How often a cell sits at an empty store is printed as a diagnostic only.

**Bars.** Each test states its horizons (N days, k generations, set horizons) and records them with its result. Those are test parameters, not world constants.

## The H1 objectives (D104)

H1 is measured on two objectives: (1) the parent alive with every cell regulated (rung 1) and (2) reproductive progress graded from sac fill through placenta, build steps and birth (rung 4), so the landscape has a slope while births are zero. `src/harness/LifeObjectives.hpp` computes both from a recorded run, for the life tests and, later, the seed search.

**Objective 1: regulation score**, in [0, 1]. Per cell, over the steady-state window:

score = (share of the run alive) × (share of window ticks with no debt) × min(1, inflow / rent) × reserve

Here reserve is 1 unless the cell trends toward empty while another fills. Then it is the fitted store at the window's end over the fitted store at its start, clamped to [0, 1]. The body's value is the mean over its cells (the worst cell is reported too). A cell scores 1 exactly when it is regulated; each criterion it misses lowers the score by how far it misses.

**Objective 2: reproductive progress** = stage + fraction, in [0, 5], the furthest point reached over the run:

| Stage | Meaning | Fraction |
|---|---|---|
| 0 | No sac | 0 |
| 1 | A sac filling | The fullest sac's bytes / what it must hold to build a placenta (`placentaBuildBytes` on the body's cord length) |
| 2 | A placenta building the child | (Built cells still alive + the placenta's provision of the next step, its store / the step's need, capped at 1) / cells in the plan |
| 3 | Every cell built and the cut made, no child released (a colony, or a child not viable) | 0 |
| 4 | A viable child born (D30) | Its age / the child horizon |
| 5 | The child alive at the child horizon (the rung-4 bar) | 0 |

The fractions are ratios of quantities the world already defines. No weight or threshold was added.

## The life tests

Both load the gen-0 kite from `data/genomes/gen0-kite.json` (D59: the genome file, spawn seed 42) and run in the cornucopia tank (`tests/support/CleanTank.hpp`): still water with tide advection off, constant sun 1.0, no sunfall, and the feed bag keeping a food string at the mouth every tick. They are in `tests/unit/test_life.cpp`.

| Test | Gate | Parameters | Records | Bar |
|---|---|---|---|---|
| `life 1` cornucopia | `[life1][gate2]` | Horizon 3 days (5,400 ticks); steady-state window ticks 2,701–5,400 | `life1_cornucopia.csv`: per cell per tick: store, capacity, eaten, axon in and out, rent (and its register and sense parts), other ledger moves, debt, bytes in and out per socket, bytes into sacs, the winning template and its match, the state byte, activation, position. Control: the same body unfed (`life1_cornucopia_unfed.csv`), printed, not a bar | Every cell alive and regulated; the world ledger drift 0 and every cell ledger balanced on every tick |
| `life 4` fruiting | `[life4][gate2]` | Parent horizon 3 days; child horizon 1 day (1,800 ticks) after its birth (the run is extended to cover it) | `life4_fruiting.csv`: per tick: the largest sac and its need, the placenta, its store and the next step's need, steps done and planned, cells built and alive, the pass counters, the child and its age, the stage and fraction. `life4_fruiting_cells.csv`: the parent's cells, as in `life 1` | A viable birth whose child is alive at the child horizon; the ledger law every tick |
| `life 4b` fruiting reference | `[life4][.measure]` | As `life 4`, with the computer's bud-site drive set to 1.0 in every template (a mutant gene value) | `life4b_fruiting*.csv` | None (a reference measurement) |

## Gates

| Gate | Runs | When | Size (2026-11-28 (i); times on the shared 2-core machine) |
|---|---|---|---|
| `[gate1]` | Parts and the fast law tests | Every agent, on every change | 248 cases, about 15–30 s |
| `[gate2]` | Life categories 1–5 (clean room), and the clean-room part tests that run a body for thousands of ticks or through a gestation | The integrator, once per wave of merges | 22 cases, about 25 s |
| `[gate3]` | Life category 6 and the world-scale law tests | Before Paul's end-of-day commit | 5 cases, about 60–200 s |
| `[.measure]` | Category 7 and long measurement runs (hidden) | On request: `evo-lab-tests "[measure]"` | 7 cases (+ `law 5b`, the within-body residue, 2026-11-28 (i)) |

Each test carries its layer tag as well: `[life1]` … `[life7]`, `[law]` or `[part]`, exactly one. The gates are disjoint: run all three before a commit. ctest registers each gate once (`gate1`, `gate2`, `gate3`; a bare `ctest` runs the suite once), and `gate1_not_empty`, `gate2_not_empty`, `gate3_not_empty` and `measure_not_empty` fail if their filter matches 0 tests (`tests/cmake/CheckGateNotEmpty.cmake`).

Hidden in `[.measure]`: `push 14` (2 × 20,000 clean-room ticks), `single camper famine`, `single camper pulsed feeding`, and the three that were already hidden (`Baseline measurement`, `single camper pulse sweep`, `single camper mouth valve`).

In `[gate3]`: `I1/I3` (12 campers, 2,400 ticks), `deletion 8` (the world ledger over thousands of ticks) and `law 1b` (determinism over 2,000 world ticks).

## Where we stand (2026-11-28 (h): rungs 1 and 4 now have tests)

| # | Status |
|---|---|
| 1 | **Met by the written definition** (`life 1`, gen-0 kite from its file, 3 days). All four cells are alive, have no debt on any tick, and pay their rent from their inflow. None trends toward empty: M, A and P are flat at 21.5 of 62, 13.8 of 32 and 12.6 of 32, and C rises from 196 k to 217 k of 350 k over the window. P's store is empty at the end of 666 of the 2,700 window ticks (A 215, M 52). The unfed control fails: C falls from 108 k to 41 k and would be empty within another window. See the decision for Paul in the research log 2026-11-28 (h) |
| 2 | **Fails** (as of 2026-11-27). Half-fed, the hub averages 0.20 and the body dies around tick 30,500. No life test yet |
| 3 | No test. Needs the omnidirectional perceptor (D82) and the flagellum (D74) |
| 4 | **Fails** (`life 4`): gen-0 reaches stage 0, with no sac (its bud-site drives are 0). With the mutant bud-site drive 1.0 (`life 4b`), it reaches stage 2 at 2.60. A placenta is built at tick 2 and 3 of the 5 planned cells by tick 10 (the copy added a locus). Two of those cells starve by tick 63. The next step, the computer, needs 171,907 bytes (its starting store), and the placenta holds 163,431 at day 3 |
| 5 | Partial. `hand 5` and `socket 2` cover copy errors over 2,000 copies; parental leakage is untested |
| 6 | **Fails.** Seed 42: 60 → 37 by day 3, 0 births |
| 7 | No test |

Before the kite (2026-11-27):

| # | Status |
|---|---|
| 1 | **Fails quietly.** Fed for 1,000 ticks, C holds about 187k while P, M and A hold 2–23 bytes; `axon bones 1` records that as its golden value |
| 2 | **Fails.** Half-fed, the hub averages 0.20 and the body dies around tick 30,500 |
| 3 | No test. Needs the omnidirectional perceptor (D82) and the flagellum (D74) |
| 4 | Partial. Budding mechanics are tested; there is no viable lineage yet |
| 5 | Partial. `hand 5` and `socket 2` cover copy errors over 2,000 copies; parental leakage is untested |
| 6 | **Fails.** Seed 42: 60 → 37 by day 3, 0 births |
| 7 | No test |

## Migration (from the 2026-11-27 read-only audit)

Done on 2026-11-28 (research log 2026-11-28 (a)):
- **Tags:** every case has one layer tag and one gate tag; the CMake gates are rewritten and the zero-match check is in.
- **Honest tests:** axon bones 1 (the golden trace is gone: bones at rest length, the ledger and two identical runs compared, every tick); continuity 1 (every copy stream, counted) and 3 (gen-0 genes and the mutant as two sections, the jump metric asserted); steric 1, 3, 6 and 8; budding 1, 2 and 6; push 12 (a bound derived from the rounding variance) and push 14; socket 6 (no tautology); hand 5 (no ratchet).
- **Ledger every tick** in growth 1, growth 2, socket 6 and push 14.
- **New law tests** (`tests/unit/test_laws.cpp`): same-seed determinism, organism-order independence, the genome-field copy census (rate 0, the jitter dial, the structural dial) and genome-only inheritance.
- **Kite:** the computer's bud site, the placenta's plan and the driven muscle joints are derived from the genes in budding 1/2, growth 1/2/4, push 8, socket 5/6, kite 5 and muscle bundle 2.

Still open:
- **Kite rewrites** not yet derived from the genome: the socket tables of push 11, socket 1/3, hand 2/4 (they pin the gen-0 kite's values) and the cost literals listed in the audit's section 4.
- **Life tests:** rungs 1 and 4 exist (2026-11-28 (h)). Rungs 2, 3, 5, 6 (as a life test) and 7 still to build. Each writes its CSV.
