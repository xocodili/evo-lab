# Uplift brief — capacities, seeds and evolved scaffolding

**Date:** 2026-10-20
**Author:** Paul (design sessions with Claude, captured for the coding agent)
**Read with:** `docs/DESIGN-NOTES.md`, `docs/EVOLUTION.md`, `docs/PARTHENOGENESIS.md`, `docs/WORLD-BINDING-GRAMMAR.md`
**Literature review:** "Evolved Neural Scaffolding — Literature Review" (Paul's claude.ai doc; ask him for the link if you need the sources)

This brief tells you what was decided today and what to build, in order. **Start by reading it end to end, then propose a plan for Phase 0 and Phase 1 and wait for Paul's approval before writing code.**

---

## 1. Ground rules (non-negotiable)

1. **Do not tune constants.** Do not change values in `src/sim/CellConstants.hpp`, `src/sim/WorldConstants.hpp`, `src/sim/Chaos.hpp`, `src/sim/WorldBinding.hpp` or `src/sim/CampNeuronGating.hpp` without Paul's explicit approval in the conversation. If a test fails, report it. Do not "fix" it by retuning. This has been the biggest recurring problem on this project.
2. **No hand-authored behaviour.** Do not add reflexes, thresholds, bias terms or special cases to make organisms behave. Behaviour must come from evolution plus lifetime plasticity. If you think a behaviour needs authoring, stop and ask.
3. **Physics vs genome.** World physics (what capacities exist, what each costs, socket and binding grammar) is authored. Everything about how an organism uses that physics is inherited and evolved.
4. **Small, tested changes.** Run the tier gates (section 6) before declaring any phase done.
5. **Keep docs honest.** When a phase ships, update `docs/RESEARCH-LOG.md` (dated entry) and the README "Current snapshot". Do not leave docs claiming something is or isn't shipped when the code disagrees.

---

## 2. What changed in the design today

### 2.1 Neuron types become recipes over capacities

P, M, C and A are no longer primitives. The world defines a set of **capacities**. A cell's type is the mix of capacities it builds and funds. Today's four types become gen-0 presets.

| Group | Capacity | What it does | Gen-0 preset |
| --- | --- | --- | --- |
| Sense | Chemosense | Detect field energon: amount and bearing | P strong, M weak (= taste) |
| Sense | Photosense | Detect light level / day phase | later (near-zero) |
| Sense | Touch | Detect contact with another organism | later |
| Sense | Interosense | Read own and neighbours' fuel and state | all |
| Act | Ingest | Take bytes from the field on contact | M |
| Act | Impulse | Push the body (stroke) | A |
| Act | Contract | Bend the joint to a neighbour | A weak |
| Act | Attack | Take bytes from a live organism on contact | later |
| Metabolise | Store | Hold bytes; size scales with what is built | C large, all small |
| Metabolise | Digest | Convert ingested bytes into usable store | C |
| Communicate (within organism) | Axon signal | Send/receive 0–7 bytes on axons | all |
| Communicate (within organism) | Axon transport | Move energon along axons | all |
| Communicate (within organism) | Broadcast | Diffuse in-body signal (modulator, morphogen) | C weak |
| Communicate (between organisms) | Vent | Emit bytes into the field as a signal (RGB cloaca) | C |
| Compute | Integrate | Combine inputs into outputs (plastic network) | C |
| Compute | Pacemake | Intrinsic rhythm | later |
| Compute | Plasticity | Adjust incoming weights by the inherited rule | all |
| Life cycle | Divide | Split one cell into two | stem cell, during gestation |
| Life cycle | Differentiate | Invest in capacity builds to become a cell type | stem cell, during gestation |
| Life cycle | Reproduce | Trigger parthenogenesis, pack the seed, run gestation | stem cell |
| Life cycle | Mate | Combine seeds with a partner (R2) | later |
| Life cycle | Die | Programmed self-deletion; build bytes spill to the field | all |

Authored world physics, **not** capacities: socket binding (multicellularity is a deliberate hand-coded scaffold, see 2.4), tumble (noise on impulse), and the cost curve per capacity.

### 2.2 Strength = energy, not an expression variable

There is no "gene expression level". A capacity's strength is how much energon and time it gets. Each capacity in a cell has **two budgets**:

- **Build (capital):** bytes invested to construct the capacity. A cell isn't a rod until its photosense build is paid. Built infrastructure needs maintenance; unmaintained builds decay.
- **Run (operating):** bytes spent per use. A capacity fires when its run wallet covers one use, so firing rate = funding ÷ cost per use. A "trace" (vestigial capacity) is simply a low funding rate.

The **genome holds the allocation policy**: how a cell splits incoming energon across its capacities' build and run wallets, given its state. This extends the existing axon `trustFeed` conveyance model down one level, into the cell.

- Owning a capacity costs a small maintenance fee; using it costs more. (Lynch & Marinov 2015.)
- The cost curve per capacity should be **convex**, so specialists beat generalists. This is the one deliberately authored economic setting; Paul sets its values.
- Basal metabolism = maintenance on whatever has been built.

### 2.3 Reproduction via seed and gestation

Reproduction will move from copying a blueprint to inheriting a **seed**. The stem cell carries the full capacity table plus one allocation/differentiation program per cell type. At reproduction the stem cell splits; the child's seed then runs a **gestation** phase (ticks, paid in energon) that divides, differentiates and binds cells into the organism.

- Gen-0 seed must grow today's CAMP/torpedo morphology. That seed is the one authored starting point.
- Today's `StemAssemblyPlan` is effectively a direct encoding (an explicit list of binds). The seed replaces it over time.
- Gestation failure = stillbirth, handled by the existing unified energon ledger and the `{P,M,C,A}` viability floor (until the floor is re-expressed in capacity terms).
- Give every cell-type program a **historical ID** at birth (like NEAT innovation numbers) so cell-type lineages can be traced. Cheap now, very hard to reconstruct later.
- Allow **leaky** allocation: small non-zero funding of unused capacities, so evolution has a slope to discover them.

### 2.4 Multicellularity stays hand-coded

Organisms are obligately multicellular. We study cell-type differentiation, not its origin. Do not try to evolve the unicellular → multicellular transition.

### 2.5 Lifetime plasticity: typed, neuromodulated rules

Controllers learn during life through inherited plasticity rules, not inherited weights. Recommended rule: ABCD Hebbian gated by the organism's own net energon change per tick, with rules **shared by source neuron type**, not per synapse.

```
Δw_ij = m(t) · η_r · (A_r·o_i·o_j + B_r·o_i + C_r·o_j + D_r),   m(t) = g · tanh(ΔE(t))
```

r = the rule for the synapse's input group. Clamp weights to [−1, 1].

---

## 3. Work plan

Phases are ordered so each one is useful on its own. Do not start a phase until the previous one passes its gate and Paul approves.

### Phase 0 — Guardrails (small)

1. Add a `CLAUDE.md` at the repo root containing the ground rules from section 1, and a pointer to this brief.
2. Add a check (pre-commit hook or a CTest target) that fails when any of the protected constant files from rule 1.1 changed without a `CONSTANTS-APPROVED:` line in the commit message. Keep it simple; PowerShell or a small script is fine.
3. Reconcile doc drift found in review: README says parthenogenesis "not yet" (it shipped 2026-08-28); EVOLUTION.md checklist marks R0 dock as not done (HGT-INSERTION.md says shipped); DESIGN-NOTES still describes the Y-star as gen-0 (gen-0 is now the torpedo M-P-C-A chain); "Nom"/"camper" rename is half-finished. Fix status lines only; don't rewrite design content.

**Gate:** docs consistent; hook blocks a test edit to `CellConstants.hpp`.

### Phase 1 — Experiment 1: evolved controller vs direct weights (the research question)

Goal: test whether a small genome of plasticity rules plus lifetime learning beats direct weight evolution on foraging.

1. New `src/sim/EvolvedController.{hpp,cpp}`: a 14→8→3 network (tanh hidden). Inputs from `ActuatorInteroception` (bearings as sin/cos relative to heading). Outputs: `netDrive`, `turnRateScale`, `tumbleRateScale`. A `ControllerGenome` holds either direct weights or typed rules.
2. `Organism` gains a `ControllerGenome` plus runtime weights (lifetime state, never inherited).
3. `SimConfig` gains `controllerMode` ∈ {Authored, Direct, TypedRules}. Branch at the `computeCampMotorIntent` call site (`OrganismDetail.cpp`, around line 516). **Authored keeps today's function untouched.** Stroke billing and steering are unchanged.
4. Typed-rule genome: inputs grouped by source neuron — P (approach, flee, salience, lock, focus bearing), M (mouth confidence, taste approach/bearing/gradient, signal delta), C (hub satiation), A (fuel). 4 input→hidden rules + 3 hidden→output rules = 7 rules × (η, A, B, C, D) + per-layer init scale + modulator gain ≈ 38 floats. Direct arm ≈ 147 floats (weights + biases). Weights sampled fresh at each birth in TypedRules mode.
5. Plasticity update once per tick after metabolise, using that tick's ΔE.
6. **Freeze axon believe-trust learning at baseline in all arms** for this experiment, so it doesn't confound the comparison.
7. New headless harness (CLI or Catch2 `[optional]` target), e.g. `tests/forage_es`: OpenAI-ES with antithetic sampling and shared seeds (Salimans et al. 2017), multi-threaded, writing a per-generation CSV (best/mean fitness, weight histograms for TypedRules).
8. Arena config, **checked in and frozen before the first run**:
   - feedbag oracle off, perception on;
   - fixed set of 8 world seeds for training, separate held-out seeds for testing;
   - energon only in pockets (EVOLUTION.md E3 rung);
   - pockets relocate at the midpoint of each lifetime;
   - fitness = net energon foraged per lifetime (bytes eaten − bytes burned), averaged over seeds. Not survival.
9. Four arms, equal evaluation budgets:

   | Arm | Genome | Weights in life | Evolved floats |
   | --- | --- | --- | --- |
   | 1 Authored | none | today's function | 0 |
   | 2 Direct | weights + biases | fixed | ~147 |
   | 3 TypedRules | 7 rules + init + gain | random at birth, plastic | ~38 |
   | 4 Rules, plasticity off | as arm 3 with m = 0 | random, frozen | ~38 |

10. **Run arm 1 in the arena first.** If it scores near zero, perception is the bottleneck: report to Paul before running arms 2–4.

**Success criterion:** arm 3 beats arm 2 on post-shift foraging (second half of life) on held-out seeds, and is within ~10% of arm 2 pre-shift. Also report generations for arms 2 and 3 to reach arm 1's score (Baldwin-effect measure). Budget estimate: ~5 core-hours per arm per seed at 2,000-tick lifetimes, 96 genomes × 300 generations; measure real throughput first.

**Gate:** all existing tier tests still pass with `controllerMode = Authored`; harness produces CSVs for all four arms; results written up in RESEARCH-LOG.

### Phase 2 — Capacity model with zero behaviour change

1. Introduce a `Capacity` enum (section 2.1 list) and per-cell capacity state: build level, run wallet, maintenance.
2. Express today's P, M, C, A as **preset allocation vectors**. The sim must behave identically: tier-3 marathon numbers must match the pre-refactor baseline within run-to-run noise.
3. Migrate type-specific code paths (P scan, M chew/feed, C digest/dispatch/vent, A stroke) to capacity-level primitives one at a time, re-running the gate after each.
4. Do not change any costs. Map existing costs onto capacities 1:1. New cost-curve values (convexity) come from Paul.

**Gate:** behaviour-identical regression on tier 3; unit tests per capacity.

### Phase 3 — Seed, gestation and life cycle

Design together with Paul before coding. Inputs: section 2.3. Expect: seed representation, gestation tick loop paid in energon, divide/differentiate/die as life-cycle capacities, historical IDs on cell-type programs, reproduction moved under life cycle.

---

## 4. Open questions — ask Paul, don't decide

- Convex cost-curve shape and values per capacity (Phase 2+).
- Rule keys: stay per neuron type (7 rules) or merge further (Pedersen & Risi 2021)? Decide after the first Phase 1 run.
- Whether an external ES loop is acceptable long-term, or selection must move into the tank after Phase 1 (Paul's preference so far: the tank decides; the ES loop is a deliberate exception for Experiment 1).
- Seed representation for Phase 3 (rule set read by the stem cell vs neural developmental program).
- Senescence (ageing) as a life-cycle capacity: deferred.

## 5. Out of scope today

Kinematics / "longboat" work, Grover/QIEA, mating (R2), epoch archive, visual polish.

## 6. Build and test (Windows, PowerShell)

```powershell
cmake -B build -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=Release
cmake --build build --target evo-lab evo-lab-tests
cd build
.\tests\evo-lab-tests.exe "[tier3][marathon]"     # primary gate (6000 ticks)
.\tests\evo-lab-tests.exe "[nursery]"              # tier 2
ctest -R tier1_diagnostic                          # tier 1
.\src\evo-lab.exe --headless --frames 120 --seed 42 --exit   # smoke
```

See `tests/TEST_PLAN.md` for the tier decision flow.
