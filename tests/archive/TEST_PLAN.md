# EvoLab test protocol

**Archived for milestone check-ins (Paul, 2026-12-14).** The default build no longer builds the suite; build it with `-DEVOLAB_BUILD_TESTS=ON` at a milestone. Since D242–D246 (byte deletion, vents, poems, no splits) several tests are known to be stale; they are brought up to date at the next milestone check-in. Day-to-day baselines are measured runs (the barnacle-on-a-vent test is the new feed-bag test).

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
| 6 | **Self-sustaining population** (ecology) | The world: sea vents, tides, no help | Seed | The population persists for N days with births ≥ deaths, and the free-energon litmus beats a lifeless tank (D38) | A lifeless tank under the same vents |
| 7 | **Selection** (evolution, then speciation) | A long world run | Who reproduces: by physics, or by a random draw (neutral control) | Heritable traits move away from the seeds faster than under the neutral control; genomes form clusters (speciation, the holy grail) | Neutral drift: the same run with parents drawn at random |

**Regulated (categories 1 and 2; homeostasis, D137):** over the steady-state window, each living cell keeps its energy store within its viable range, with no sustained decline, while its intake is perturbed (life 2's fasts). The viable range comes from the physics, not a chosen number: alive (above its death threshold, D134) and at most its store's capacity. Decline is judged by the store's trend over the window, not its endpoints. And no cell starves while another cell holds a surplus.

A body where one cell hoards and the others starve fails, even if all four are alive.

How the tests read it (2026-11-30, D137, D152; before it QA M-4, D106, D130; `rung1Regulation` in `src/harness/LifeObjectives.cpp`; life 1's window is the run's second half, life 2's the second half rounded down to whole feeding periods; test parameters):
- **Alive:** the cell is alive on every recorded tick of the window (death is for good, so on every tick before it too).
- **No sustained decline (the trend):** the least-squares line of the cell's store on the tick, over the window ticks it was alive, with debt counted as a negative store (store − debt). Its slope is not negative. The line's start, end and slope are recorded per cell.
- **Never starves while another cell holds a surplus:** on no window tick does it end with an empty store or in debt while another live cell of the body ends that tick holding a surplus. A surplus is any byte held with no debt (D130): a store above 0 and no debt, that is, the other cell is not starving itself. Until 2026-11-29 a surplus was a store above the holder's own rent that tick, so a body whose other cells sat at or below their rent excused the starving cell (QA 2026-11-29 M-1).
- **Regulated** = all three. The body meets the bar when every cell is regulated.
- **Debt within grace is inside the viable range** (D137): a cell in debt is starving (the rule above), but debt is no longer a criterion of its own. Until 2026-11-30 (D130) the verdict also required no debt on any window tick and a net income over the window at least its rent; both are printed as diagnostics only. The rent share still grades the score (below).
- No reward for low stores and no penalty for a reserve (the computer's reserve is left alone, D106, D130 (3)): the trend reads the store's slope, which the flows set, not its level; a larger reserve with the same flows only lifts the line further above the death threshold, so it never scores lower (`stage1 8`). Nothing else is a criterion: no fill fraction, reserve size or significance threshold. A flat store's least-squares slope is as often a hair below 0 as above it, so the yes/no verdict of a flat cell is close to a coin toss; the graded score (below) is not.

**Bars.** Each test states its horizons (N days, k generations, set horizons) and records them with its result. Those are test parameters, not world constants.

## The H1 objectives (D104)

H1 is measured on two objectives: (1) the parent alive with every cell regulated (rung 1) and (2) reproductive progress graded from sac fill through placenta, build steps and birth (rung 4), so the landscape has a slope while births are zero. `src/harness/LifeObjectives.hpp` computes both from a recorded run, for the life tests and, later, the seed search.

**Objective 1: regulation score** (the stage-1 score of D106: life 1 and life 2 each, `harness/Stage1.hpp`), in [0, 1]. Per cell, over the window:

score = (share of the run alive) × trend term × (share of window ticks not starved while another held a surplus) × rent share

trend term (D137) = 1 if the trend's slope is ≥ 0; otherwise T / (T + W), where T is the ticks the fitted line, projected from the window's last tick, takes to reach the cell's death threshold (a debt of its grace gene × its whole upkeep a tick, D134, read on its last live window tick: a store of −threshold; T = 0 if the line ends there already) and W is the window's length in ticks. A store whose line would reach death within one window scores below 0.5, one that never declines 1, and a slower decline, a larger reserve or a larger grace always score higher. Until 2026-11-30 the second factor was the share of window ticks with no debt (D130).

rent share (D130 (2), graded, never a cliff) = min(1, I / (O + rent)), where per window tick the cell's net income that tick is x = eaten + axon in − axon out − discarded, I is the sum of x over the ticks where it is positive and O the sum of −x where it is negative (I − O = net income; bytes that go out and come back on the same tick cancel). It is 1 exactly when the cell pays its rent and falls smoothly toward 0 as its deficit (O + rent − I, the rate its reserve drains) grows: rent share = I / (I + deficit). Until 2026-11-29 it was min(1, max(0, net income) / rent): any net loss scored 0, so a computer funding the others through a fast scored 0 whatever its deficit.

The body's value is the mean over its cells (the worst cell is reported too). A cell that scores 1 is regulated; a regulated cell scores 1 when its income also covers its rent. Each criterion it misses lowers the score by how far it misses.

**Several rooms at two rates** (D130 (1), D135, D152, D153; the seed search, `harness/Stage1.hpp`): every evaluation runs the genome in 3 clean rooms (room 42 and two drawn from 1..128 by the search's seed; `--seeds`, `--rooms`), each at the world's entropy rate and at twice it (default 3% and 6%; `--entropy-rate X` gives X and 2X; `--entropy-rates X1,...` gives the rates explicitly, one alone for measures; recorded in `state.txt`, a resume with another set is refused), and each objective is the worst (the minimum) of that rung's score over rooms × rates; no further stress (D152). The stress follows the world's rate (D153). An evaluation costs twice a single-rate one. A room seed is the room's whole randomness: the world's random streams (tick seeds and every keyed stream), the energon field's seed and the spawn stream (height, heading, starting store, spawn jitter). The tank's terrain stays seed 42's (the same pond and site in every room; `--terrain-seed room` gives each room its own seed's terrain, whose ponds differ in depth and shore). Room 42 is the clean room of the life tests, tick for tick. The life tests run room 42 alone.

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

Both load the gen-0 kite from `data/genomes/gen0-kite.json` (D59: the genome file, room seed 42) and run in the cornucopia tank (`tests/support/CleanTank.hpp`): still water with tide advection off, constant sun 1.0, supply 0 (no vent flux), and the feed bag keeping a food string at the mouth every tick. They are in `tests/unit/test_life.cpp`.

| Test | Gate | Parameters | Records | Bar |
|---|---|---|---|---|
| `life 1` cornucopia | `[life1][gate2]` | Horizon 3 days (5,400 ticks); steady-state window ticks 2,701–5,400; bud-off fixture on (D106) | `life1_cornucopia.csv`: per cell per tick: store, capacity, eaten, axon in and out, rent (and its register, sense and change parts), other ledger moves, discarded, debt, the death threshold (D134; `death_debt`), bytes in and out per socket, bytes into sacs, the winning template and its match, the state byte, activation, position. Control: the same body unfed (`life1_cornucopia_unfed.csv`), **asserted to fail** | Every cell alive and regulated (D137: alive the whole window, its store's trend not declining, never starving while another holds a surplus); the world ledger drift 0 and every cell ledger balanced on every tick |
| `life 2` intermittent feeding | `[life2][gate2]` | Horizon 4 days (7,200 ticks); fed the first half of each day (900 on, 900 off; a harness parameter, Paul to confirm); window the last 2 days (ticks 3,601–7,200); bud-off fixture on | `life2_intermittent.csv` as life 1. Control: the same body fed every tick over the same horizon and window (`life2_control_fed.csv`), printed | Every cell alive and regulated across the cycle (D137: its store's trend over whole feeding periods not declining through the fasts, never starving while another holds a surplus); the ledger law every tick |
| `life 4` fruiting | `[life4][.aspire]` | Parent horizon 3 days; child horizon 1 day (1,800 ticks) after its birth (the run is extended to cover it) | `life4_fruiting.csv`: per tick: the largest sac and its need, the placenta, its store and the next step's need, steps done and planned, cells built and alive, the pass counters, the child and its age, the stage and fraction. `life4_fruiting_cells.csv`: the parent's cells, as in `life 1` | A viable birth whose child is alive at the child horizon; the ledger law every tick |
| `life 4b` fruiting reference | `[life4][.measure]` | As `life 4`, with the computer's bud-site drive set to 1.0 in every template (a mutant gene value) | `life4b_fruiting*.csv` | None (a reference measurement) |
| `life 4c` second generation | `[life4][.aspire]` | `data/genomes/library/stage3-breeder2-ind290.json`; rooms 1001, 2002, 3003, 4004, 5005, 6006, 7007, 8008 at entropy 0.03 (terrain 42); budding not blocked; the parent and every child of it wear the feed bag (a child from its birth), grandchildren are not fed (D229); up to 60,000 ticks (earlier once the parent and every child are dead and every grandchild dead or judged); health = all four cell types alive (own cells, a bud's excluded) 5,400 ticks after birth (D229). Lineage from the sim's records (`origin` Birth and `parentOrganismId`, every id a split gave the parent, D129). Also runnable on any genome: `evo-lab-gen2 --genome PATH [--rooms ...]` | `life4c_second_generation.csv`: per room: ticks, seconds, parent alive and its buds and births, children (judged, healthy at day 3, reached sac / placenta / launch / BIRTH / born), grandchildren (judged, healthy at day 3), later generations, the ledger counts. `life4c_second_generation_lineage.csv`: per organism: generation, parent, birth tick, healthy at day 3, alive at end, death tick, age, furthest stage, buds, BIRTHs, resorbed, births, the first cell type lost and when, the bud it still carries at the end (head instruction, cells built, waits, copy structure) | The ledger law every tick and every room run (the generation counts are a measurement, printed, not asserted) |
| `stage3 9` patch-fed stage 3 (2026-12-10) | `[part][gate1]` | Bag (default): `stage3-breeder7-ind368.json`, room 42's tank, room seed 77, entropy 0.03, 3,000 ticks, child horizon 600, pinned against the tree before the option. Patch (`--feed patch`): `stage2-groove1-ind622.json`, rooms 77 and 15, 600 ticks; no feed bag, the stage-2 test-A patch (distance 4, radius 1.2) from the parent's pose at spawn and the room seed, one string a tick for the whole run, budding not blocked; a 1-generation stage-3 search each way (60 ticks) | Printed on failure only; the measure (`evo-lab-search --measure --stage 3 --feed bag|patch --csv P`) writes `P_rooms.csv`: per room: birth score, furthest stage, buds, births, child healthy at the horizon, parent alive and homeostasis, the parent's intake a tick and from the patch, the share of ticks its mouth is in the patch's zone, the child's intake, its intake from the patch and whether it ate there | Bag: the pinned result (score, homeostasis, plan, buds, sac and placenta ticks, instructions, waits, sac byte-ticks) unchanged. Patch: no bag attached; the patch's centre 4 units from the mouth along actuator -> mouth in an independent build of the same room, gap 2.8; another room another place; strings laid = ticks run; the bud-off fixture forced nothing and a sac filled; intake and time at the patch counted; deterministic; the laws. Search: `feed patch`, `patch_distance`, `patch_radius` in state.txt, the feed columns in population.csv, a resume as bag refused, a bag search records `feed bag` |

## Gates

| Gate | Runs | When | Size (times on the shared 2-core machine) |
|---|---|---|---|
| `[gate1]` | Parts and the fast law tests | Every agent, on every change | 301 cases on 2026-11-30 afternoon (248 on 2026-11-28), about 15–30 s |
| `[gate2]` | Life categories 1, 2, 3 and 5 (clean room), and the clean-room part tests that run a body for thousands of ticks | The integrator, once per wave of merges | 7 cases on 2026-12-02 (23 before the reproduction tests moved to `[.aspire]`) |
| `[gate3]` | Life category 6 and the world-scale law tests | Before Paul's end-of-day commit | 5 cases, about 60–200 s |
| `[.measure]` | Category 7 and long measurement runs (hidden) | On request: `evo-lab-tests "[measure]"` | 7 cases (+ `law 5b`, the within-body residue, 2026-11-28 (i)) |
| `[.aspire]` | Reproduction (hidden): budding, placenta, gestation, birth, life category 4 | On request: `evo-lab-tests "[aspire]"`; aspirational, expected to fail until stage 3 rebuilds the reproduction floor (Paul 2026-12-02) | 16 cases on 2026-12-02 |

Each test carries its layer tag as well: `[life1]` … `[life7]`, `[law]` or `[part]`, exactly one. The gates are disjoint: run all three before a commit. ctest registers each gate once (`gate1`, `gate2`, `gate3`; a bare `ctest` runs the suite once), and `gate1_not_empty`, `gate2_not_empty`, `gate3_not_empty`, `measure_not_empty` and `aspire_not_empty` fail if their filter matches 0 tests (a bare `ctest` never runs `[aspire]`) (`tests/cmake/CheckGateNotEmpty.cmake`).

Hidden in `[.measure]`: `push 14` (2 × 20,000 clean-room ticks), `single camper famine`, `single camper pulsed feeding`, and the three that were already hidden (`Baseline measurement`, `single camper pulse sweep`, `single camper mouth valve`).

In `[.aspire]` (2026-12-02, moved from `[gate2]`, assertions unchanged): `budding 1`, `budding 2`, `budding 4`, `budding 6`, `continuity 1`, `growth 1`, `growth 2`, `hand 5`, `kite 5`, `frames 3`, `life 4`, `life 4c` (added 2026-12-09), `push 8`, `push 9`, `socket 6`, `sockets 7`, `steric 6`.

In `[gate3]`: `I1/I3` (12 campers, 2,400 ticks), `deletion 8` (the world ledger over thousands of ticks) and `law 1b` (determinism over 2,000 world ticks).

## Where we stand (2026-11-29: rungs 1, 2 and 4 have tests)

**2026-11-30 afternoon (D137-D150 merged).** gate1 301 cases, 2 failing (spawn pose, steric 8); gate2 23 cases, 10 failing (budding 1, budding 2, continuity 1, growth 2, hand 5, life 1, life 2, life 4, push 8, socket 6); gate3 5 pass. Under the new rot (D139) gen-0 still lives fed (0.87) but dies in the fasts (0.35); ind1578 0.9999 / 0.46; the stage-1 pass-4 search rebuilt the floor (life 1 1.0, life 2 0.9999). Reproduction: a fed parent's placenta forms and builds 3 of the child's 4 cells (D146); no birth yet. The same ten names fail as this morning, but not all the same way: spawn pose stops at its setup, push 8's premise fails, life 2 also fails all-alive, budding 2's drift of 5 is a test count (research log 2026-11-30 (b)).

**2026-11-30 (merged tree with D132-D136).** gate1 293 cases, 3 failing (spawn pose, steric 5, steric 8); gate2 23 cases, 10 failing (budding 1, budding 2, continuity 1, growth 2, hand 5, life 1, life 2, life 4, push 8, socket 6); gate3 5 pass. Life 1 and life 2 still test the gen-0 kite, which is alive but not regulated (0.81 / 0.76). The stage-1 search's best, `data/genomes/library/stage1-pass3-ind1578.json`, scores 0.99993 / 0.99943 over seven random rooms with every cell alive and its store flat or rising in 13 of 14 runs; it misses the strict bar below by 0.01-0.15% of rent. Homeostasis is now defined by the store's trend within the physics' viable range (D137, research log 2026-11-30 (a)); the bar below changes to match when that is built. The rows below are from 2026-11-29.

| # | Status |
|---|---|
| 1 | **Fails** (2026-11-29, D130 rule, room 42; `life 1`, gen-0 kite, 3 days, budding blocked). All four cells alive; score 0.849 (worst 0.628, A). Only C is regulated (net income 24,460 against rent 17,157; store mean 185,896, min 182,236). M, A and P starve while C holds its reserve: an empty store or debt on 33, 993 and 598 of the 2,700 window ticks; A is in debt on 18 of them and misses its rent by 1 byte (net income 14,436, rent 14,437). The unfed control fails (asserted): C's net income is −60,645 (rent share 0.423: it lives off its reserve) and M, A, P starve on 14, 975 and 1,055 ticks; score 0.665 (0.559 under the old rule, whose rent share was 0 for any net loss). Over the search's 3 rooms gen-0 scores 0.646 (room 43: A dies at tick 29, in debt from tick 17; room 43's C starts with 86,864 against 175,563 in room 42) |
| 2 | **Fails** (2026-11-29, D130 rule, room 42; `life 2`, 4 days, fed the first half of each day). All alive; score 0.741 (worst 0.638). C's net income is −24,416 against rent 22,696 over the 2-day window (store 127,650 → 80,500), rent share 0.652 (I 88,193 over O 112,609 + rent): it funds the others through the fasts. P, A and M starve on 1,121, 1,283 and 57 of the 3,600 window ticks; A is in debt on 29 of them, M on 2. The fed control scores 0.850. Over the 3 rooms gen-0 scores 0.622 (room 43) |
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
- **Life tests:** rungs 1 and 4 exist (2026-11-28 (h)), rung 2 (2026-11-29). Rungs 3, 5, 6 (as a life test) and 7 still to build. Each writes its CSV.
