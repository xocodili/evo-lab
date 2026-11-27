# EvoLab test protocol

Settled with Paul on 2026-11-27 (D87). This replaces the old tier plan. That plan's marathon and nursery gates matched no tests, and it named files that are now in `tests/retired/`.

## The idea

A test **category** asks one question about life. It fixes the environment, varies one thing, and names what would count as a yes. The **test** inside a category is an instance. It is replaceable: when the topology, the gen-0 body or the physics changes, we rewrite the test, and the category and its bar stay.

There are three layers:

1. **The laws.** These invariants hold in every test of every layer, and they get their own dedicated tests too.
2. **Parts.** Mechanism tests check one piece of physics or one genome operation each. They are fast, and most of the 225 cases (2026-11-27) are in this layer.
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
| Order-independence | Reordering the organisms before a tick gives the same result |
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

**Bars.** Each test states its horizons (N days, k generations, set horizons) and records them with its result. Those are test parameters, not world constants.

## Gates

| Gate | Runs | When |
|---|---|---|
| `[gate1]` | Parts and the fast law tests | Every agent, on every change |
| `[gate2]` | Life categories 1–5 (clean room) | The integrator, once per wave of merges |
| `[gate3]` | Life category 6 and the world-scale law tests | Before Paul's end-of-day commit |
| `[.measure]` | Category 7 and long measurement runs (hidden) | On request |

Each test carries its category tag as well: `[life1]` … `[life7]`, `[law]` or `[part]`. A ctest check fails if any gate matches 0 tests.

## Where we stand (2026-11-27, before the kite)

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

- **Tags:** retag all 225 cases into `[part]` or `[law]`, plus the gate tags. Rewrite the CMake gates, and add the zero-match check.
- **Honest tests.** Fix the weakened or self-referential tests:
  - axon bones 1 (golden values re-recorded);
  - continuity 1 and 3 (fixtures changed);
  - steric 1, 3, 6 and 8;
  - budding 1, 2 and 6;
  - push 14;
  - socket 6 (compares a tick with itself).
- **Ledger every tick.** Move the end-only ledger checks into every tick.
- **Kite rewrites.** Rewrite the roughly 25 torpedo-bound tests for the kite (gen-0 is now the kite: D79, D85), or derive their sockets and tree from the genome.
- **New law tests:** same-seed determinism, organism-order independence, and a genome-field copy census.
- **Life tests:** build the seven life-category tests, starting with 1 and 2 on the kite. Each writes its CSV.
- **Docs:** update CLAUDE.md "Build and test" to these gates.
