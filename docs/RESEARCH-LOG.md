# evo-lab — research log (publication-oriented)

**Started:** 2026-08-27  
**Status:** Active exploratory / engineering research  
**Working title:** *Distributed metabolic regulation in a minimal aquatic artificial organism (CAMP camper)*

### 2026-08-30 — Heritable tumble, energon anchor, pineal analogue

**Sim changes:** Tumble is **heritable** (`tumbleRateFactor`, `tumbleTurnFactor`, `tumbleChiralityBias` — jittered at spawn / parthenogenesis). Tumble fires only when **unanchored**: no P food/threat lock, no directional M taste (symmetric ambiguity still tumbles — Lorenz orbit, not lock-on). Hub-satiation tumble boost removed. M→A gain and turn scale down when P locked (vestigial mouth chemo).

**Biology note (user query — pituitary vs pineal):** The “deep buried photosensitive number co-opted for circadian control” story matches the **pineal** (epiphysis), not the **pituitary** (hypophysis — endocrine master gland, not a photoreceptor). Literature supports:
- **Anamniotes / lamprey–fish–amphibian:** pineal is **directly photosensitive**; melatonin rhythms driven locally ([Falcón et al. 2007 PMC1693265](https://pmc.ncbi.nlm.nih.gov/articles/PMC1693265/); [J Pineal Res cross-species scRNA 2024](https://doi.org/10.1111/jpi.12927)).
- **Mammals:** pinealocytes **lost direct photosensitivity**; light via **retina → SCN → sympathetic** innervation; gland co-opted for **neuroendocrine melatonin** ([ICB 1983 pineal photoperiod review](https://doi.org/10.1093/icb/23.3.597)).
- **Parietal / “third eye”:** dorsal median photoreceptor in sauropsids; mammals retain condensed **pineal** without parietal opening ([“The lonely eye” PMC1772576](https://pmc.ncbi.nlm.nih.gov/articles/PMC1772576/)).
- **Duplication / composite median eye:** recent work posits vertebrate retina repurposed from a **composite ancestral median eye** with ciliary + rhabdomeric modules ([Kafetzis et al. 2026 Current Biology preprint](https://badenlab.org/wp-content/uploads/2026/02/2026-Kafetzis-et-al-Current-Biology.pdf)).

**Sim mapping:** **P** = lateral focal vision (dominant lock); **M** taste = vestigial omnidirectional chemo (pineal/barbel analogue) — full gain when P silent, damped when P locked. **A** tumble = Berg run-and-tumble on the **unanchored** Lorenz surface (EVOLUTION.md §2.3).

### 2026-08-30 — Symmetric food choice + stem-cell Hz coordinator

**Observation (live runs):** When energon is roughly equidistant / symmetric around a camper, heading wanders — matches nursery-blind homing but visible in open field. Root cause in sim: M taste **vector-sums** salience-weighted directions → zero bearing when symmetric; tumble suppression treats |bearing|≤0.25 as “tracking” → straight run with no break.

**Literature (puppy / two-bowl analogue):**
- **E. coli dual gradients:** Decision uses **Tar/Tsr receptor ratio** as internal bias, not pure geometry ([Kalinin et al. 2010, JB](https://journals.asm.org/doi/10.1128/jb.01507-09); [PRX Life 2024](https://doi.org/10.1103/prxlife.2.013001) — phenotypic variability → “bet hedging”).
- **No gradient / flat field:** Berg run-and-tumble — **stochastic tumbles** break symmetry; temporal ΔC when field is not static.
- **Multichoice spatial decisions:** Vector averaging fails; brains use **serial binary bifurcations** ([PNAS 2021 geometry paper](https://www.pnas.org/doi/10.1073/pnas.2102157118)).
- **Equal-alternative forced choice:** **Idiosyncratic bias** emerges from neural noise without external reason ([Nature Human Behaviour 2019](https://www.nature.com/articles/s41562-019-0682-7)).

**Sim mitigations (2026-08-30):** `mouthTasteSymmetricAmbiguity` when vector cancels + flat Δ; **idiosyncratic bearing bias** per mouth node; **tumble boost** (`kMouthTasteSymmetryTumbleBoost`) so campers don’t lock straight.

**Taste grid weights (2026-08-30):** Coarse M layer now deposits **all wet grounded energon** with byte weights — world food/cornucopia **1.0**, fragment **0.85**, distress blue **0.12**, baseline green **0.05** (mate/waste/signal **0**). Peak cell picks highest weighted mass so fresh food beats sparse blue; blue-only fields support cannibal homing without equating alarm to feast.

**Coarse taste sensory layer (2026-08-30):** Separate **256×256** byte-density map over world extent (`EnergonTasteSensoryGrid`, rebuilt each tick with spatial queries). Mouth taste steers toward the **peak coarse cell** within taste radius — clumping / mass-flux analogue, not per-blob vector sum. Fine P cone unchanged.

**Population sync (2026-08-30, visual):** Multiple campers under the same food / tide / patch geometry fall into **the same heading/tumble regime** — looks like cannibal lock-step but tracks **shared choice paralysis** (symmetric taste, run-and-tumble, REFUSE/chew FSA), not coordinated feeding on death emissions. Diagnose with per-camper inspector + `V` neuron overlays before assuming social copying.

**Mouth→C hub (2026-08-30):** When M wallet sits at the 32 B peripheral cap, further bites were **silently dropped** — energon vanished from the field but C hub never grew. Fix: overflow bytes route to C; tick order is chew → **digest** → M conveyance (DESIGN-NOTES order).

**Feedbag oracle birth (2026-08-30):** Oracle uses the same ε structural morphogenesis as natural parthenogenesis (chaos preserved). Spawn gate is `campGenotypeValid` (P+M+C+A floor + legal axons), not full `isCamper()` — inspector labels non-canonical topology **freak**. A lone **M** label usually means P/C/A died post-spawn (fuel), not a single-neuron birth: deletion cannot remove the last neuron of each type.

**Stem-cell Hz coordinator (precursor C):** `NeuronCoordinator.cpp` — every node runs local pattern match (4-byte register) over fuel + sense + Δ → `coordinatorDutyScale`. Full C neuron composes dispatch gain × duty (recursive mini-C inside C). Tick: after M taste, before advect. Constants: `kCoordinator*` in `CellConstants.hpp`.

---

## 1. Research frame

### Core question
Can a **minimal four-module organism** (Perceive → Metabolize → Compute → Actuate) achieve **viable homeostasis** in a tidal energon field without hand-tuned controllers—such that **evolutionary search** (genotype + trust plasticity) is the primary mechanism for long-horizon survival?

### Hypotheses (testable)

| ID | Hypothesis | Operational metric |
|----|------------|-------------------|
| H1 | Decentralized peripheral wallets + central hub reserve create **selective pressure** for conveyance/trust policies that refuel starving modules | Time-to-A-refuel from hub; A death before C death rate |
| H2 | Satiation brakes (M→A, C→A) sufficient for **open-loop regulation** at generation-0 without learning | Stroke suppression after feed; crawl burn ↓ after satiation |
| H3 | Multi-mouth morphologies improve **intake bandwidth** vs single deep mouth buffer | Bytes/tick ingested per morphology at equal total M storage |
| H4 | Star topology (C hub, P/M/A radial) improves **spatial sampling** vs chain topology | Food contacts / fuel-day; P scan hit rate |
| H5 | Trust plasticity on believe + feed channels converges to **functional axon motifs** under oracle survival | Belief entropy ↓; feed trust ↑ on rewarded edges |
| H6 | **Upper-bound satiety** (abundant food): regulation suppresses crawl and routes excess via hub signal expulsion | Stroke rate ↓; Signal-origin blob rate ↑; Fragment flood absent |
| H7 | **Autotrophic break-even:** single-M intake cannot match idle burn at net +1 B/chew; indefinite life requires reserves, env tuning, or multi-M / yield change | At **+8 B net/chew**, feedbag needs ~1 bite/tick for crawl break-even; see DESIGN-NOTES §2.11 |

### Axon bundles (musculature analogy, 2026-08-27)

A skeletal **P↔C** link may correspond to a **bundle** of directed neural axons (e.g. P→C and C→P), not a single edge. Pruning/chaos may break symmetry over evolutionary time. Mechanical flex (future) may co-evolve with bundle density on the same bone — see KINEMATICS phases 5–6.

### Non-goals (explicit)
- Full-tank quantum simulation (see DESIGN-NOTES §4.6).
- Hand-authored controllers for crawl/feed.
- Indefinite population sustainability without environmental tuning (pre-train phase accepts attrition).

---

## 2. System under study

**Organism:** CAMP camper — developmental P(1), M(2), C(3), A(4); 12 neural axons (all directed pairs); skeleton **Y-star** (C hub, P forward, M/A on ±120° arms).

**Environment:** BarrenWorld tidal shallow sea; abiotic energon food; wet placement at spawn.

**Control architecture:** Universal 0–7 confidence bytes; believe-trust + feed-trust; Computer pattern register + dispatch gain; no RL, no backprop.

**Key constants (see `CellConstants.hpp`):** basal 1 B/tick/neuron; mouth cap 32 B; hub reserve ¼ fuel-day; stroke 2 B from A wallet; bite net **+8 B** (`kBiteNetYieldBytes`); basal grace **8 ticks** before neuron death when unpaid.

### Feedbag oracle protocol (benchmark harness)

Upper-bound intake benchmark — **not** default tank behaviour:

| Control | Setting |
|---------|---------|
| Food | Wet well at mouth every tick; world food spawn **off** |
| Perceive | **Skipped** (no threat/flee blocking grazing) |
| `computerFeedGain` | **1.0** in test only (full dispatch) |
| Axon trust | **100%** feed + believe in test only (`prepareFeedbagOracleAxons`) |
| Spawn | 2 fuel-days nominal; no hub pre-fill |
| Day length | `kVisualDayCyclePeriodTicks` = 1800 |

Shared runner: `runFeedbagOracle(cycleDays, worldSeed, energonSeed)` in `test_regulation_satiety.cpp`. Logs daily snapshots via Catch2 `INFO` (fuel, hub, mouth, actuator, bites, strokes, signal expulsions).

---

## 3. Observations (chronological)

### 2026-08-27 — Energon flow review (pre-train pause)

**Setup:** Default seeding `chaosInitialStorage` 1–3 fuel-days; 50% hub / 50% peripheral split; 60 campers; world food 6–14 blobs/tick.

**Findings:**
- Regulation architecture is **structurally closed-loop** (digest, brakes, conveyance, computer dispatch).
- Actuator wallet decoupling from hub is **intentional evolutionary pressure** (author): legs thirsty while hub full.
- Population-level food supply **<** full-population basal duty cycle → expect **thinning** until intake matches drain.
- Test coverage: 400-tick intact without feed (short vs fuel-day scale); no long-horizon autotrophy benchmark yet.

**Screenshot (tick ~777, seed 42, day ~22):** HUD reports **0 intact CAMP / 60 degraded**; inspected camper #13 = single actuator survivor. Consistent with peripheral bankruptcy + neuron death cascade over multi-hour run. **Action item:** add telemetry run logging survival curves before env tuning.

### 2026-08-27 — Kinematics intent

**Current:** `KinematicLocalPose` yawDelta = **0** everywhere → rigid bind pose. Engine supports joint constraints (±π default); no IK; no actuator-driven flex.

**Target morphology:** Flux-capacitor Y — C center, P forward, A/M on 120° arms (see KINEMATICS.md update pending).

**Multi-mouth:** Scale intake **horizontally** (N mouths × cap) not deep single-M buffer; star-mouth factory precedent exists (`makeStarMouthOrganism`).

### 2026-08-27 — Upper-bound satiety regulation test

**Test:** `tests/unit/test_regulation_satiety.cpp` — abundant food well at mouth; hub pre-filled to satiation threshold.

**Expected signatures (H6):**
- Mouth bites >92% of measurement ticks
- Actuator stroke ≤15% of ticks; inhibited ≥70%
- Computer hub expels **Signal**-origin blobs (blue); Fragment (red M-cloaca) stays low
- CAMP topology intact after 600 ticks

**Ramp companion:** 4000-tick always-eating run from nominal spawn confirms hub monotonic growth toward expulsion regime.

**First run results (2026-08-27):** Upper-bound harness **passes** (`132` tests). Steady-state satiety window (480 ticks, hub pre-filled):
- `strokesPaid=0`, `actuatorInhibited=480/480` — crawl fully suppressed
- `signalOut≈447` — computer hub expelling ~1 blue byte/tick (primary cloaca under max satiety)
- `fragmentOut=0` — no red M-cloaca flood from axon feed
- `bites≈102`, `feedSuppressedWithFood≈217` — regulation **refuses** excess intake when M+C satiated (not gluttony)
- `mouth.store≈143` when hub near max — digest backlog above 32 B cap when hub acceptance is saturated (design note for multi-M)

Ramp: `hubPeak≈57k` from `43k` start in 4000 ticks; hub end lower due to basal+expulsion equilibrium — satiation threshold (~222k B) not reached from spawn alone in that horizon.

### 2026-08-27 — Three visual day-night cycles (food well, nominal spawn)

**Test:** `test_regulation_satiety.cpp` — `[regulation][satiety][long]` — `DayCycle(1800)` × 3 = **5400 ticks** (~6.25% of one fuel-day); abundant wet food at mouth; **2 fuel-day** nominal spawn (no hub pre-fill); diurnal sun on energon + perception.

**Results (first run):**
- **Alive + intact** after 3 cycles — all four CAMP neurons survive
- **Fuel:** 172 800 → 85 987 B (~50% net drain); `hubMin≈85 748`
- **Intake:** ~1402 bites / 5400 ticks (~0.26/tick) — not enough to match burn
- **Crawl:** 460 strokes (~8.5%) — more than pre-satiated short window (0)
- **Hub signal expulsion:** 0 — never reached satiated steady state; no blue vent regime
- **Drain rate:** ~16 B/tick net (basal floor ~4–6 B/tick + P costs + strokes + conveyance/entropy)

**Verdict:** **Survives** three day/night cycles in a food well but **does not defy entropy** — reserves monotonically fall. Extrapolation: ~6 visual days to bankruptcy from 2 fuel-day spawn at this drain rate (linear, optimistic). **Not** proof of indefinite life; **not** satiated equilibrium. Contrast with pre-filled hub short test (H6) where regulation + venting dominate.

**Note:** Visual day (1800 ticks) ≠ fuel-day (86400 ticks). Long-horizon autotrophy benchmark at fuel-day scale remains P0 backlog.

### 2026-08-27 — Eight-byte feedbag + 3 visual day oracle

**Constants:** `kEnergonUnitsPerByte = 9`, `kBiteNetYieldBytes = 8`; feedbag grazing (`allowFoodBite` unless threat/flee); dev axons `η=1`, `trustFeed=100%`.

**Test:** `[regulation][satiety][long]` feedbag oracle (no perceive/threat; food well; world food off).

| Metric | Before (1 B net) | After (8 B net feedbag) |
|--------|------------------|-------------------------|
| Bites / 5400 ticks | ~1264 (~23%) | **5400 (100%)** |
| Fuel end (2 fuel-day spawn) | 85 987 | **136 973** |
| Net Δ / tick | −14.4 B | **−6.6 B** |
| Linear runway from end | ~3.7 visual days | **~11.5 visual days** |

**Life projection (linear, pessimistic):** at −6.6 B/tick from end reserves, **~20 700 ticks ≈ 11.5 visual days ≈ 0.24 fuel-days** until bankruptcy. Much of the 3-day dip is **peripheral spawn buffer draining to 32 B cap** (not steady-state crawl deficit); longer runs should flatten toward hub accumulation.

**Not yet indefinite** at 8 B net in 3-day window — peripheral spawn buffers still draining. Default tank (with threat + partial contact) still harder.

**Design decision (same day):** **Hub basal subsidy rejected** — no auto-pay from C when P/M/A wallets empty. **Basal grace = 8 ticks** before death (viability runs before conveyance; grace absorbs same-tick refuel lag). See DESIGN-NOTES §2.12.

### 2026-08-27 — Nine visual day feedbag oracle (post-cap equilibrium)

**Test:** `[regulation][satiety][long][extended]` — 9 × 1800 = **16 200 ticks**; seeds world=11, energon=17; shared `runFeedbagOracle`.

**Results:**

| Metric | 3-day (prior) | 9-day |
|--------|---------------|-------|
| Bites / window | 5400 (100%) | **16 200 (100%)** |
| Fuel start (2 fuel-day) | 172 800 | 172 800 |
| Fuel end | 136 973 | **180 049** |
| Fuel min | — | **116 649** (days 1–3 peripheral buffer drain) |
| Net Δ / tick | −6.6 B | **+0.45 B** (net accumulation) |
| firstThird Δ/tick | — | ~−7.1 B (early buffer drain) |
| lastThird Δ/tick | — | **+4.0 B** (hub accumulating post-cap) |
| Alive + intact | yes | **yes** |

**Interpretation:** Early window **understates** steady-state — large peripheral spawn allocations drain toward 32 B cap while hub accepts overflow. By days 7–9 the organism is **net positive** (~+4 B/tick in last third), trending toward hub satiation / signal vent rather than bankruptcy. Still an **oracle** (100% contact, no threat); not proof of default-tank indefinite life.

**Life projection at day-9 end:** non-draining over measured window; linear extrapolation from +0.45 B/tick would grow reserves (hub-limited by vent threshold ~222k B).

### 2026-08-27 — Twenty-seven visual day feedbag oracle (cloaca / steady-state health)

**Test:** `[regulation][satiety][long][marathon]` — 27 × 1800 = **48 600 ticks** (~15 s headless); seeds world=11, energon=23.

**Results:**

| Metric | 9-day | 27-day |
|--------|-------|--------|
| Bites / window | 16 200 (100%) | **48 600 (100%)** |
| Fuel end | 180 049 | **283 168** |
| Fuel min | 116 649 | 116 649 (same early dip) |
| Net Δ / tick | +0.45 B | **+2.27 B** |
| Hub peak | — | **259 198 B** (~99.99% of `kComputerHubStoreMaxBytes`) |
| Hub signal vents (C cloaca) | — | **26 463** total; **12 600** in final 7 days (~1 B/tick) |
| Field Signal blobs (net) last week | — | **0** (TTL purge = expulsion rate; use `lastHubSignalExpelledThisTick` for truth) |
| Fragment expulsions (M red cloaca) | — | **0** |
| Alive + intact | yes | **yes** |

**Cloaca health verdict:** Hub reaches satiation threshold and vents **blue Signal-origin** bytes at ~**1 tick⁻¹** in steady state — classic “digest in, signal out” regularity. **No Fragment flood** (dysregulated M/axon feed spam). Field blob count plateaus once energon TTL balances expulsion; direct hub-vent counter added (`lastHubSignalExpelledThisTick`) for oracle telemetry.

**Interpretation:** 27 visual days under feedbag oracle is **indefinitely viable** at this intake/burn — reserves climb until hub-cap + vent equilibrium, not bankruptcy. Still oracle conditions (no threat, 100% food contact, boosted trust). Default tank remains harder.

---

## 4. Planned experiments (backlog)

| Priority | Experiment | Output |
|----------|------------|--------|
| P0 | Headless survival cohort: 1/12/60 campers × 1–3 fuel-days × world food {6,14} blobs/tick | Kaplan-Meier-style alive/intact/degraded curves |
| P0 | Upper-bound satiety regulation (`test_regulation_satiety.cpp`) | ✅ initial harness |
| P0 | Flux-cap factory (C-root star) + render regression | Visual + FK tests |
| P1 | Mouth cap sweep {16, 24, 32} × mouth count {1, 3} | Hub response lag; bytes to first dispatch |
| P1 | Generation-0 regulation audit: brake engagement rate | % ticks stroke suppressed when M or C satiated |
| P2 | Trust convergence over 10 fuel-days (single camper, food-rich patch) | Axon trust heatmaps |

---

## 5. Publication checklist (lightweight)

- [ ] Related work: ALife minimal cognition, chemotaxis run-tumble, distributed metabolism
- [ ] Reproducible seeds + config dump per run
- [ ] Figure: energon flow schematic (field → M → C → axons → P/A)
- [ ] Figure: morphology comparison chain vs Y-star
- [ ] Table: generation-0 parameters + viability floors
- [ ] Ethics: N/A (in silico)

---

## 6. Venue sketch (informal)

Plausible directions: **ALife conference** (short/long); **ECAL**; workshop track on artificial metabolic networks. PhD qualification: yes *if* formalized around a novel genotype oracle + empirical viability study—not merely implementation.

---

*Append new dated sections below as runs complete.*

### 2026-08-28 — Evolution closure kickoff

**Mouth diet layer shipped:** postingestive EMA on energon origin/cloaca band; `mouthOutboundConfidence` applies gag reflex when distress-cloaca share ≥ 55% (CTA analogue). P decodes spatial RGB; M confirms ingestion — predictive machinery hook for C trust (RPE) next.

**First design question answered:** baseline `[CAMP]` parthenogenesis ≈ **259k B** reproductive debit + **86k B** parent reserve (median endowment). Reproduction is metabolically expensive relative to idle runway (~29k ticks at 6 B/tick for 172k spawn).

**Next implementation:** R0 field insertion scaffold → R1 parthenogenesis with entropy morphogenesis + variable cost. Full plan: [EVOLUTION.md](EVOLUTION.md).

### 2026-08-28 (b) — HGT vs reproduction, variable child cost, Lorenz training

**Literature verdict:** Horizontal gene transfer / communal code exchange **predates** tight vertical reproduction (Woese Darwinian threshold; Vetsigian *Sci. Rep.* 2018; Fournier & Gogarten 2015). **Revised order:** R0 insertion (mouth-mediated field graft) → R1 parthenogenesis.

**Variable child cost:** Parthenogenesis runs per-locus entropy (default 3%); operators {dup/del/ins} with literature weights. `[CCAMP]` costs more than `[CAMP]`. Grover amplifies **viable** candidates, not insertions specifically.

**Lorenz strange attractors:** Training curriculum explicitly inspired by bounded chaotic orbits — not hill-climbing to a single optimum.

### 2026-08-28 (e) — Partial topology death cascade (rev 2)

**No free-floating axons.** Death leaves **partial topologies**: dangling axons with one uncapped end. Axons subject to death cascade — both-end-dead axon prunes; one-end-live **draws transit basal from downstream cell** (proposed `kAxonTransitBasalCostPerTick`) accelerating collapse when upstream flow stops.

**HGT dock:** entropy at **uncapped end brushes neuron** — not field blob, not live-live bump. Grover `{P,M,C,A}` floor confirmed for eventual birth collapse.

### 2026-08-28 (g) — PARTHENOGENESIS.md drafted

R1 spec: [PARTHENOGENESIS.md](PARTHENOGENESIS.md) — two-layer entropy (structural gate + mandatory parametric jitter), unified energon-vs-outcome ledger (abort = spent, no child), Grover floor at birth, rub-until-birth test plan.

### 2026-08-28 (h) — R1 parthenogenesis implemented + birth-rub tests

**Implementation:** `OrganismParthenogenesis.cpp` — eligibility (age ≥600, solvency ≥345 600 B hub, wet, valid CAMP, no basal arrears), morphogenesis pipeline (init 864 B + 19×8 B step basal + finalisation to **259 200 B** baseline), Gate 2 parametric jitter (trust, η, bones, register, sense radius, heading), Gate 1 structural dup/del/ins on axon graph (**developmental edges protected** from deletion). Child endowment **172 800 B** (2 fuel-days). Integrated in `CellPopulation` tick after HGT prune.

**Harness:** `tests/unit/test_parthenogenesis.cpp` — tags `[parthenogenesis]`, `[birth_rub]`; `ParthenogenesisPassOptions` exposes `structuralRateOverride` and `skipEligibilityChecks` for oracle parents.

**Results (Release build, seed 42 world):**

| Test | Result | Key metric |
|------|--------|------------|
| Wealthy aged parent spawns faithful camp child | ✅ | `bytesSpent` = **259 200**; parent hub debited exactly; Gate 2 jitter on P→M axon; `offspringSpawnedCount` = 1 |
| Young parent cannot spawn | ✅ | age &lt;600 → **0 B** spent, no child |
| Insolvent parent aborts without spawn | ✅ | partial pipeline debit (**964 B**: full wallet consumed — 864 init + 12×8 step basals + remainder on failed step 13); `aborted` = true |
| 0% structural rate preserves axon count | ✅ | child axons **12/12** (matches parent) |
| 100% structural rate rub (16 trials) | ✅ | **16/16** valid CAMP spawns (`campGenotypeValid`); dup/ins may add axons, del skips `{P,M,C,A}` developmental edges |
| Population tick adds child | ✅ | population 1→2; parent telemetry set |

**Full suite:** **161/161** tests passed (was 156 pre-R1; +5 parthenogenesis cases, 28 assertions in `[parthenogenesis]` filter).

**Interpretation:** Reproductive debit matches design target (259 200 B ≈ 3 fuel-days at 1 B/tick basal duty). Abort path correctly spends init + partial morphogenesis without spawning — unified ledger behaviour. Structural entropy at 100% does not break CAMP viability when developmental axons are immutable (R1 axon-level ops only; full `G_seq` locus operators deferred to R1b).

**Backlog:** 50%/10% structural-rate binomial calibration (mirror death-feast HGT rub); Grover `{P,M,C,A}` floor at birth; inspector HUD for `lastParthenogenesisBytesSpent` / `offspringSpawnedCount`; headless cohort survival with spontaneous parthenogenesis under default tick (no oracle skip).

### 2026-09-02 — Interoception audit, stem dedup, marathon viability

**Interoception closure (P/M/C/A):** All camp neuron intent paths now read organism fuel/state only through gathered interoception at tick time — no side-channel `store.size()` or mutable out-params in intent compute. **A:** locomotion fuel unit/bytes in `ActuatorInteroception`. **C:** hub fuel, satiation, reserve floor, conservation export, distress/mate, vent affordances in `ComputerInteroception`; feed gain and cloaca band from interoception only. **P:** body hunger, scan payment caps, `canAffordMaxScanPayment`, `selfMateReady` via shared body gather. **M:** `mouthChewPaused` in interoception/`FeedIntent`.

**P scan + cloaca centralization:** `perceptorScanPaymentBytes` / `canAffordMaxScanPayment` / `seedPerceptorScanPaymentInteroception`; early scan gate uses worst-case scan+transduction payment. Distress/mate predicates live in `NeuronStem::gatherCampBodyInteroception` (removed P→C header coupling).

**Stem / bind refactor:** Gen-0 camp via `assembleOrganismFromStemPlan()` + `StemAssemblyPlan` replay at parthenogenesis birth. `closeStemNeuralGraphAmongLoci` alone wires canonical 4-locus clique (12 directed axons); redundant post-assembly `ensureCampDevelopmentalAxons` dropped from stem bind path (kept for clone/mutant repair). **Endowment dedup:** single `splitCampStorage` + `endowCampNodesFromSplit` (per-type share split for multi-P/A freaks); parthenogenesis child endowment and `makeRandomCampMutant` route through stem helpers. **Axon helper:** `makeDevelopmentalAxon` consolidated in `OrganismNeuron.hpp`.

**Feedbag / parthenogenesis visibility:** Console log on feedbag spawn; marathon telemetry (`firstBirthTick`, parent/child ids, stroke/scan rates). Parthenogenesis **does** fire at tick **120** for feedbag oracle (parent id=1 → child id=61); easy to miss without log/HUD.

**Marathon (6000 ticks, seed 42, 60 campers):**

| Metric | Value |
|--------|-------|
| Alive | 60 → 43 |
| Seed survivors | ~41/59 |
| Cumulative energon spawns | ~113k |
| Stroke rate | ~25.6% |
| Percept scan rate | ~0.19% |
| First birth | tick 120, feedbag parent |
| Offspring alive end | 1 (feedbag line) |
| Seed-organic offspring (non-feedbag parents) | 0 at 6k; tracked via `seedOrganicBirthCount` in ultra |

**Modularity assessment (~65% for production camp):** Stem owns fuel/bind/endowment/surplus; gather→intent pattern is sound. Remaining duplication: dual-computer test factory manual endowment; unused `kStemBindCooperativeStrength` / `kStemBindAssemblyEpsilonFactor`; parthenogenesis clone-then-bind-replay (often no-op); test factories bypass `StemAssemblyPlan` where morphology is intentionally freakish.

**Population viability framing:** Seed cohort is **metabolically viable** (40+ intact CAMP at tick 600; 30+ survive 6000 ticks) but **reproductively feedbag-led** at marathon horizon — organic seed births need ~270k B hub + age 600 + wet terrain; ultra-marathon gate now tracks `seedOrganicOffspringAlive`. ALife/PhD hook: stem-cell genotype oracle + empirical viability under the world's food supply/throttle, not hand-authored behaviour trees.

**Next:** R0 HGT dock; trust/RPE on mouth CTA; headless Kaplan-Meier cohort; Grover floor at birth; reduce feedbag-oracle dependence once seed-organic births stable in ultra-marathon.

### 2026-09-02 (b) — Torpedo chain morphology (M→P→C→A, ram nose)

**Literature:** Aquatic prey capture spans a ram–suction spectrum (Norton & Brainerd 1993; Wainwright et al., *J. Exp. Biol.* 2001). Ram suspension feeders swim forward with an open mouth and use forward motion to stream water (and particles) through the oral cavity — distinct from pump/suction feeders that rhythmically expand the buccal cavity (Sanderson & Wassersug 1993; Sanderson et al., Frontiers in Marine Science 2023–2024). For pelagic “tow-net” feeding, the **mouth leads** the body axis; sensors are commonly set back or lateral (e.g. herring, mackerel, paddlefish/basking ram filterers).

**Gen-0 layout:** Colinear **torpedo chain** along `heading`: **M (ram nose) — P — C — A (tail/root)**. Mouth contact is at the foremost node; P sits one segment aft with a forward focus cone (preview corridor before/at ram contact). Actuator at tail; stroke along body heading.

**Stem genotype:** `StemChainRecord` links A→C→P→M; inherited via `StemAssemblyPlan.chains`. Hub-star `binds` retained for legacy test morphologies.

**Validation:** `organismHasCampTorpedoChain()` / skeleton checks; parthenogenesis replays 3 chain bind steps.

### 2026-09-02 (c) — Viability retune (2× P range) + forward agenda

**Perception tweak:** `kPerceptorSenseRadiusFactor` **2.0 → 4.0**; `kMouthTasteRadiusFactor` held at **4.0** (decoupled from 2×P) so ram-nose M and aft P no longer share the same effective patch — reduces twitchy run/tumble from overlapping mouth/taste and focus cone.

**Marathon gates (post-retune):**

| Horizon | Alive | Seed survivors | Notes |
|---------|-------|----------------|-------|
| 6k | 43 | 41/59 | stroke ~22%, percept scan ~0.18% |
| 18k (ultra) | 24 | **20/59** | min alive 23; feedbag + 3 offspring; 0 seed-organic births |

**Playtest:** ~9k ticks — original seed campers still alive (qualitative); aligns with ultra seed-survivor curve.

**Deferred — aging & senescence (not now):** Current cohort has **no age-linked mortality**; survival success is metabolic + behavioural only. For later evolution stages, add **aging / senescence** as explicit selection pressure — turnover, parent–offspring replacement, and “rocket fuel” for the evolution hose (otherwise long-lived well-fed gen-0 anchors dominate indefinitely). Kind baseline first; senescence when reproduction ecology is ready.

**Next session — kinematics (longboat, not worm):** Colinear **MPCA** chain should behave like a **longboat**: **keel steering**, coherent body axis, segment flex on stroke — not a twitchy worm. Revisit `NeuronMusculature` keel yaw, articulated FK/dynamics, axon-bundle flex, and [KINEMATICS.md](KINEMATICS.md) / [KINEMATICS-PHYSICS-DESIGN.md](KINEMATICS-PHYSICS-DESIGN.md) trail-lag / negative yaw on aft segments. Goal: stroke at A propagates smooth heading hold; P/M lag appropriately behind ram nose M.

**Still later:** R0 HGT dock; trust/RPE on mouth CTA; headless Kaplan-Meier; Grover floor at birth; seed-organic births without feedbag oracle.

### 2026-09-03 — Itch deploy + visual flicker (render-only)

**Distribution (tonight):** Fresh **itch.io** deploy needs a **full Release build zip**, not the exe alone. Package everything under `build\src\` (`evo-lab.exe`, `assets/`, `resources/`). See README **Play (itch zip)** section. User handling deploy tonight.

**Visual flicker (“two heads”):** While running, campers can read as double-headed / oversized; **paused** they look like normal single MPCA chains. Diagnosis: heading chevron was drawn at **A (tail)** while **M (ram nose)** leads — two forward-facing indicators at opposite ends of the chain, plus stroke-pulse chevron scaling. Structural morphology is fine.

**Render fix (only):** Torpedo MPCA chains skip the heading chevron; mouth sprite + chain links carry direction. Hub-star morphologies unchanged. **Kinematics/longboat work deferred** — to be designed together before any sim changes.

**Next session — kinematics (longboat, not worm):** Discuss first; no drive-by constant retunes. See [KINEMATICS.md](KINEMATICS.md) / [KINEMATICS-PHYSICS-DESIGN.md](KINEMATICS-PHYSICS-DESIGN.md).

### 2026-11-22 — Energon plumbing: single-camper tests, routing fixes, feedbag reduced to food only

**Why:** A single-camper trace showed the hub almost never dispatched under Bigmouth, P went blind while feeding, the hub vented distress every tick, and the in-tank feedbag oracle bypassed conveyance, the computer phase, perception and movement while refilling the hub every tick, so it hid all of it.

**Fixes (no constants changed):**
- **Hub dispatch every tick.** Removed the "no hub dispatch on bite ticks" gate (in `conveyFromComputerHub` and the hub's equilibrium export scale). Metabolism no longer waits on the mouth.
- **No hub basal subsidy** for P/M/A (restores the 2026-08-27 decision, DESIGN-NOTES §2.12). Peripherals are fuelled only by axon conveyance. Paul's call: dispatch-only, early peripheral deaths accepted as un-evolved behaviour.
- **Distress = real deficit** (hub below reserve, or basal arrears). Dropped the "hub below 3/7 of cap" clause that made every normally fed camper vent blue each tick.
- **Satiety as a signal:** the mouth now reads the hub's C→M byte (believe-trust weighted) and the same replete gate the actuator uses on C→A withholds the bite. Other bite-drive terms stay advisory.
- **P→M carries the spatial percept**, not the diurnal light level. The mouth decodes P→M as approach/threat, so darkness was read as "threat, flee" and feeding stopped at night. P→C keeps the diurnal channel.
- **Feedbag oracle = food at the mouth only.** All behavioural `feedbagOracle` branches removed (perceive/coordinator/computer/advect/conveyance skips, basal special case, hub refill, hub cap raise, axon prep, age-120 birth, wet-check and spawn-probe bypasses). The flag is now a label for logs/inspector.
- **Telemetry:** `SkeletonNode::conveyInBytesTotal` (bytes delivered by conveyance), `Organism::freshBytesDiscardedTotal` (bitten bytes with no room, previously lost silently). `CellPopulation::findById` (mutable) and `seedCamperAt` for test fixtures.

**New tests (`[plumbing]`, `test_single_camper_plumbing.cpp`):** one baseline camper in deepest open water, food supplied by an external harness that only touches the energon field. (1) food always available; (2) food 300 on / 300 off, offset from day/night. Gates are plumbing only: mouth ingests; hub→P/M/A conveyance runs while feeding and while food is absent; P scans while feeding; C→M satiety byte arrives ≥90% of ticks; no distress vent without a deficit. Survival and efficiency are reported, not gated.

**What the plumbing tests show (seed 42, Linux build):**
- Always-on: 5,399 chomps; hub 57.6k → 353k; but P and A receive only ~4k bytes and die around tick 905 next to a full hub (computer dispatch gain ≈ 0.03 is the remaining bottleneck). C→M satiety arrives every tick but, weighted by untrained believe-trust, never reaches the replete brake: 755k chewed bytes discarded (now counted).
- Half-on: conveyance to P/M/A continues in the off-phase (3.2k / 13.6k / 3.5k bytes), P keeps scanning; first neuron loss ~tick 1,856.

**Test status after this change (Linux GCC build; confirm on MinGW):**
- Tier 1: 6 failures. 5 pre-existing Bigmouth knock-ons (mouth conveyance reserve = mouth cap = 32 B, so M→A operational conveyance can never fire; skeleton chomp test; stem-equilibrium mouth export; feed-trust growth). Fixing them needs a decision on `kMouthConveyReserveBytes` (protected constant). Plus `single camper chemotaxis toward eternal cornucopia`: its 9 earlier "bites" were the camper eating its own distress-vent bytes; with distress fixed it never reaches the food (drifts 1.4 → 11 units away).
- Tier 2: 4 nursery failures, identical on the pre-change commit.
- Tier 3 marathon: oracle-birth assertions removed (oracle no longer preloads/gives birth at 120). Seed survivors 26/59 against the ≥30 gate (31/59 before) — the cost of removing the hub subsidy. Gate left as is for Paul to decide.
- Tests that encoded the subsidy or the oracle shortcuts were updated: subsidy tests now assert no subsidy; reproduction tests prime an aged parent via `tests/support/ReproductiveParentFixture.hpp`.

**Open (Paul):** computer dispatch gain vs peripheral need; mouth reserve/cap pairing; marathon survival gate; whether satiety should reach the brake before trust is learned.

### 2026-11-22 (b) — Feedbag moved out of the camper into an external harness

**Why:** Paul: the feedbag must be strippable without touching camper code. A label flag on `Organism` and hooks in `CellPopulation` still coupled the two.

**Change (no constants changed, behaviour identical — plumbing-test numbers unchanged):**
- New `src/harness/` library (`evolab_harness`, links `evolab_sim`; the sim never links back). `evolab::harness::FeedbagHarness` holds the fed organism ids and a `FoodSchedule` (on/off/offset ticks); `supply(population, field, cellSize, tick)` is called by the caller *before* `CellPopulation::tick` and only injects one chomp-sized wet blob at the mouth when none is in contact range.
- Removed from the sim: `src/sim/OrganismFeedbagOracle.*`, `Organism::feedbagOracle`, `CellPopulation::installFeedbagReproductionOracle` and its tick hook, the oracle print in parthenogenesis, the inspector `[feedbag]` label.
- `SessionDebugLog` tracks a generic organism (`setTrackedOrganismId`, record field `tracked=`, summary `tracked_id`), set after `open()`.
- App: `--feedbag` (alias `--feedbag-oracle`) attaches the harness to the first camper; `VisualApp` and the headless smoke drive `supply()` and add the `[feedbag]` label in the app layer.
- Tests (marathon, locomotion diagnostic, debug session, plumbing) use the harness. Marathon seed survivors 24/59 (was 26) — trajectory shift from food injection now running before the tick; gate ≥30 still unmet, left for Paul.

**Leftovers (Paul):** `kFeedbagOracleParthenogenesisMinAgeTicks` in `CellConstants.hpp` is now unused (protected file, removal needs approval). `test_regulation_satiety.cpp` and `test_cornucopia_chemotaxis.cpp` still carry their own test-local feedbag pipelines that prime camper axons; candidates to migrate to `evolab::harness`.

### 2026-11-22 (c) — Computer hub floor = its own survival need (fixed reserve removed)

**Why:** Paul: the computer is the stem cell's own regulator scaled up to the organism. Its mini-C guards its own survival; whatever that needs is the floor, everything above is free for export. The fixed 21,600 B reserve + 3,600 B slack (25,200 B, below which the hub exported nothing) was an authored policy, not regulation. Approved removal in conversation.

**Change:**
- Removed `kComputerHubReserveBytes` and `kComputerHubConservationSlackBytes` (and the unused `kFeedbagOracleParthenogenesisMinAgeTicks`; `kParthenogenesisMinAgeTicks = 600` still gates every organism) from `CellConstants.hpp`.
- New `computerOwnSurvivalFloorBytes()` (`NeuronFuel`) = one tick of the hub cell's basal. Used as the hub's stem-equilibrium reserve (slack 0), the vital-spend floor, the dispatch reserve NoGo, distress ("hub can't cover its next basal"), and the mate/baseline vent affordability gates.
- How much the hub actually exports is still the existing stem equilibrium (heritable `equilibriumExportStartUnit` knee, direction factor) × mini-C duty × dispatch match — all inherited, none hand-set per behaviour.
- Tests: stem-equilibrium params use the new floor; `returned axon bytes dissipate at mouth` now empties the hub so it tests only the P→M return path; two test setups that used the reserve as a starting fill now say "quarter-day start" explicitly.

**Results (Linux GCC, seed 42):**
- Plumbing always-on: camper survives all 5,400 ticks intact (was: P/A dead ~tick 905). Conveyance into P/M/A 21k/20k/24k B (was ~4k). Discarded chewed bytes 81k (was 755k); satiety now blocks 454 bites.
- Plumbing half-on: survives intact (first neuron loss was ~tick 1,856). Off-phase conveyance 9.4k/7.4k/9.5k B.
- Tier 1: 6 failures, all pre-existing (5 Bigmouth/mouth-reserve knock-ons + cornucopia chemotaxis). Tier 2 nursery: 4 failures, same as baseline. Smoke OK.
- Tier 3 marathon: **passes** — seed survivors 31/59 (gate ≥30; was 24/59).

**Open (Paul):** peripheral → C signals should combine each neuron's external percept with its own interoception (mini-C fuel/gear); P→C currently carries only diurnal light, A→C only stroke activity. `computeComputerFeedGain` still subtracts a "replete" NoGo (a fuller hub dispatches less) — worth a look under the regulator-of-need framing.

### 2026-11-22 (d) — One generic stem-state signal on every axon

**Why:** Paul: a neuron's signal is a blind secretion of its own internal state, not a message addressed to a receiver. C doesn't need to know whether it is hearing from P, M or A; it learns what the bytes mean (Chinese-room). Sending different bytes down different axons is itself encoding, so every axon carries the same thing. Literature: signalling starts as leaked metabolic state (Prindle et al. 2015, *Nature*), runs on generic secretory machinery (Burkhardt et al. 2011, *PNAS*), is paracrine before synaptic (Moroz 2021; Najle et al. 2023, *Cell*), and its first targeted use serves feeding (Musser et al. 2021, *Science*; Senatore et al. 2017, *J Exp Biol*).

**Change:**
- `stemStateSignalByte(organism, node)` (`NeuronCoordinator`): the mini-C's existing observed byte (`encodeCoordinatorObserved`: own fuel unit + sense drive). Specialisation enters only through each type's sense drive (P focus salience, M taste, A stroke, C match score).
- `emitStemStateSignal` writes that byte to every live outbound axon of the node (no per-destination allow-lists). Mouth, computer, perceptor and actuator emitters all use it. Energon route weights and musculature drive read the same byte.
- Removed per-type encoders: `mouthOutboundConfidence` (+ diet gag/palatable modulation), `mouthTasteApproachConfidence`, `mouthOutboundConfidenceForDst`, `perceptorOutboundConfidenceForDst`, `mouthEnergonDispatchConfidence`, `actuatorActivityConfidence`, `encodeNeuronOutboundConfidence`, `emitOutboundConfidence`. Inspector role label is "stem state" for all types.
- Receivers are unchanged (their existing decoders now read state bytes, as residual connections).

**Results (Linux GCC, seed 42):**
- Plumbing: both tests pass; camper survives 5,400 ticks intact in both. Always-on: conveyance P/M/A 22k/22k/24k B, 0 bytes discarded, but 0 satiety-blocked bites (C→M now carries C's state, which never trips the mouth's replete brake). Half-on: hub ends 93k (was 274k).
- Tier 3 marathon: passes, seed survivors 36/59 (was 31/59).
- Tier 1: 7 failures = the 6 known + `chemotaxis slews heading toward off-axis food via P interoception` (heading turns away). Expected: the actuator decodes P→A as approach/threat valence, and a state byte has no sign. Not fixed (it's an authored decoder; steering is now an evolutionary target). Tier 2: same 4 nursery failures. Smoke OK.

**Open (Paul):** diet EMAs are still recorded but no longer read; `kMouthDietGagDistressThreshold` and the diet palatability threshold are now unused (protected file). Daylight no longer reaches any signal (P's sense drive is focus salience only). Receiver-side decoders (A and M reading P→A/M as valence, M reading C→M as satiety) are the next authored layer to revisit.

### 2026-11-22 (e) — Light in the perceptor's state; unused diet constants removed

- P's sense drive (and so its stem-state byte) is now the mean of perceived light and focus salience: analog, light + food > dark + food > dark with nothing (Paul).
- Removed `kMouthDietGagDistressThreshold` and the diet palatability threshold (unused since 2026-11-22 d). Diet EMAs are still recorded, unread.
- Tests (Linux): tier 1 back to the 6 known failures — the chemotaxis slew test passes again, but only because daylight lifts P's byte above neutral, which the actuator's decoder reads as "approach"; it is not evidence of real chemotaxis. Plumbing passes (both survive intact). Marathon passes, seed survivors 35/59. Nursery unchanged (4).

### 2026-11-22 (f) — The axon carries the delta: short-term plasticity, heritable

**Why:** Paul: the delta ("what was vs what is") belongs on the axon, not in each receiving neuron (no per-receiver memory that multiplies with topology). Literature: short-term depression/facilitation make a synapse's output depend on its recent history (Tsodyks & Markram 1997, *PNAS*); depression passes changes and compresses steady input (Abbott et al. 1997, *Science*); depression/facilitation act as temporal filters (Fortune & Rose 2001; Zucker & Regehr 2002). Benchmark: *E. coli* compares its last ~1 s against the previous ~3 s (Segall, Block & Berg 1986, *PNAS*).

**Change:**
- `NeuralAxon` genes `stpUse` (U), `stpRecoveryTicks` (τ_D), `stpFacilitationTicks` (τ_F); state `stpResource` (x), `stpFacilitation` (u). Full Tsodyks–Markram form: depression alone cannot mutate into facilitation, so τ_F is present but seeded vestigial (0.25 ticks, ~2% carry-over), which makes the seed behave as pure depression.
- `writeAxonConfidence` passes each sent byte through `transmitThroughShortTermPlasticity`: delivered = sent × u·x/U (1 at rest, <1 depressed, >1 facilitated, clamped to 0–7). `lastSentByte` keeps the raw byte. Receivers are unchanged and store nothing.
- Heritable: axon genes jittered at development and birth, state reset (HGT clones reset state). Organism genes `stemStateFuelWeight` (replaces the 0.55/0.45 split) and `perceptorLightWeight` (replaces the 0.5 mean), jittered at spawn and birth.
- Seeds (approved 2026-11-22): τ_D = 32 ticks (~one world cell of travel at the measured gen-0 speed, 0.034 units/tick); U = 1/τ_D so a full-on sender settles near half efficacy (U = 0.5 at per-tick transmission would silence steady input); weights 0.5.
- New `[axon][stp]` plumbing tests: rest is transparent; steady input is depressed but not silenced; a rise overshoots the settled level; silence recovers; seed facilitation is vestigial and a long τ_F facilitates; genes jitter and state resets.
- Steering-dependent tests suspended under the hidden tag `[.steering]` (6 tests: chemotaxis slew, cornucopia chemotaxis, 4 cornucopia nursery runs).

**Results (Linux GCC, seed 42):** tier 1: 5 failures, all the known Bigmouth/mouth-reserve set. Nursery passes. Plumbing passes (both intact for 5,400 ticks; satiety now blocks 281 bites in always-on; half-on hub ends at 38k and is draining). Marathon passes, seed survivors 35/59. Smoke OK.

**Next (Paul approved in principle):** perceptor drops its focus (target, bearing, range, lock) for a single analog intensity in its cone; mouth taste becomes total energon at the mouth; actuator reads resistance (intended vs actual displacement).

### 2026-11-22 (g) — Receptors standardised: one analog reading per cell, no focus

**Why:** Paul: focus is an emergent property of topology, not a capacity of one cell. A single receptor cannot produce a bearing (Fraenkel & Gunn klinotaxis vs tropotaxis; Nilsson 2009 class 2 "directional photoreception"; *Platynereis* eyespot spiralling, Jékely et al. 2008; *Euglena*; *C. elegans* pirouette + weathervane, Iino & Yoshida 2009). Each cell reports one analog reading; the axons (2026-11-22 f) turn it into "what was vs what is".

**Change:**
- New `energonReceptorIntensity` (`EnergonReceptor`): sum of blob bytes in a cone, linearly attenuated with distance, saturating in chomp units (1 − e^(−bytes/chomp)). Optional dissolved-only reading for taste.
- **P:** one intensity in its shaded cone along the gaze (radius still shrinks at night) plus ambient light. Removed: candidate scans of energon/organisms/dry-land blocks, kind classification (food/mate/threat), bearing, range, lock, noise, the hunger-biased salience prior, the food-salience temporal gradient, P's decoding of M/A bytes. Paid scan unchanged.
- **M:** taste = dissolved energon intensity around the mouth (omnidirectional). Removed: taste peak, latch, switch cost, hysteresis, bearing, symmetry-ambiguity, temporal gradient.
- **A:** receptor = resistance r/(1+r), r = actual displacement / mechanical thrust of the stroke it paid for (efference copy); held between strokes, read next tick. Replaces "stroke paid ? 1 : baseline".
- Steering by bearing removed (P focus bearing, M taste bearing, threat-flee thrust heading). Thrust runs along the body axis; turning comes only from the heritable tumble, modulated by the receivers' existing byte decodes. Receivers no longer read the sender's internal fields (`focusBearing`, `mouthTasteBearing`, `focusLocked`): bytes only. A's receiver-side M→A delta memory removed (the axon does it).
- Perceptor trust learning keyed on "sensed energon" instead of "locked on food". Mate-readiness no longer checks a perceived threat.
- Tests: removed tests of the deleted authored behaviours (taste latch/symmetry/gradient/grid weights, perceptor threat/mate/food classification, temporal gradient, M→A satiation gradient, bearing slew). New: taste reads nothing without dissolved energon; closer food tastes stronger; cloaca vents read as intensity regardless of band; P reads energon ahead as intensity. Plumbing tests now also gate: P and M receptors read the supplied food; A's resistance moves.

**Results (Linux GCC, seed 42):** tier 1: the 5 known Bigmouth failures only. Nursery passes. Plumbing passes (both intact 5,400 ticks; always-on: P sensed 4,575 ticks, M 2,546, A resistance 0.03–0.98). Marathon passes, seed survivors 34/59, first organic offspring alive at the end (offspringAlive=1). Smoke OK. The 5 suspended `[.steering]` tests fail as expected.

**Open (Paul):** 28 constants in `CellConstants.hpp` are now unused (P focus/noise, mouth taste latch/symmetry/gain set, a few older ones) and `EnergonTasteSensory` (the taste grid) is no longer read by the mouth — deletion needs approval.
- Follow-up (Paul approved): the 28 unused constants removed from `CellConstants.hpp` (orphaned comments with them). Linux tier 1 unchanged (5 known); Windows MinGW Release build clean. `EnergonTasteSensory` (taste grid) is still built but unread — pending.

### 2026-11-22 (h) — Game engine restructured as `engine::core::<module>`

**Why:** Paul wants the engine reusable on its own, the way Unity/Unreal/GameMaker are engines rather than games. The engine was clean of simulation code but was one monolithic library (`evolab_engine`: kinematics + OpenGL + sprites + text + camera + SDL), and the simulation linked all of it, so headless runs and tests carried SDL/OpenGL for no reason.

**Change (no behaviour change):**
- One hierarchy for folders, CMake targets, C++ namespaces and include paths: `engine/core/<module>/` ↔ `engine::core::<module>` ↔ `"engine/core/<module>/..."`.
  - `engine::core::kinematics` — articulated bodies, FK, constraints, medium drag, math. Standard library only.
  - `engine::core::time` — fixed-timestep clock. Standard library only.
  - `engine::core::gfx` — GL context/loader (`gfx::gl`), shaders, camera and viewport math, text, sprites (`gfx::sprites`). Links the SDL platform layer and OpenGL.
  - `engine::core` — umbrella (all three).
- `evolab::` prefix dropped from the engine (it is not part of the project); the platform layer is unchanged (`evolab::platform`).
- `evolab_sim` (and so `evolab_harness` and the headless run) links only `engine::core::kinematics`; `evolab_game`, the app and the tests link `engine::core`.
- Docs updated (CLAUDE.md, README layout table, KINEMATICS*, SPRITE-ANIMATION, ART-STYLE, DESIGN-NOTES).

**Verified (Linux GCC):** clean build, no warnings. Dependency graph: `evolab_sim -> engine_core_kinematics` only. Tier 1: the 5 known failures; plumbing, axon STP and nursery pass; smoke OK; marathon identical to before (seed survivors 34/59).

### 2026-11-25 — Taste radius becomes a heritable per-cell gene; sensing is paid; taste grid removed

**Decisions (Paul, D41–D43):** the actuator stays out of passive taste (its stroke-resistance receptor supersedes it); the stem taste radius is a heritable per-cell gene; sensing costs energy; the unread `EnergonTasteSensoryGrid` goes.

**Change:**
- `SkeletonNode` / `LocusGenes::tasteRadiusFactor` (cell sizes): extracted into the genome, copied with multiplicative jitter at `kChaosJitterRate` (clamped only at ≥ 0), built back into cells, jittered at gen-0 seeding. Seed `kStemTasteRadiusSeedFactor = (2/3) × kNominalBoneLengthFactor` = 0.70 cell sizes (0.84 world units; adjacent discs overlap by 1/3 of a bone). Retires the fixed `kStemTasteRadiusFactor` (5.32 cell sizes).
- Cost `capacity::tasteCostPerTick(r) = kTasteBaseCostPerTick × (r / r_seed)^kTasteCostRadiusExponent` (1.0 unit/tick, exponent 2 = by area, confirmed by Paul: a linear cost would let range grow greedily). Charged in `stem::payUpkeep` with basal and register upkeep (stochastic rounding of the fraction, unpaid part becomes `debtBytes`), booked in `ledgerSpent` / `ledgerHeat`, telemetry `tasteUpkeepPaidTotal`. Only cells that stem-taste pay (`capacity::stemTastes`: live, not perceptor, not actuator).
- `EnergonTasteSensoryGrid` (256×256, rebuilt every tick, no readers) and its four byte-weight constants and resolution constant removed. How to rebuild it: [ENERGON-TASTE-GRID.md](ENERGON-TASTE-GRID.md).
- Viewer: the taste ring is drawn on every tasting cell at its own radius (was the mouth only, at the old fixed radius).

### 2026-11-25 (b) — Review fixes: cord flag, graft donor death, chirality jitter

**From the end-of-day review (approved by Paul):**
- A grafted or re-docked former cord is now an ordinary energy axon (`becomeOrdinaryEnergyAxon` in `OrganismHgt.cpp`: `cord = false`, gate and carried-bytes reset). Before, it was skipped by convey and register sync and never moved energy.
- A donor that loses its last live cell to a graft now dies: the organism-death block of `killCells` is factored out as `stem::settleOrganismDeath` and called at the end of `applyGraft`. Leftover stores go to the field, so `tickHgtDockPass` now takes the `EnergonField`.
- `tumbleChiralityBias` (signed, seed 0) is jittered additively (`jitterSigned`) in the genome copy and at gen-0 spawn. Multiplicative jitter had kept it at exactly 0 forever.

**Observed:** with chirality free to move, a gen-0 camper starts with a slight turn. Headless run (seed 42, 60 campers): full CAMP campers 56 → 29 → 7 at ticks 450 / 2,700 / 5,850, the same decline as before the fixes. Total population is lower because graft donors with no live cells are now removed.

### 2026-11-25 (c) — Body folding at spawn was a joint-frame bug

**Symptom:** in the viewer, bodies sat folded into odd shapes. Gen-0 shape depended on spawn heading (M–C distance 0.16 to 2.51 over 10 seeds), and the fold persisted in motion.

**Cause:** `SkeletonLink::jointAngle` holds a bone's direction in the body's link frame. `buildAuthoredBones` (`OrganismKinematics.cpp`) copied it straight into `KinematicBone::jointAngle`, which forward kinematics reads as a turn from the parent bone, and the root yaw was added again. On the tail-rooted A→C→P→M chain, the bones pointed at 2θ, 3θ, 4θ.

**Fix:** `buildAuthoredSkeleton` converts each bone's direction into a turn: from the link frame for a bone off the root, otherwise from its parent bone. The solver itself was correct. Factory test bodies without stem records now rotate into the spawn frame too (`reconcileLinkJointAnglesFromSpawnYaw`).

**Test:** `test_spawn_pose.cpp` (`[kinematics][birth][spawn-pose]`): across 34 spawn headings and budded children, the body is a straight M—P—C—A chain of nominal bone lengths, identical up to rotation. It fails 275 assertions with the old conversion. `budding 1`, which had failed after the chirality fix, passes again; the fold had been the cause.

**Every run before this fix had heading-dependent bodies.** Treat earlier visual observations of body shape, and anything that depended on it, accordingly. Open: what the rules for folding should be once bodies bend (Q12).


### 2026-11-26 — Review fixes: dead gate slots, twin axons as wires, dead placenta reabsorbed, graft id check

**From the 2026-11-25 review (approved by Paul):**
- **Dead gate slots.** `stem::syncEnergyRegisters` now keeps a slot only while its neighbour is a live cell still joined by a capped, non-cord axon (either direction). Before, any live neighbour kept its slot, so a child whose genome copy lost the axons to a neighbour paid slot upkeep every tick for a gate that did nothing. Valid slots keep their learned state.
- **Twin axons are wires of their own.** Two axons on one (src, dst) pair are legitimate (duplication drives evolution). `NeuralAxon::id` is a per-body identity handed out by `Organism::addNeuralAxon` (every builder and factory uses it; `ensureUniqueAxonIds` fixes axons placed directly). It is not a gene: the genome keeps twins as separate `AxonGenes` records and a built body gives them fresh ids; a born child keeps the ids its cells' axons had on the parent. A graft names its stub by id, erases only that axon, and draws its dock chance on a stream keyed by the axon id (twins used to share one stream); a bud's cord is held by id. Both twins to one neighbour are gated by the sender's one slot for that neighbour.
- **A dead placenta is reabsorbed (supersedes part of D28).** In every release path the parent keeps no dead placenta: node, cord bone and cord axon are removed, so the socket is free and no open end is left. On a failed cut (still `kAbscissionFailRate`) the placenta dies on its cord, and the existing death recycling (D35, which already treats the cord like any connected axon for the dying cell's last act) passes what it can up the cord to the hub, paying the hop loss; the rest goes to the field. A clean cut sends the whole store to the field. For a placenta already dead (starved, or a non-viable bud) the failed and the clean cut are now identical.
- **Graft id check.** The self-loop check in `compatibleDockTarget` (an open end may not dock onto its own live-end cell) applies to internal docks only. Node ids are unique only within one organism, so for a cross-organism graft it compared unrelated cells, and same-type cells of gen-0 campers (all numbered 1–4) could never graft.

**Measured (budding 3, 4000 trials):** after a viable birth the placenta holds about 9,835 units. A failed cut returns about 20 of them to the hub (one cord bandwidth, less the hop loss) and the rest goes to the field. A clean cut sends all of it to the field. Failure is now almost without consequence (Paul to decide what it should mean).

### 2026-11-26 (b) — The genome builds its own factory (D33); outbound-only gate slots; 8 sockets; a failed cut makes a colony; twins allowed (D46)

**Outbound-only gate slots (review fix, approved).** A slot gates only its cell's own outbound flow, so `stem::syncEnergyRegisters` now keeps (and creates) a slot only for a neighbour the cell has a live, capped, non-cord axon *to*. If C → M is lost while M → C survives, C drops its slot for M (and its upkeep); M keeps its slot for C. Side effect: a bud cell fed only by the placenta no longer pays for a slot on it. Test: `gates 1g` (new section); the graft test now expects a slot on the sender only.

**Fruiting factory genes (D33, approved by Paul).** `Genome::fruiting` (`FruitingGenes`) and `LocusGenes::startingStore` carry every value the factory used to reset at each birth. The bud's copied genome builds its own factory (cord and placenta) and the placenta builds the child in the genome's order with the genome's stores; the child carries all of them (`Organism::fruiting`, `SkeletonNode::startingStoreGene`), so its own fruiting uses what it inherited. Gen-0 seeds are the old values:

| Gene | Seed | Copy error |
|------|------|-----------|
| `cord.restLength` | `nominalBoneLength(kWorldCellSize)` (the old cord bone) | multiplicative jitter |
| `cord.exitSocket` | 0: the cord takes the first free hub socket from here upward (cyclic), so seed 0 is the old "lowest free socket" rule | one shift to another socket per copy at `kMisalignmentRate` |
| `cord.axon` | the axon gene seeds, unjittered (`axonGenesAtSeed`; before, each cord drew a fresh jitter of them) | as every axon |
| `placenta.storeCapacity` | `kStemCellStorageMaxBytes` = 4 reserve units = 4 × 48 stem-cell days × 1,800 ticks × 1 B = 345,600 (the old fixed capacity of an undifferentiated cell, `capacity::storeCapacity` case `None`) | multiplicative jitter |
| `placenta.cell` | a default stem cell (activation bias 0.5, fuel weight 0.5, taste radius seed, no register), as before | as every cell |
| `placenta.feedAxon` | the axon gene seeds (the placenta → cell axon it builds when no built cell feeds a new one) | as every axon |
| `buildOrder` | the body's node order (the old order) | one transposition of two adjacent steps per copy at `kMisalignmentRate`; deleted loci drop out, new loci are appended |
| `startingStore` (per locus) | the old fixed `kParthenogenesisChildEndowmentBytes` (172,800) water-filled across the cells by capacity; gen-0 torpedo: P 15, M 30, C 172,737, A 15 | multiplicative jitter |

The fixed endowment is gone from the build path; it survives only as the gen-0 seed of `startingStore` (`seedStartingStores`, `seedGen0FruitingGenes` at the end of `finalizeSpawn`). A duplicated locus copies its source's starting store, so the total endowment is now heritable too. `pumpGain` was already carried through `OrganismGenes`; the pump still uses the hub owner's value. The new genes' copy errors are drawn after every other gene's, so the other genes' copy errors are unchanged. Not made genes: the placenta → first-cell bone length (nominal) and its angle (along the cord).

**Same timeline with the entropy off (probe, food every tick, capacity gate skipped):** before, steps at ticks 7, 13, 10,784, 10,787 (released: the first two cells starve while the placenta saves for the computer's 172,785). With only the gate-slot fix: 7, 13, 11,025, 11,028. With the factory genes on top, the plan, costs and shares are identical; with the cord and feed-axon genes set to the values the old code happened to draw, the timeline is identical to the gate-slot fix alone (11,025 / 11,028). With the unjittered seeds (cord feed weight 0.33 instead of a fresh 0.337) the third step is at 11,489. Entropy-on runs differ because the copy now jitters the starting stores (budding 1: steps 20,004, 20,009, 29,354, 29,357; was ..., 29,480, 29,482).

**Eight bind sockets (approved change to `WorldBinding.hpp`).** `kWorldHubSocketCount` 3 → 8, separation `kTwoPi / 8` (45°). The torpedo is unchanged: chain bones are not socket-placed; seen from the computer its front and back bones are sockets 0 and 4. The cord's free-socket scan now counts a bone into the hub (hub as child) by the direction it leaves the hub (joint angle + 180°), so the back bone takes socket 4. The gen-0 cord now leaves on socket 1, 45° off the body axis toward the head (was socket 1 at 120°). It is not perpendicular (that would be socket 2 or 6). Legacy Y-star arms (120°) no longer land on sockets; no current test depends on their socket geometry (`budding 4c` uses the dual-computer factory only for its free sockets).

**A failed cut makes a colony (approved by Paul; supersedes D28's dead-placenta outcome).** The cut still fails with `kAbscissionFailRate`. On a clean cut nothing changed. On a failed cut of a viable bud nothing is released: the placenta stays alive, the cord stays a pumped one-way cord, the child stays bonded through the placenta, and the body carries both CAMP sets plus the placenta. The `BudState` ends, so either computer can fruit again. Every cord that is not a bud's is pumped each tick by the same physics (`pumpColonyCords`). A colony placenta that dies is reabsorbed (D45: node, bones and axons removed after its D35 death recycling), and the piece of the body left without the root leaves as its own organism, with the colony's organism genes (`reabsorbDeadColonyPlacentas`). Tests: `budding 3` (cut rate, colony kept whole, clean cut back to base), `budding 6` (joined, alive, one body, ledgers, either computer fruits; fed run; starved placenta reabsorbed and the two bodies part).

**Colony flows (probe: 4,000 ticks fed, then unfed).** Fed, the parent's hub rises from 175,514 to 196,600 and the pump carries 11–20 B/tick (effort 0.50 → 0.56, following the fill). The placenta keeps most of it (9,843 → 65,943): it feeds only the first-built child cell, which is small and full. The child's computer, unfed, drains from 167,547 to 87,149. Unfed, the pump eases as the hub empties (cord bytes 20 → 13 → 9 → 3 → 1 → 0 at hub fill 0.57 → 0.47 → 0.38 → 0.24 → 0.14 → 0.05). The colony dies at about tick 15,085 with roughly 30,000 units still in the placenta. So the parent drains into the placenta, not into the child.

**Twins allowed (D46, approved by Paul).** An internal re-dock onto cells already joined now makes a twin; only the self-loop check stays. The genome copy's reversed-axon insertion no longer skips an existing reverse edge. Paul's reasoning: duplicate the cord, reverse the copy, and there is artery and vein. Tests: `HGT graft: an internal re-dock can create a twin...` and `budding 7` (the twin is built, carries energy and has its own id).

**Open (Paul):** cord exit perpendicular or not (seed socket 1 vs 2/6); whether the pump should use the hub owner's `pumpGain` (now) or the bud genome's; the stranded placenta store in a colony; a colony's own fruiting reads one genome off both bodies, so its offspring is a two-piece plan (the second piece is built onto the placenta); pre-provisioning and commitment point not added.

### 2026-11-26 (c) — Steric exclusion (excluded volume); fibre-bundle audit fixes

**Steric exclusion (approved by Paul).** Two live cells may not be closer than one cell diameter, centre to centre, and the diameter is the world cell size (`kWorldCellSize`, passed as `cellSize`): no new constant. Energon is not a body, so mouth contact and the bite are unchanged. Engine: `engine/core/kinematics/StericExclusion.hpp` (no sim types).
- **Within a body** (every pair of skeleton cells, bonded neighbours included; they rest at about 1.05 cell sizes): a hard position projection interleaved with the bone-length sweeps in `stepArticulatedBody` (`ArticulatedStepParams::stericMinDistance`), in the same `kBoneDistanceConstraintIterations` and with the same root pin. Tick order: muscle PD → FK → root advection → FK → per-node medium drag → impulses → **bones + exclusion** → heights → joint state from the world pose. It sits after everything that moves cells and before the world-to-joint sync, so the corrected pose becomes joint state and is not undone next tick. A jammed pose ends with exclusion-only sweeps (a bone may end that step stretched; the next FK restores its length). Also applied after the stroke's re-pose and to bodies without dynamics (static FK).
- **Between bodies** (`resolvePopulationStericExclusion`, once per tick in `CellPopulation::tick` after every body has moved, before anchored food follows its mouth): spatial-hash broad phase (grid cell = one diameter, O(n) average), then Gauss-Seidel sweeps in which a contact shoves the two bodies **as wholes**, shared by cell count, so a contact never changes a body's shape. This includes a parent and its bud: while attached the bud is part of the parent's skeleton (within-body rule); after abscission it is a separate body.
- **Cost (seed 42, ~180–240 cells):** body step 1.4 → 2.3–2.8 µs per torpedo; cross-body pass 15–30 µs per tick (broad phase ~15 µs); tick ~7 ms. **Residual (end-of-tick audit every 50 ticks over 6,000 ticks of the seed-42 debug run):** no pair of skeleton cells of one body closer than a diameter; 8 of 120 audits had a pair of bodies that had passed through each other within one tick (worst 0.10). Point exclusion cannot untangle bodies already crossed (no continuous collision); such pairs stay jammed until they swim apart.
- **Tests:** `tests/unit/test_steric_exclusion.cpp` (`[steric]`): a muscle-driven fold, the broad phase against brute force, two campers pushed together, a gen-0 torpedo unchanged (bit-identical with and without), the bite with a neighbour in contact, and gestation (bud in the parent's skeleton, dragged through the cord bone, never overlapping; abscission jump measured).
- **Observed:** with 8 sockets the gen-0 cord (socket 1, 45° off the body axis) puts the placenta 0.96 from the perceptor at rest; exclusion bends the cord to ~57°. Two bones of one cell 45° apart cannot both hold a cell: adjacent cells need ≥ 57° at bone length 1.05 cell sizes.

**Fibre-bundle audit fixes (`NeuronMusculature.cpp`, engine `WorldPoseSync.hpp`, `JointConstraint.hpp`).**
- **Twins dropped.** `campAxonBundleTension` read only the first axon of each direction (`findNeuralAxon`), so a silent first twin hid an active second one. Now every axon that crosses the bone counts: the mean of their delivered drives per direction (a silent fibre counts as slack). The mean keeps the tension independent of the fibre count; more fibres meaning a stronger joint is not built.
- **The actuator bone never flexed.** `buildMuscleCommands` looked a joint's bone up by "link whose child is this FK joint". The FK tree is rebuilt from the mouth (M → P → C → A) against the authored A → C → P → M links, so P and C found the wrong bone (same flag by luck) and A found none. Now the bone joining the two cells is found whichever way it was written.
- **A bend from a bind near ±π snapped to the opposite limit.** The world-to-joint sync clamped a wrapped angle without unwrapping it. The torpedo's first joint (M → P, bind π) could never bend one way and sat at the +0.38 rad limit for the whole run (seed 42: delta 0.380 at every sample). The sync now takes the turn nearest the middle of the limit arc before clamping (`JointConstraint::clampMeasuredLocalYaw`); unlimited joints are unchanged.
- **Tests:** `tests/unit/test_muscle_bundle.cpp` (`[muscle-bundle]`).

**Headless seed 42, 6,000 ticks (pop / campers at 0.5, 1, 2, 3, 3.25 days):** all three changes off 60/58, 56/36, 52/32, 49/15, 49/7; bundle fixes only 59/52, 55/32, 52/29, 49/13, 49/5; all on 55/44, 53/32, 51/30, 47/15, 47/6. The bundle fixes bring the first losses earlier (half a day); the end state is the same collapse.

**Found, not changed:** (1) the FK skeleton misses cells: the authored path (root without a mouth, e.g. a camper whose mouth died) follows links one way only, and the mouth-root path skips dead cells, so cells upstream of the root or beyond a dead cell are never posed, bone-held or excluded (seed 42: a degraded camper with C and A 0.06 apart). Whether a dead cell still carries its bones is Paul's call. (2) At abscission the child is re-laid out at its rest pose around its mouth with a jittered heading (`chaosJitterHeading`), so its cells jump: 0.94 at the tail in the gestation test. (3) The joint constraint's stiffness (`kAxonBundleFlexStiffness` 0.82, also the PD stiffness) scales the pose in FK but not in the sync, so every joint decays toward bind by 0.82 per tick: a passive return spring for unmuscled bones (cord, bud, grafts) and a steady state at ~93 % of the PD target. (4) Bending costs nothing.

### 2026-11-26 (d) — Abscission continuity; a dying cell keeps its bones

**Approved by Paul.** Both found in the 2026-11-26 (c) audit ("found, not changed" items 1 and 2).

**Abscission continuity.** `releaseBud` used to send the child through `initializeArticulatedSpawnPose`, which re-laid its cells out at the rest pose around its mouth (`layoutNodesFromSkeletonLinks`) in the jittered heading `makeChild` drew. The child snapped; the tail jumped 0.94 in the gestation test. Now the child keeps every cell where the bud's cell was (`Organism::adoptKinematicStateFromWorldPose`): no layout and no FK. Its root yaw is the one that fits the root's own bones (circular mean of each root bone's measured direction less its bind turn; for the torpedo's single M–P bone that bone's delta is 0), and every joint's delta is measured from the world pose, as the body step does (`syncJointYawDeltasFromWorld`, within the joint limits). Body and joint velocities start at rest. The heading jitter still sets `linkFrameYaw`, the genome frame the plan's bones are written in; it no longer moves any cell. The bones (rest lengths, directions, muscle flags) are still the genome's records, so what is inherited is the plan and the pose at birth is only where the cells are. A failed cut (colony) releases nothing and moves nothing: the colony's next 50 ticks are identical to the uncut body's.

A child released mid-bend is born bent and relaxes under the ordinary joint physics (the PD muscles and the joint's own stiffness), within a few ticks. `[spawn-pose]`'s budded-child case still passes unchanged: its fixture poses the bud by FK only, so the bud is straight at release, and so is the child. The bent case is the new `continuity 1`.

**A dying cell keeps its bones.** Until a cell is dispersed, it and its bones stay in the kinematic skeleton: posed, held at bone length, excluded, carried by the body. Before, cells were lost from the skeleton in five places (`OrganismKinematics.cpp`):
- `buildKinematicBonesFromRoot` (the mouth-root walk) stopped at a dead neighbour, and `computeRestNodePosesAnchoredAtRoot` gave rest poses to live cells only. A camper with a dead P was posed as the mouth alone.
- `buildAuthoredSkeleton` followed links parent to child only (`KinematicSkeleton::buildFromBones`). A body rooted inside its chain (a torpedo whose mouth died, re-rooted on P) never reached C and A. This is the seed-42 camper with C and A 0.06 apart.
- `findAuthoredSkeletonTailRoot` (the rest-pose reference) skipped a dead tail.
- `resolvePopulationStericExclusion` shoved only live cells. A dead cell had no volume against other bodies and was left behind by a shove.
- `refreshAllNodeSurfaceHeights` skipped dead cells.

Now every node present is walked and posed. The authored walk is undirected: links are taken parent to child first, exactly as before (a tree walked from its tail is unchanged), and only when that walk is stuck is a link walked from its child end (the same bone, direction + π). Dead cells are particles in the cross-body pass and count toward their body's mass there.

A dead cell exerts no muscle force. `buildMuscleCommands` (`NeuronMusculature.cpp`) issues no command on a bone with a dead end, so the bone is passive and only its joint constraint acts, as on the cord and the bud. Before, it was given a PD target of 0, which held it at bind.

**Root death.** The existing rule picks the root (`ensureKinematicRootNodeId`): the lowest-id live mouth when the body is mouth-rooted; otherwise the current root if it is alive; otherwise the lowest-id live mouth; otherwise the first live node in body order. For a torpedo whose mouth dies, the new root is P, or C if P is dead too. `runLocomotion` now applies the rule at the start of the tick, so drift and the actuator's travel act on the root of that tick. The joint state was written against the old root. When the skeleton's root changes (`Organism::kinematicStateRootId_`), the state is re-measured from where the cells are before the body step, so the body does not jump. On the re-rooting tick in the test, the live body moves 0.12 and the re-rooted one 0.19.

**Dispersal (unchanged, for the record).** A node leaves a body only:
- when a dead colony placenta is reabsorbed;
- with the placenta and the bud's cells at release;
- with the whole organism when it dies.

When a node is erased, its bones and axons go with it (`eraseNodesAndEdges`). The body is then split by its bones (`bodyPieces`): every piece without the root leaves as its own organism, with the colony's organism genes, and a piece of dead cells only is discarded. A piece that leaves is still re-laid out at rest (`initializeArticulatedSpawnPose`). An ordinary dead cell in a living body is never dispersed, so it now keeps its bones for the life of the body.

**Tests:** `tests/unit/test_body_continuity.cpp` (`[kinematics]`, plus `[abscission]` / `[dead-cell]`):
- continuity 1: four gestations dragged and turned on a moving parent. At a clean cut every child cell is within 1e-5 of its bud cell. The bones equal the genome's records. Ledgers balance. The old re-layout would have moved the same children by 1.25, 0.19, 1.27 and 1.87. After release, the torpedo children's largest per-tick move is 0.16, 0.64 and 0.17 (the bend relaxing, never more than unwinding the whole birth bend at once), and they are still by tick 300.
- continuity 2: a failed cut moves nothing.
- continuity 3: a fed camper with a dead P for 4,000 ticks. Every node, P included, is in the skeleton every tick. Bones hold within 2.4e-6. The closest pair of nodes is 1.27. The mouth stays the root.
- continuity 4: the same with a dead mouth (root to P), and the re-rooting step.
- continuity 5: no muscle command on the dead cell's bones; the C–A muscle remains.

`steric 6`'s whole-tick abscission jump is now 0.037 (was 0.94).

**Headless seed 42, 6,000 ticks (pop / campers / degraded at 0.25, 0.5, 1, 2, 3, 3.25 days):**

| | 0.25 | 0.5 | 1 | 2 | 3 | 3.25 |
|---|---|---|---|---|---|---|
| Before | 59/56/3 | 55/44/10 | 53/32/15 | 51/30/8 | 47/15/19 | 47/6/24 |
| Now | 60/57/3 | 59/48/11 | 59/37/16 | 59/31/9 | 58/17/23 | 58/7/29 |

Probe, same run:
- Bodies with two nodes closer than a diameter at the end: 4 before (worst 0.30), 0 now.
- Organisms that died: 13 before (12 of them had 1 live and 3 dead nodes), 2 now.
- Cells grafted over the run: 23 before, 2 now.

The population holds because grafting almost stops. An open end sits at its dead cell, and a dock needs a live cell within `kAxonDockRadiusFactor` (0.5 cell sizes) of it. A dead cell now keeps every other cell one diameter away, within its body and across bodies. So the dead-cell graft is now physically impossible, and so is the donor death that followed a last live cell's graft. The camper decline is the same as before.

**Open (Paul):**
- HGT from a corpse ("death feast") cannot happen while a dead cell has excluded volume and the dock radius is half a cell. Options: a dock reach measured from the cell's surface, no cross-body volume for dead cells, or a dispersal process.
- An HGT donor keeps a dead placeholder node where its grafted cell was. It now has bones and volume: a cell that has left.
- Ordinary dead cells are never dispersed.
- A colony piece that splits off is still re-laid out at rest. It is the same jump as abscission was.
- A body whose actuator dies drops to static FK (rest pose every tick) and straightens at once. This is unchanged.
- A child is born at rest velocity, and a re-rooted body's joint velocities restart at 0.
- The viewer does not draw dead cells (`sampleArticulatedRenderPoses`).

### 2026-11-26 (e) — Composite fruiting trigger (genes); the old trigger could not fire

**Why:** fruiting started only when a computer held its full store capacity. Conveyance is diffusion on fill fraction, so a camper fed every tick levels off at about 0.73 hub fill and never fruited (clean room, `[budding]` test 1).

**Sim change (approved by Paul):** a computer starts fruiting when both hold:
- **own fill** (store / own capacity) is at or above `fruiting.trigger.fillThreshold`;
- **neighbours full:** for every live cell it has a capped, non-cord axon out to, the byte that cell last delivered to it exists, the register's best-matching template for it (the rule that sets the gate) inhibits (sign < 0), and its match is at least `fruiting.trigger.neighbourFullMatch`.

The rule is local: the computer reads only its own store and what arrives on its axons. Both thresholds are genes (`FruitingTriggerGenes`, with the fruiting factory genes). They are copied with multiplicative jitter at `kChaosJitterRate` and kept in [0, 1]. They are drawn after every other gene, so no other gene's copy errors changed. Gen-0 seeds: fill 0.8 (Paul); neighbour match 0.5, a **new free constant awaiting approval** (`kFruitingNeighbourFullMatchSeed`; 0.5 = within about 0.83 sigma of the template). The test-only option `skipStoreCapacityGate` is now `skipFruitingTrigger`.

**Measured (clean room, fed every tick, 6,000 ticks, seed 42):** the gen-0 seeds do not reach the trigger. Hub fill peaks at 0.71 (0.73 by 20,000 ticks), under the 0.8 seed. The neighbours also never read full: P, M and A deliver bytes 2–3 of 7 (S = 73–109) almost all the time, because short-term depression roughly halves a sent byte and the 0.5 fuel weight mixes in a low sense drive. The starve template (T ~218–224, sigma ~64) matches byte 5 (S = 182) at 0.74, but byte 4 (S = 146) only at 0.29. Byte 5 arrived on 6 of 18,000 neighbour-ticks. Reported, not tuned.

**Tests:** `[budding]` test 8 (`[trigger]`): fires when both hold and not otherwise (fill one byte under, a hungry, weakly matched or silent neighbour, both failing); only wired neighbours count; both thresholds are the genes; through the pass a bud starts only when it fires; exact copy with entropy off, jitter in bounds with entropy on, never above 1.

**Withdrawn by Paul (2026-11-26).** Both trigger genes, their seeds and the composite trigger were removed. Paul rejected them: the fill threshold and the neighbour-match threshold are hand-set constants, even as gen-0 seeds of genes. Fruiting is to become a register pattern that pushes energy into an empty socket, under a new push rule (later work). Until then the trigger is the one before this entry: a computer at its own store capacity starts a bud. So the gen-0 camper still never fruits naturally (`[budding]` test 1). The test-only option keeps the name `skipFruitingTrigger`. Test 8 is removed. The trigger genes were drawn last, so removing them leaves every other gene's copy draws unchanged. The README snapshot line is reverted.

### 2026-11-26 (f) — Collision module (`engine::core::collision`); continuous detection; cells drawn at world size

**Approved by Paul** (design `collision-and-axon-bones-v1`, step 1 of 5). Steps 2–3 (axon bones as capsules, dead-cell deletion) are not built.

**Engine module `engine/core/collision`** (namespace `engine::core::collision`, one target, std only, in the `engine::core` umbrella; `kinematics` links it):
- Colliders: circle (a cell) and capsule (a segment with a radius, for bones in step 2; built and tested, unused by the sim). Each holds its pose at the start and at the end of a tick, plus caller data (body, two keys, layer) for the caller's pair filter.
- Broad phase: uniform spatial hash over swept boxes (counting sort into a power-of-two bucket table; each pair emitted once, from the bucket of its boxes' overlap corner; a box over 1,024 grid cells is tested against all). O(n) average. Output sorted, so deterministic.
- Narrow phase: circle–circle, circle–capsule, capsule–capsule, discrete (end pose) and continuous (first touch over the tick's linear motion). Circle pairs are exact (quadratic); pairs with a capsule use conservative advancement.
- Output: a contact list (collider pair, time of impact, normal, point, depth at the end along the normal, segment parameters). The engine resolves nothing by policy.
- Resolution helpers the sim may call: point exclusion, half-space projection along a contact normal, a capsule side split over its ends by contact position, and rigid two-body shoves. All take pins and weights.

**`StericExclusion.hpp` is deleted.** Its behaviour moved onto the module. A body's own solve is now `kinematics/BodyCollision.hpp`; the cross-body pass uses the module directly. Rules unchanged:
- cell–cell solid within a body and between bodies;
- minimum centre distance = one cell diameter = `kWorldCellSize` (cell collider radius 0.6, `cellColliderRadius`);
- energon not a collider; bite and mouth contact unchanged;
- inside the bone-constraint iterations with the same root pin;
- the cross-body pass in `CellPopulation::tick`.

The response rules are a sim pair filter (`sim/CollisionRules.hpp`):
- between organisms, everything is solid;
- within one, a bone ignores its own end cells and the bones it shares a cell with;
- everything else is solid.

`kBoneColliderRadius = 0.06` is added to `CellConstants.hpp` (approved by Paul 2026-11-26; unused until step 2).

**Continuous detection, within a body.** The body step records where every node starts. Before the bone solve, every pair is swept from there to the pose the step reached. The sweep is in the body's own frame: the start pose is carried rigidly by the root's travel and the root-yaw change, so only joint motion is swept. A tumble turns a whole camper by up to ~0.7 rad in a tick, and a straight-line sweep of that rigid turn reported false contacts between bonded neighbours. A pair that met during the step is projected along the normal it met on (half-space), so a cell that swept across another is put back on its own side. Point exclusion over all pairs stays, as before. The stroke's re-pose uses the same start. Bodies posed without dynamics (static FK) test the pose only.

**Continuous detection, between bodies.** Every cell's position is recorded at the start of the tick, before any body moves. The pass sweeps every pair of cells of different organisms. A pair that met during the tick and ends more than a radius deep along its contact normal would be resolved from the wrong side, or not at all, by the end pose. The bodies of such pairs are moved along their paths in sub-steps: each cell moves at most half a radius per sub-step (`kSubstepTravelRadii`, at most `kMaxCrossBodySubsteps` = 64; engineering values, not physics). At each sub-step the old position-only rigid exclusion runs. Otherwise there is one sub-step, and the pass is the old one exactly. A first version projected cross-body contacts along their time-of-impact normals. It was dropped: the free motion's later contacts between the same two bodies (b's far cells meeting a's from beyond) carry opposite normals, and `steric 3` jammed (0.10).

**Probe (seed 42, 6,000 ticks, the headless debug run; end-of-tick audit every 50 ticks, all nodes):**

| | Before | After |
|---|---|---|
| Audits with a within-body pair closer than a diameter | 0 / 120 | 1 / 120 (worst 1.199) |
| Audits with a cross-body pair closer than a diameter | 20 / 120 (39 pairs, worst 0.048) | 13 / 120 (16 pairs, worst 0.966) |
| Pair-ticks whose straight path passed within half a diameter, cross-body (started apart) | 1,147 | 16 |
| Same, within a body (body frame) | 0 | 0 |
| Tick | 7.62 ms | 7.86 ms |
| Cross-body pass | 42.9 µs | 45.7 µs |
| Body step (`updateKinematics`, per articulated camper) | 7.7 µs | 7.3 µs |

Before the change, bodies passed through each other, and deep jams followed (worst 0.048, a cell nearly on another's centre). These are gone. What is left is shallow (worst 0.966). It sits in crowds of 3–6 bodies, where the rigid Gauss-Seidel does not converge within `kBoneDistanceConstraintIterations` (16) per sub-step, and in bodies placed inside each other at spawn. The timings are within run-to-run noise on this machine.

**Headless seed 42, 6,000 ticks (pop / campers / degraded at 0.25, 0.5, 1, 2, 3, 3.25 days):** before 60/57/3, 59/48/11, 59/37/16, 59/31/9, 58/17/23, 58/7/29; after 60/59/1, 60/48/12, 60/36/17, 60/33/7, 60/18/22, 60/7/30.

**Viewer (`src/game/OrganismDrawer.cpp`).** Each cell (billboard or sprite) is drawn at its collider radius in world units at every zoom. Before, it was a fixed 12 px (`kNeuronDiameterPx`, removed), so its size against the world changed with zoom. When a cell is smaller than 12 px on screen (`kCellMarkerMinDiameterPx`), a thin, faint ring of 12 px marks it. The ring is an overlay for finding cells when zoomed out, not the body. Sim behaviour is unchanged. Not checked on screen here (headless build).

**Tests:**
- `tests/unit/test_collision.cpp` (`[collision][engine]`, 10 cases):
  - each narrow-phase pair, and capsule geometry against a sampled reference;
  - the broad phase and the full collector against brute force, including fast movers and an oversize box;
  - a fast cell tunnelling through another in one tick, and two circles swapping sides (both missed by the end pose, caught swept, put back on their side);
  - swept capsule pairs against sampled times of impact;
  - the resolution helpers' pins and weights;
  - two bodies driven through each other (rigid).
- `test_steric_exclusion.cpp` now uses the module, and three cases are added:
  - `steric 7`, the purse: a hard muscle swings cell 5 of a curled chain across cell 1 in one tick. With the end pose only it ends on the wrong side; with continuous detection it stops on its own side, bones within 0.05, and stays so for 60 ticks of pull.
  - `steric 8`: a camper driven twice the gap through another in one tick is stopped against it (42 sub-steps), with no overlap then or over 100 more ticks.
  - `steric 9`: the pair-class rules.
- `steric 3`'s guard that the two campers were pressed together read "roots closer than 2 cells". It now reads "in contact on at least 50 of the 150 ticks": 59 now, 79 before. How close the roots get depends on how one camper slides round the other, and that changed: a's tumbling tail is now stopped against b instead of being pushed out of it from inside (closest roots 1.46 before, 2.66 after).

**Found, not changed:** `Organism::finalizeKinematicsBoundary` moves the root twice when it clamps a body at the world edge. The root is clamped in place, and then the delta is added to every node, the root included. So the clamp bends the body (seed 42, an earlier build of this change: a camper at the edge held two cells at 1.18 every other tick). It is the likely source of the within-body audit above.

### 2026-11-26 (g) — Axons carry their own bones (one graph); bone capsules; dock on contact; edge-clamp fix

**Approved by Paul** (design `collision-and-axon-bones-v1`, step 2 of 5). Step 3 (dead-cell deletion) is not built.

**Bones are on the axons.** `NeuralAxon` gains `boneRestLength`, `boneAngle` (direction src → dst as a turn from the body's link frame; a reverse axon carries +π) and `boneMuscle`; `AxonGenes` carries the same three genes. `SkeletonLink` is no longer stored: it is a **derived, cached view** (`Organism::skeletonLinks()` for the tree, `Organism::bonePairs()` for every pair), rebuilt from the axons when a fingerprint of the axons, node ids and link frame changes (`sim/AxonBones.*`). Kept as a view, not removed, because some twenty read sites (FK, rest pose, muscles, CAMP topology, viewer, tests) read "the bone between two cells", and a view that cannot be written cannot drift from the axons. The genome's chain and bind records carry no bones any more (a `Genome`'s `morphology` is its loci); the records survive only as the assembly input of gen-0 and test factories (`seatAxonBonesFromAssembly`).
- **Kinematic edge rule:** one edge per pair of cells joined by at least one axon whose both ends are in the body, either direction. Rest length = mean of the pair's bones; bind direction = their circular mean, a reverse axon turned by π (D52); directions within `kBoneAngleSnapRad` (1e-5 rad, engineering tolerance for the float round trip of a turn by π) count as one, so agreeing bones keep their exact value. Muscle if any bone on the pair is (never a cord). The fibre-bundle tension is unchanged.
- **The tree:** the articulated solver takes the **minimum spanning tree by mean rest length** (ties: first-axon order). The gen-0 torpedo is wired every cell to every other (12 axons, 6 pairs), so M–C, M–A and P–A close loops over the chain: they are not held and have no collider of their own (they lie along the tree path). A held, straight one would make the torpedo a rigid truss and run through the cells between its ends. An edge points the way of its first axon within a quarter turn of the frame's forward (walk order only).
- **Seeds:** the gen-0 chain axons take today's bones (nominal 1.05 cell sizes, the chain's angles, muscle); the long-range axons take the straight rest geometry between their cells along the chain (2 and 3 bones long, not muscles). The spawn jitter is drawn per assembly bone, as before, and applied to every axon on that pair (twins start identical at gen 0). Sockets: each bone end sits in the socket nearest its direction (`boneEndSocket`, D49); the cord's free-socket scan counts every bone pair at the hub.
- **Bit-identical gen-0 torpedo:** a fed and an unfed camper in the still tank match the previous build float for float over 4,000 ticks (`axon bones 1` checks tick 1,000 against values recorded from the previous build).
- **Genome copy:** each axon's bone length is jittered multiplicatively and its angle additively where the chain records were; so every copy draw after them moved (budding timelines differ). Structural errors: a duplicated locus copies the source's axons with their bones, turned together by one draw of the old ±0.35 joint jitter; an inserted locus gets one source → new axon (seed genes, nominal muscle bone), because a cell with no axon would have no bone; a deleted locus is not bridged (its bones went with its axons; with gen-0 wiring the remaining long-range axons hold the body, with a gap where the cell was); a reversed-axon insertion turns its bone by π.
- **Budding:** the cord axon carries the cord bone (cord length gene, socket direction, passive); each bud cell's bones are its plan axons (passive while attached, as the bud's bones were; `makeChild` restores the genome's muscle genes; a colony's child stays passive), the placenta feed axon the nominal along-the-cord bone. A new bud cell is placed off the built cell whose edge is shortest.
- **Graft:** the stub's bone is the grafted cell's bone: its own rest length (before: the recipient's first bone length), a random direction (same draw), passive.

**Dead cells keep their axons.** `transitionAxonsOnNeuronDeath` no longer removes an axon whose other end is dead: it is a bone of dead tissue, open with no live end, and costs no upkeep (`stem::payUpkeep`); before it was erased, and its bone with it, which would have dropped a dead cell from the skeleton. `countDanglingAxons` counts only open axons with a live end. Pruning a wire for unpaid upkeep now removes its bone: a body left in pieces is split by its bones each tick (`splitBodyIntoPieces`, the colony rule: pieces without the root leave as organisms, dead-only pieces are discarded).

**Dangling bones.** While the dead cell is in the body, an open bone holds it like any other bone. With no cell at the open end (only from step 3 on, or a test), the bone is a passive stick fixed at its live cell, its free tip one rest length away, rigid at its direction relative to the live cell (the cell's link-to-world turn, measured from its tree edges); no drag. The tip pose is kept in `uncappedWorldX/Z`.

**Capsule colliders** (radius `kBoneColliderRadius` 0.06): one per tree edge (it stands for every bone on the pair: twins and reverse axons overlap exactly) and one per free-tipped stick. Within a body (engine `BodyCollision`, new `boneRadius` and `BodyStick`): a bone ignores its end cells and bones sharing a cell (the filter's key 0 = no cell); bone–cell and bone–bone otherwise solid, solved on material points (a capsule's correction shared by its ends; a stick carried by its cell); circle pairs are solved exactly as before. Between bodies: the cross-body pass carries cells and free tips as body points; capsules are swept with them, rigid shoves by cell count as before. Sub-steps for a pair that would cross are now half the pair's mean radius (half a cell radius for two cells, unchanged; 0.165 for bone–cell; 0.03 for bone–bone).

**Dock on contact.** `kAxonDockRadiusFactor` and the point test are gone (the constant stays in `CellConstants.hpp`, now **unused**). A candidate is a live cell touching an open bone's **tip region: the last third** (`kAxonDockTipFraction` = 1/3, **new constant awaiting approval**) of the segment its open end is on: the free tip's stick, or the tree edge reaching the dead cell (a loop-closing open bone lies along the tree path, so its last stretch is that edge). Touching = core distance within the radii plus `kContactTouchTolerance` (1e-3, engineering). Nearest the tip wins; dock rate, self-loop rule and twins unchanged.

**Edge clamp fix.** `Organism::finalizeKinematicsBoundary` moved the root twice (clamped in place, then shifted with every node). Every node now moves once by the clamp's delta (`axon bones 9`).

**Viewer:** every bone collider is drawn as a strip of its 0.12 world-unit thickness at every zoom, dangling and dead bones dimmer. Not checked on screen here.

**Tests:** `tests/unit/test_axon_bones.cpp` (`[axon-bones]`, 9 cases): gen-0 bit identity and its tree; genome round trip and copy errors of the bone genes; twins and the mean edge; a free-tipped stick hangs at rest length and pushes a foreign cell off; dock at the tip, not the base or middle; graft through the tip; the cord bone drags the bud; a fast cell is stopped by another body's bone it would have crossed (continuous; without the bone it passes); the edge clamp. Changed assertions: `budding 0` (genomes carry no chain records; bone genes compared with the axons; copy bounds on every axon's bone), `budding 6` (the colony genome check copies without structural errors: the moved draws put a deletion on rng(3)), `budding 7` (the reversed twin's bone is turned by π), `continuity 1` (child edges compared with the genome's axon-bone means), the HGT graft fixtures (the ghost's computer sits one bone from its dead cells; edges looked up either way; the dock-rate test counts the open ends whose tip the recipient touches, 4; the dead cells' twin stays as a bone of dead tissue), `spawn pose` budded child (two copy errors on its bone lengths, not one), `steric 6` (the abscission jump is measured net of the parent's rigid motion over the tick: a tumble drawn on that tick turned the body; 2.22 raw, 0.036 in the body frame).

**Headless seed 42, 6,000 ticks (pop / campers / degraded at 0.25, 0.5, 1, 2, 3, 3.25 days):** before 60/59/1, 60/48/12, 60/36/17, 60/33/7, 60/18/22, 60/7/30; after 60/57/3, 60/47/13, 60/35/19, 60/31/9, 60/19/21, 60/8/29. Grafts over the run: 0 before (0 internal docks), 0 after (0 internal docks, no open end ever had a candidate): the dead cell sits on the tip region of every open bone and keeps every live cell out of it. Tick time about +16% (probe run 46.8 s → 54.4 s).

**Open (Paul):** keep the long-range wires out of the structure (slack along the tree path) or make them straight held bones (the torpedo would no longer bend), or wire gen-0 along the chain only; the MST rule; deletion without a bridge leaves a one-cell gap; insertion now adds a wire; pruning a wire cuts a bone; dead-tissue axons are free; `kAxonDockTipFraction`; `kAxonDockRadiusFactor` unused; free tips have no drag.

### 2026-11-26 (h) — Dead cells are deleted (D55); structural mass; world ledger of the living

**Approved by Paul** (design `collision-and-axon-bones-v1`, step 3 of 5). Before, a dead cell stayed in its body for good (`alive = false`): it held its bones, collided, and sat on the tip of every open bone, so no live cell could touch a tip (seed 42: 0 dock candidates in 6,000 ticks, 0 grafts, 0 internal docks).

**The rule.** When a cell dies it recycles first, as before (D35, `stem::killCells`: its store passes along its connected axons to live neighbours, the rest goes to the field). At the end of the tick it died in, the deletion pass (`disposeDeadTissuePass`, `stem::disposeDeadCells`) removes it:
- its shell, the structural mass its build cost, goes into the water as raw energon at the cell's position, less the world entropy rate (`kEntropyRate` of it, stochastic rounding, is heat; the rest goes through the ordinary field release);
- the node is freed (its bones went with it: they are on the axons);
- each of its axons with a live end left becomes dangling, open at the removed end, its bone a free stick on its live cell (the step-2 kinematics);
- an axon with no live end left is deleted, and its structural mass goes into the water with the shell;
- the root, if deleted, is re-chosen by the existing rule (`ensureKinematicRootNodeId`), and a body left in pieces is split by the existing rule (`splitBodyIntoPieces`: pieces without the root leave as organisms, a dead-only piece is discarded with its mass released).

A graft donor's placeholder (the dead node a grafted cell leaves) goes by the same rule; it holds no mass (the cell left whole, with its mass). Axons marked for pruning are pruned in the same pass and release their mass (`stem::pruneAxons`; `Organism::pruneNeuralAxons` is unchanged for tests).

**Timing: the tick of death.** The pass runs once per tick after the reproduction and dock passes, the last passes that can kill a cell (upkeep, a bud's release, a graft's placeholder). By then every death of the tick has recycled against its own phase's start-of-phase stores, so the deletion moves no store, only structural mass to the field. Each organism draws on its own stream (keyed by its id), reads and writes only its own body and the field, so the result does not depend on population order (`deletion 7`). Deleting on the tick of death means no tick ever starts with a dead cell in a body: every ledger snapshot at a tick boundary is of living tissue. Within the death tick the dead cell is still there for the reproduction and dock passes (a placenta that dies goes by its own D45 path first, so its cord is removed, not left dangling).

**Structural mass (new fields).** `SkeletonNode::structuralMass` with its own ledger (`ledgerStructureIn` / `ledgerStructureOut`; `structuralMass == in - out`), `NeuralAxon::structuralMass` (not a gene), and a new store debit `ledgerBuiltOut` (store paid into structure). `stem::ledgerImbalancedNodes` checks both ledgers. Building is lossless (`stem::tryBuildFromCell`); the entropy is paid once, at release. What each build cost today, and where it is now held:

| Build | Cost (units) | Held as |
|------|------|------|
| Placenta (paid by the hub at initiation: a cell, a bone, the cord axon) | 3 × 8 = 24 | placenta 8, cord axon 16 (axon 8 + its bone 8) |
| Build step (paid by the placenta: the cell, one bone, each axon), 8 × (2 + axons) | gen-0 torpedo order P, M, C, A: 24, 32, 48, 64 | cell 8; each axon 8; the step's bone 8 on the first axon on the edge the cell is placed off (the placenta feed axon, or the axon to the attach cell) |
| HGT insertion (paid by the touching cell) | 4 | the docked axon (internal dock), or the joining axon (graft) |
| Gen-0 spawn (no build) | none | each cell 8 (one cell's step cost), booked as endowment; axons 0 |

So every cell, of every type, holds 8 (`kParthenogenesisStepBasalCost`; no new constant). Axons with a creation cost: the cord (16), every axon a build step places (8, or 16 with the step's bone), and a docked or grafted axon (+4). Gen-0 axons have none and release nothing. A gen-0 torpedo's child holds 152 when born (cells 32, its 12 axons 120); the parent then releases the placenta (8), the cord (16) and the placenta's feed axon (16) into the water. Before, all of it was heat at build. A grafted cell takes its mass with it; a born child's cells and their axons keep theirs (`ledgerStructureIn` reset to it, as `ledgerBirthIn` to the store).

**Gen-0 (stated exactly).** `Organism::finalizeSpawn` (the gen-0 spawn hook) gives every live cell 8 units of structural mass, on top of the store its factory placed (the store endowment is unchanged, so gen-0 lives are bit-identical: `axon bones 1` passes). The world ledger counts both as endowment: `Organism::ledgerEndowment` = every unit the factory gave (`endowOrganism`, including its water-fill rounding heat, and the single-node factories' `endowNode`) + 8 per cell.

**World ledger of the living** (`PopulationEnergyAudit`, `CellPopulation::energyAudit`): over every organism the population has held, dead ones included, `stores + structural mass + heat + released to the field = gen-0 endowment + taken from the field` (`Organism::ledgerFromField`, the gross units of every bite, before its mastication cost). Births, splits and grafts move energy between bodies and cancel; a child or a piece starts its counters at zero. `drift()` must be 0. The pass report carries its own `energyDrift` (0), as the reproduction pass does.

**Split pieces stay where they are.** `splitBodyIntoPieces` no longer re-lays a piece out at rest (`initializeArticulatedSpawnPose`): as abscission since (d), the piece keeps every cell where it was and its root yaw and joint state are measured from the pose (`adoptKinematicStateFromWorldPose`). This also closes the (d) open item for colony pieces. A body that lost nodes (deletion or split) re-measures its joint state from its pose at its next body step (`Organism::kinematicStateStale_`, as on a root change), since the joint state is indexed by the old tree.

**Node ids.** A deleted cell's id stays on its dangling axons as their open end, so a new cell must not take it: `Organism::freshNodeId()` (one above every node id and every axon end) replaces the max-node-id rule for the placenta, build steps and grafts. Where no deleted id is referenced it is the old value.

**Collision rule (needs Paul's approval).** A free-tipped bone now touches nothing of its own body (`collidersRespond` in `sim/CollisionRules.hpp`); it stays solid against other bodies. Reason: the gen-0 torpedo is wired every cell to every other, so a dead perceptor leaves P–A and P–C sticks (and a dead mouth M–C and M–A sticks, 2 and 3 bones long) rigid at their bind directions straight through the cells and bones between their ends, where their loop-closing bones had no collider either. Solid, every deletion jammed the body: in the still tank, bones off by up to 3.3 world units for 20 ticks, per-tick jumps of 1–3.5. With the rule the bones hold within 2.4e-3 over 4,000 ticks and the moves are tumbles.

**Findings.**
- A gen-0 torpedo whose P dies does **not** split: M stays joined to C and A by its long-range axons, and the M–C edge (2 bones long, passive) becomes a tree edge. Only a chain-wired body splits into M and C–A (`deletion 3`).
- A dead cell's sticks all end where it was (six for a dead P), so a cell touching there can be a candidate of several (`deletion 5`: 2).
- A stick on a healthy cell makes that cell graftable. Seed 42: camper 10's mouth died at about tick 260; at tick 490 a foreign cell touched one of the computer's sticks left by it, and the computer (78,740 units) moved to the toucher; the perceptor and actuator starved about 8 ticks later. Corpse grafts now include live cells next to a corpse.
- Field release rounding (pre-existing, not changed): `releaseUnitsToField` packs whole field bytes and books whole units, so an 8-unit shell books 7 released + 1 heat while the field receives 113 of value (7.98 units). The world ledger of the living is exact; the field's own value is not audited.

**Tests:** `tests/unit/test_dead_cell_deletion.cpp` (`[dead-cell][deletion]`, 8 cases): recycle, shell at build cost less entropy into the water where the cell was, node gone, six free sticks at rest length, ledgers and energy balance (`deletion 1`); the entropy rate on 100,000 units (`deletion 2`); a chain-wired torpedo whose P dies splits into M and C–A, no cell moved (0.0), next step 4e-7 (`deletion 3`); axons with no live end deleted with their mass, both ends dying together and a stick whose live cell dies later (`deletion 4`); a corpse's stick grafted again at dock rate 1, the foreign cell a diameter from every donor cell after the steric pass and touching the stick's tip region (`deletion 5`); the graft placeholder removed, no mass released (`deletion 6`); order independence (`deletion 7`); gen-0 endowment and the world ledger every tick over 2,000 ticks of 12 campers with tides and world food (18 cells deleted, drift 0) (`deletion 8`). Changed assertions:
- `HGT graft: brushing a dying computer` and `twins ... separate wires`: conservation now counts structural mass (the 4-unit insertion is held by the joining axon, not heat); "heat ≥ insertion" became "structure +4 on the joining axon, heat ≥ 1" (the move's entropy).
- `test_budding.cpp` and `test_death_recycling.cpp`: their `organismEnergy` helpers are `stem::organismEnergy` (stores + structural mass + heat + releases). This fixed `budding 2` (no-bite drift 136 = build costs now held) and `budding 3` (energy before/after a release). `recycle b` (ghost hub): field + heat = store + the body's 32 units of structure (the organism dies with its last cell); `recycle c`: field < stores + structure released.
- `continuity 3` (was "a camper with a dead perceptor keeps its bones"): the dead P is gone after its tick; 3 nodes, 6 free sticks, deletion tick moves 0.053, bones within 2.4e-3, pairs ≥ a diameter. `continuity 4`: 3 nodes, deletion-tick check, and a new deleted-root step (moves 0.36, under half a diameter; bones 3.6e-7).
- `axon-bones` and `steric` needed no change (their fixtures place dead cells directly and do not run the pass).

**Full suite:** 163 test cases, 227,515 assertions, all pass (was 155 / 147,751). `tier1_diagnostic` and both smoke tests pass.

**Headless seed 42, 6,000 ticks (pop / campers / degraded at 0.25, 0.5, 1, 2, 3, 3.25 days):** before 60/57/3, 60/47/13, 60/35/19, 60/31/9, 60/19/21, 60/8/29; after 60/57/3, 58/48/10, 57/34/13, 57/34/6, 55/17/22, 55/8/26 (56 at the end: a piece split off at tick 5,943). Over the run: 110 cells deleted (824 units of shell released: 103 shells of 8 and 7 empty graft placeholders), 332 axons freed, 42 deleted, 253 pruned; 4 pieces split off (all single cells; 3 died, two of them the tick after); 8 organisms died (before: none), 5 of them on or right after a graft that took a cell from them. **Grafts 11, internal docks 11** (were 0 and 0); open-end ticks with a candidate 13,444 (were 0). World ledger drift 0 on every tick (held 3,810,117; endowment 9,597,536; from the field 59,312; heat 5,845,989; to the field 742); the deletion and reproduction passes' drift 0. Probe run 56.5 s (was 54.4 s).

**Open (Paul):** approve the free-stick collision rule; the step's bone cost on its first axon (or on the cell: then a deleted cell's free sticks would hold nothing); gen-0 cell mass on top of the store endowment (or out of it); gen-0 axons hold no mass while built axons do; healthy cells taken through a corpse's sticks; the field release rounding; whether a lone cell split off should live as an organism (they mostly die at once).

### 2026-11-26 (i) — Register push v2 (D57): every cell pushes by pattern; fruiting is a push into an empty socket

**Approved by Paul (D57).** Each cell matches a pattern and pushes energy according to it. No pump organ, no trigger threshold, no special case; the patterns and the pushes are heritable.

**Sockets (each axon end sits in one).** `NeuralAxon::srcSocket` / `dstSocket` and the same genes in `AxonGenes` (copied exactly; `AxonBones.hpp`). The existing geometric rule (`boneEndSocket`, nearest socket to the bone's direction) put every gen-0 neighbour on sockets 0 and 4 (the torpedo is straight, and the long-range wires run along the chain), so the mouth's C, P and A were all one socket. Assignment is now per neighbour, deterministic from the bone direction:
- an end whose cell already has an axon (either direction) to the same neighbour takes that neighbour's socket: twins and reverse axons share it;
- otherwise the free socket nearest its bone direction at that cell; of two equally near, the one on the negative turn (7 before 1 for a bone at 0); with all 8 taken, the nearest (shared);
- gen-0 bodies are seated in one batch (`seatAxonSocketsFromAssembly`): per cell, neighbours by rest length (shortest first, ties by id). Gen-0 torpedo: M: P 4, C 3, A 5; P: M 0, C 4, A 3; C: P 0, M 7, A 4; A: C 0, P 7, M 1.
- the genome copy re-seats only ends a structural error made (`normaliseAxonSockets`: a duplicated locus's ends on its neighbours, an inserted locus's bone, no draws); a graft keeps the stub's socket at the grafted cell and seats the recipient's end; an internal dock re-seats the docked end; a reversed-axon insertion swaps the two sockets. "Empty" = no axon end of the body in that socket (`socketEmpty`). The forced test bud's free-socket scan uses the same (the gen-0 cord still takes socket 1).

**Templates (replace the gate templates T, σ, s, b).** `RegisterTemplate` (`Genome.hpp`): `expected[9]` (own state byte, then one per socket, on the byte scale 0..7) with one `width`, and `drive[8]` in [0, 1]. Inputs (`stem::registerInputs`): own byte = what the cell emitted this tick; socket s = the latest received byte on the axons into the cell in s (rounded mean if several; cords included); nothing received or no axon = left out. `match = exp(-mean over present slots of ((S - T)/σ)²)`; the best match wins (ties: earlier). Copy errors: expected additively ±rate × 7 (kept on 0..7), width multiplicatively, drives additively ±rate (kept in [0, 1], so a drive of 0 can move); the stack's existing duplication / deletion / insertion (pattern redrawn) / copy errors. Gen-0 spawn jitter is the same except drives are jittered multiplicatively, so an empty-socket drive of 0 stays exactly 0 at gen 0. Registers are positional, so all slot re-keying is gone (`remapRegisterSlots`, `syncEnergyRegisters`, `twinSlotsFor`, `eraseSlotsFor`). Upkeep: `kRegisterSlotUpkeepPerTick` (= kEntropyRate, the old per-slot value) per template per wired socket (a socket with an outbound capped axon to a live cell): the gen-0 torpedo pays exactly what it paid before.

**Push (`stem::push`, replaces `stem::convey`).** Every capped axon to a live cell, cords included, carries drive[its socket at the sender] × its bandwidth (`max(1, floor(feedWeight × 64))`, Hebbian feed-weight learning unchanged); twins each their own bandwidth from the socket's one drive. The fill gradient is ignored. All flows from start-of-phase stores, then each sender's scaled to its spendable store (held − its one-tick upkeep, as convey did) and each receiver's to its room. Whole bytes by stochastic rounding, so a small drive moves energy on average; each flow draws on a stream keyed by its axon id (or sac cell and socket), so the result does not depend on list order (D11); a rounded-up byte is taken back (in key order) if it would pass the sender's store or the receiver's capacity. Each hop loses kEntropyRate (kAxonHopEta) as heat, paid by the sender. No pump cost.

**Fruiting = a push into an empty socket.** A drive on an empty socket of a cell that may fruit pushes drive × the cord's bandwidth gene (`fruiting.cord.axon.feedWeightGene`, 21 bytes at the seed) into a `BudSac` there (a store on the organism, counted in every ledger), paying the hop loss; its room is the placenta capacity gene. In the reproduction pass a sac holding 24 (the placenta's build cost, 3 × kParthenogenesisStepBasalCost) at an eligible site builds the placenta, its cord axon and bone at that socket; the 24 become structure (placenta 8, cord 16) and the rest the placenta's store (birth credit). The hub pays nothing directly. From then on the D33 factory runs; the hub's drive on that socket flows down the cord. Type-blind. Kept site conditions (from the old bud start, less the trigger): in water, no unpaid debt in the body, the four-type set outside buds, the socket still empty, the cell ceiling. A placenta (any cord's destination, bud or colony) or a built bud cell does not fruit (`stem::cellCanFruit`): in gestation a bud cell's sockets for loci not built yet are empty, and a colony placenta whose seed drives every socket was budding 300 times in 4,000 ticks. One bud per socket (the per-computer clock of D34 is now the sac itself). A sac decays (contents to the water less kEntropyRate, as a shell) when unfed for the organism's `forgetTicks` gene (one day at the seed; no new constant), when its socket stops being empty, or when its cell dies, is grafted away or joins a bud; also when the organism dies, or with a piece split off from a dead-only part. Colony-on-failed-cut, placenta reabsorption, recycling, structural mass: unchanged.

**Factory change needed by the push (flag for Paul).** Under diffusion the placenta fed down the gradient and fed only a cell no built cell fed. Under the push a cell is fed only if a sender drives its socket, and a sender can judge only a receiver whose byte it receives. So the placenta now wires two axons to every cell it builds: a feed axon (placenta → cell) and a return axon (cell → placenta), both with the placenta's feed-axon genes; each costs a step cost like any axon (+16 per step; released at birth with the placenta). Feed bones of cells placed off a built cell are seated from where the cells are (a loop over the bud). The placenta's gen-0 seed (`placentaCellGenesAtSeed`) is the computer's hungry / full pair on every socket; no constant of its own. Tried first and rejected (clean room, fed): drive 1.0 on every socket (the placenta pours its income into the bud computer, and the last step, 87 units, never saves up); constant drives 0.1–0.5 (0.25 completed a child on one socket and stalled or starved the bud mouth on four others).

**Removed.** The gate rule (`gateSlotValue`, `registerGate`, `gateInputOnTemplateScale`, `receivedFrom`, `GateSlot`, `GateTemplate`) and its seeds (`kGateByteScale`, the mouth seed, the computer feed/starve mirror pair, perceptor and actuator seeds); the cord pump (`pumpCord`, `pumpCordAxon`, `pumpColonyCords`, `effort = clamp01(pumpGain × hub fill)`), the `pumpGain` gene and `kPumpGainSeed` (its spawn draw too); the at-capacity trigger. `kPumpWorkPerByte` (CellConstants.hpp, protected) is now unused and left in place. Test-only: `ParthenogenesisPassOptions::forceBudStart` (was `skipFruitingTrigger`) starts a bud on a computer at the first free socket from its exit-socket gene, the hub paying 24. `cord.exitSocket` is now read only by that path. Report fields: `cordBytes` (was `pumpedBytes`), `sacsBuilt`, `sacsDecayed`, `sacUnits`; telemetry `SkeletonNode::lastTemplate` / `lastMatch`, `NeuralAxon::lastDrive` (was `lastGate`).

**Gen-0 seeds (`StemPhysicsConstants.hpp`, `seedGen0CellGenes`, which now reads which cell type each socket sends to).**

| Cell | Templates | Expected (own, sockets) | Width | Drives |
|---|---|---|---|---|
| Mouth | 1 | 3.5 all | 7 | to C 0.67, to P 0.17, to A 0.17 (Paul's example) |
| Perceptor, actuator | 1 | 3.5 all | 7 | to C 1.0 |
| Computer "hungry" | 1 of 2 | own 3.5, sockets 1.0 | 2 | 1.0 to every wired socket |
| Computer "full" | 2 of 2 | own 3.5, sockets 3.5 | 2 | 0 |
| Placenta | the computer pair | as the computer | 2 | hungry 1.0 / full 0 on all 8 |
| Any empty socket | | | | 0 |

The pair's own slot and width are equal, so they cancel: "hungry" wins while the mean received byte is below (1.0 + 3.5) / 2 = 2.25. Measured in the clean room (fed, last 10% of 20,000 ticks, the hub's sockets): P arrives as 1 (hungry) or 4 (full), A as 1 or 3, M as 0–5 (mostly 2–3: its byte is half taste).

**Clean room (gen-0 seeds, seed 42, 20,000 ticks).**

| | Before (diffusion, gates v1) | Push v2 |
|---|---|---|
| Fed every tick: hub fill plateau (last 10%) / max | 0.732 / 0.733 | **1.000 / 1.000** (capacity, reached ~16,000) |
| Fed every tick: store, net per tick | 175,603 → 253,045, +3.87 | 175,603 → 345,812, +8.51 |
| Fed every tick: survival | alive, no cell death | alive, no cell death |
| Fed half the time (300/300): hub plateau / max | 0 (dead) / 0.531 | 0.198 / 0.518 |
| Fed half the time: survival | dies at 16,442 | alive at 20,000 (63,495 left, −5.61 / tick), dies at 30,520 |
| Ledger / world audit drift | 0 / 0 | 0 / 0 |

So the 0.73 ceiling is gone. The hub's pair runs period-2 bang-bang (each template wins half the ticks): P and A are fed 30 bytes, read full, are not fed, empty into the computer (they push their excess to it), read hungry. Peripheral capacity is tiny (P, A 32; M 62), so they swing 0.03 ↔ 0.84 fill every tick. The feed weights follow the drives (a drive d keeps its axon's bandwidth near d × 64).

**Fruiting measurements (clean room).** Gen-0 never fills a sac (no drive on an empty socket). With the computer driving its empty socket 1 at 1.0 (mutant): sac at tick 1 (20 units), placenta at socket 1 on tick 2. `budding 1`: a camper fed 20,000 ticks (hub full) then given that drive buds at 20,002 and bears a full gen-0 child at 23,572 (steps 20,004, 20,008, 23,568, 23,571); the parent lives. From a half-full gen-0 hub the same drive drains the parent's hub to 0 in ~4,000 ticks (cord ~63 bytes / tick vs ~29 of income); the placenta reaches ~160,000 and then loses ~1.6 / tick (the bud's upkeep), short of the computer's 172,737 starting store: no birth in 15,000 ticks. `push 8` uses a mutant computer starting store of 20,000: birth at tick 460, and the parent fruits again as soon as the cord is gone (its socket is empty again). Children inherit the drive, and their empty-socket drives move ±0.03 per copy, so most children fill sacs from birth.

**Tests.** New `tests/unit/test_push_rule.cpp` (`[push]`, 14 cases): the match formula and best match (in a body: the winner's drives set which sockets carry); push up the gradient; spendable and room limits; order independence; twins (each drive × own bandwidth); ledger and exactly 3% per hop (measured 0.02993 over 95,975 bytes, each hop within rounding); two hops (0.9415 = 0.97²); a sac fills, builds a placenta at that socket and the factory completes a child; an unfed sac decays after `forgetTicks` (1,814) into the water less entropy; template inheritance (exact off, bounds on, zero drives move, structural ops, gen-0 empty drives exactly 0); the socket table and seating rules; register upkeep; twins as wires (moved from the gates file); the clean-room measurement. Retired: `test_energy_gates.cpp` (to `tests/retired/`): gates 1a–1g and 2 tested the removed rule; 1h's twin sections and 2's inheritance and structure sections are rewritten in `push 10` and `push 13`. Changed assertions:
- `budding 0`: no `pumpGain` in the genome or the child; the placenta's seed register is the computer pair (was empty, "ungated").
- `budding 1`: gen-0 must not bud in 20,000 ticks (was: the natural run is reported, then the trigger skipped); the second run is natural via a mutant drive on socket 1 (was the forced start).
- `budding 2a`: the hub drives the forced cord's socket (mutant), so the cord carries energy. `budding 2b`, `budding 4` (pass), `budding 6` (starving colony): the gen-0 hub does not drive the cord's socket, which replaces the mutant `pumpGain = 0`.
- `budding 6` (fed colony): the cord carries ≤ drive × bandwidth with the hub driving its socket at 0.5 (mutant); was ≤ effort(pumpGain × fill) × bandwidth.
- `budding 7`, HGT twin re-dock: the twins' sockets are driven (mutant), since gen-0 P drives only C's socket. A re-docked twin keeps its live end's socket (its bone did not move), so twins need not share the sender's socket; they share it at the docked end.
- HGT graft / internal re-dock: "the joining axon carries energy" became "it sits in a socket at both ends, carries nothing at drive 0 and energy at drive 1" (`lastGate == 1` became `lastDrive == 0`); the gate-slot checks are gone.
- `I4` (physics baseline): the fullest cell drives every socket (mutant) and the sacs count as stores.
- `continuity 1`: copy stream 2 now gives a non-viable plan (each template draws 18 genes, so the copy's later draws moved); stream 4 replaces it.
- `continuity 3`: the hub keeps only its "hungry" template (mutant). With the gen-0 pair a computer left with M and A reads the mouth's taste-heavy byte as "full", stops feeding A, and A starves ~35 ticks after P's death; the test is about the body's shape.
- `axon bones 1`: the 1,000-tick reference trace was re-recorded from this build (every energy flow changed).
- `deletion 8`: runs until a cell has been deleted (4,008 ticks here, up to 9,000): no cell dies in the first 2,000 ticks any more.

**Full suite:** 168 test cases, 351,548 assertions, all pass (was 163 / 227,515). `tier1_diagnostic` and both smoke tests pass. (`[tier3][marathon]` and `[nursery]` match no test case, as before this change.)

**Headless seed 42, 6,000 ticks (pop / campers / degraded at 0.25, 0.5, 1, 2, 2.25, 2.5, 3, 3.25 days):** before 60/57/3, 58/48/10, 57/34/13, 57/34/6, 56/31/9, 55/27/12, 55/17/22, 55/8/26; after 59/58/1, 59/58/1, 59/58/1, 59/59/0, 49/49/0, 36/36/0, 36/36/0, 36/36/0. Cells no longer starve one at a time (the computer feeds its peripherals); whole campers die when their hub runs out, between day 2 and 2.5. Heat 6,863,140 (was 5,845,989): the computer ↔ peripheral circulation pays the hop loss both ways. Taken from the field 134,340 (was 59,312). Fruiting: 2 placentas built from sacs (first at tick 411), 4 build steps, 0 births, 2 buds released, 3 sacs decayed, largest sac 1,431 units; all from a computer grafted onto another body at about tick 340, whose register drives the sockets it lost. World audit drift 0 every tick; reproduction and deletion pass drift 0.

**Open (Paul):** the per-neighbour socket rule and its negative-turn tie; sockets as discrete genes that can drift from the bone direction; the placenta's return axons and its seed (the computer pair); placentas and bud cells may not fruit; one bud per socket (D34 per socket); the kept site conditions (water, no debt, four-type set); drives jittered additively in the copy but multiplicatively at gen-0 spawn; children fruit from ±0.03 drives on empty sockets (sacs that mostly decay, or buds that starve); a grafted cell fruits from the sockets it lost, and a new wire (graft, dock, a duplicated locus's axons) carries nothing until its socket's drive evolves; the computer pair reads the mouth's half-taste byte; the gen-0 computer starting store exceeds what a half-full parent can send; `kPumpWorkPerByte` unused; `cord.exitSocket` used only by the forced test start.

### 2026-11-26 (j) — Adversarial review of today's work: known issues

An independent review of everything from (a) to (i), measured against commit e955eb2. These results hold up: the world energy ledger balances to the unit every tick (seeds 42, 7 and 1234), the address and undefined-behaviour sanitizers report nothing, runs are deterministic, the suite passes in any order, and under the push rule the computer's hub reaches capacity. The hop "cooling" of byte values is not a double charge (byte values in stores are never read), but it is wasted work.

**Known issues, to fix before any seed optimisation:**
- **Grown bodies tear.** Cells added to a body (bud, placenta, graft) can be placed inside existing cells. The final collision sweeps then stretch bones up to 4× their rest length, and bodies thrash for thousands of ticks. The joint state is also not reset when the skeleton's tree changes.
- **Every child fruits from birth.** The genome copy jitters drives additively, so drives of 0 on empty sockets become positive. There were no births in 6,000-tick world runs on three seeds. In the clean room there were 3 births against 47 failed buds, and every child died. A sac whose site can never qualify never decays.
- **Hand-authored special cases in the push rule,** which conflict with the "no special case" claim in (i):
  - a "who may fruit" exclusion;
  - CAMP-specific site conditions (four types, no debt);
  - a placenta seed chosen by trial;
  - the computer's hungry/full switch at a fixed byte level.
  Still live but not yet approved: the dock-tip fraction (1/3), the rule that a free stick ignores its own body, and the placenta's return axons.
- **Tests weakened or self-referential:**
  - the axon-bones golden values were re-recorded from the same build;
  - two continuity fixtures were changed;
  - steric 3 and 6 were loosened;
  - budding 6 runs with structural copy errors turned off;
  - budding 1 and 2 pass with warnings.
  The CLAUDE.md tier gates match no tests.
- **Energy churn.** The gen-0 push seeds move about 86 B/tick along axons against about 35 B/tick eaten, so hop heat rises about 3.7×. Ticks are about 25% slower than at e955eb2.
- **Stale docs.** DESIGN-NOTES, WORLD-BINDING-GRAMMAR and KINEMATICS still describe separate bones and 120° arms.

The full findings are kept in the project's review notes. Earlier entries' claims about collision ("a cell cannot cross another within one tick") and graft counts are superseded by this entry.


### 2026-11-27 (a) — Grown bodies no longer tear (review blocker B1): room is collision physics; bones end every tick at rest length; joint state re-measured when the bone graph changes

**Approved by Paul** (blocker B1 of the 2026-11-26 (j) review). Paul's principle: the build plan lays out where things grow and the cell's routing decides where energy goes; a spot only counts as somewhere a cell can grow if there is physical room there, and room is decided by the collision physics, not by a new rule. No constant was added or changed.

**A. Room is geometric (`sim/GrowthPlacement.*`).** A new cell placed one rest bone length out from an attach cell is clear when, at the body's current pose, neither the new cell (circle, radius 0.6) nor its new bone (capsule, 0.06) overlaps a collider of its own body that the sim's response rules (`CollisionRules.hpp`) make solid against it: every cell (neighbours, the attach cell and dead cells still in the body included) and every tree-edge bone capsule. A free-tipped stick touches nothing of its own body (D55), so it does not block. Overlap means a penetration deeper than `kContactTouchTolerance`. Directions are taken at the attach cell as it actually lies (`frameTurnToWorldDirection`: the genome's turn + the link frame + the cell's measured link-to-world turn). Found on the way: the placenta and every build step were placed with the link frame alone, so a body that had turned since spawn put its new cells off their socket by its turn. That is fixed by the same function. Where it is used:
- **A push into an empty socket** fills a sac only if the socket is available (empty and clear one cord-length gene out). Otherwise the drive delivers nothing and the energy stays with the sender. A sac already at a socket that loses its room is unfed and decays by the existing rule (`forgetTicks`), so "a sac at a site that can never build never decays" cannot happen for want of room.
- **A sac's placenta** and the test-only forced start check the same, the forced start scanning from the exit-socket gene for the first available socket. The bud genome's own (jittered) cord length is checked again before the placenta is built.
- **Each fruiting build step** is judged on a trial body with the cell and its plan axons in place, because placing the cell can change the tree (a long-range M–C bone built before P spans P's spot; once P is in it closes a loop and has no collider). A blocked step **waits** and pays nothing (`ReproductionPassReport::buildStepsBlocked`; `tryBuildStep(..., bool* blocked)`).
- **A graft** seats the grafted cell one stub rest length from the touching cell, toward where the donor cell actually is (the side away from the toucher), with its bone in that measured direction (before: a random direction, which FK then snapped the cell to). The direction draw is still made, unused, so the move's entropy draw is unchanged. With no room in the recipient's body the graft does not happen that tick and nothing is paid.
- **Gen-0 bodies** are authored factories laid out at rest (`buildBodyFromGenome` places no cells), so the build step is the only genome-built placement.

**Gen-0 cord.** The exit-socket gene is still 0. Socket 1 (45°) would put the placenta 0.968 from P, so it is skipped. The cord now leaves on **socket 2, at 90° to the body axis**: Paul's H, with the cord perpendicular to the body.

**B. The exclusion no longer stretches bones (`engine/core/kinematics/BodyCollision.hpp`).** The trailing exclusion-only sweeps are gone. When the last joint iteration's exclusion still moved something, the solve runs up to the same number of further bone + exclusion iterations (until the exclusion rests). It then puts every tree edge back at rest length along its current direction (`restoreRestLengthsAlongTree`), which is the pose the next FK builds from the measured joint state. Bones end every step at rest length. An overlap that a jam cannot undo stays visible as overlap instead of hiding in a stretched bone that snapped back the next tick. A body whose exclusion never has the last word (a free gen-0 torpedo) is solved exactly as before: `axon bones 1` is still bit-identical. Continuous detection is unchanged.

**C. Joint state re-measured when the bone graph changes (`OrganismKinematics.cpp`).** Each body step fingerprints the skeleton the joint state is written against: node set, tree edges, edge rest lengths and root. Bind directions are left out because the mouth-rooted skeleton derives them from the rest pose at the current root yaw. When the fingerprint changes (a graft, build step, internal dock, prune, deletion or split), the state is re-measured from the actual pose (`adoptWorldPoseAsJointState`, as on re-rooting) instead of being kept by index. It used to be zeroed only when the joint count changed.

**Other code.** `makeDualComputerCampOrganism` (test-only factory) put its second computer on the 0° arm, the perceptor's since the torpedo seeds, 0.03 from P. It now sits on the third arm with its actuator beyond it.

**Tests.** New `tests/unit/test_growth_placement.cpp` (`[growth]`, 6 cases):
- `growth 1`:
  - socket 1 has no room and 2 and 6 do;
  - a drive on socket 1 for 2,000 ticks fills no sac and leaves every store and axon ledger equal to a control run without the drive;
  - a sac left there decays after `forgetTicks` (1,814) unfed;
  - the forced start takes socket 2 at 90°.
- `growth 2`: clean-room fruiting with a forced drive (exact copy):
  - placenta at tick 2, birth at 446, 4 steps, 0 blocked;
  - every new cell at least 1.26 from every other;
  - closest pair 1.2475 in parent and child;
  - worst bone error 0.0032 through gestation, birth and 300 ticks after;
  - shape jump on step ticks 0.055.
- `growth 3`: a graft seats the cell at its bone from the toucher, 0 from where the donor cell was, a diameter clear, its bind pointing at it, and 50 body steps with jump 0. `growth 3b`: a graft with no room does not happen; nothing paid; the donor keeps its cell.
- `growth 4`: largest per-tick change of any pairwise cell distance:
  - build steps: 0.0018. The bound is 0.1: the change itself moves nothing, and quiet world ticks stay under 0.16.
  - a prune that rebuilds the tree: 0.35 on the first tick, then a few hundredths. The bound there is 0.5, the review's tear threshold, because a muscle bundle handed a new joint takes a PD step toward its target, up to its 0.38 rad flex limit on a 1.27 bone. This is the same with or without the re-measure: the old state's angles were all small.
- `growth 5`: a step blocked by a cell on its spot waits 5 tries (no store paid, no step taken), then builds exactly on the spot once it clears.

Changed assertions and fixtures (each encoded the old placement):
- `budding 0` and `axon bones 7`: the gen-0 cord's socket is 2, not 1.
- `budding 0` (inherited genes): the mutant cord length was 0.8 × nominal (1.01, under a diameter, so the placenta sat inside its hub). It is now 1.15 ×.
- `budding 1`, `budding 2`, `push 8` and `push 9`: the mutant drive is on socket 2, not 1.
- `budding 4` (two computers) and `recycle c`: the fixtures are laid out at rest. Their factories left every cell on one point. `recycle c` also uses nominal bones, since its 1.0 bones under the 1.2 diameter gave a plan whose cells overlap.
- HGT graft tests: the recipient is a laid-out toucher (`makeToucherAtOrigin`), not a body with every cell on one point. One section faces it away from a donor 45° off.
- `steric 1` (a fold placed in one step) asserted the cells ended a diameter apart. They did, on bones stretched 0.74 (0.91 after a few steps) that snapped back every tick. It now asserts bones within 1e-3 for 20 steps and that the overlap does not get worse. It stays at 0.58–0.60 of a diameter.

**Full suite:** 174 test cases, 363,567 assertions; 173 pass, **1 fails: `push 8`** (no birth; `tier1_diagnostic` fails with it). Both smoke tests pass. The cause is not a regression in what push 8 tests. Its bud's genome copy duplicated a locus, and a duplicated locus copies its source's bones turned by at most ±0.35 rad, so it is planned 0.44 from its source. Its step waits for good and the bud never completes. Before, the duplicate was built inside its source (the tear). `budding 1` now ends with its existing warning (no birth) for the same reason: its copy also has a fifth locus. Static measurement: of 2,000 gen-0 bud copies (default rates), 104 plans have a step that can never be placed, including 101 of the 106 copies that added a locus. In the clean room with an exact copy, 0 build steps were blocked.

**World runs (headless debug world, 6,000 ticks; review probe `probe_world2` plus a bone audit).** "Shape jump" is the largest per-tick change of any pairwise distance between a body's cells.

| | seed 42 before → after | seed 7 | seed 1234 |
|---|---|---|---|
| Ticks with a shape jump > 0.5 (worst body) | 12 (org 10: 12) → **0** | 777 (org 11: 777) → **0** | 1,634 (org 63: 953, org 45: 561, org 60: 117) → **0** |
| Worst shape jump | 1.98 → 0.15 | 3.10 → 0.14 | 4.65 → 0.43 |
| Audits (every 50 ticks) with two cells of one body closer than a diameter | 0 → 0 | 0 → 0 | 9 (25 pairs, worst 1.041) → **0** |
| Worst bone error at the end of a tick / edge-ticks over 0.05 | 0.45 / 27 → 0.004 / 0 | 1.58 / 9,127 → 0.006 / 0 | 4.47 / 19,042 → 0.43 / 7 |
| Organisms at ticks 1,000…6,000 | 59 59 59 59 36 36 → 59 59 59 59 36 36 | 60 59 59 58 43 44 → 60 60 60 56 43 43 | 56 56 60 55 43 44 → 58 58 58 57 42 42 |
| Sacs built / grafts / internal docks / births | 2 / 1 / 0 / 0 → 1 / 1 / 0 / 0 | 2 / 1 / 0 / 0 → 1 / 1 / 0 / 0 | 9 / 6 / 14 / 0 → 0 / 2 / 4 / 0 |
| Build steps blocked | – → 0 | – → 0 | – → 0 |
| World audit drift | 0 → 0 | 0 → 0 | 0 → 0 |
| ms per tick | 12.4 → 12.7 | 11.7 → 11.8 | 12.8 → 12.3 |

The remaining 0.43 (seed 1234, 7 edge-ticks) are two-cell bodies under static FK, M and C, on the long M–C edge. The edge's rest length is the mean of its bones, and a prune of one bone moved that mean by 0.41. The next pose takes the new rest length. This is a structural change of the shape, not a tear.

**Open (Paul):**
- **A duplicated (or inserted) locus is planned onto its source, so the bud waits for good.** The genome copy turns the duplicate's bones by at most ±0.35 rad off the source's, which puts it 0.44 from the source. Options:
  - leave it: a duplication is lethal to that bud;
  - the copy seats the duplicate's bones at the nearest available socket of its attach cell (a structural copy rule, like the socket re-seating it already does);
  - a step that waits past some time drops its locus. This needs a time, which is a constant or a gene.
  `push 8` fails until this is decided.
- A waiting bud's placenta keeps being fed by the hub's drive on the cord.
- Room is judged against the body's own colliders only. Another body on the spot is resolved by the cross-body pass after placement (a rigid shove, no shape change).
- A jam the solver cannot untangle (the one-step fold) now stays as overlap at rest-length bones.
- The prune case: a muscle handed a new joint by a rebuilt tree steps toward its target at once (0.35 here).

### 2026-11-27 (b) — Valves copy exactly, with rare mutation (review issue "every child fruits from birth")

**Approved by Paul.** A closed socket is part of the inherited geometry, so a template's drives (its valves, one per socket) are copied exactly by default. Before, the genome copy moved **every** drive on **every** copy by up to ±0.03 and clamped at 0: a closed valve (drive 0) almost never stayed closed (2,000 of 2,000 gen-0 bud copies had a positive drive on an empty socket), and the clamp piled values on the bound. No constant was added or changed; the rule uses the copy's jitter rate (`GenomeCopyRates::jitter`, default `kChaosJitterRate` = `kEntropyRate` = 0.03).

**The rule (`copyDrive` in `src/sim/Genome.cpp`, called from `jitterTemplate`).** Per drive, per copy:
- a mutation event fires with probability = the rate;
- when it fires, the drive moves by a uniform amount in [−rate, rate);
- the result is folded back into [0, 1] by reflection (`reflectUnit`): below 0, −x becomes +x; above 1, 1 + x becomes 1 − x. Never a clamp.
So a drive of 0 stays exactly 0 unless its event fires, and then it opens by at most the rate. Template patterns, widths, the template stack's structural errors and every other gene are unchanged. Gen-0 spawn jitter (`jitterSeedTemplate`) is unchanged: multiplicative, so an empty-socket drive of 0 stays exactly 0 at gen 0.

**Draw order: unchanged.** The old rule made one draw per drive (`rng.range(-rate, rate)`); the new one also makes exactly one (`rng.unit()`): the event fires when u < rate, and given that it fires u / rate is uniform on [0, 1), so the step 2u − rate is uniform on [−rate, rate). The draw count per copy does not depend on the drives or on whether their events fire, so every other gene's copy error is bit-identical to before (tested). The file's signed-jitter helper (`jitterSigned`) is not used for the step: using it after a `chance` draw would make the draw count vary with the events and shift every later gene's draws.

**Measurements.**
- Review probe (2,000 gen-0 bud copies, default rates incl. structural errors): copies with any positive empty-socket drive **2,000 (100%) → 1,158 (57.9%)**. Drives changed per copy 56.0% → 3.1%; zero drives that opened 49.5% → 3.2%. Jitter only (`push 15`): 25 empty-socket drives per gen-0 body, 1,102 of 2,000 copies (55.1%) open at least one, against 1 − 0.97²⁵ = 53.3% expected. So about half of children still carry one slightly open valve (≤ 0.03, mean 0.015, about 0.3 B/tick into a sac at the gen-0 cord bandwidth of 21).
- Clean-room forced fruiting (the probe of the review: gen-0 camper fed every tick, hub drive 1.0 forced on socket 2 after a warm-up, computer starting-store gene 20,000, default copy rates, 8,000 ticks; 8 runs, warm-ups 300…370). Before → after, summed: births 40 → 33; placentas started by the parent 116 → 53; buds ended without a birth (all organisms) 356 → 51; sacs started by children at sockets other than the inherited forced one (i.e. from copy errors) 662 → 61. Every child still fruits on the hub's socket 2, because it inherits the forced drive exactly; that is the mutant, not a copy error. Ledger drift 0.
- Headless world (seed 42, 6,000 ticks; `--headless --debug 1000`): pop / campers / degraded at 0.25…3.25 days: before 59/58/1 ×8, 49/48/1, 36/35/1, 36/36/0 ×3; after 59/58/1 ×5, 59/57/2 ×3, 50/47/3, 36/33/2, 36/34/1 ×3. Fruiting (probe on the same world): before, sacs started 3, placentas built 1, buds started 1, births 0, buds released 1, sacs decayed 1; after, sacs started 1, built 1, started 1, births 0, released 1, decayed 0. The same sac at tick 342 (the grafted computer, org 10, socket 7) builds a placenta at 411 in both; before, the bud released at 4,730 (org 62) then fruited twice from its jittered drives (one sac decayed); after, it releases at 4,745 and does not fruit. World audit drift 0 every tick in both.

**Tests (`tests/unit/test_push_rule.cpp`).** New `push 15` (`[push][genome]`):
- entropy off: every drive (0, 1 and between) an exact copy;
- 4,000 copies × 40 drives: changed fraction 0.0297 (bound 0.03 ± 0.0025); a drive of 0 stays exactly 0 in 0.9692 (bound 0.97 ± 0.0025); every moved zero drive positive and ≤ 0.03 (max 0.02999); every step ≤ the rate;
- from 1.0 and 0.99: never above 1, every moved drive within [start − rate, 1], none landing on exactly 1 (a clamp would put a half or a third of them there);
- no drift: 500 lineages × 600 generations from 0.5, mean 0.5005 (bound ± 0.0025; sd of the mean 0.0005);
- draw order: two genomes differing only in their drives, copied with the same stream at default rates, give identical other genes and leave the stream at the same position (200 copies);
- the gen-0 bud-copy measurement above (bound ± 0.045 of the expected 53.3%).
Changed assertion (`push 10`, "entropy on"), which encoded the old every-copy drive jitter: `varied > 17000` over patterns, widths and drives became patterns and widths `> 9500` (of 10,000) plus drives changed in 120…400 of 8,000 (about 240 expected); `zeroMoved > 1000` became 120…400. The bounds and range checks are kept.

**Full suite:** 175 test cases, 446,805 assertions; 174 pass, **1 fails: `push 8`**, unchanged (no birth: its bud plan has a duplicated locus that can never be placed, 2026-11-27 (a); the structural draws are unchanged, so it is the same copy). `tier1_diagnostic` fails with it; both smoke tests pass; `[tier3][marathon]` and `[nursery]` match no test case, as before.

**Open (Paul):**
- About half of children still open a closed valve slightly (25 closed valves × 3% per copy). Whether that is the intended rate is for Paul: it is the rule as stated, and the sacs it feeds fill at about 0.3 B/tick against a build cost of 24.
- Reflection removes the pile-up at a bound, but a drive at 0 that mutates can only go up: drives near 0 still drift up over generations until selection holds them (a bounded random walk spreads toward uniform). Mid-range drives do not drift.

### 2026-11-27 (c) — A dead cell's light goes out (D66); the push agent's special cases stripped (D65); dock tip approved; free-stick rule marked provisional

**Approved by Paul** (four small changes; review 2026-11-26 (j), "hand-authored special cases"). No constant value changed.

**1. A dead cell's light goes out (D66).** `emitSignals` skips dead cells and nothing cleared `NeuralAxon::lastReceived`, so a dead cell's neighbours kept reading the last byte it sent alive, forever, including through the axons left dangling after it was deleted. Activations, register inputs and learning skip open axons, but the muscle bundle's inbound read (`NeuronMusculature.cpp`) does not check, and the inspector shows the stale byte. Now every outbound axon of a dying cell carries 0 from the moment it dies (`silenceAxonFromDeadCell`, called from `transitionAxonsOnNeuronDeath`, which both deaths use: `stem::killCells` and a graft donor's cell): `lastSentByte` = 0 and a valid delivered 0, written through `writeAxonConfidence`. That path does not distort a 0 (delivered = byte × efficacy), and it is written at the axon's last transmission tick, so the short-term state sees a 0 with no time elapsed: no depletion, no facilitation, no recovery credited (tested: resource and facilitation unchanged). Death comes after `emitSignals` in the tick, so it is in place before every later read on the death tick and the next tick's. Nothing writes a dangling axon again, so it reads 0 for good. The deletion pass also silences the outbound axons of a cell marked dead directly (a test path; idempotent otherwise).

**2. The push agent's special cases are gone (D65).**
- `stem::cellCanFruit` and its three calls (the push's sac flows, `budSiteEligible`, `settleBudSacs`). Placentas and cells of a bud in gestation may fruit; valves copy exactly (2026-11-27 (b)), so this is left to physics and selection. A sac is no longer decayed because its cell joined a bud.
- The organism-wide site checks before a placenta is built: the four-type set outside the buds (`hasFourTypes(…, without)`) and no unpaid debt in the body (`hasUnpaidDebt`, removed). The site conditions left: a live cell, the socket available for growth (empty, with room), **in water** (the only site condition proper), and the cell ceiling (checked by the callers).
- Kept: the four-type floor for newborn viability (D30, `releaseBud`): a child released without all four types is non-viable.

**3. Dock tip approved.** `kAxonDockTipFraction` (1/3) moved from `OrganismHgt.hpp` to `CellConstants.hpp`, "Approved by Paul 2026-11-27: the outer third of a loose axon is its tip". Value unchanged.

**4. Free sticks ignore their own body: unchanged, provisional.** Paul deferred the rule to the contraction and geometry work; `CollisionRules.hpp` says so at its definition.

**Consequence (flag for Paul): every placenta fruits at once.** The placenta's gen-0 seed (`placentaCellGenesAtSeed`, the computer's hungry / full pair) drives **all 8 sockets** at 1.0 in its hungry template, the 7 empty ones included. `cellCanFruit` was what stopped that (2026-11-26 (i): "a colony placenta whose seed drives every socket was budding 300 times in 4,000 ticks"). With it gone, a placenta pushes its store into sacs on its empty sockets, those build placentas, which do the same. No placenta saves the 47 a first build step needs. Measured (probes, scratchpad):
- Clean room, `growth 2`'s setup (hub drive forced on socket 2, exact copy): placenta at tick 2, sacs on 5 of its sockets at tick 3, 3 more placentas on it at tick 8, 16 buds in the body by tick 52. 1,310 placentas built, 1,308 released, 15 build steps, **0 births**; the parent's computer drains from 175,546 to 0 and the camper dies at tick 3,563. Default copy rates (`push 8`'s): 1,389 placentas, 0 steps, 0 births, the parent dies at 3,926. Ledger and audit drift 0.
- World (seed 42, 6,000 ticks, probe of 2026-11-27 (b)): all from the grafted computer of org 10 (sac at 342, placenta at 411, as before), whose placenta then cascades; released pieces (orgs 62–85) fruit again. Before → after: sacs started 1 → 198, placentas built 1 → 39, buds started 1 → 39, build steps 2 → 9 (7 blocked), births 0 → 0, buds released 1 → 39, sacs decayed 0 → 60, largest sac 713 → 3,695. Worst world audit drift 0.
Options are for Paul (none is taken here): a placenta seed with drive 0 on empty sockets (a seed change); leave it to selection (gen-0 cannot reproduce this way); something else.

**Tests.** New `deletion 9` (`[dead-cell][deletion][signal]`): a gen-0 camper's P lights its three outbound axons (at least one above 0 on the death tick); after `killCell` on the death tick all three carry `lastSentByte` 0 and a valid 0, at the death tick, with the short-term state unchanged; 0 on the 3 ticks after while the dead cell is still in the body; deleted (`findNode(P)` null), the three dangling axons read 0 for 20 more ticks; a cell marked dead directly is silenced by the deletion pass. Changed (each encoded a removed rule):
- `budding 4`, "through the pass": "no second bud while the computer's own is in progress" counted the organism's buds and starts (`camper->buds.size() > 1`, `report.budsStarted`), true only while the computer was the only cell that could fruit. It now counts the computer's own buds (hub = the computer, by placenta id): starts, releases, starts while one is in progress (0) and ticks with two (0) are unchanged assertions. Measured 27 starts, 26 releases, 0, 0 (was 605 / 604 / 0 / 0: the forced cycle is slower now that the placenta's buds draw on it).
- `growth 2`: the loop dereferenced `room.camper()` unchecked and crashed (SIGSEGV, which stopped the suite) once the parent died; it now `REQUIRE`s the parent first. Not weaker: a missing parent was undefined behaviour, it is now a failure.
- `push 9`: a comment only ("a stem cell is not a site that can build (no four-type set)" → only the push and sac rule run there).

**Full suite:** 176 test cases, 453,360 assertions; 173 pass, **3 fail**, all from the cascade above (not changed to pass):
- `push 8`: fails earlier than before: the parent dies before any birth (`REQUIRE(o != nullptr)`, was "no birth" from the unplaceable duplicated locus of 2026-11-27 (a)). The duplicated-locus cause is still there behind it.
- `growth 2`: the parent dies (3,563) with no birth (was: birth at 446).
- `budding 2` ("food cut after the bud's first cell"): the run ends at tick 52 when the first of the placenta's own buds is released, before the parent's bud builds a cell; `conservationTicksChecked > 1000` fails (0; was 2,070).
`budding 1` passes with its existing warning (no birth; steps 20,004 and 20,008, was also 23,575 and 23,578). `budding 6` (fed colony) passes; its colony placenta now starts 72 buds in 4,000 ticks (was 0). `tier1_diagnostic` fails with these; both smoke tests pass; `[tier3][marathon]` and `[nursery]` match no test case, as before.

**Headless seed 42, 6,000 ticks (`--headless --debug 1000`), pop / campers / degraded at 0.25…3.25 days:** before (2026-11-27 (b)) 59/58/1 ×5, 59/57/2 ×3, 50/47/3, 36/33/2, 36/34/1 ×3; after 59/58/1 ×8, 50/48/2, 36/35/1, 36/36/0 ×3. 48.5 s wall (was 48.4).

**Open (Paul):** the placenta cascade above (blocks `push 8`, `growth 2`, `budding 2`); the per-socket one-bud rule now lets a placenta, and each of its placentas, hold up to 7 buds at once; `hasFourTypes`'s `without` argument is now unused (kept).

### 2026-11-27 (d) — Handedness (D67); duplicated and inserted cells seated by geometry; the placenta's seed drives no socket (Question 12)

**Approved by Paul** (D67, and Question 12 for the placenta seed). No constant was added or changed.

**1. Handedness gene.** `Handedness { Right, Left }` in `OrganismGenes` and on `Organism` (`Genome.hpp`), extracted and applied with the other organism genes, so a child inherits it. Gen-0 seed: right (no spawn draw). It is not steering (`tumbleChiralityBias` is unchanged). Clockwise is as seen from above (+y up, the viewer's camera): a negative turn, a lower socket index. Right-handed turns clockwise, left-handed anticlockwise. Copy: a rare mutation event flips it, with one chance per copy at `GenomeCopyRates::structural` (`kMisalignmentRate` = `kEntropyRate`, 3%). It is a discrete gene, like the cord exit socket and the build-order transposition. The draw is made after every other draw of the copy, and none is made at rate 0.

**2. A new locus is seated by geometry (`Genome.cpp`: `duplicateLocus`, `insertLocus`, `findNewLocusSeat`).**
- **Attach cell.** A duplicate takes the source's neighbour whose edge is shortest (the mean rest length of the source's bones on that pair; ties go to the first in genome order). This is the cell a fruiting build step places the copy off. An insertion's attach cell is the locus it is drawn on.
- **Search.** It starts from the source's socket on the attach cell. For an insertion it starts from the socket nearest its drawn bone, which is always socket 0 because the draw is within ±0.35 rad. It runs around the clock in the source genome's hand: right gives s-1, s-2, …, left gives s+1, s+2, …. It takes the first socket with room.
- **Room** is judged on the child's planned layout (`plannedLayout`, `GrowthPlacement.*`, new). That is the body `buildBodyFromGenome` makes, laid out at rest along its kinematic tree (mean rest lengths and mean bind directions) in the genome's own frame (link frame 0, no turn). Only the attach cell's piece is kept, since a cell with no bone path to it is placed against the placenta. A socket has room when it passes three checks:
  - it is empty in the layout (`socketEmpty`);
  - a cell one attach-bone length out along it passes `growthSpotClear`: the new cell (radius 0.6) and its bone capsule (0.06) overlap no cell or tree-bone capsule of the layout deeper than `kContactTouchTolerance`;
  - with the new cell and all its bones put into the layout (the tree re-derived, since its bones can change it), the new cell and its bones overlap nothing (`newCellClear`, the test a build step makes).
- **Bones and sockets.** The attach-pair bones run along the socket, each keeping its own rest length. Every other bone of the new cell takes the straight rest geometry between its two cells in the layout, as the gen-0 long-range wires do, so whichever bone the tree takes puts the cell on the same spot. At the attach cell its ends sit in the seated socket. At each other neighbour they take the free socket nearest the bone, with ties by the hand. A duplicate's own ends keep the source's sockets, so its register still routes by them. An inserted cell's end faces back (seat + 4). `normaliseAxonSockets` then finds nothing to move.
- **No room.** If no socket has room, the locus is not inserted and that copy error is lost. A duplicate of a locus with no neighbour is lost the same way; before, it was inserted with no bones. An insertion at the axon ceiling is also lost; before, it was inserted without its bone.
- **Hand used.** The structural errors are seated in the source genome's hand. The flip is drawn last and applies to the child from then on.
- **Exposed for tests:** `duplicateGenomeLocus` and `insertGenomeLocus`.

**3. Socket ties follow the hand.** `nearestFreeSocket(direction, taken, hand)`: between two equally near sockets, right-handed takes the clockwise one (the old negative-turn rule), left-handed the anticlockwise one. It is used by `seatEnd` and `seatAxonSocketsFromAssembly` (the organism's hand) and by `normaliseAxonSockets` (the genome's hand). The right-handed gen-0 torpedo seats exactly as before (M: P 4, C 3, A 5; P: M 0, C 4, A 3; C: P 0, M 7, A 4; A: C 0, P 7, M 1). A left-handed one seats the mirror (M: C 5, A 3; P: A 5; C: M 1; A: P 1, M 7).

**Draw order.**
- **The flip** is +1 draw per copy, made last, so no other gene's draw moved when it was added.
- **Seating** makes no draw. The duplicate's old ±0.35 turn is still drawn (unused). The insertion's type and angle draws are still made, and the angle now only names the first socket. In a copy whose duplications and insertions all seat, every draw is where it was. Later outcomes can differ, because the new cell's bones differ (e.g. a reversed-axon insertion copies the seated bone).
- **A dropped duplication or insertion** makes its own draws, but the records it would have added are missing. Its axons' per-record structural chances (and their op draws, if fired) and its starting-store jitter in `copyFruitingGenes` are not drawn, so every later draw in that copy moves (cord exit socket, transposition, the flip). This changes the draw count only in copies with a dropped locus. No gen-0 locus was ever dropped in the seating probe below.

**4. The placenta's gen-0 seed drives no socket (Paul, Question 12).** `placentaCellGenesAtSeed` keeps the computer's hungry / full pair (patterns and widths) with every drive at `kPushEmptySocketDriveSeed` (0). Before, hungry drove all 8 sockets at 1.0. This is the convention of every gen-0 cell: a socket with no outbound axon at seed time seeds 0. When it is built, a placenta's only axon is its cord, which runs into it, and a drive on the cord's socket moves nothing anyway. A second reading was tried and rejected: "wired" meaning the sockets the placenta's axons occupy once the gen-0 plan is built, read off a dry run of the factory at spawn (cord socket 6, feed sockets 1, 2, 3 and 4 at 1.0). The feed sockets are empty until their cells are built, so the placenta still fills sacs there. In `push 8` there were 7 buds by tick 23.

**Measurements (probes in the scratchpad).**
- **2,000 gen-0 bud copies** (the 2026-11-27 (a) static measurement: forced start, default rates, parent at rest, every step tried with the store given):
  - plans with a step that can never be placed: **104 → 28**; complete plans 1,896 → 1,972;
  - all 28 are a locus the copy added, seated on the first-built cell's socket 6, which is where the placenta sits during gestation;
  - why socket 6: the gen-0 cord leaves hub socket 2, so the placenta sits one bone from the first cell in its socket-6 direction. A right-handed search from socket 0 goes 7 (no room), then 6. The placenta is not in the child's planned layout.
- **Planned-layout guarantee** (`hand 5`): 112 loci added in 111 copies, **0** without room in the child's own layout. Separately, 2 of 2,000 copies have a tree bone across a cell in their own layout. These come from an axon deletion (both P–C bones lost, so the long P–A bone becomes a tree edge across C), not from seating, and neither blocks in gestation.
- **Seating table** (1,000 jittered copies of the gen-0 genome per row, attach cell and socket):

| Duplicate of | Right | Left |
|---|---|---|
| P | M 2 (332) or C 6 (668), by length jitter | M 6 or C 2 |
| M | P 6 | P 2 |
| C | P 2 (193) or A 6 (807) | P 6 or A 2 |
| A | C 2 | C 6 |

  Insertions off P, C and A: socket 6 (right) or 2 (left). Off M: socket 0 (empty). **No gen-0 duplication or insertion was ever dropped.**
- **Hand flips:** 62 of 2,000 bud copies (3.1%); 324 of 10,000 (3.24%) in `hand 1`, both ways.
- **World (seed 42, 6,000 ticks, the 2026-11-27 (b) fruiting probe), (c) → (d):** sacs started 198 → 1, placentas built 39 → 1, buds started 39 → 1, build steps 9 → 2, blocked 7 → 0, births 0 → 0, buds released 39 → 1, sacs decayed 60 → 0, largest sac 3,695 → 713. Population at 6,000 is 36 → 37, the same as (b). World audit drift 0. 49.3 s.

**The three tests the placenta runaway broke:**
- **`budding 2`: passes.** The bud is released at 2,083 with the parent alive and 2,070 conservation ticks checked. Before, it ended at tick 52 with 0 checked.
- **`push 8`: fails** (`REQUIRE(born.has_value())`: no birth in 4,000 ticks, parent alive).
  - Its duplicated-locus problem is gone: the bud's plan has a fifth locus (a second actuator), seated at the computer's socket 2, and the plan builds completely in a static check (5 steps, 0 blocked).
  - The new cause, traced: the bud's first cells (P with 15 bytes, M with 30) are not fed, because the placenta's drives are 0. P also pushes its store into a sac on its socket toward the computer, which is not built yet (gen-0 P drives that socket at 1.0, and bud cells may fruit since D65).
  - P and M starve and are deleted while the placenta saves for the computer's 20,000 (about 380 ticks). The bud is then released non-viable, and the cycle repeats.
- **`growth 2`: fails** (`REQUIRE(bornAt.has_value())`: no birth, parent alive; was: parent dead at 3,563). Exact copy; same cause (P and M starve before C is built). It took 53 steps over repeated buds, with 29 blocked step ticks (not examined further).

**Tests.** New `tests/unit/test_handedness.cpp` (`[handedness]`, 5 cases):
- `hand 1`: gen-0 right; body → genome → body round trip; entropy off gives an exact copy (2 × 1,000); entropy on gives 0.0324 flipped from right and from left (bound 0.03 ± 0.006). The hand moves no draw: two genomes differing only in hand, copied with the same stream, flip together and leave the stream at the same place, and with no locus added (≥ 250 of 300) every other gene is equal.
- `hand 2`: in the gen-0 layout, the first socket around the clock is empty but has no room (`growthSpotClear` false). The duplicate of M is seated at P 6 (right) or P 2 (left), and the duplicate of A at C 2 or C 6. For each:
  - the source's wiring is copied, the attach pair sits at the seat with its bone along it, and the duplicate's own ends keep the source's sockets;
  - no cell holds two neighbours in one socket, and `normaliseAxonSockets` moves nothing;
  - the new cell is a diameter clear and `newCellClear`, and every bone agrees with the layout within 1e-3.
  An insertion off P is seated at 6 or 2 with its end at 2 or 6.
- `hand 3`: a four-armed star (arms on 0, 2, 4, 6; 1, 3, 5, 7 empty but with no room). Every duplication and the insertion are lost in both hands, with the genome unchanged. With three arms, the duplicate is seated at 6 in both hands.
- `hand 4`: ties: π/8 gives 0 for right and 1 for left; 0 with socket 0 held gives 7 or 1; a non-tie is the same for both hands. The gen-0 table is checked for right (as spawned and re-seated) and left (mirror).
- `hand 5`: the 2,000-copy measurement above. 0 added loci without room; every blocked plan is on an added locus whose spot lies on the placenta (28 of 28); fewer than 104.

Changed assertions:
- `budding 0`: the placenta seed was hungry `drive[0]` = 1.0 and full `drive[0]` = 0. It is now every drive of both templates = 0 (the approved seed; it checks all 8 sockets instead of one).
- The organism-gene equality helper in `test_budding.cpp` also compares `handedness` (stronger).
- `growth 2`: comment only.

**Full suite:** 181 test cases, 460,270 assertions; 179 pass, **2 fail: `push 8`, `growth 2`** (above; not changed to pass). `tier1_diagnostic` fails with them. Both smoke tests pass. `budding 1` passes with its existing warning: steps 20,004, 20,008, 23,082, 23,083, no birth; was 20,004 and 20,008. `budding 6`'s colony placenta starts 0 buds in 4,000 ticks (was 72). `budding 4`: 27 starts, 26 releases, 0, 0 (unchanged).

**Open (Paul):**
- **The placenta feeds nothing** with the seed as read here. The placenta's feed sockets are empty until their cells are built, so a drive there either fills sacs (the runaway) or, at 0, leaves the first bud cells unfed. Neither reading of the seed gives both. This now blocks `push 8` and `growth 2`.
- **A bud cell pushes into the empty socket of a neighbour not built yet** (gen-0 P drives its computer socket at 1.0; bud cells may fruit since D65), which spends its starting store into a sac.
- **The placenta is not in the child's planned layout**, so a right-handed copy seats a duplicate where the placenta sits during gestation (28 of 2,000; it waits for good). One option is to judge room with the factory in the layout: the placenta one bone from the first-built cell, opposite the cord. That needs the cord's socket at copy time; both start paths know it, but the copy is made before the forced start picks its socket.
- **Seating uses the source's hand.** A flipped child's genome was seated in its parent's hand.
- A duplicate's bones other than the attach pair take the layout's straight geometry, losing their jittered lengths.
- A duplicate with no neighbour, or an insertion at the axon ceiling, is now lost (before: inserted without bones).
- An insertion's first socket is the one nearest its drawn bone, always 0.
- An axon deletion can still leave a layout with a tree bone across a cell (2 of 2,000).

### 2026-11-27 (e) — Heritable socket types (D71, D72): junction, vent, bud site, flagellum; a mutated junction re-seats or its bond fails; the placenta feeds through its plan's junctions; seating in the child's hand, with the placenta in the layout

**Approved by Paul (D71, D72).** No protected constant was added or changed. One gen-0 seed constant was added, `kComputerBudSiteSocketSeed` = 2 (`StemPhysicsConstants.hpp`: the socket where the gen-0 cord already left under the growth-room rule).

**1. The gene.** `SocketType { Junction, Vent, BudSite, Flagellum }` (`Genome.hpp`). Every cell carries 8 (`LocusGenes::socketTypes`, `SkeletonNode::socketTypes`; the placenta's in `PlacentaGenes::cell`). Extracted, built and moved with the cell like its other genes; a grafted cell keeps its own.
- **Gen-0 seed** (`seedGen0CellGenes`, no draws): every socket holding a bond is a junction, the computer's socket 2 is its bud site (unless a bond holds it), every other socket is a vent. Torpedo: M `vvvJJJvv`, P `JvvJJvvv`, C `JvBvJvvJ`, A `JJvvvvvJ` (sockets 0–7).
- **Build plans** (`normaliseSocketTypes`, at extraction and in the copy after the structural errors): every socket a planned bond occupies is a junction. A duplicated or inserted locus is still seated at any empty socket with room (D67), and that socket becomes a junction.
- **Copy:** one draw per socket per cell (`copySocketType`): `u = unit()`; if `u < rate` (the structural rate, `kMisalignmentRate` = `kEntropyRate`) the type becomes one of the other three, picked by `floor(3u / rate)`. The draw count does not depend on the types or on which events fire. None at rate 0.

**Draw order of a copy.** Organism, per-cell and per-axon jitter, bone jitter (unchanged); then **the handedness flip** (moved here from the last draw, so the structural errors are seated in the child's hand); the structural errors; the fruiting genes; then **the socket-type draws, appended last** (loci in genome order, then the placenta's cell). Impact: the jitter draws are where they were; every draw from the structural errors on is one draw later in the stream than before, so structural outcomes of a given stream differ (e.g. `budding 1`'s bud plan now has three loci). The hand still moves no draw (`hand 1`).

**2. A mutated junction re-seats (D72; `reseatMutatedJunctions`, run in the copy after the type draws, no draws).** A planned bond between X and Y (all their axons, either way) whose socket at X is no longer a junction moves its X end to the nearest **junction** of X with room, searched around the clock from the old socket in the genome's hand (child's), on the planned layout without that bond (with the placenta when known):
- the junction must be empty in that layout;
- **a bridge** (Y's piece hangs off X by this bond alone): Y's piece moves, Y one bond length out along the new socket. The spot must pass `growthSpotClear` and, with the bond re-seated, every cell of Y's piece `newCellClear`. The bond's bones run along the socket;
- **a loop bond** (Y is placed by other bones): no cell moves. The bond keeps its bones (straight between its cells) and only its X end changes socket;
- with no such junction **the bond fails**: its axons are removed (`GenomeCopyReport::bondsFailed`, `axonsRemoved`). The child is built without them; a body left in pieces is split at birth by the existing rules. Y's end keeps its socket.

**3. Push by type (`stem::push`).** An axon carries its socket's drive whatever the type (junctions with bonds as before; a bud site's cord as before). A drive on a socket with no outbound axon: **bud site** → the sac rule (unchanged, with the growth-room check; the only type a sac forms on; `budSiteEligible`, the forced start's scan and `settleBudSacs` check it too); **junction** → nothing, the energy stays with the sender; **vent** and **flagellum** → nothing for now, with a `HOOK` comment in the switch for the next agents.

**4. The placenta (Question 12 revisited).** `plannedPlacentaSockets` reads the placenta's sockets off the child's planned layout with the placenta in it: its cord end (nearest the hub's direction) and, per locus in build order, the free socket nearest the direction to that cell. Gen-0 from the computer's socket 2: cord 6; P 2, M 1, C 3, A 4.
- **Seed** (`seedGen0FruitingGenes`, no draws): those sockets are junctions, every other socket a vent (no bud site); the hungry template drives the four feed junctions at 1.0 (`kPushComputerHungryDriveSeed`), every other drive 0; the full template stays all 0, as the computer's.
- **At build** (`placeBudAt`): the placenta takes its genome's types plus junctions on its plan's cord and feed sockets (`BudState::placentaSockets`). Each feed and return axon is seated at the plan's socket at the placenta. At the new cell it takes the free socket nearest the bone, where the sockets of the cell's own planned bonds count as taken (they are junctions reserved for neighbours not built yet; before, a feed could land on one, and the return axon sharing it would then carry the cell's drive toward that neighbour back into the placenta).

**5. Seating fixes from (d).** (a) Seating uses the child's hand (the flip draw moved, above). (b) The child's planned layout includes the placenta when its position is known (`plannedLayout(..., PlacentaPlan)`): one nominal bone back along the cord from the first-built cell, with its feed axon seated at that cell. Natural births know it (the sac's bud site). The forced test start now picks its bud site before the copy, from the body's exit-socket gene and cord length (was: after the copy, the bud genome's), then checks the bud genome's cord length.

**Measurements (tests and probes in the scratchpad).**
- **Type copy** (`socket 2`): 5,624 of 186,048 sockets flipped (0.0302); each other type receives a third ± 0.06.
- **Child's hand** (`socket 4`): 6 flipped copies with one duplicate, each seated as `duplicateGenomeLocus` seats it in the child's hand; in all 6 the parent's hand gives another socket.
- **2,000 gen-0 bud copies** (`hand 5`, forced start, placenta known at socket 2): socket-type flips 2,477; bonds re-seated 78; **bonds failed 663, in 583 copies (29%)**. Plans with a step that can never be placed: **240** (was 28). On the placenta's spot: **0** (was 28 of 28). With a failed bond: 238. Of these, 135 are a step whose locus has no bone to a built cell (its bond to the earlier-built cell failed), so it hangs off the placenta on the first cell's spot; 104 have a long-range bone that became a tree edge across a middle cell (e.g. C–A failed, A is placed off P along the P–A wire through C), 1 other. Without a failed bond: 2 (axon deletions). Added loci: 108, 0 without room in copies where nothing was removed after the seating.
- **Placenta** (`socket 6`, `growth 2`'s fixture): P built at tick 4, fed at 7; M built 8, fed 12; C built 442, fed 443; A built and born at 445. 0 sacs and 0 buds on any placenta; world audit drift 0.

**`push 8` and `growth 2`.**
- **`growth 2` passes:** birth at 445, 4 steps, 0 blocked (was: no birth). Its child checks are vacuous, though: the child's computer inherits the forced drive and its bud site and starts a bud of its own at 444, in gestation (D65 lets bud cells fruit). At the birth that bud is left on the parent, its placenta loses its cord and leaves as a one-cell organism, and the test takes that as "the child" (closest pair 1e30).
- **`push 8` fails, for that reason:** the placenta now feeds P and M, and the bud builds three of its five loci (its copy duplicated C, and the second C needs 19,551). The bud's computer fruits in gestation, its own child is born at 895, and its orphaned placenta is the organism the test picks (`organismHasCampNeuronFloor` false, then no computer). The parent's own bud never completes: the nested buds drain the parent's hub (0 by tick 3,430).

**Tests.** New `tests/unit/test_socket_types.cpp` (`[socket-types]`, 6 cases): gen-0 seeds and the placenta seed; exact copy with entropy off, flip rate and equal odds, the type draws last (vent/flagellum genomes copy identically otherwise) and none at rate 0; re-seat of a loop bond (right 6, left 1), of a bridge (right 6, left 2, the arm on the spot), a failed bond (removed, the body in two pieces; the torpedo stays one piece), every copied bond on a junction; seating in the child's hand; an empty junction, vent and flagellum move nothing (unit, and the clean room store for store against a control), an axon carries whatever the type, a sac only on a bud site; the placenta feeds each cell in gestation and never fruits. Changed assertions and fixtures:
- `budding 0`: the structural-error count adds back the axons the copy's report says failed bonds removed (so it still counts structural errors only; plus `bondsFailed > 0`); the placenta seed is the new one (types and both templates' drives, all 8 sockets); the child-fruits section gives the mother a mutant second bud site at socket 6 (the forced start scans bud sites only, and the test is about the inherited exit-socket gene).
- `budding 4`: a bud is identified by placenta id and start tick (a placenta released and restarted in one pass reuses its node id, so the id alone missed restarts: 608 starts and 607 releases measured, was 27 / 26 counted); the dual-computer fixtures get mutant bud sites on every socket with room.
- `budding 6`: the parent's hub gets a mutant second bud site (its only one holds the colony's cord).
- `growth 1`: the computer's socket 1 is made a bud site (mutant), so the test is still about a bud site without room.
- `push 8`: `REQUIRE` the child's computer before dereferencing it (it crashed the suite; stronger, as `growth 2` in (c)).
- `push 9`: the stem cell's socket 3 is a bud site (mutant).
- `hand 5`: the forced start knows the placenta; `addedUnclear == 0` is counted over copies where nothing was removed after the seating (a failed bond or a later deletion can change the layout); `blockedOnPlacenta == 0` replaces "every blocked plan is on the placenta"; blocked plans without a failed bond `< 28` replaces `< 104`; `bondsFailed > 0`.

**Full suite:** 195 test cases (including the concurrent ligation work's 8), 488,920 assertions; 194 pass, **1 fails: `push 8`** (above). `tier1_diagnostic` fails with it; both smoke tests pass; `[tier3][marathon]` and `[nursery]` match no test case, as before. `budding 1` passes with its existing warning (no birth; steps 20,004 and 23,249 on a three-locus plan). `budding 6`'s colony placenta starts 0 buds.

**Headless seed 42, 6,000 ticks (`--headless --debug 1000`; this build includes the concurrent ligation change, D75, so it is not a clean before/after).** Pop / campers / degraded: 59/58/1 at every quarter day to 2.0, 50/49/1 at 2.25, 36/35/1 from 2.5 to 3.25. 48.7 s. Fruiting (the (b) probe on the same world): sacs 0, placentas 0, buds 0, build steps 0, births 0, buds released 0 (before, (d): 1 sac at tick 342 from the grafted computer of org 10, on its socket 7, then 1 placenta and 1 released bud; that socket is now a junction whose bond was lost, so its drive moves nothing). Population at 6,000: 37 (probe). World audit drift 0 every tick.

**Open (Paul):**
- **Most mutated junctions lose their bond.** Gen-0 has no spare junction, so a junction that mutates re-seats only if a vent became a junction in the same copy (78 of 741). 29% of gen-0 bud copies lose a bond, and 12% of plans then have a step the factory cannot place (a locus with no bone to an earlier-built cell hangs off the placenta on the first cell's spot; or a long wire becomes the tree edge through a middle cell). The bud then waits for good. Options: let the factory build such a locus later or off any built neighbour; let a bond re-seat onto a vent (making it a junction); accept it as the cost of the rule.
- **A bud cell's own bud is orphaned at birth.** Since D65 a bud's cells may fruit; when the bud is born, a bud whose hub moves to the child stays on the parent and its placenta leaves as a one-cell organism. It decides `push 8` and makes `growth 2`'s child checks vacuous. Options: the nested bud moves with the child; it is released at the birth; bud cells may not fruit until born.
- **Re-seat semantics chosen here:** a loop bond moves only its socket (no cell moves, so "room" is an empty junction); a bridge moves its neighbour's piece, checked cell by cell.
- **Axons in non-junction sockets.** A graft or internal dock seats the recipient's end at the nearest free socket whatever its type, and that axon carries its socket's drive. A duplicate can still be seated on the computer's bud site (the duplicate of A, right-handed, at C 2), which then becomes a junction and the child loses its bud site.
- **The placenta's types** are a heritable gene, but the plan's cord and feed sockets are always junctions; the full template's drives stay 0 (the computer's convention), and only the hungry template drives the feed sockets.
- **Feed axons at the new cell** avoid the sockets its planned bonds will occupy (a reservation added here so a feed cannot sit on a junction kept for an unbuilt neighbour).
- The build-order transposition is drawn after the seating, so the seating's placenta is placed off the first cell before any transposition.
- Test morphologies whose computer's socket 2 holds a bond have no bud site (fixtures use mutant bud sites).

### 2026-11-27 (f) — Free energon strings clump by contact: ligation (D75)

**Retired 2026-12-14 (one energon model, Paul): blobs do not join; ligation is removed. See the 2026-12-14 entry.**

**Approved by Paul (D75).** Passive physics (D12): joining costs nothing. No constant was added or changed.

**The rule** (`EnergonField::ligateTouchingStrings`, called once per `EnergonField::tick` after decay and before the world's food spawns):
- **Contact:** the head (last byte) of one string and the tail (byte 0) of another lie within one byte pitch, `cellSize × kEnergonSegmentUnitFactor` (0.264 at the world cell size). This is the spacing of adjacent bytes inside one string, so touching ends are as close as neighbouring bytes.
- **Which ends:** head to tail only. The joined string is the first string's bytes then the second's, with its tail at the first's tail and its head at the second's head. Head-to-head and tail-to-tail don't join, because joining them would mean reversing one string's byte order.
- **Length:** no join if the two together would exceed `kEnergonMaxBytesPerBlob` (32). World food arrives at 32 B, so only strings shortened by bites, decay or release can join.
- **Who takes part:** grounded wet strings. Mouth-anchored, falling, dry and cornucopia strings don't join. Strings of different origin don't join either, because origin sets TTL scale, decay rate and mouth stickiness, and a mixed string would need a new rule (open below).
- **Order:** candidates are resolved in ascending id. Each takes its nearest compatible partner; ties go to the lower id. Each string joins at most once per tick. The survivor keeps the lower id. Results don't depend on the order of the blob vector (tested).
- **TTL:** the joined string keeps the longer of the two TTLs. `initialBytes` becomes the joined length. The existing per-tick clamp (TTL ≤ information mass × wet TTL) still applies.
- **Broad phase:** a sorted grid of string ends, with the contact distance as its cell, so a lookup scans 3 × 3 cells.
  - The shared spatial index (`prepareSpatialQueries` / `forEachBlobNear`) was tried first. It registers each string over its bounding box padded by its span, and rebuilding it for this pass cost about 10 µs per string: field tick time rose from 0.20 to 5.6 ms, against 0.48 ms now.
  - The shared index is left as it was.
- **Telemetry:** `lastLigationCount()` and `cumulativeLigations()`. `EnergonStats` counts from the blob vector, so blob counts stay correct.

**Also fixed:** `EnergonSpatialIndex::forEachNear` now skips indices past the end of the vector it is given. The index is rebuilt in the population tick, and the feedbag harness queries it after the field tick has removed strings. That was a latent out-of-range read. It existed before this change; this change did not cause it.

**World (seed 42, 6,000 ticks, the `--headless --debug 1000` session, probe in scratch), before → after:**
- 1,409 joins in 6,000 ticks.
- Mean blob count 813.6 → 801.6; mean grounded wet 477.0 → 464.9; peak 1,743 → 1,737.
- Most strings can't join: two strings of more than 16 B don't fit. At tick 1,000, 1,142 of 1,145 strings are under 32 B, averaging about 17 B.
- Field tick 0.20 → 0.48 ms; population tick about 8 to 9 ms (noisy: another agent was building on the same 2 cores).
- Population at 6,000 ticks: 36 → 37. World audit drift 0 at every tick, before and after.

**Tests.** New `tests/unit/test_energon_ligation.cpp` (`[energon][ligation]`, 8 cases, 299 assertions, all pass):
- `ligation 1`: byte order follows geometry in both directions (A then B, and B then A); the survivor keeps the lower id and the longer TTL.
- `ligation 2`: no join across a gap of 1.5 pitches, head to head, tail to tail, or across origins.
- `ligation 3`: 17 + 16 B doesn't join; 16 + 16 B does.
- `ligation 4`: a mouth-anchored string doesn't join.
- `ligation 5`: falling and cornucopia strings don't join.
- `ligation 6`: 400 random strings over 8 ticks. Byte value and byte count are conserved exactly, blob count falls by one per join, and no string exceeds 32 B.
- `ligation 7`: 300 random strings, forward and reversed vectors: identical joins and strings every tick.
- `ligation 8`: 32 fragments of 4 B in a line become 16, 8, then 4 strings of 32 B in three ticks, with the line's byte order intact.

**Full suite (build5):** 189 test cases, 451,124 assertions; 188 pass, **1 fails: `push 8`** (`child` lacks the CAMP floor; `findNode(C)` is null). It fails the same way with ligation compiled out, so the other agent's in-progress socket work is the cause. `growth 2` passes. Both smoke tests pass.

**Open (Paul):**
- Should strings of different origin join, and if so, what origin, TTL scale and decay does the joined string get?
- Should head-to-head and tail-to-tail contacts join, with one string's bytes reversed?
- Dry grounded strings don't join (they decay quickly).

### 2026-11-27 (g) — A mutated junction migrates instead of losing its bond (refines D72)

**Approved by Paul** (correction 1 of the (e) open list). Paul's rule: the bond "wiggles about and finds its way to the next junction". No constant was added or changed. Part 2 of the same request (a nested bud travels with the child at birth) was **dropped by Paul** before any code was written: he sees it as a build-plan question and will take it up with the build-plan design. Nothing about birth or about how `growth 2` and `push 8` pick the child changed.

**The rule as built (`reseatMutatedJunctions`, `src/sim/Genome.cpp`; no draws).** A planned bond between X and Y whose socket s at X is no longer a junction moves its X end:
- **to the nearest socket of X with room, of any type** (junction, vent, bud site or flagellum), searched around the clock from s in the child's hand (right: s − 1, s − 2, …; left: s + 1, …). The hand's flip is drawn before the structural errors, so this is the child's hand;
- **room** is the (e) check, unchanged: the socket must be empty in the child's planned layout without the bond (with the placenta when known). A loop bond (Y placed by other bones) moves no cell and keeps its bones. A bridge (Y's piece hangs off X by this bond) moves Y's piece one bond length out along the new socket; the spot must pass `growthSpotClear` and every cell of the piece `newCellClear`;
- **types:** the socket it takes becomes a junction, and s keeps its mutated type. Every other socket is unchanged. So a junction that mutated to a vent and moved onto a vent swaps the two types. A target of another type loses that type (see Open);
- **bud site:** the cell's only bud site (no other socket of X is a bud site, s with its new type counted) is passed over if any later socket in the search has room. It is taken, and becomes a junction, only when nothing else has room. The search runs one way, so two sockets are never at an equal distance; "prefer non-bud-site sockets at equal distance" therefore reduces to this rule. Telemetry: `GenomeCopyReport::budSitesSpared` and `budSitesTaken`;
- **the bond fails** (its axons removed, as before) only when no socket of X has room.

**2,000 gen-0 bud copies (`hand 5`; forced start, placenta known at socket 2), before → after:**

| | (e) | (g) |
|---|---|---|
| Socket-type flips | 2,477 | 2,477 |
| Bonds re-seated / migrated | 78 | **747** |
| Bonds failed | 663, in 583 copies (29%) | **0** |
| Plans with a step that can never be placed | 240 | **2** |
| … of which with a failed bond | 238 | 0 |
| Only bud site passed over / taken | – | 4 / 0 |
| Added loci without room in the layout | 0 | 0 |

The 2 plans still blocked have no failed bond; they are the 2 "without a failed bond" of (e), which that entry put down to axon deletions. In one, the blocked step is an added locus; in the other, a locus with no bone to a built cell. 76 of the 2,000 children have no bud site at all, none of them because of a migration (`budSitesTaken` 0). The causes are the bud site's own type mutating, and a duplicate seated on it by D67 (see Open). Over 400 gen-0 copies at default rates (`socket 3`), 140 bonds migrated and 0 failed.

**Tests** (`tests/unit/test_socket_types.cpp`, `socket 3` rewritten):
- **loop bond:** for spare sockets of each type (J, V, F) and each mutated type (V, F, B), in both hands (right 6, left 1). The taken socket becomes J, the vacated socket keeps its mutated type, every other type of every cell is unchanged, no bone moves, and a second pass does nothing;
- **gen-0 torpedo:** C's junction 0 mutated. Right 6, left 1, the bud site at 2 untouched, the body in one piece. This case failed under (e);
- **bridge:** star({0, 4}) with no spare junction. Right 7, left 1, with the arm at the new spot and its bones along the socket (was 6 / 2 under (e), onto spare junctions);
- **search reach:** star({0, 2, 5}). Only socket 7 has room: right finds it first, left last;
- **no room anywhere:** star({0, 2, 4, 6}) with the free sockets J, V or F. The bond fails in both hands and no type changes;
- **bud-site preference:**
  - the only bud site on 6 is passed over and the bond takes 5;
  - with a second bud site (2), or with s itself mutated to a bud site, 6 is taken;
  - left-handed, the only bud site on 1 is passed over and the bond takes 2;
  - star({0, 2, 5}) with the only bud site on 7 and no other room: taken (`budSitesTaken` 1).

**Changed assertions** (each encoded the (e) rule; none weakened in what it measures):
- `hand 5`: `bondsFailed > 0` is now `bondsReseated > 0`, `bondsFailed == 0`, `blockedWithFailedBond == 0` and `budSitesTaken == 0`. The printout carries the before numbers.
- `socket 3` (copy section) and `budding 0`: `failed > 0` / `bondsFailed > 0` are now `> 0` migrated and `== 0` failed.
- `socket 2` (flip rate and odds): a socket that holds a bond end in the copy and held none in the germ (a migration target) is not counted. The migration overwrites what the draw gave it, as an added locus's junctions already were not counted. The fraction is 0.0302 (5,570 of 184,434; 1,614 targets left out), exactly as in (e).
- `socket 2` (draws last): the stream is still compared in all 300 copies. The vent and flagellum genomes now give different bonds when the bud-site preference arises, because a vent's and a flagellum's mutation draws give different types (a vent's alternatives are J, B, F; a flagellum's J, V, B). Those copies (2 of 300) are counted apart; `compared == 300` is now `compared + preference == 300` and `compared >= 290`.
- `hand 1` (the hand moves no draw): a migrated bond is seated in each hand's own direction, as an added locus already was. Its sockets and bone direction are not compared, and every other gene is, its bone length included. 284 copies compared, 111 of them with a migrated bond; `compared > 250` is unchanged.

**Full suite (build3):** 195 test cases, 496,314 assertions; 194 pass, **1 fails: `push 8`** (unchanged: `child` lacks the CAMP floor, `findNode(C)` is null). `push 8` still fails because the bud's computer starts its own bud in gestation, and at birth that nested bud is left behind while its orphaned placenta is the organism the test picks. That is deferred to the build-plan session. `growth 2` passes, but its child checks still measure the orphaned one-cell placenta (closest pair 1e30): same deferral. `tier1_diagnostic` fails with `push 8`. Both smoke tests pass. `[tier3][marathon]` and `[nursery]` match no test case, as before. `budding 1` passes with its existing warning (no birth; steps 20,004 and 23,249).

**Headless seed 42, 6,000 ticks (`--headless --debug 1000`):**
- Pop / campers / degraded:
  - 60/60/0 at 0.25 days, 60/59/0 to 1.0, 60/58/0 at 1.25;
  - 59/58/0 from 1.5 to 2.0, 50/48/1 at 2.25;
  - 36/35/0 at 2.5 and 2.75, 37/35/0 at 3.0 and 3.25.
- 52 s.
- Fruiting (the (b) world probe): sacs 0, placentas 0, buds 0, build steps 0, births 0. This world makes no bud copy, so the change cannot touch it.
- Population at 6,000: 37 (as in (f)). World audit drift 0 every tick.

**Open (Paul):**
- **A migration's target loses its own type.** Taking a vent when the junction mutated to a vent is a clean swap. Taking a vent when it mutated to a flagellum leaves the cell one vent fewer and one flagellum more; taking a flagellum loses that flagellum. Built literally ("the vacated socket keeps its mutated type"). The alternative is a true swap, where s takes the target's old type and the mutation is discarded.
- **A duplicate (D67 seating) can still take the computer's only bud site.** The bud-site preference was applied to migrating bonds only, as asked. The duplicate case the review found is unchanged. The same preference could be added to `findNewLocusSeat` if wanted.
- The bud-site preference counts bud sites by type only, not whether they are available (empty, with room).
- `push 8` and `growth 2`'s child identification: deferred to the build-plan session (above).

### 2026-11-27 (h) — A migrating junction swaps types; no bud-site preference (D83, corrects (g))

**Paul's decision D83:** "A mutated junction migrates: its bond moves to the nearest socket with room of any type (handedness order), which becomes the junction, swapping types with the vacated socket; the bond fails only if no socket has room." This settles the first Open item of (g) (true swap). It also strips (g)'s bud-site preference, which Paul did not approve: it was a special case. No constant was added or changed.

**The rule as built (`reseatMutatedJunctions`, `src/sim/Genome.cpp`; no draws).** A planned bond between X and Y whose socket s at X is no longer a junction moves its X end to the **first socket of X with room** in the search around the clock from s, in the child's hand. Any type qualifies, the bud site included. Room is the (e)/(g) check, unchanged. **Types swap:** the socket it takes becomes a junction, and s takes that socket's old type. The mutation drawn at s is discarded, and X's multiset of socket types is the one it had before the mutation. With no socket with room the bond fails and no type changes, as before. `GenomeCopyReport::budSitesSpared` and `budSitesTaken` are removed.

**2,000 gen-0 bud copies (`hand 5`), (g) → (h):** socket-type flips 2,477 → 2,477; bonds migrated 747 → 747; bonds failed 0 → 0; plans with a step that can never be placed 2 → 2 (0 with a failed bond); added loci without room 0 → 0; **children with no bud site 76 → 84**. A seed-by-seed probe (outside the repo, both rules on the same 2,000 copies) explains the 8. Each of them has one migrated bond, and its own bud site mutated away. Under (g), the junction that mutated had mutated to a bud site, and the vacated socket kept that type, so the child still had a bud site. The swap discards that mutation. In 219 copies the child has one bud site fewer than under (g), for the same reason. No child loses a bud site to a migration: a migration that takes a bud site moves it to the vacated socket. (Under (g) the only bud site was passed over 4 times and taken 0 times, so no child differs on that count.) `socket 3` at default rates: 140 migrated, 0 failed, as in (g).

**Tests:**
- `socket 3`, loop, torpedo, bridge and search-reach sections: the types after the move are `swappedTypes(before, s, c)`: c is J, s has c's old type, and every other socket is unchanged. C's multiset equals the one before the mutation. The torpedo and bridge cases now mutate the junction to a flagellum, so the swap is visible (a vent comes back to s). Under (g) they asserted that s kept its mutated type.
- `socket 3`, bud-site sections: these replace the two preference sections. Torpedo cases: the only bud site on 6 (right) or 1 (left), a second bud site on 2, and s itself mutated to a bud site. Each time the first socket with room is taken, whatever its type. The bud site moves to s, and the cell's bud-site count is what it was before the mutation. star({0, 2, 5}) with the only bud site on 7: the bud site is taken and 0 becomes the bud site.
- `socket 3`, copy section: new check. In copies where every type flip moved a bond (one flip per migration, no locus or axon gained or lost; 35 of 400), every cell has the germ's multiset of types.

**Changed assertions:**
- `socket 2` (flip rate and odds): no socket that holds a bond end in the germ or the copy is counted (57,246 left out), moved or not. Under (g) only migration targets were left out. Since the swap, the vacated socket shows the taken socket's old type, not its draw (usually a vent: "from J" shares failed at 0.06 off 1/3). Leaving out every bond socket keeps the count unconditioned on the draw. The junctions counted are now the placenta's five, which hold no planned bond. Fraction 0.0302 (3,886 of 128,802); the bounds and the per-type share checks are unchanged.
- `socket 2` (draws last): the bud-site carve-out is gone, so `compared + preference == 300, compared >= 290` is back to `compared == 300`. The migration reads no type of its target. Added checks: equal `bondsReseated` and `bondsFailed` in both genomes. 300 of 300 compared.
- `hand 5`: the `budSitesTaken == 0` check is removed with the counter. The printout carries (g)'s 76.

**Full suite (build3):** 195 test cases, 496,992 assertions; 194 pass, **1 fails: `push 8`** (known, Q20; unchanged). `hand 1`: 284 compared, 111 with a migrated bond (as in (g)). The headless smoke passes (seed 42, 120 frames, checksum 107814).

**Open (Paul):**
- A duplicate (D67 seating) can still take the computer's only bud site (unchanged from (g)). With the preference stripped there is no special case anywhere. Whether D67 seating should also swap types is not decided.
- When a migration's target socket also mutated in the same copy, the swap moves that drawn type to s. The swap uses the types after the draws, which is the only state the rule sees.

### 2026-11-27 (i) — Gen-0 is the kite (D79, D80, D81, D85); every bone held; built from its genome (D59, factory path)

**Paul's decisions D79, D80, D81, D85.** No protected constant was added or changed, and no new tunable constant, threshold or special case. The diagonal length is derived geometry (side × √2).

**1. The kite (`gen0KiteGenome`, `src/sim/StemBinding.*`).** Gen-0 is authored as a Genome:
- **Cells** (locus id = node id, in build order): M 1, A 2, P 3, C 4. The body frame's forward is the mouth: M north, P west, C east, A south. Id 0 means "no cell" throughout the body code (free tips, no computer, no impulse), so the locus ids start at 1: the build order [1, 2, 3, 4] is the loci 0..3 of D85 in order. The torpedo's ids were P 1, M 2, C 3, A 4.
- **Wiring (D81):** one axon each way per pair, so 12 axons, each a bone along its source socket's direction (`hubSocketAngleRad`).
  - Four sides at `nominalBoneLength(kWorldCellSize)` = 1.26.
  - Two diagonals, M–A and P–C, at side × √2 = 1.78.
  - The sides are muscles (as the torpedo's chain bones were); the diagonals are passive.
- **Sockets and types:**

  | Cell | Types (0–7) | Neighbours |
  |---|---|---|
  | M | V V V J J J V V | C 3, A 4, P 5 |
  | A | J J V V F V V J | M 0, C 1, flagellum 4, P 7 |
  | P | V J J J V V V V | M 1, C 2, A 3 |
  | C | V V B V V J J J | bud site 2 (`kComputerBudSiteSocketSeed`), A 5, P 6, M 7 |

- **Build order (D85):** M, A, P, C.

**2. The factory (`assembleOrganismFromGenome`; `makeCamperOrganism` calls it).** One cell per locus, carrying its genes and socket types (`buildCell`), and one axon per axon gene (`buildAxon`: its genes, bone and sockets). It also takes the build order and the factory genes.
- **The build plan's records** (`assemblyPlanFromGenome`) come from the build step's own attach rule (`planBuildAttach`), which is now shared with `planNextStep` (same arithmetic; `planNextStep` calls it):
  - M is the root;
  - A hangs off M by the diagonal, its only built neighbour;
  - P hangs off M at M 5, and C off M at M 3 (ties between equal sides go to the first in genome order);
  - the other three bonds close as loops.
- **Spawn:** the existing gen-0 spawn jitters those three records: 3 records × 3 draws, the same draw count as the torpedo's three chain records. Every other bone is the straight line between its cells (`seatAxonBonesFromAssembly`; a derived bone now keeps its own muscle flag, which is false for a fresh axon as before). The sockets are seated by the gen-0 batch rule, which reproduces the genome's map (tested).
- **Seeds**, as today: the register seeds use the typed routing (the mouth now reaches C, P and A directly; P and A push to C; the computer's hungry/full pair). `seedGen0CellGenes` now starts from the socket types the cell was built with: the kite's genome, or all vents for a body made without a genome. A bonded socket is a junction and the computer's socket 2 is its bud site, as before, so the actuator keeps its flagellum. The flagellum's drive is 0. Handedness right, taste seed, starting stores and placenta/cord seeds as before.

**3. Every bone held (D79): engine `LoopBone`.**
- **Bone solve:** the bones that close a loop over the kinematic tree are held at their rest length. They are a second set of distance constraints (`BoneDistanceConstraintParams::loops`), swept after the tree's edges in the same sweep, and each is a capsule like a tree edge (`BodyCollisionParams::loopBones`, `ArticulatedStepParams::loopBones`). The sim passes every non-tree pair edge (`heldLoopBones`, `OrganismKinematics.cpp`) to the body step, the stroke's re-solve and static FK.
- **Colliders:** the cross-body pass, growth placement and the viewer take bone capsules from every pair edge (`bonePairs`, `collectBoneSegments`), not only the tree's. An open end at a dead cell is the bone itself (`openBoneEndSegment`).
- **Unchanged:** a body with no loop is solved as before, since the tree sweep's arithmetic is unchanged.

**4. Bones pass over each other (D80, `CollisionRules.hpp`).** Within one organism two bones never respond; they still respond to every cell but their own two ends and to everything of other bodies. The kite's diagonals cross at its centre.

**5. The stroke's turn.** The yaw kick of a stroke is now the torque of the impulse about the root (lever × impulse). Before, only the impulse's part lateral to the effector's tree edge counted. On the torpedo that edge lay along the lever, so the two were equal. On the kite the actuator's tree edge is a side, 45° off the mouth–actuator line the stroke is aimed along, so every straight stroke would have turned the body. The stroke itself (impulse, aim, carve) is unchanged.

**Measurements (build3; probes in the scratchpad).**
- **Shape:** in the clean room (fed, still water, 3,000 ticks) every pair is at its rest length within 1.4e-6, sampled every 100 ticks (`kite 2`). The exact kite: side 1.26, diagonal 1.78, corners at (±0.891, −0.891) and (0, −1.782) from M.
- **Bud copies:** 2,000 gen-0 bud copies (`hand 5`, forced start, placenta known at socket 2):

  | | torpedo, (h) | kite |
  |---|---|---|
  | Socket-type flips | 2,477 | 2,440 |
  | Bonds re-seated | 747 | 709 |
  | Bonds failed (copies) | 0 | 2 (2) |
  | Plans with a step that can never be placed | 2 | **2,000** |
  | … of which on the placenta's spot | 0 | 1,951 |
  | Loci added (copies) | 108 | **37** (all insertions) |
  | Children with no bud site | 84 | 70 |
  | Hand flips | 54 | 54 |

- **Headless seed 42, 6,000 ticks (`--headless --debug 1000`).** Pop / campers / degraded:
  - 60/60/0 at 0.25 days; 60/59/0 at 0.5 to 1.0; 60/58/0 at 1.25 to 2.0;
  - 51/48/2 at 2.25; 37/35/0 at 2.5 to 3.0; 37/34/0 at 3.25.
  - Births 0, buds started 0, build steps 0, sacs 0, grafts 1, internal docks 0.
  - World audit drift 0 every tick; reproduction pass drift 0.
  - 61.4 s wall, **10.2 ms per tick** (world probe: 9.8). The (g) and (h) runs took about 52 s; those were other runs, not a controlled before/after.

**Why no kite child is born (found here; for Paul).**
- **The placenta sits on the child's P.** The cord leaves C's socket 2, and the first-built cell (M) hangs off the placenta one bone further along the cord. The child is planned in the parent's frame, so its P (at M 5) lands **0.96 from the placenta**, under a diameter (1.2). The P step waits for good: in `kite 4`, M and A are built, then P is blocked. This is a cell-on-cell overlap, so it would happen whether or not loop bones are held.
- **Other bud sites fail too** (probe: the kite's computer given a mutant bud site, exact copy):
  - sockets 0 and 4 have no room for a placenta;
  - socket 1 puts the placenta on P's spot, and socket 2 puts it 0.96 from P: P is blocked either way;
  - socket 3 blocks A: the placenta's straight, now held, feed bone to A passes 0.56 from the child's M.
- **Held bones cross cells.** Every bone is held and solid against cells, so the placenta's feed bones (straight from the placenta to every cell it builds) and a duplicate's straight bones run across cells. **Every duplication of a kite cell is lost** (`hand 2`): wherever it is seated, one of its three held bones crosses a cell of the diamond. Only insertions add loci (37 of 2,000 copies; was 108).
- **D85 / Q20 cannot be checked yet.** `push 8` fails at "no birth": the sac is at tick 1, the placenta at 2, and the bud waits at P. Whether building the computer last stops the nested bud cannot be verified until a bud completes.

**What D59 still needs** (gen-0 is built by the factory from its genome, not by the birth path):
- **Placement core:** a build step without a placenta. Split `tryBuildStep` / `planNextStep` into:
  - the placement core: the attach rule (now shared: `planBuildAttach`), the room check (`newCellClear`) and the plan axons between built cells;
  - the placenta's own parts: feed and return axons, plan sockets, step cost and starting store from the placenta, bud bookkeeping.
  Gen-0 would run the core from a root cell at the spawn point, with the world paying (as the D55 endowment does now).
- **Room (D63):** the factory lays the body out along its tree at rest and checks nothing. For the kite no check would fail at rest.
- **Seating (D67):** gen-0 sockets come from the batch rule (`seatAxonSocketsFromAssembly`), which gives the genome's map. They do not come from the genome's own sockets via the copy's seating.
- **Jitter:** gen-0 jitter is the spawn jitter of the three build-plan bones, with the other bones re-derived as straight lines. It is not the genome copy's per-axon jitter. A per-axon jitter would make the held diamond inconsistent (six held lengths for four cells).
- **Seeds:** the per-cell gene seeds (registers, taste, fuel weight) are still applied to the built body (`seedGen0CellGenes`), not authored in the genome.

**Tests.**

New `tests/unit/test_gen0_kite.cpp` (`[kite]`, 4 cases, all pass):
- `kite 1`: the genome's and the spawned body's loci, ids, 12 axons (one per direction), socket map, socket types (flagellum, bud site), bones and muscles; build order; the flagellum's and bud site's drives 0.
- `kite 2`: the exact diamond. Spawned and fed for 3,000 ticks: every pair at its rest length within `kContactTouchTolerance`, the rest lengths within one jitter of 1.26 / 1.78, and the body moves.
- `kite 3`: the body's prepared colliders.
  - 0 bone–bone pairs, 12 bone–cell pairs (each bone against the two cells it does not end on), 6 cell–cell pairs.
  - The two diagonals do overlap geometrically (1 crossing pair).
  - Nothing to correct at rest.
  - Every bone responds to another body's cell.
- `kite 4`: build order M, A, P, C, the computer last; the three plan records (M→A at M 4, 1.78; M→P at M 5; M→C at M 3). In gestation M is built first, then A. It prints where the factory stops: 2 of 4 built, blocked, planned P 0.964 from the placenta.

**Changed assertions and fixtures** (each encoded the torpedo, its ids or its loop-free bones):
- **Socket maps and types:**
  - `push 11`: the kite's socket table; the P→C and A→C drives on P 2 and A 1; the hub's hungry template on 5, 6, 7.
  - `push 11` (new end): the "nearest free" case uses a bone along C 7, so it takes 0. The kite's C 0 is free, so the old bone along 0 tested nothing.
  - `hand 4`: the kite's table; the left hand seats the same table, since every kite neighbour lies on its own socket and no tie arises (the tie rule is still tested above it).
  - `socket 1`: the kite's types (flagellum included) and the placenta's feed sockets 2, 3, 4, 1 (loci M, A, P, C). `socket 6`: the same feed sockets.
  - `socket 3`: the migration cases use C's junction to P (6). Right takes 4, left 0; the bud-site cases are re-cast on 6.
- **Shape:**
  - `spawn pose` (both cases): the kite check `requireKite` replaces `requireStraightTorpedo`. Every pair is held at its rest length; the sides and diagonals are within jitter of nominal; the diamond holds in the body frame; the three plan records point along M 4, 5, 3 at every heading (the torpedo's records pointed forward, 0).
  - `camp birth layout` (`test_kinematics`): spread = √2 × bone with the actuator straight behind the mouth (was > 2.5).
  - `axon bones 1`: the tree is 3 of the 4 sides and the diagonals are never in it. The muscle flags are checked by side and diagonal (was "tree pairs = muscle pairs"). Every bone end sits in its nearest socket. A derived pair's two axons agree within 1e-5, since they are composed separately; the recorded pairs are exact as before. The bit-identical trace was re-recorded, and the test now prints it in hex.
  - `axon bones 3`: the twins' lengths average to the pair's (L0 ± 0.3; were 1.6 and 1.0). The held diamond cannot reach a P–M mean that disagrees with the other five bones. The mean formula is checked as before.
  - `axon bones 4`: the stick's expected direction uses the M→P bone's own turn (was π); the tree size is 3.
  - `budding 0`: 8 muscle axons (four sides, both ways; was the chain's 6).
- **Node order** (the first live cell is now A, not P):
  - `continuity 4` (root re-chosen by the rule) and `deletion 4`: the new root is A, the first live node of M, A, P, C.
  - `continuity 5`: counts that every live muscle joint of the tree gets a command, instead of naming the torpedo's C–A bone. Which sides form the tree depends on jittered lengths.
  - `I5`: takes the perceptor explicitly. It took the first cell, which was the torpedo's P; the kite's first is M, whose upkeep includes its stochastic register and taste costs.
  - `plumbing` (food every tick, pulsed): the cell filter assumed ids ordered P ≤ M ≤ C ≤ A. It now matches the four ids.
- **Loop bones now held:**
  - `HGT graft` (dock rate): `stubs == 6` (was 4). Every bone is held, so the ghost's long-range stubs run straight to the toucher.
  - `HGT graft` (cord stub re-dock): the push helper now drives the axon of the given direction first. The kite's first joining axon in either direction is the mouth's, whose store is nearly empty.
  - `deletion 5` and `deletion 6`: the foreign cell sits on the outer side of the M→P stick. The kite's other sticks to P lie inside the diamond.
  - `budding 4` (two computers): the dual-computer fixture keeps its arms only. Its long-range wires are now held straight across its hub, so neither computer had room for a placenta.
- **Other:**
  - `HGT graft` (still reproduces): `campSpawnMorphologyValid`, the legacy torpedo/hub-arm shape check, which has not been on the birth path since budding v1, is replaced by a forced bud start on the grafted body.
  - `steric 9`: two bones of one body sharing no cell no longer respond (D80); the kite's diagonals are added as a case.
  - Renamed (no assertion changed): `deletion 3`, `steric 4`, `muscle bundle 2`.

**Full suite (build3):** 199 test cases, 523,817 assertions; 184 pass, 15 fail. None was changed to pass.
- **14 fail because no kite bud completes** (above): `budding 0`, `budding 3`, `budding 4`, `budding 5`, `budding 6`, `spawn pose` (budded child), `steric 6`, `continuity 1`, `continuity 2`, `push 8`, `push 10`, `growth 2`, `growth 4` (build-step section), `socket 6`. Each stops at `tryBuildStep` returning false or at "no birth".
- **`hand 5`** fails on the numbers in the table: added loci 37 < 50; 1,951 blocked plans on the placenta's spot; 1,998 blocked plans without a failed bond; 2 failed bonds.

Both smoke tests pass (checksum 107814).

**Open (Paul):**
- **Where the child's first cell faces.** No gen-0 bud socket lets a kite child be built (above). Options include: a different bud site or cord seed; the child built in a frame turned so the placenta sits at its first cell's front socket (but see the next item); a different build order; a cord-length seed.
- **Which bones are solid against cells.** With every bone held and solid against cells (D79, D80), the placenta's straight feed bones and a duplicate's long bones cross cells. All kite duplications are lost, and a turned child would still have its feed bone to A cross M. Should feed axons be bones? Should a loop bone be solid against cells of its own body?
- **The stroke's torque** (item 5): a physics change, made so a straight stroke does not spin the kite.
- **Muscles:** the sides are muscles and the diagonals passive. The rigid diamond leaves the muscles nothing to bend, so contraction is the later work.
- **Locus ids** are 1–4 rather than 0–3 (id 0 is "no cell").
- **Viewer:** the kite is drawn as cells and bones; the torpedo/hub-arm muscle overlay (`organismUsesCampSkeletonVisual`) does not apply to it.

### 2026-11-27 (j) — The child grows back from its mouth (D88); the placenta feeds only its mouth (D89)

**Paul's decisions D88 and D89.** No protected constant was added or changed, and no new tunable constant, threshold or special case. Nothing branches on a cell type.

**1. The child's frame (D88, `childFrameTurn`, `src/sim/OrganismParthenogenesis.cpp`).**
- The rule: the child's frame is the parent's link frame turned by the cord's bone direction + π. The first cell of the build order hangs off the placenta along the cord, so the child's north (turn 0, its first cell's socket 0: the mouth on the kite) points from that cell back to the placenta, and the body grows away from the placenta and the parent. One geometric rule from the cord, no gene.
- **Build steps** (`planNextStep`, `tryBuildStep`): a cell placed off a built cell goes along the genome's turn plus the child's frame. Every plan axon's bone in the parent's body is the genome's turn plus the child's frame, so the parent's articulated solver and loop bones hold the child as the genome wrote it.
- **The first cell's socket facing the placenta.** The feed axon's end at the first cell is seated in the free socket nearest the bone *in the child's frame*: socket 0 on the kite's M (a vent; an axon carries flow whatever the socket's type, D71, so M's socket types are unchanged).
- **A cell's socket frame** (`SkeletonNode::socketFrameTurn`, new field, not a gene). A child's cell in the parent's body (gestation, or a colony after a failed cut) carries the child's frame turn, so its socket k points at k × 45° plus that turn. It is used wherever a socket is turned into a direction:
  - the growth spot of a socket (`socketGrowthSpot`: sacs, a placenta's room, `push` into a bud site);
  - the cord's bone (`placeBudAt`), and the placenta, which takes its hub's socket frame;
  - the seating of a new axon end (`seatEnd`, `AxonBones.cpp`).

  It is 0 for every other cell, so gen-0 bodies are unchanged. Without it a colony child's computer judged its bud site in the parent's frame and had no room (`budding 6`).
- **Birth** (`makeChild`): the child's link frame is the parent's (jittered heading, as before) turned by the child's frame. Its axons' bones go back to the genome's own turns (the nearest gene on the same ends within `kBoneAngleSnapRad`, the existing float round-trip tolerance, so no drift). Its cells' socket frames are 0. The newborn faces where the placenta was.
- **The planned layout** (`plannedLayout` with the placenta known): the placenta is one nominal bone due north of the first-built cell in the genome's frame, whatever the hub socket. It was one bone back along the cord in the parent's frame.

**2. The placenta feeds only the child's first cell (D89).**
- **One feed axon:** placenta → the first cell of the build order (the cell it attaches to), whatever its type, carrying the placenta's feed-axon genes. It is that cell's bone to the bud. There is no return axon, and no feed or return axon to any other cell. The +16 per build step for those axons is gone: a step costs one step cost per thing placed (the cell, its bone, each axon), as before. For the kite: M 24, A 32, P 48, C 64 (they were 32, 48, 64, 80).
- **Planned sockets** (`PlacentaSockets`, `plannedPlacentaSockets`): the cord's end and one feed socket. They are read in the placenta's frame, along the cord, and the layout is no longer needed. `BudState::placentaFeedSocket` replaces the per-locus `placentaSockets`.
- **Gen-0 seed** (`seedGen0FruitingGenes`): junctions on the cord (6) and the feed (2), and the computer's hungry drive (1.0) on the feed only. Every other socket is a vent; nothing else is driven.

**Measurements (build3; probes in the scratchpad).**

**2,000 gen-0 bud copies (`hand 5`; forced start, placenta known at socket 2, static gestation with every step's store):**

| | (i) | (j) |
|---|---|---|
| Plans completed | 0 | **1,919** |
| Plans with a step that can never be placed | 2,000 | **81** |
| … first cell A (build order transposed M↔A) | – | 57 of 57: north of A is inside the kite, the placenta lands 0.52 from M |
| … M first, order unchanged | – | 23: a jittered loop puts a cell under a diameter from another (e.g. C placed off A by the A–C bone lands 1.198 from M) |
| … other | – | 1 |
| Bonds re-seated / failed | 709 / 2 | 709 / 0 |
| Socket-type flips | 2,440 | 2,441 |
| Loci added | 37, all insertions | **30**: 29 insertions, 1 with two or more axons, which is a duplication or an insertion that later gained an axon |
| Duplications seated, direct (each locus × 200 seeds, placenta in the layout) | – | **0 of 800** (insertions 600 of 800) |
| Children with no bud site | 70 | 70 |

Of the 1,919 completed plans, 1,831 are born (first clean cut), 88 are not viable, and 1,268 have 4 cells and 12 axons.
- **The born diamond is not exact.** The copy jitters every axon's bone on its own, so the six held bones of four cells disagree.
  - At birth from the static build, the worst bone error has a mean of 0.042 and a worst of 0.12.
  - After 400 ticks of the child's own body step (300 children), the mean is 0.014 and the worst 0.058; 168 of 300 are over 0.01. The closest cell pair is 1.200.

**Duplicated cells are still lost.** The loss happens in the genome copy's seating, not in gestation: a duplicate's own held straight bones to its source's other neighbours cross a cell of the diamond wherever it is seated. The feed bones were never in the copy's layout (only the first cell's feed was). D89 removes the feed bones that crossed child cells in gestation, but no duplicate reaches gestation.

**D85, the nested bud (probe `push8probe`, push 8's clean room).** `push 8` still fails at "no birth", for a new reason:
- **Fixture as in the test** (the bud computer's starting store gene 20,000, entropy on): M, A and P are built within about 10 ticks. The placenta then saves 20,064 for the C step, about 400 ticks. Meanwhile A and P, fed only by M, starve and are deleted: M's gen-0 routing sends them about 2 bytes a tick each (drive 0.17), under their upkeep. There were 10 buds, 18 bud-cell losses and 0 births in 6,000 ticks.
- **Same room, exact copy, starting store gene 2,000 or 200** (mutant values, probe only):
  - births at tick 63 and tick 20;
  - C is built last and the child released in the same pass;
  - no sac or bud ever on a bud cell or placenta (0 nested ticks);
  - drift 0.

  So D85 holds: building the computer last stops the nested bud.

**Headless seed 42, 6,000 ticks (`--headless --debug 1000`; world probe with the pass reports summed).** Pop / campers / degraded:
- 60/60/0 at 0.25 days; 60/59/0 at 0.5 to 2.0;
- 51/50/0 at 2.25; 37/36/0 at 2.5 to 3.25.
- Births 0, buds 0, sacs 0, build steps 0 (0 blocked), grafts 0, internal docks 0. Gen-0 does not drive its bud site, so nothing in this change runs here.
- World audit drift 0 every tick; reproduction-pass and disposal drift 0.
- 57.2 s wall, **9.5 ms per tick** (app: 61.8 s).
- (i) reported 58 campers from 1.25 days, 2 degraded at 2.25, and 1 graft. With the two bud-free paths this change touches reverted (`seatEnd`, `socketGrowthSpot`), the run is identical to the one above, so the difference does not come from them. Its cause was not identified.

**Tests.** Full suite (build3): 204 test cases, 520,242 assertions; 198 pass, 6 fail. (i) reported 199 cases, 184 passing and 15 failing; the new case is `kite 5`. Smoke passes (checksum 107814).
- **Resolved (9 of the 14 kite gestation failures):** `budding 0`, `budding 3`, `budding 4`, `budding 5`, `budding 6`, `steric 6`, `continuity 2`, `push 10`, `growth 4`.
- **Still failing, each on the next real blocker:**
  - `push 8`, `growth 2`, `socket 6`: no birth. A and P starve in gestation while the placenta saves for C's 20,000 starting store (above).
  - `spawn pose` (budded child): the newborn is not an exact diamond. The copy's per-axon jitter over-constrains six held bones of four cells, e.g. M–A at 1.758 for a rest of 1.813.
  - `continuity 1`: the same, worst bone error 0.020 to 0.022 after 400 ticks (asserted < 0.01).
  - `hand 5`: loci added 30 (asserted > 50), 57 plans on the placenta (asserted 0: the A-first orders), 81 blocked plans without a failed bond (asserted < 28).

New `kite 5` (`[kite][budding][fruiting][growth]`, passes): an exact copy, forced start, every step's store.
- **M:** one nominal bone from the placenta. Its feed axon sits in placenta 2 and M 0, and M's socket 0 points at the placenta. No return axon.
- **The child in its frame:** north from M to the placenta. A is at (0, −1.764), P at (−0.897, −0.897) and C at (0.904, −0.904), each within one jitter of the kite. Every cell is farther from the placenta and from the parent's computer than M is. The child's north is the cord's direction + π.
- **The placenta:** exactly one feed axon (into the first-built cell), no return, two axons in all (cord, feed). Its seed types are V V J V V V J V, with the hungry drive on 2 only.
- **Born:** 4 cells and 12 axons. The socket map and types are the kite's, and every socket frame is 0. Every axon's bone equals a gene of the genome exactly. The diamond is held within the touch tolerance (worst 4.8e-7). The forward points from the child's centre through its mouth, and back along the cord.

**Changed assertions and fixtures** (none was changed to pass; each one encoded the per-cell feed, the parent's frame, or a fixture the kite cannot hold):
- **Placenta seed and sockets:**
  - `socket 1`: the plan's feed is one socket (2), and the seed types are V V J V V V J V with the hungry drive on 2 only. It was feed sockets {2, 3, 4, 1} for M, A, P, C, types V J J J J V J V, and drives on 1 to 4.
  - `budding 0` (gen-0 factory seeds): the same types and drives.
  - `socket 6`: renamed.
    - Only the first cell has a feed axon, at the plan's socket, with no return axon; there is no placenta axon to any later cell.
    - "Fed" now means any axon into the cell carried bytes. It was the placenta's feed axon to each cell.
    - The empty-junction check applies before the first cell is built (`nextStep == 0`). A first cell that was built and died leaves its feed as a stick until pruned.
- **The child's frame:**
  - `hand 5`: where a blocked step would go is computed in the child's frame (the cord + π). It was the parent's frame, so `blockedOnPlacenta` counted the wrong spot.
- **Fixtures the kite cannot hold:**
  - `budding 0`, three mutant build orders now keep M first:
    - "entropy off": M, C, P, A (was the reverse, C, P, A, M);
    - "hand-mutated": M, C, A, P (was C, A, P, M);
    - "a child's own bud": M, P, C, A (was A, P, C, M).

    Under D88 a first cell that is not at the kite's north puts the placenta inside the child (see the open question below).
  - `budding 0` ("a child's own bud"): the mutant second bud site and exit-socket gene are on C 3 (was 6). The kite's C 6 holds the bond to P, so it is never empty, and the test asserts the child's cord at 3.
  - `budding 6` (a colony's parent computer fruits again): the fixture also sets the body's cord gene to 2 × nominal. With the first placenta on C 2, every other socket of the kite's C is 0.96 from M, A or that placenta at the nominal cord.
  - `spawn pose`: `requireKite` takes the number of non-kite pairs. The parent carrying a complete bud has 8 (cord, feed, the child's 6); this line was never reached before.
- **Strengthened:** `kite 4` asserts that all four cells are built and nothing is blocked (it printed where the factory stopped).

**Open (Paul):**
- **A first cell that is not the mouth.** North-to-placenta works for the kite with M first. For any other first cell (57 of 2,000 copies transpose M and A), the placenta lands inside the child. One geometric generalisation would turn the frame so that the direction from the planned body's centre to the first cell points at the placenta. For the kite with M first that is exactly D88.
- **Starvation in gestation (D89).** With gen-0 routing seeds, M passes about 1/6 of its drive to each of A and P, under their upkeep, so they live only until C is built. The C step's need is its starting-store gene: the gen-0 seed is 172,737, and the fixtures use 20,000. Is that for evolution to fix (M's routing, C's store gene), or should the fixtures use a smaller C store?
- **Copy jitter on a held loop.** The copy jitters each axon's bone independently, so a born kite cannot hold all six bones (mean error 0.014 after relaxation). This is what fails `spawn pose` and `continuity 1`. Options include jittering the plan's tree bones and deriving the loop bones (as the gen-0 spawn does), or accepting the compromise and changing the tolerances.
- **Jittered loops block placement.** 23 M-first plans with an unchanged order are blocked: a cell placed off its shortest edge lands under a diameter from another.
- **A colony's genome mixes two frames.** A colony's child half keeps its turned bones and child-frame sockets, so a genome read off the whole colony (`extractGenome`) has the child's bones in the parent's frame with sockets in the child's.


### 2026-11-27 (k) — Ligation is head-to-tail and origin-blind; the joined string inherits from its larger part (D75a)

*Built in a separate copy of the tree by a parallel agent and merged by the integrator.*
**Rule as built.** Ligation is head to tail only, and origin does not matter (energon is energon):
free strings of any two origins join. The joined string takes its origin from the part with more
bytes, and with it that part's decay rate (`energonWetTtlScaleForBlob`, entropy gating)
and mouth stickiness (`isMouthStickyFoodBlob`), since all three are functions of origin only. On
a tie in byte count the lower id's origin wins (the lower id is also the survivor's id, so the
tie rule is order independent). TTL is the longer of the two. No new constants.

**What changed in the code** (`src/sim/Energon.{hpp,cpp}`, `ligateTouchingStrings`):
- Removed the same-origin requirement on a ligation partner.
- After a join, `joined.origin` is set from the larger part (tie: lower id).
- Head to tail only was already the D75 behaviour (a head is only matched against tails, and a
  tail against heads); unchanged, now pinned by a stronger test.
- Header comment updated.

**Numbers** (probe replicating the seed-42 headless session, 6,000 ticks, built against this
copy's libs; probe source in the scratchpad, not in the repo):
- Cumulative joins: 1,419 before (D75), 1,491 after (D75a), +72 (+5.1%).
- Energy audit drift: 0 at every 1,000-tick checkpoint, worst |drift| 0, both runs.
- Live origins in this world are only the world's food and Fragment (Fragment from bite snips
  and death release); at tick 6000 the field holds 1,508 food and 11 Fragment strings (before: 1,510
  and 5). Signal, Waste and Cloaca have no producer in live code.

**Tests** (`tests/unit/test_energon_ligation.cpp`):
- Changed assertion: "ligation 2" section "strings of different origin do not join" (expected 0
  joins) is removed; D75a reverses that rule. Replaced by "ligation 10".
- Helpers: `randomScatter` now also draws origins (from a separate RNG stream, so geometry is the
  same as before); `snapshot` now includes origin. Tests 6 (ledger) and 7 (reverse order) thereby
  run over mixed origins; their assertions are unchanged.
- New: 9 head to tail only, even when a head-head (0.1 pitch) or tail-tail (0.1 pitch) contact is
  closer than the head-tail one (0.5 pitch); 10 all 25 origin pairs join; 11 origin and decay
  scale from the larger part in all four (larger first/second x lower/higher id) layouts, TTL the
  longer even when it is the smaller part's, the tie takes the lower id's origin in both
  geometries, and a larger sticky food part makes a Waste+food string food; 12 four
  random shuffles of a 300-string mixed scatter give the same joins and strings (origins
  included) over six ticks, and at least one survivor changed origin.
- `[ligation]`: 12 test cases, 474 assertions, all pass. Against the D75 library, tests 10, 11
  and 12 fail (they tell the two rules apart); 9 passes, since D75 was already head to tail.
- Full suite: 203 cases, 188 passed, 15 failed (22 assertions). The same test binary linked
  against the D75 sim library fails the same 15 non-ligation cases with the same assertion
  counts (budding 0/3/4/5/6, continuity 1/2, growth 2/4, socket 6, spawn pose, steric 6,
  push 10, plus the known hand 5 and push 8). No new failures.

**For Paul.** One unreachable edge: a Cloaca string's decay band is read from its byte 0. If a
larger Cloaca part were the head part, the joined string would read its band from the other
part's byte 0. No live code produces Cloaca strings today, so this cannot happen now; if Cloaca
comes back, decide whether the band should travel with the part.


### 2026-11-27 (l) — Loose axons re-dock rarely, only into a free junction with room; autapses (D76)

*Built in a separate copy of the tree by a parallel agent and merged by the integrator.*
**Settled by Paul (D76).** No constant was added or changed.

**What was there.** The dock pass (`tickHgtDockPass`, `OrganismHgt.cpp`) already had an internal dock: an open end whose tip touched another live cell of its own body docked at `kAxonDockRate` (= `kMisalignmentRate` = `kEntropyRate`, 0.03), into any socket (`reseatAxonEndSocket`: the neighbour's socket for a twin, else the nearest free one whatever its type), with no room check. It paid `kHgtInsertionCostBytes` from the touched cell and kept the free stick's bone genes (rest length and direction), so the new edge was not where the cells were. D76 replaces that path. Grafts are unchanged.

**The rule as built** (`OrganismHgt.cpp`, comment in `OrganismHgt.hpp`):
- Candidate as before: the touching live cell nearest the open end's tip (tip region = last `kAxonDockTipFraction` of the open segment); never the axon's own live cell.
- Own-body candidate: one draw per open end per tick on the existing keyed stream (`kChaosSaltHgtDock`, keyed by organism and axon id) at `kEntropyRate` (was `kAxonDockRate`, same value, so the first draw is unchanged). When it fires, a second draw on the same stream at `kEntropyRate`: if it fires the target is the axon's own live cell (an autapse), else the touched cell. The second draw is made only when the first fires, so no other draw in the world moves.
- Socket: the free junction of the target nearest the direction from the target to the tip (in the target's link frame), ties by the organism's hand (`nearestFreeSocket`, D67). Free = type `Junction` and `socketEmpty` (no axon end of the body in it). Vents, bud sites and flagella never take a bond.
- Room (non-autapse): the new bone's capsule (live cell to target, `kBoneColliderRadius`) may overlap, deeper than `kContactTouchTolerance`, no collider of the body the response rules make solid against it: every other cell of the body, dead ones still in it included (bones of one body never respond to each other, D80; free sticks touch nothing of their own body, D55). This is the bone half of the D63 growth-room rule (`growthSpotClear`); no cell is placed, so the cell half does not apply. Cells on one spot (no direction) are no room. An autapse adds no bone in space, so its room is the free junction alone.
- No socket or no room: nothing happens, nothing is paid (`redockNoRoom`).
- Cost: as the existing dock path, the target pays `kHgtInsertionCostBytes` (D55), held by the axon as structural mass. An autapse is paid by the live cell itself. Unpaid: nothing happens.
- Bone: the new bond's bone is seated where its cells are now (`seatAxonBone` on the docked copy: rest length = the cells' current distance, direction measured, passive; for a twin the pair's mean bone, which the bone solve already holds the cells at). Chosen because a graft seats its bone from where the cells actually are (D63, 2026-11-27: its direction measured, its cell placed at the rest length), and a re-dock moves no cell, so the only bone that agrees with the positions is the measured one; the old path kept the stick's gene and would have pulled the cells to it.
- Autapse: src = dst = the live cell; the live end keeps its socket, the docked end takes the cell's free junction nearest the tip. The bone graph already skips self-loops, so it adds no edge and keeps its bone genes (inert). It is an ordinary wire: a drive on its socket pushes the cell's store round the loop, paying the hop's heat (ledger balances; tested).

**Telemetry.** `HgtDockPassReport` gains `autapses`, `redockEvents`, `redockNoRoom`, `internalCandidates` (`internalDocks` now counts re-docks, autapses included). `HgtDockPassOptions` gains `autapseRateOverride` (tests); `dockRateOverride` now overrides the re-dock rate too.

**World (seed 42, 6,000 ticks, the headless debug session's loop in a probe, scratchpad `redock/probe.cpp`):** pop / campers / degraded 60/59/0 at 1,500, 60/58/0 at 3,000, 37/35/0 at 4,500, 37/34/0 at 6,000. Dock candidates 2, grafts 1, **own-body contacts 0, re-dock events 0, re-docks 0, autapses 0**; 26,353 open-end-ticks (open ends with a live end, summed over ticks); worst world audit drift 0 (checked every tick). The baseline (the snapshot's dock pass in the same probe) gives the identical run (same counts, 0 internal docks). Seed 7: 22 candidates, 0 grafts, 0 own-body contacts, 0 re-docks, drift 0. A free stick points where its dead cell was, and the kite's cells sit a bone apart, so no stick's tip reaches another cell of its own body in these runs.

**Tests.** New `tests/unit/test_redock.cpp` (`[redock]`, 9 cases, 2,625 assertions, about 2 s): fixture = gen-0 kite at rest, P killed and deleted, M's stick M -> (P) turned along the M - A diagonal so its tip touches A (the only candidate). 1 fixture (one own-body contact; free junctions only with the M - A diagonal lost); 2 re-dock into A's free junction nearest the tip, insertion paid by A, bone = current distance and measured direction, passive, pair restored, energy and ledgers exact; 3 the full kite (no free junction) and A's free socket made a vent, bud site or flagellum: no re-dock, nothing paid; 4 a cell of the body across the new bone: no re-dock, nothing paid; moved clear: re-dock; 5 nearest free junction, tie by hand (right: clockwise, left: anticlockwise; different sockets); 6 autapse onto M's free junction, no new bone pair, bone genes kept, paid by M, pushes energy round the loop with ledgers exact; no free junction on M: no autapse; 7 rate: 188 re-docks in 6,000 contact ticks (expected 180, 4 sd bound); 8 autapse share: 616 of 20,000 re-docks (expected 600), and 76 autapses in 100,000 contact ticks at world rates (expected 90, sd 9.5); 9 same seed, same result over 400 ticks (first dock tick 12, once), energy, ledger and drift 0 every tick.

**Changed assertions** (`tests/unit/test_hgt_graft.cpp`, both encoded the old internal-dock rule):
- `HGT graft: a grafted or re-docked cord stub is an ordinary energy axon`, section `internal re-dock of a cord stub`: fixture only. The cells sat co-located (P and C at (50, 50), the dead actuator on the mouth), so the new C - M bone has no room under D76. Now C at (50, 50), P at (-50, 50), M at the origin, the dead actuator at (-1, -1) (on the line from C, beyond M). The mouth's free junction (its C socket; the C <-> M axons are removed by the test) takes C's first stub (A -> C, giving M -> C), so the mouth gets one mutant junction (its first empty vent) for C -> M. `autapseRateOverride = 0`. Assertions unchanged.
- `HGT graft: an internal re-dock can create a twin, which carries energy on its own`: fixture as above (P at (50, 50), C at (-50, 50), dead actuator at (-1, -1)); every mouth junction holds a bond, so the mouth gets two mutant junctions. `autapseRateOverride = 0`. Changed assertion: the two P -> M twins' sockets at M were `==` (a twin shared its neighbour's socket); now `!=`, and each is a junction (D76: a re-dock goes only into a free junction).
- No other assertion changed. `#include "sim/AxonBones.hpp"` added to that file (`socketEmpty`).

**Full suite:** 208 test cases (199 + the 9 new), 526,444 assertions; 193 pass, 15 fail. The snapshot (`wt/base`, built out of tree) fails the same 15 by name: budding 0, 3, 4, 5, 6; continuity 1, 2; growth 2, 4; hand 5; push 8, 10; socket 6; spawn pose (budded child); steric 6. No new failure, none fixed. `[hgt]` 26 cases pass.

**Open (Paul):**
- **Free means empty.** A junction whose bond's neighbour died still holds the live cell's own free sticks, so it is not free. In the gen-0 kite every junction holds a bond, so a gen-0 body has no free junction until a cell's type mutates (or bonds are lost otherwise): re-docks in gen-0 bodies cannot happen. Alternative: count a socket held only by the live cell's own open (dangling) axon ends as free. For Paul to decide.
- **Twins no longer share a socket when made by a re-dock** (they sit in separate free junctions). The push v2 sharing rule (`seatEnd`) still applies everywhere else.
- **Room for a bond between placed cells** is read as the bone half of the growth-room rule (above). The D72 loop-bond re-seat read it as "an empty junction" only. Both are interpretations.
- **Autapses** are now possible in the genome path (extraction copies them as self-loop axon genes; the builders already skip self-loops when seating bones). Not exercised in the world runs (0 autapses).
- **Old-rule cost.** The re-dock still pays `kHgtInsertionCostBytes` (the existing dock path booked it). The brief said "free unless the existing path books a cost"; it does.


### 2026-11-27 (m) — The perceptor's sense cone: a reshaped taste with heritable direction, width and range, paid per area (D94)

*Built in a separate copy of the tree by a parallel agent and merged by the integrator.*
**Built.** The perceptor is a reshaped taste sense. Each tick, at its own position, it reads the
energon within its cone's range and within the half-angle of the cone's direction. The reading
is `energonReceptorIntensity(range, bodyYaw + direction, halfAngle)`: weaker with distance,
saturating at one chomp, and no gradient or bearing beyond what the cone sampling gives.

- **The cone is fixed to the cell.** Its direction is a turn from the body's forward axis
  (`campLocomotionBodyYaw`; the cell has no rotation of its own), so a moving body sweeps it.
- **Kept from the D82 build:**
  - no gaze field and no "look where you feed" (the old cone was locked to the body axis; that
    is gone);
  - no activation gate (it senses every tick, with any store);
  - the type-blind upkeep call;
  - `perceptorLightWeight`;
  - night shortening of the range (`kPerceptDiurnalRadiusFloor`);
  - dry-land energon is sensed (taste reads dissolved energon only).

**Genes.** Three per-cell genes, in `LocusGenes` and `SkeletonNode`. Every cell carries them and
only the perceptor's capacity reads them.

| Gene | Meaning | Copy jitter | Guard |
|---|---|---|---|
| `senseConeDirection` | radians, signed turn from body forward | additive, like `boneAngle` | none; exact at rate 0 |
| `senseConeHalfAngle` | radians | multiplicative | clamped to [0, pi] |
| `senseConeRangeFactor` | cell sizes, like `tasteRadiusFactor` | multiplicative | >= 0 |

They are copied, extracted, built and seeded like the other per-cell genes (Genome.cpp:
`jitterLocusGenes`, `extractGenome`, `buildCell`, `seedGen0CellGenes`). The placenta's cell
carries them too (OrganismParthenogenesis.cpp, 3 lines).

The organism-level `senseRadiusFactor` is **removed**. Nothing else read it. It was deleted from:

- `OrganismGenes` and its extract/copy/apply in Genome.cpp;
- `Organism` and its `finalizeSpawn` jitter draw (Organism.cpp);
- the `StemBinding.cpp` and `OrganismFactories.cpp` assignments;
- the viewer and the tests.

**Cost.** `capacity::senseAreaCostPerTick(r, h) = kTasteBaseCostPerTick x (h / pi) x (r / r_taste_seed)^kTasteCostRadiusExponent`.
This is base x area / the taste seed disc's area. It is written in cell sizes; at
`cellSize = kWorldCellSize` it is the world-unit formula.

- `tasteCostPerTick(r)` is now `senseAreaCostPerTick(r, pi)`. Taste is unchanged.
- `senseCostPerTick(node)` returns the taste disc for M, C and stem cells, the cone for P, and
  0 for A. `stem::payUpkeep` calls it without looking at cell type.
- My D82 overload `tasteCostPerTick(r, seed)` and `perceptorSenseRadius` are gone.
  `senseConeRange(node, cellSize)` replaces the latter.

**Gen-0 seeds** (derived, no new constants):

- **Half-angle:** `kPerceptorFocusHalfAngle` (pi/4).
- **Range:** `senseConeRangeSeedFactor(h) = kStemTasteRadiusSeedFactor x sqrt(pi / h)`. That is
  2 x 0.84 = 1.68 world units, and the seed cone costs 1 (to float precision).
- **Direction:** `gen0SenseConeDirection(organism, cell)` (Genome.cpp). It is computed from the
  body's own bone geometry, not the gestation layout code:
  - the placenta is one bond (a nominal bone, the length gestation uses for the first cell)
    along the mouth's forward socket (socket 0);
  - the cell sits at the end of its bone from the mouth;
  - the seed is the direction from the cell to the placenta.
  - For the kite's perceptor this is pi/8 (the test derives it from `gen0KiteGenome`). The mouth
    and A get 0 and C gets -pi/8; only P reads the gene.
  - Gen-0 jitter: additive ±kSignedGeneJitter on the direction, `chaosJitterFloat` on the other
    two. That is three more draws per cell.

**Files.**
- src/sim/Capacities.{hpp,cpp}
- src/sim/StemPhysics.cpp: one call in payUpkeep
- src/sim/Genome.{hpp,cpp}: genes, seed helpers, copy/extract/build/seed;
  `OrganismGenes::senseRadiusFactor` removed
- src/sim/Organism.{hpp,cpp}
- src/sim/StemBinding.cpp, src/sim/OrganismFactories.cpp: one line removed in each place
- src/sim/OrganismParthenogenesis.cpp: placenta carries the cone genes, 3 lines
- src/game/OrganismDrawer.cpp: the arc is drawn from the cell's genes
- src/app/VisualApp.cpp: help string
- tests/CMakeLists.txt; tests/unit/test_perceptor_cone.cpp, which replaces my D82
  test_perceptor_omni.cpp

**Tests.** `[perceptor]` 1-4 are new.

1. Inside the cone is sensed. Outside the half-angle (±1.2h), behind, or beyond the range (1.1r)
   is not. Readings are equal at equal distance anywhere inside the cone and match a plain cone
   sample. Turning the body sweeps the cone. Night shortens the reach. Activation and store do
   not gate sensing. The reading reaches the state byte.
2. The gen-0 seeds:
   - half-angle pi/4, range 1.68;
   - the direction derived from the kite genome is pi/8, and the seeded gene is within jitter
     of it;
   - in the world, the cone's axis points from P to where the placenta is built (< 0.1 rad).
3. The price:
   - seed cone ≈ 1; a disc at the taste radius = 1 exactly (= taste);
   - half the half-angle = 0.5; double the range = 4;
   - narrower and further costs the same;
   - over 2000 ticks of upkeep: exactly 2000 (disc), 8000 (double disc), 2000 ± 2 (seed cone);
   - ledger balanced, heat = spend, an unpaid bill becomes debt;
   - a 300-tick live run keeps `organismLedgerDrift` at 0 every tick.
4. The three genes round-trip through extract, copy and build, exactly at rate 0. With jitter:
   the direction moves additively within ±r; the half-angle multiplicatively, held at pi by the
   guard; the range multiplicatively. A child's cost follows its own genes.

Changed elsewhere:

- **taste 2:** "the perceptor senses by its own cone, not by passive taste". Food ahead in the
  cone is sensed. Food beside the cone, in taste range where the mouth tastes it, is not. Food
  beyond any taste radius but inside the range is sensed.
- **taste 4:** the receptor pass spends nothing from any cell (unchanged from the D82 rework).
- **taste 7:** P is set to a full disc at the taste radius and pays exactly 1 per tick. Its inert
  taste gene still costs nothing.
- **I5:** the basal-only setup is now `cell->senseConeRangeFactor = 0`. The assertion is
  unchanged.
- **budding round-trip/copy tests** (test_budding.cpp):
  - `senseRadiusFactor` removed from the organism-gene checks;
  - the three cone genes added to `locusGenesEqual`, `requireGenomesEqual` and the entropy-on
    jitter bounds.
- **axon bones 1:** the golden trace is re-recorded. The values are deterministic over two runs.
  - yaw: -0x1.5f0f42p+1
  - stores: 11/2/0/185343 (D82 build: 27/26/26/185604; snapshot: 23/27/27/185041)
  - Re-record again after the merge.

**Full suite** (final): 203 cases, 15 failed, all known baseline gestation cases plus `hand 5`
and `push 8`. They fail at the same assertions as in the snapshot; line numbers in test_budding
moved with my edits. No new failures. `budding 1`, which failed in my D82 run, now passes: the
RNG stream changed. I did not build the app target, so there is no headless smoke run.

**For Paul.**
- **Dead constants** in protected CellConstants.hpp; I left them in place:
  - `kPerceptorSenseRadiusFactor` (4): no longer a seed and unused;
  - `kPerceptorScanCostPerTick` and `kPerceptorTransductionCostPerTick`: no longer charged. They
    are still used in the world's food budget calibration. Not touched.
  - `kPerceptorFocusHalfAngle` is in use again, as the half-angle seed.
- **Weak peripheral stores in the golden trace.** In the 1000-tick fed trace, A's and P's stores
  end at 2 and 0 bytes (they were about 26 before). The cone changes P's sense, hence its state
  byte and its push. Nothing is retuned. Worth a look in a longer run.
- **Cone direction uses the root yaw.** The world direction is the body's root yaw plus the gene
  (the cell has no rotation of its own). If the body bends at its joints, the perceptor's cone
  does not follow the local joint angle.


### 2026-11-27 (n) — What a body pays for its wiring and membrane: length-priced bones, rent and hop loss; socket rent as basal; heritable grace (D84, D86, D93, D95, D96)

*Built in a separate copy of the tree by a parallel agent and merged by the integrator.*
Built in `src/sim/StemPhysics.{hpp,cpp}` and `src/sim/OrganismParthenogenesis.{hpp,cpp}`. No new
constants: every price is an existing constant times `length / nominalBoneLength(kWorldCellSize)`
(1.26). Helpers (StemPhysics.hpp): `axonBoneLength`, `boneLengthRatio`, `lengthBuildCost`,
`axonRentPerTick`, `hopLossRate`, `socketRentPerTick`; after Paul's follow-ups (D95, D96, HGT,
viewer) also `lengthPricedCost`, `axonGraceBytes`, `cellBasalPerTick`, `meanUpkeepPerTick`.

Fractions: the code's existing mechanism is **stochastic rounding on a keyed stream**
(`Rng::roundStochastic`: floor + Bernoulli(fraction)), as `kRegisterSlotUpkeepPerTick` (0.03) is
paid. Reused everywhere: mean exact, whole bytes, ledger drift 0.

- **D84 build cost.** A build step pays the flat 8 for its cell, and `8 x L / 1.26` for each axon
  (L = its seated rest length) plus the step's bone (the plan's rest length) on the first axon on
  the edge the cell is placed off. Each axon's mass is drawn in whole bytes (stream forked from the
  bud-tick stream by the new cell's id, so no other draw of the pass moves) and held as that
  axon's structural mass; the cell holds 8. Lengths come from the room trial (which already seats
  every bone), so a feed axon off a built cell is priced at the placenta-to-cell distance. A step
  is built only when the *ceiling* (each fraction rounded up) plus the share is in store, so
  whether it is built never depends on the draw. Placenta: cell 8, cord axon and bone
  `2 x 8 x Lcord / 1.26` (24 at the nominal cord; same ceiling rule; fork keyed by site).
- **D86 (a) axon rent.** `roundStochastic(kAxonTransitBasalCostPerTick x L / 1.26)` per axon per
  tick on the organism's tick stream, paid by the receiver (or live end), unpaid -> the axon's
  debt as before. The push's one-tick reserve and the learning modulator's scale
  (`fixedUpkeepPerTick`) use the same mean.
- **D86 (b) hop loss.** `eta = 1 - kConversionLossRate x L / 1.26` (at most a loss of 1) on every
  push hop (axon length; a sac hop uses the cord length the sac becomes), death recycling (axon
  length) and the birth transfer (the feed axon's length). Byte cooling uses the same eta.
- **D93 socket rent.** `kEntropyRate x node.socketTypes.size()` per live cell per tick (8 sockets:
  0.24), wired or sealed.
- **D96 socket rent is basal** (follow-up). `cellBasalPerTick(node)` = `kStemCellBasalCostPerTick`
  + socket rent; the cell's basal due is `roundStochastic(cellBasalPerTick)` (one draw, the same
  draw count as before); the death threshold is `kNeuronBasalGraceTicks x cellBasalPerTick`
  (8 x 1.24 = 9.92, was 8); `fixedUpkeepPerTick` (the push's one-tick reserve, the learning scale)
  starts from `cellBasalPerTick`. Register upkeep is not folded in.
- **D95 axon grace** (follow-up). Prune when debt > `axonGraceBytes` = `kNeuronBasalGraceTicks x
  kAxonTransitBasalCostPerTick x L / 1.26 x upkeepGraceGene` (8 nominal, 11.3 diagonal, 16 with a
  gene of 2). New per-axon gene `upkeepGraceGene` (AxonGenes and NeuralAxon, seed 1): built
  (`buildAxon`), extracted (`extractGenome`), seed in `axonGenesAtSeed`; copy jitter
  multiplicative (`jitterScale`, >= 0), one draw per plan axon then the cord's and the placenta's
  feed axon, appended after every other draw of `copyGenomeWithEntropy` (no other draw moved).
  Gen-0: jittered in `finalizeSpawn` on a stream forked from the spawn stream by the axon id (no
  other gen-0 draw moved). HGT clones carry it (whole-axon copy).
- **HGT insertion by length** (follow-up). Internal dock and graft: the toucher pays
  `kHgtInsertionCostBytes x L / 1.26` (L = the docking axon's / the stub's rest length), whole
  bytes by stochastic rounding on a fork (keyed by axon id) of the dock / graft stream (the graft
  stream is now created before the payment; its own draws are unchanged), ceiling must be in
  store; booked as the axon's structural mass. 4 at 1.26.
- **Viewer** (follow-up). `src/game/OrganismInspector.cpp` "days of energon" divides by
  `stem::meanUpkeepPerTick(organism)`: every live cell's basal with socket rent, register and
  taste (the sense upkeep), plus every axon's length-scaled rent that a live cell pays (the same
  payer rule as `payUpkeep`, shared helper). Activity costs (perceptor scan, stroke, plasticity)
  are not upkeep and are left out. The label prints it with two decimals.

#### Numbers

Kite rent per tick (gen-0, seed 42 clean room; register and taste as seeded; capacity costs such
as scan and stroke not included):

| cell | basal | register | taste | axons before -> after | sockets | total before -> after |
|---|---|---|---|---|---|---|
| M | 1 | 0.09 | 0.95 | 3 -> 3.42 | 0.24 | 5.04 -> 5.70 |
| A | 1 | 0.09 | 0 | 3 -> 3.38 | 0.24 | 4.09 -> 4.71 |
| P | 1 | 0.09 | 0 | 3 -> 3.43 | 0.24 | 4.09 -> 4.76 |
| C | 1 | 0.18 | 0.95 | 3 -> 3.44 | 0.24 | 5.13 -> 5.81 |
| body | | | | 12 -> 13.67 | 0.96 | 18.35 -> 20.97 (+14%) |

Each cell receives two sides and one diagonal: 2 + sqrt 2 = 3.41 (gen-0 jitter).

Build: kite bud step 1 (M off the placenta, all 1.26): 32, as before. Step 2 (A off M by the
1.76-1.78 diagonal, feed axon placenta->A seated at 2.17): mean 69.1 (flat rule: 48).
Hop loss measured: 1.26 -> 0.0300, 1.78 -> 0.0426 (exact 0.0424). Axon rent measured on the
diagonal: 1.4156 (exact 1.4142). Socket rent: 0.237 (0.24).

Headless seed 42, 6,000 ticks (60 kites, one fed; as `runHeadlessDebugSession`, probe in the
scratchpad; "before" built from /home/claude/wt/base out of tree):

| tick | organisms before | after | stores before | after |
|---|---|---|---|---|
| 500 | 60 | 60 | 8.99M | 8.90M |
| 1000 | 60 | 60 | 8.37M | 8.20M |
| 2000 | 60 | 60 | 7.08M | 6.75M |
| 3000 | 60 | 60 | 5.82M | 5.32M |
| 3500 | 60 | 60 | 5.19M | 4.59M |
| 4000 | 58 | 37 | 4.55M | 4.10M |
| 4500 | 37 | 37 | 4.15M | 3.67M |
| 6000 | 37 | 37 | 3.01M | 2.35M |

Births 0 in both. World audit drift 0 on every tick and no ledger-imbalanced node, before and
after. The same die-off (23 kites) comes between ticks 3500 and 4000 instead of 4000 and 4500;
stores drain about 22% faster by tick 6000.

With the follow-ups (D95, D96, HGT): 60 organisms to tick 3500 (two kites have lost a cell by
tick 500: camp 58, axons 711), 39 at 4000, 38 at 5000-6000 (camp 36), stores 2.34M at 6000.
Drift 0 every tick, no ledger-imbalanced node.

#### Tests

New: `tests/unit/test_wiring_rent.cpp` (`[rent]`, 6 cases): rent 1 prices; rent 2 kite bud build
cost 1.26 vs 1.78, mean of 4,000 draws, structural-mass round trip at death (booked 109, released
109); rent 3 axon rent mean (1.0 nominal, 1.41 diagonal) with ledger balanced, debt; rent 4 hop
loss 3% / 4.24% mean, heat = loss; rent 5 socket rent 0.24; rent 6 kite rent by cell and world
audit drift 0 for 600 fed ticks.

Changed assertions (all for the length rule):
- push 6: per-hop delivered bound uses the axon's own eta; mean loss expected
  `0.03 x 1.05/1.26` (cells 1.05 apart), margin 4 sigma of the hops' rounding computed in the
  test (was a fixed 2e-4, about 2 sigma at the old 0.08 fraction). Title updated.
- push 7: expected ratio `eta(1.05)^2` instead of `kAxonHopEta^2`.
- push 8: `cord->structuralMass == 16` -> within floor/ceil of `2 x lengthBuildCost(cord length)`;
  `sac < 24` -> `< 8 + ceil(2 x lengthBuildCost(placentaBoneLength))`. (push 8 still fails at
  `born` as in the baseline.)
- push 9 clean room: `held < 24` -> the same placenta ceiling.
- taste 7: exact `spent == ticks x (basal + inbound x 1) + register + taste` -> per-cell bounds
  `ticks x (basal + floors) <= rest <= ticks x (basal + ceilings)` of socket + length-scaled axon
  rent, and the mean within 0.06 of `basal + sum axonRent + socketRent` (no telemetry exists for
  socket or axon rent paid, so the exact form cannot hold).
- axon bones 1: golden trace re-recorded (intended change; P and A now end 1000 fed ticks at
  store 0, were 27 and 27).
- single camper plumbing (log arithmetic only): receipts use each wire's own eta.

Checked and left: deletion 1/4/8, recycle b (gen-0 cells still 8; deletion 4's 2 x 8 is a hand-set
fixture), hgt graft (kHgtInsertionCostBytes, not in scope), budding 0 `birthIn >= 0.9 x share`
(still holds; budding 0 is a baseline failure).

Follow-up tests (`[rent]`): rent 6 also checks `meanUpkeepPerTick(kite)` equals the table;
rent 7 grace: 8 nominal (debt 8 kept, 9 pruned), diagonal x 1.41 (10-11 kept, which the old rule
pruned; 12+ pruned), gene 2 -> 16; rent 8 the gene is seeded with jitter at gen-0, extracted,
built, copied exactly at rate 0 and within +-3% (mean 2.000) at the world rate, cord and feed
genes included; rent 9 D96: death at 9.92 (debt 7 + 1..2 survives, 9 + 1..2 dies), push reserve
mean 8.752 of 10 (exact 8.76).

Follow-up changed assertions:
- push 3 (spendable): expected mean `10 - cellBasalPerTick` (8.76) instead of 9, same margin.
- HGT graft: insertion mass `== 4` (two checks) -> within floor/ceil of `4 x joining length /
  1.26`, and the structure delta equals that mass (the fixture's stub is shorter than 1.26: 3).
- deletion 5: joining axon mass `== 4` -> within floor/ceil of the same length price.
- axon bones 1: golden re-recorded again (D96 changes the reserve and death threshold): M 21, A 1,
  P 0, C 183179.

Full suite: 208 cases, 15 failed, the same 15 as the baseline snapshot (kite gestation family,
push 8, push 10, hand 5 ...); no new failures.

#### Files changed

- src/sim/StemPhysics.hpp: the six price helpers (declarations, doc); push/payUpkeep docs.
- src/sim/StemPhysics.cpp: helpers; `fixedUpkeepPerTick` (float, length-scaled axon rent);
  death-recycling hop, push hop (axon and sac) by length; `payUpkeep` socket rent and
  length-scaled axon rent.
- src/sim/OrganismParthenogenesis.cpp: `kPlacentaBuildCost` replaced by `cordBuildCost` /
  `placentaBuildCeiling` / `drawCordMass`; `birthTransfer` takes the wire length; `StepPlan`
  carries planned lengths and the bone carrier; `stepAxonCosts` / `stepCostCeiling`;
  `tryBuildStep` prices the trial-seated lengths; `placeBudAt` takes the cord mass;
  `initiateBud` and `tryBuildPlacentaFromSac` price the cord.
- src/sim/OrganismParthenogenesis.hpp: doc comments only.
- Follow-ups: src/sim/StemPhysics.{hpp,cpp} (`lengthPricedCost`, `axonGraceBytes`,
  `cellBasalPerTick`, `meanUpkeepPerTick`, payer helper, payUpkeep); src/sim/Genome.hpp
  (`AxonGenes::upkeepGraceGene`); src/sim/Genome.cpp (extract, build, seed, copy jitter);
  src/sim/NeuralAxon.hpp (`upkeepGraceGene`); src/sim/Organism.cpp (gen-0 grace jitter in
  `finalizeSpawn`); src/sim/OrganismHgt.cpp (length-priced insertion); src/game/OrganismInspector.cpp
  (viewer upkeep); tests test_hgt_graft.cpp, test_dead_cell_deletion.cpp, test_push_rule.cpp
  (push 3), test_axon_bones.cpp, test_wiring_rent.cpp (rent 7-9).
- tests/CMakeLists.txt: adds unit/test_wiring_rent.cpp.
- tests/unit/test_wiring_rent.cpp (new); test_push_rule.cpp (push 6/7/8/9, include
  GrowthPlacement.hpp); test_stem_taste.cpp (taste 7); test_axon_bones.cpp (axon bones 1 golden);
  test_single_camper_plumbing.cpp (log arithmetic).

#### For Paul

Ruled 2026-11-27 (D95, D96, HGT by length, viewer) and built above. Still open:
1. The placenta's feed and return axons are priced like any wire: off a built cell they are long
   (placenta to A in the kite: 2.17 -> 13.8 bytes each, and the birth transfer loses 5.2%).
2. A build step (and a placenta, an HGT insertion) waits until every fraction rounded up is in
   store (so the draw never decides whether it is built); the mean paid is exact.
3. The viewer's upkeep leaves out activity costs (perceptor scan, stroke, plasticity).
4. The food budget calibration (`kStemCellBasalCostPerTick x 4 + scan`) still counts the
   old basal (no socket rent, no axon rent); not touched (world calibration, not asked).


### 2026-11-27 (o) — Integration, clean-up and the adversarial QA review

*By the integrator, after the four parallel agents (k)–(n) were merged.*

- **Merge.** The rent work (n) conflicted with gestation (j), the perceptor (m) and re-dock (l) in 14 hunks across 6 files; each was resolved by keeping both intents (for example, the placenta's single feed axon is priced by length; re-dock and graft insertions are priced by length; `payUpkeep` charges basal with socket rent, the perceptor's cone cost and length-scaled axon rent). The `axon bones 1` golden trace was re-recorded from the merged build. `budding 4` now uses exact copies: it tests the one-sac rule, and with entropy on, its fixture depended on a seed landing on a placeable copy.
- **D90 built.** All six kite bones are muscles (`gen0KiteGenome`); four assertions that encoded "diagonals passive" now expect every bone to be a muscle.
- **Constants clean-up (approved by Paul).** Removed the dead `kPerceptorSenseRadiusFactor`, `kAxonDockRadiusFactor` and `kPumpWorkPerByte` from `CellConstants.hpp`, and the test that only pinned the first one's value. The perceptor scan and transduction costs stay: the food budget calibration still reads them (deferred, X9). CLAUDE.md now protects `StemPhysicsConstants.hpp` instead of the nonexistent `CampNeuronGating.hpp`.
- **Adversarial QA review** (against commit 4b4efa3): 1 blocker, 7 major, 12 minor, 8 nits. The ledger (drift 0 every tick), determinism (identical worlds hash the same every tick), random test order, the type-blind core and the gene plumbing all held; ASan/UBSan clean apart from M7. Fixed tonight:
  - **M7:** `kite 5` read the cord through a pointer kept across build steps that grow the axon vector (use-after-free, on the line that checks D88). It now looks the cord up again.
  - **M4:** `I5` asserted the old flat basal of 1 and passed by seed luck; basal is now 1.24 with socket rent, drawn by stochastic rounding. It now asserts the due is the floor or ceiling of `cellBasalPerTick`, and that the repaid store leaves only the rounding difference.
- **Deferred by Paul to tomorrow:** B1 (gen-0 never completes a birth on its own; X8); M1 (the placenta's feed drive is a gene pinned to socket 2, so when the bud site moves the placenta feeds an empty socket and the child gets 0 bytes); M2 (D67 says a failed duplication kills the bud, the code drops the copy error); M3 (held-diamond jitter, X8); M5 and M6 (golden trace, empty gates: tomorrow's test realignment); the minors (stale D90 comments, `continuity 3`'s unasserted jump metric, the spatial-index guard, colony genome frames, pricing on absent bones, about 10% slower per organism-tick).
- **Suite:** 225 cases, 216 pass, 9 fail: `push 8`, `growth 2`, `socket 6`, `hand 5`, `spawn pose`, `continuity 1` (deferred, (j)), and three from the merge: the HGT re-dock fixture (a 70-unit bone priced by length), `push 12` (seed shift; over 200 seeds the mean is 1.001× expected) and `continuity 3` (the merged kite travels 1.99 against 2.4). Smoke passes. World seed 42, 6,000 ticks: 60 campers to tick 3,000, 43 from 4,000; 0 births; drift 0.

### 2026-11-28 (a) — The suite realigned to the test protocol (D87): layers, gates, honest assertions, the law tests

*By the test-realignment agent. Tests, test infrastructure and test docs only: no simulation code or constant changed.*

- **Tags and gates.** Every `TEST_CASE` now carries one layer tag (`[law]` 21, `[part]` 214, `[life1]`..`[life7]` none yet) and one gate tag: `[gate1]` 208 cases (about 15 s), `[gate2]` 18 (about 15 s), `[gate3]` 3 (about 60 s), hidden `[.measure]` 6. Moved to `[.measure]`: `push 14`, `single camper famine`, `single camper pulsed feeding` (with the three already hidden). In `[gate3]`: `I1/I3`, `deletion 8`, `law 1b`. `tests/CMakeLists.txt` registers `gate1`, `gate2`, `gate3` once each (the per-case discovery is dropped, so a bare `ctest` runs the suite once; `tier1_diagnostic`, `tier2_nursery` and `tier3_marathon` are gone), plus `gate1_not_empty` … `measure_not_empty`, which fail if a filter matches no test (`tests/cmake/CheckGateNotEmpty.cmake`). CLAUDE.md "Build and test" and the TEST_PLAN gate table follow.
- **Changed assertions, each with its reason:**
  - `axon bones 1`: the bit-identical trace recorded from the same build (QA M5) is gone. In its place, on each of 1,000 fed ticks: every bone pair (tree and loop) within 1e-3 of its rest length; every axon carrying its pair's rest length; every cell's ledger balanced; world audit drift 0; and a second tank, built the same way and stepped alongside, bit-identical (world state hash). Passes (worst bone 7e-6).
  - `continuity 1`: copy streams 1–8, none hand-picked (the old list {4, 1, 3, 99} had dropped stream 2 when its plan stopped being viable). A plan that cannot be gestated, or a child the cut does not release, is counted and printed. The case needs at least the four released children the old list had. Result: 5 released, 2 not gestatable at rest (blocked steps, as in `hand 5`), 1 not released. It **still fails** on bone error (0.014–0.038 > 0.01; M3, the held diamond strained by jitter) in 3 of the 5 children.
  - `continuity 3`: split into two sections. (1) Gen-0 genes: the run ends when the body starves (another cell dies, at tick 27), and the shape is asserted over the ticks it lived; before, a `REQUIRE` that only the mutant could meet. (2) The mutant computer (hungry template only), which keeps its 3,000-tick and travel claims. Changes common to both: the per-tick jump (`worstTick`, computed and never asserted: QA minor 4) is now asserted below a cell radius (0.6), and `skeletonChecks > 1000` became "posed on every tick but the deletion tick". It **fails honestly**: jumps of 1.25 (gen-0) and 1.34 (mutant), and the mutant travels 1.99 < 2.4.
  - `steric 1`, section 3: renamed as the exception it is ("a stable jam, not resolved"). It now asserts that the overlap is real (closer than a diameter) and that the closest pair neither worsens nor snaps open by more than 0.05.
  - `steric 3`: `contactTicks >= 50` accepted a glancing pass. Now, after first contact: contact on a majority of the remaining push ticks (67 of 89), at least 30 such ticks, and at the end b is held against a or has passed a's starting centre line.
  - `steric 6`: a failed cut used to `WARN` and return, skipping the abscission half. The fixture is now rebuilt with the world clock advanced until a cut is clean (`REQUIRE` within 20 tries), so the half always runs.
  - `steric 8`: added `substeps < kMaxCrossBodySubsteps`. At the clamp, a sub-step is longer than the no-tunnelling bound. It **fails**: 64 sub-steps, at the clamp.
  - `budding 1`: `WARN` on no birth became `CHECK(birth)`. It **fails** (B1: gen-0 does not complete a birth on its own).
  - `budding 2`: `WARN` became `CHECK(released)` and `CHECK(parentAlive)`. Passes.
  - `budding 6`: the re-fruit copy now runs at the world rates (the structural dial was 0). `loci.size() == 8` became: every locus is a colony cell or a new one, never the placenta, both CAMP sets present, and at least 6 of 8 read. Passes.
  - `push 12`: the flat 15% bound over 4,000 ticks (about 3 sigma, seed-luck) became 5 sigma of the stochastic-rounding variance sqrt(N f (1 - f)), per cell and pooled, over 20,000 ticks. Passes.
  - `push 14`: the world audit is now checked on every tick of both runs, a death included (`auditTicks == 20000`). Before, the run stopped at a death and nothing recorded how many ticks the audit covered. Moved to `[.measure]`.
  - `socket 6`: `carriedBeforeBuilt` was a tautology (the build tick was recorded as "now" just before being compared with "now"). It is replaced by: the placenta's `ledgerAxonOut` does not grow on any tick on which, when the push ran, the child's first cell did not exist. The world audit is now checked every tick, before the `REQUIRE`s. The planned feed socket, the placenta's types and its drive are derived from `plannedPlacentaSockets` instead of the literals 2, {V,V,J,V,V,V,J,V} and {0,0,1,…}. It still fails on the birth (B1). Found along the way: the child's first cell dies during gestation (built at tick 4, gone for the last 592 ticks).
  - `hand 5`: the ratchet `blockedPlans - blockedWithFailedBond < 28` became "every blocked plan is explained": a failed bond, a removal after the seating, or a step with no bone to a built cell. It **fails**: 199 of 284 blocked plans are unexplained, and 60 are on the placenta.
  - `growth 1` (sections 1 and 2) and `growth 2`: the world audit, checked only after the last tick (and in growth 2 only after a birth), is now checked every tick. In growth 1's third section, the expected cord socket comes from the scan rule instead of the literal 2.
  - `HGT graft: internal re-dock of a cord stub`: fixture geometry only. A laid-out kite with C<->M and P<->A unwired; the actuator dies and is deleted; the mouth is moved onto the tip of C's free stick, one kite side from C and P. Before, cells at (50, 50) and the origin seated a 70.7-unit bone whose insertion the mouth could not pay. Now passes.
  - The bud site and placenta plan are read off the genes instead of the literal 2 (gen-0's) in `budding 1`/`2`, `growth 2`/`4`, `push 8`, `socket 5`, `socket 6` and `kite 5` (`kite 1` still pins the gen-0 map). `muscle bundle 2` now derives its driven joints from the tree's muscle bones (was {P, C, A}).
- **New law tests** (`tests/unit/test_laws.cpp`; helpers in `tests/support/`):
  - `law 1` / `1b`: same-seed determinism, 12 campers in the full world, bit-identical every tick for 200 ticks (gate1) and every 10th tick for 2,000 (gate3). Passes.
  - `law 2`: organism-order independence. The population is reversed before every tick, and every organism and string is compared by id. It **fails**, a finding about the simulation. The cross-body steric pass resolves contacts in population order: at tick 42, with 7 contacts in a cluster of 3 or more bodies (organisms 7, 8, 10, 12), the bodies end about 1e-3 apart depending on order. The 39 earlier ticks with contacts gave no difference. It stays failing for Paul.
  - `law 3` / `3b` / `3c`: the genome copy census. Every Genome struct is unpacked by a structured binding of its exact field count, so a new field does not compile until it is walked. At rate 0, all 97 walked fields are exact over 200 copies. At the jitter dial (3%), each of 67 continuous fields moves by its rule: |move| ≤ r, mean |move| = r/2 and mean 0 within 5 sigma; drives move at rate r. At the structural dial (3%), these all match r within 5 sigma: handedness, the exit socket, the build-order transposition, socket types (the placenta's, and the loci's unbonded ones; new type equally likely), axon-record events and the template stacks; locus deletions run at r/2, the op mix. With the jitter dial at 0, no continuous gene moves. Passes. No gen-0 gene sits at 0 under a multiplicative rule.
  - `law 4`: genome only. Two parents identical in genes and pose, one with every piece of non-genome state changed (learned weights, plasticity and short-term state, activation, means, telemetry, extra store of other byte values), give bit-identical children, whose learned state sits at their genes. Passes.
- **Suite:** 235 cases (yesterday's 228, 3 of them hidden, plus the 7 new laws). gate1: 208, 205 pass; fails `law 2`, `steric 8`, `spawn pose: a budded child`. gate2: 18, 11 pass; fails `budding 1`, `continuity 1`, `continuity 3`, `growth 2`, `hand 5`, `push 8`, `socket 6`. gate3: 3, all pass. The three new `[.measure]` cases pass. Of yesterday's 9 failures, the re-dock fixture and `push 12` now pass; the other 7 still fail for the reasons above. The 3 new failures (`budding 1`, `steric 8`, `law 2`) come from claims made honest. Smoke passes. **Open:** in about 20 `[gate1]` runs on one intermediate build, `law 1` failed twice before any tick. Two worlds freshly built from the same seed hashed differently, in organism 2, in a field other than positions, stores and axon ids. A more detailed diagnostic is now printed if it happens. It did not happen in the 17 runs after that build, and valgrind is clean over the whole of `[gate1]` and over `law 1` alone. It may be state carried across test cases, or an uninitialised read that valgrind does not see; not settled.

### 2026-11-28 (b) — Local frames everywhere (D98): every cell counts its sockets from the cell it grew from, in its hand; a moved bud site keeps the placenta's feed (QA M1)

**Paul's decision D98.** There is no global compass inside a body. No protected constant was added or changed, no new gene, no new tunable constant, threshold or special case. Nothing branches on a cell type.

**1. The rule as built (`src/sim/LocalFrames.*`, new).**
- **A cell's frame** is the direction its socket 0 points (a turn from the body's link frame) and the hand it counts in. Right-handed counts clockwise (a negative turn, D67's definition: seen from above, +y up), left-handed anticlockwise. On a body it is stored on the cell (`SkeletonNode::socketFrameTurn`, which generalises D88's field, and the new `SkeletonNode::socketHand`; not genes). In a genome it is not stored: it follows from the build tree (`genomeFrames`).
- **What a cell holds in its frame:** its socket types, its register (input slots and routing vector), the socket of every axon end on it, the bone of every axon leaving it (`NeuralAxon::boneAngle` and `AxonGenes::boneAngle` are now turns from the source cell's socket 0, counted in its hand), and its sense-cone direction (D94).
- **The one conversion** to geometry is `localToLinkTurn` / `linkToLocalTurn` (socket k is the local turn k × 45°; `socketLinkTurn`, `axonBoneLinkTurn`, `senseConeLinkTurn` are built on it). Every place that turned a socket or bone into a direction now goes through it: the bone graph (`buildBoneGraph`), seating (`seatEnd`, the gen-0 batch rule, the genome's `normaliseAxonSockets`), growth spots, the cord, the placenta's layout, the build step, the sense cone (`capacity::sense` and the viewer), HGT docks and grafts.
- **Ties and searches run along the count.** `nearestFreeSocket` now takes a local turn and no hand: between two equally near sockets it takes the one further along the cell's count. D67's searches (a new locus's seat, a migrating junction) walk +1 along the count. In the link frame this is D67's rule exactly (right: the clockwise candidate, searches clockwise), so the hand enters only through the frame and a handedness flip builds the mirror body.
- **The attachments (type-blind):**
  - a cell built in a build step: the cell it is placed off (`chooseBuildAttach`, the selection `planBuildAttach` always made: the built cell with the shortest plan edge, ties the first in genome axon order). The bond is socket to socket: its socket 0 points straight back at the attachment's socket that holds the bond (the parent's end of the first axon on the pair). So every cell's rim stays on the 45° lattice of its first cell, and a bone's copy jitter moves the bone, not the rim. (A first version took the direction of the parent's bones; it made copy jitter compound along the tree and raised the blocked plans of `hand 5` from 284 to 358. Socket to socket gives 306, within the noise of the baseline's 284.)
  - the first cell of the build order, and any cell with no plan bone to a built cell: the placenta. In a genome its socket 0 is the genome frame's forward; in gestation that is the cord's direction + π (D88 is this case); in a born body, the body's forward.
  - **gen-0's root (no placenta):** the mouth's socket 0 is the body's forward (north), where a placenta would sit by the same rule, so the kite reproduces the old geometry.
  - the placenta: its cord. Its socket 0 holds the cord and faces the hub, and the first cell hangs off its socket 4, straight along the cord (`plannedPlacentaSockets` now takes no hub socket).
  - a grafted cell (HGT): its graft bond. The stub's socket becomes its socket 0, facing the dock cell, and the cell counts in the recipient's hand. Its per-socket genes are re-indexed so each socket keeps its place on the rim relative to the bond, mirrored in order when the hands differ.
  - a re-dock moves an axon end, not a cell, so no frame changes. The docked end takes the nearest free junction in the touched cell's frame.
  - an axon whose source cell is deleted (a dangling stick) has its bone re-expressed into the frame a sourceless bone is read in (turn 0, right-handed) at deletion, so the stick keeps its direction.
- **Re-anchoring (`reanchorGenome`, `reexpressGenome`).** When a copy error changes a cell's attachment, the cell is re-expressed in its new frame. Its sockets move by whole sockets, and its bones and cone are carried through the link frame, so the planned geometry is kept and the cell is counted from its new attachment. Errors that do this: a jittered rest length that flips which of two equal sides a cell hangs off (on the kite P and C hang off M or A by a tie), a transposition, a lost cell or bond, a junction that migrates at a cell's attachment. A cell that keeps its attachment is not touched, so a copy at rate 0 is exact. Reading a genome off a body does the same where the body has changed since it was built (a dead cell, a graft, a colony half, or a gen-0 body whose spawn jitter flipped a tie). For a body built from a genome and unchanged since, extraction is exact (tested).
- **What a flip does:** the genes are the same, and the body is their mirror image. The copy's structural errors are seated in the child's mirrored layout along its cells' counts, which is the mirror of the parent hand's seats (tested: `hand 1`, `socket 4`, `frames 4`).

**2. Gen-0 (`gen0KiteGenome`).** The kite's table is still authored in the body frame's count (socket k at k × 45° from the forward, anticlockwise, i.e. a left-handed count from north), then rewritten in local frames by `reanchorGenome`, which keeps the geometry. In each cell's own count (right-handed, clockwise):

| Cell | Frame (its socket 0) | Types 0–7 | Neighbours |
|---|---|---|---|
| M | north (forward) | V V V J J J V V | P 3, A 4, C 5 |
| A | north (toward M) | J J V V F V V J | M 0, P 1, flagellum 4, C 7 |
| P | north-east (toward M) | J V V V V V J J | M 0, A 6, C 7 |
| C | north-west (toward M) | J J J V V B V V | M 0, P 1, A 2, bud site 5 |

Every bone is a turn from its source's socket 0; each bond's bone to its attachment is 0.
- Bodies built without a genome: `seedGen0CellGenes` puts the computer's bud site on its socket facing the body frame's socket `kComputerBudSiteSocketSeed` (east). For the kite that is the genome's own bud site.
- The legacy assembly-plan factory (`assembleOrganismFromStemPlan`) has no caller and was left as it was (its cells keep frame 0). Hand-built test bodies choose their cells' frames.

**3. Evidence.**
- **Gen-0 equivalence (`frames 1`):**
  - the genome's planned layout is the kite of before to 1e-4: M (0, 0), A (0, −1.782), P (−0.891, −0.891), C (0.891, −0.891);
  - the build tree is M root, A, P and C off M, and every cell's socket 0 points at its attachment (1e-4), its bond to it in socket 0 with bone turn 0;
  - the spawned body (`seedCamperAt`), against the old body-frame table: every bond in the socket pointing at its neighbour (1e-5); every bone along its old direction (exact on the three plan records, within the spawn's rest-length jitter, 0.05, on derived bones); every socket type the old type of its physical direction; no drive on an unwired socket.
  - The seeded registers route to the same physical neighbours. The jitter of a seed lands per socket index, so the exact jittered values sit on other physical sockets than before (the draw count is unchanged).
- **Mirror (`frames 2`):** a left-handed kite has the same genes; its layout is x → −x to 1e-4, every frame and bone turn negated, and the spawned body is the mirror by physical direction.
- **QA M1 is gone (`frames 3`, gate2, clean room, exact copy, the computer's bud site moved by mutating its types, driven at 1.0, the C starting-store fixture of `socket 6`):**

  | Body-frame bud site | Socket of C's count | Cord at | Feed carried over the first 100 fed ticks |
  |---|---|---|---|
  | 1 | 6 | 6 | 703 B |
  | 3 | 4 | 4 | 712 B |
  | 2 (gen-0) | 5 | 5 | 703 B |

  The QA probe carried 0 B from sites 1 and 3. Every placenta's feed socket is 4, and the seeded drive is on it. World ledger drift 0 every tick.
- **Copy under a flip (`frames 4`):** the first copy (seed 25) whose only change is the hand is built step by step. Every child cell, in the child's frame, is the mirror of the exact copy's (1e-4), and the right child has P west, the left child P east. The placenta counts left-handed, feed socket 4.
- **Read-back, re-anchoring, ledger and determinism (`frames 5`):**
  - an exact copy, born, reads back to the bit (bones, sockets, types, cones), and every born cell has its genome frame;
  - an A-first transposition re-counts M from A (its bond to A in socket 0) with the planned layout unchanged (1e-4) and the types the same by direction;
  - re-anchoring twice is a no-op;
  - two identical runs give bit-identical children;
  - ledger 0.
- `law 1` (every tick, gate1) and `law 1b` (gate3) pass.
- **Headless seed 42, 6,000 ticks (`--debug 1000`):** pop / campers 60/60 at 0.25 days; 60/59 to 1.0; 60/58 at 1.25; 59/56 (1 degraded) at 1.5 to 1.75; 45/42 at 2.0; 42/38 from 2.5 to 3.25. 50.8 s. The run is not bit-identical to (j): the seed jitter mapping moved.
- **`hand 5` (2,000 gen-0 bud copies):**

  | | 2026-11-28 (a) | now |
  |---|---|---|
  | Loci added | 30 | 38 |
  | Plans with a blocked step | 284 | 306 |
  | … unexplained | 199 | 213 |
  | … on the placenta | 60 | 61 |
  | Bonds failed | 0 | 0 |
  | Hand flips | – | 58 |

  It still fails, on the same three claims.

**4. Tests.** New `tests/unit/test_local_frames.cpp`: `frames 1`, `2`, `4`, `5` (gate1) and `frames 3` (gate2), all pass.
- **Test support** (`tests/support/GenomeDerived.hpp`):
  - `socketFacing`: a body-frame socket read in a cell's count;
  - `inSourceFrames`: a copy re-expressed in its source's frames, a flipped hand compared in its own hand, so genes compare index by index;
  - `inBodyFrames`: a read genome in its body's cell frames;
  - `plannedPlacenta` takes no hub socket.

**Changed assertions and fixtures** (none to make a test pass; each encoded the body-frame count, the parent-frame placenta plan, or "the hand changes the seat"):
- **Body-frame literals derived from the genome or the local frame:**
  - `axon bones 7`: the cord socket is `budSiteSocket` (was 2).
  - `push 9` (clean room), `socket 5`: the bud site is `budSiteSocket` (was 2).
  - `push 11`: the kite table and seeded routing indices in local counts (mouth C 5 / A 4 / P 3, P→C 7, A→C 7, hub 0/1/2), and the new-end cases' sockets derived from directions (were twin 7/3, east 2, west 6, north 0).
  - `growth 1`: the computer's sockets via `socketFacing` (were 0–4).
  - `budding 0` ("a child's own bud"): the second bud site and exit gene via `socketFacing` (was 3; the physical check is unchanged).
  - `hand 5`: the hub socket is `budSiteSocket`, and the blocked spot uses `planBuildAttach` (the test summed body-frame turns itself).
  - `kite 1`: Paul's map is kept as the body-frame tables and checked equal by direction to the new local tables, which are pinned; the computer's bud-site drive is read at `budSiteSocket` (== 5).
  - `kite 5`: the born child's sockets and types are the bud genome's, and its frames the genome's (were the gen-0 literals and frame 0).
  - `socket 1`: the local type table, and the placenta plan cord 6 / feed 2 → 0 / 4, types {V,V,J,V,V,V,J,V} → {J,V,V,V,J,V,V,V}, hungry drive on 2 → on 4 (the M1 fix). Its title now says the computer's east socket and the actuator's back socket.
  - `budding 0` seeds: the same placenta plan change.
  - `socket 3`: the fixture is `gen0KiteGenome()` (C counts from M). C: M 0, P 1, A 2, bud 5 (were P 6, M 7, A 5, bud 2); the mutated junction is 1. Both hands seat 3 (were right 4 / left 0).
  - `hand 2`: P's sockets checked by direction and its bond to its build parent in socket 0 (were M 1, C 2, A 3). The insertion's seat is computed by the rule on the planned layout and is the same socket in both hands (were right 7 / left 5); the new cell's end is its socket 0 (was seat + 4).
  - `hand 3`: the star genome is authored in the body-frame count and converted; the expected seat is the freed arm's socket (was 6), the same in both hands.
  - `socket 3` stars: the same conversion. The bridge takes 1 in both hands (were 7 / 1), its direction checked per hand. "Far along the search": the {0, 2, 5} star's one free socket is now first in both hands, so its mirror {0, 3, 6}, where it is last in both, was added.
- **The hand changes no seat now (the mirror body):**
  - `hand 1` ("the hand moves no draw"): was the same other genes, leaving out migrated bonds and copies with an added locus. It is now stronger: all 300 copies, every gene equal in both hands, sockets exactly, bone turns and new straight bone lengths within 1e-5.
  - `hand 4`: the tie rule is tested in local turns (along the count) and in the link frame (D67's clockwise/anticlockwise); the kite table is tested by direction. It asserted that a left hand seats the same table on the same body; the mirror is `frames 2`.
  - `redock 5`: the left case is a left-handed kite (was the right body with its hand flipped); picked[0] != picked[1] → == (the same socket of each count), with the clockwise / anticlockwise check per hand kept.
  - `socket 4`: handMatters ≥ 1 → == 0, and the new cell sits at the mirror of the parent hand's seat (x → −x). The parent-hand insertion must now seat (it was optional).
- **Compared in the source's frames, or as directions** (a lossless re-count; the same claims):
  - `axon bones 2`: genome bone == body bone becomes the same link direction within 1e-5; copies are read with `inSourceFrames`.
  - `budding 0` (jitter), `law 3b`, `law 3c`, `push 10` (entropy on), `perceptor 4` (entropy on), `socket 2`: copies compared via `inSourceFrames`.
  - `push 10`: germline against the parent via `inBodyFrames`; the born child's sockets against its genome's.
  - `kite 1`, `socket 1`: the read genome via `inSourceFrames`.
  - `perceptor 4`: genome against body cone as a direction within 1e-5 (was to the bit); with entropy off, copy and body genes still to the bit.
  - `law 3c`: an axon record matches with its bone turn within 1e-5 (was to the bit), and a reversal's turn is read in its new source's frame (was turn + π). In paired copies the cone turn matches within 1e-5; every other continuous gene still to the bit.
- **Fixtures that set or read bone and cone turns in the link frame** now go through the conversion: `axon bones 3`, `4`, `8`, `growth 5` (and the prints of `growth 1`), the graft check of `growth 3`, `redock 1`, `kite 5`, `perceptor 1`, `2`, the cone case of `stem taste`, `push 8` (the cord's bone is now `socketLocalTurn(site)`).
- **Hand-built test bodies** (`stemBody` in `test_push_rule.cpp`): their cells count in the body-frame count (frame 0, left-handed), the count the cases are written in. No assertion changed.
- **`socket 2`:** kCopies 5,000 → 6,000. Its sample guard (`total > 300` flips from a junction) sat at its own expectation (295) with the placenta's two junctions; this is not a weaker check.

**Suite (build3):** 240 cases (235 + 5 new).
- **gate1:** 212 cases, 209 pass. It fails `law 2`, `steric 8` and `spawn pose: a budded child`, as in the baseline. `law 1` failed once in five `[gate1]` runs, before any tick ("built worlds differ", node y 0.12 / 0.05): the known open flake of (a). It passed on its own and in the other four runs.
- **gate2:** 19 cases, 11 pass. It fails `budding 1`, `continuity 1`, `continuity 3`, `growth 2`, `hand 5`, `push 8` and `socket 6`, as in the baseline, each on the same assertion. **New:** `budding 2` (the bud's first cell survives on the placenta's feed, the never-released bud drains the parent through the cord the fixture drives at 1.0, and the parent dies). It is seed luck, not the mechanism: with the camper seed varied, seeds 3, 5 and 6 pass and 1, 2 and 4 fail. D98 moved which physical socket each seed draw lands on, which flipped seed 42.
- **gate3:** 3 cases, all pass.
- The gate-not-empty checks and both smoke tests pass (checksum 107814).

**Open (Paul):**
- **Which way is clockwise.** Built as D67 defines it (negative turn, as seen from above), so a right-handed cell counts towards lower old indices: M's P is its socket 3 and C its 5 (they were 5 and 3 in the body-frame count). The docs' compass ("C east") puts +x to the right of north, which is the mirror of the top view. If Paul meant today's numbering by "clockwise", it is one sign in `countSign`, and the gen-0 genome follows automatically.
- **Re-counting on the kite's ties.** P and C each have two equal sides to built cells, so a copy's rest-length jitter decides whether they hang off M or A. About half of copies re-count them (a lossless re-index; the geometry is the same). Is this the intended reading of "the cell it was attached to in its build step", or should the attachment be inherited?
- **A bond that migrates at a cell's attachment** re-points that cell's frame. It keeps its geometry (it is re-expressed), so its bond to the attachment may then sit in socket ±1 rather than 0. The literal reading of D98 would instead swing the cell and everything hanging off it by 45°.
- **Gen-0's frames come from the unjittered genome.** The spawn jitters only rest lengths, so the rim is exactly the old lattice; but a spawned body whose jitter flipped a tie reads back re-counted.
- **`budding 2`** depends on seed luck (above); the fixture's permanent cord drive decides it.

### 2026-11-28 (c) — Axons grow by ray cast at placement (D99); unended axons are heritable (D102, inheritance half); clockwise runs right and a migrating attachment bond swings its limb (D98 amendments)

*By the axon-growth agent, finishing a job a previous agent left part-done (its edits were reviewed, kept where right and corrected where not; listed below).* No protected constant was changed, no new constant, threshold or gene. Nothing branches on a cell type. The bleed (emission at an open tip, D102's second half) is not built: the push still skips open axons.

**1. The rule as built (`src/sim/AxonGrowth.*`, new).**
- **When.** An axon grows when it is placed: in a fruiting build step (`tryBuildStep`), and in gen-0 assembly (`assembleOrganismFromGenome`, through `growGenomeAtPlan`, which places the genome's cells at their planned layout in build order and grows each step's axons there).
- **What it is.** From its source cell along its planned direction (its bone gene: a turn in the source's local frame, read at the cell as it lies) up to its bone-length gene (its reach). The growing axon is its bone's collider: a capsule of `kBoneColliderRadius` (0.06) swept from the source out to the reach, tested against each cell's circle with `engine::core::collision::intersectSwept`.
- **What it can hit.** The live cells of its own body, the source excepted. Dead cells still in the body do not stop it. Bones never stop it (bones of one body never respond to each other, D80; a free stick touches nothing of its own body, D55). During gestation the bud is part of its parent's body, so the parent's cells and the placenta count. **Other bodies are not seen:** placement is a body's own act (the room test for a new cell is judged on its own body too), and a bond into another body would be a graft, which only the dock pass makes.
- **The first thing hit decides:**
  - its **target**: a bond as planned (its genes as they are);
  - **another cell**: a bond there if a junction faces it, that is, the hit cell's socket nearest the ray's incoming direction (in that cell's own count, ties along it) is a junction with room (empty, and the new bone clear: the re-dock rule, D76). Its bone is seated where the cells are (passive, as a re-dock seats it). Otherwise it stops at that cell's surface: a **loose axon** whose open tip touches the cell (a re-dock may take it later);
  - **nothing**: a loose axon of its full reach, its tip open.
- **A loose axon** is an open axon (`uncappedNodeId`) whose open end is an id no cell of the body has: its bone is a free stick of the length grown, rigid on its source. It pays rent by length (D86) from its one live cell, runs up debt and is pruned past its heritable grace (D95, unchanged code). Re-docking (D76) is possible meanwhile (tested).
- **Cost (D84).** A build step is priced on the length each axon is actually placed with: a bond as planned its rest-length gene, a bond to another cell its seated length, a loose axon the length it grew.
- **Pruning (D99's recycling).** A pruned axon releases its structure into the water at its booked structural mass by the D55 rule cells use (`stem::releaseAxonStructure`: the world entropy rate of it as heat, the rest free energon). **Content:** in today's code an axon holds no energon. The push takes and delivers in the same phase, and nothing is pushed into an open axon until the bleed is built. So there is nothing to drain back to its cell, and its cell's store is unchanged at pruning (tested). When the bleed gives an axon content, the drain-back minus hop entropy is still to build.
- **D67 stands for the cell itself (Q24).** A duplicated or inserted locus is seated at copy time by its own room alone: the cell and its seat (its bones to the cell it hangs off). Its other axons grow by ray cast when placed, so a duplicate's wire into the diamond ends where the diamond stops it. Until today every bone of the new cell had to be clear, and no duplicate of a kite cell could be seated. **No socket with room: the duplication fails and the bud dies.** The copy reports it (`GenomeCopyReport::lociUnseated`; the genome is left without the cell). A bud made from such a copy is marked (`BudState::unseatedCell`, bookkeeping, not a gene) and released unborn in the next reproduction pass: its placenta dies by the ordinary death path (its store goes back up the cord to the hub, D35; its structure goes into the water, D55). Before today the copy error was dropped and the bud lived (QA M2). The same holds for an inserted cell, which is seated by the same rule.

**2. Unended axons are heritable (D102, inheritance half).**
- An axon gene may have no target (`dstLocusId == 0`, `dstSocket` unseated). It is placed with its source cell, grows from its source socket along its bone gene to its reach, and stays an open pipe if it meets nothing.
- `extractGenome` reads an open axon as such a gene when its source is a cell being read and its open end has no cell in the body. That covers a loose axon, and also a stick left by a deleted cell (decision below). It used to skip every open axon.
- It is copied and jittered like every axon gene (reach and direction by the bone rules, grace by D95). It holds no bond, so it makes no junction and never migrates. A reversal has no other end to run back from, so that structural error on it is lost.
- **Fix to the previous agent's work:** `growGenomeAtPlan` gave a loose axon the body's next free id while cells of the genome were still unplaced, so the open end took a later cell's id and corrupted that cell's growth (found by `grow 6`). Loose ends now take ids above every locus id.

**3. Local-frames amendments (D98, Paul 2026-11-28).**
- **Clockwise runs right.** A right-handed cell counts from its socket 0 turning to its right, north to east on the body's own compass. That is a positive turn of the link frame: one sign in `countSign`. The gen-0 genome follows automatically: its body-frame authoring table is re-anchored through `countSign`, and the authoring hand is derived from it. Gen-0 geometry is unchanged. Right-handed kite: M north, P west, C east, A south. Left-handed: its mirror (`frames 1`, `frames 2`, `kite 1`). In each cell's own count (derived by `gen0KiteGenome`, and printed by a probe from the built genome):

  | Cell | Frame (its socket 0) | Types 0–7 | Neighbours |
  |---|---|---|---|
  | M | north (forward) | V V V J J J V V | C 3, A 4, P 5 |
  | A | north (toward M) | J J V V F V V J | M 0, C 1, flagellum 4, P 7 |
  | P | north-east (toward M) | J J J V V V V V | M 0, C 1, A 2 |
  | C | north-west (toward M) | J V V B V V J J | M 0, bud site 3, A 6, P 7 |

  These are the mirror of (b)'s table (CLAUDE.md Terminology updated). Test helpers derive the local tables through `countSign` (`kite` tables, `GenomeDerived.hpp`); none is pinned.
- **A migrating attachment bond swings the whole limb** (`reseatMutatedJunctions`). A planned bond whose junction mutated moves to the first empty socket along the cell's count (of any type; the types swap, D83). If the bond is a build-tree attachment, the cell's 0 follows its attachment bond:
  - if Y hangs off X, Y and everything downstream swing about X by the socket step;
  - if the bond is X's own attachment, X is re-counted by the step, so the bond stays in its socket 0 and X's limb turns about X.

  Room is judged where every cell is judged, at placement: a swung limb with no room waits at its build step (Paul). So the migration now takes the first *empty* socket. Until today it took the first socket with room in the planned layout, and a re-pointed cell kept its geometry. A loop bond still moves only its end. Paul confirmed the kite's tied sides (P and C re-counting off M or A by jitter) stay as they are.

**4. Evidence.**
- **Gen-0 is unchanged:** every one of the kite's 12 axons reaches its target unobstructed, in both hands (`grow 1`). The spawned body is the kite of before (`frames 1`, `kite` cases).
- **2,000 gen-0 bud copies** (hand 5's static gestation: forced start, world rates, parent at rest, every step tried with the store given; probe in the agent's scratchpad):

  | | before (b) | now |
  |---|---|---|
  | Copies with a seated duplicate | 0 (0 of 800 in the gestation agent's count) | **74** |
  | Loci added (duplicates + insertions) | 38 | 108 (74 + 34) |
  | Copies whose new cell had no room: the bud dies | (error dropped) | 22 |

  Of the 74 duplicates, 51 are built. In the other 23 plans an earlier step is blocked. The 306 axons placed with those 51 cells end:
  - 160 as planned bonds;
  - 141 loose at a cell's surface: 19 at the duplicate's original, 122 at another cell of the child;
  - 5 loose at full reach;
  - **0 bonded into the cell that stopped them.**

  The reason: on a gen-0 kite every junction holds its bond (D101: a held junction is occupied), and the socket facing an incoming ray is a vent. So a duplicate blocked by its original stops at its surface. It is wired to it only through a re-dock, which needs a free junction, and none exists. It is then pruned past its grace. Of all other steps' 19,982 axons, 19,297 are planned bonds and 685 are loose, every one in a copy whose limb swung: the swung limb's loop-closing bones point where the limb was (95 stop at a cell, 590 run to full reach).
- **Statically** (`grow 8`, genome at its planned layout, no parent, another 2,000 seeds): 69 copies seat a duplicate. Their 410 axons: 204 reach their target, 1 bonds into another cell, 187 stop at a surface (33 of them at the original), 18 run to full reach. 29 copies have a new cell with no room.
- **`hand 5`:**

  | | (b) | now |
  |---|---|---|
  | Loci added | 38 | 108 (its `addedLoci > 50` now passes) |
  | Plans with a blocked step | 306 | 404 |
  | … on the placenta | 61 | 87 |

  By copy:
  - with a swung limb: 162 of 333 blocked;
  - with no structural event: 133 of 1,191;
  - with a moved build order: 25 of 50;
  - with a lost locus: 31 of 92;
  - with a moved loop bond: 38 of 278;
  - with an added locus: 15 of 56.

  The rise is mostly the limb swing waiting for room, as Paul ruled. Unexplained blocked plans: 213 → 165, now counting a swing as an explanation (303 if not).
- **The grown length is what is paid** (`grow 4`): a loose axon of 1.7 sides costs 13.6 bytes on average (13.6155 over 2,000 builds; ledger exact).

**5. Tests.** New `tests/unit/test_axon_growth.cpp`, all gate1, all pass:
- `grow 1`: a ray reaching its target bonds; the kite unchanged in both hands.
- `grow 2`:
  - blocked by a cell whose facing socket is a free junction: it bonds there;
  - facing a vent or a held junction: it stays loose at the surface (length = side − cell radius − bone radius);
  - a later re-dock takes it;
  - the first cell in the way decides;
  - a dead cell does not stop it.
- `grow 3`: nothing hit, loose of full reach, rent by length.
- `grow 4`: D84 on the grown length.
- `grow 5`: a loose axon is pruned after its grace. It held no content, so its cell's store is unchanged; its 10 booked bytes go to the water (field + heat = 10); drift 0 every tick.
- `grow 6`: an unended gene is assembled, read back, copied exactly at rate 0, jittered at the dial, built by `buildBodyFromGenome`, and never reversed.
- `grow 7`: it regrows through gestation; the child is born with it; the energy is conserved across the birth.
- `grow 8`: the 2,000-copy census above.
- `grow 9`: a copy with an unseated cell dooms its bud. One pass later the bud is released unborn, nothing is built, the cord and placenta are gone, the hub's store is not lower, drift 0; the same start with the copy exact is not doomed.
- `socket 7` (gate1, previous agent): a migration at an attachment socket rotates the downstream layout by one socket step, in both hands, in both directions of the bond (1e-4).

**Changed assertions, each with its reason:**
- **The clockwise sign (amendment 1):**
  - `hand 4`: `countSign(Right) == -1` / `Left == 1` became `+1` / `-1`.
  - `frames 1`: M's socket 1 is at `+45°` of the link frame (was `-45°`).
  - `redock 5`: the right hand's tie turns positive (`h == 0 ? delta > 0 : delta < 0`; was the opposite).
  - `push 11`: the mouth's seeded drives and the A→C / P→C drives are read at the derived sockets (`at(M, A)` etc.; were the literals 3/4/5 and 7), and the twin's socket via `socketFacing` (was 5).
  - `kite 1` (bud-site drive): read at the derived socket `localSocketOf(C, east)` (was `== 5`).
  - `socket 3`: C's sockets are derived from the genome (were literals M 0, P 1, A 2 and a pinned type table).
- **The limb swing (amendment 2), `socket 3`:**
  - the title and every section now take the first *empty* socket (was the first with room);
  - "a bridge moves to the nearest socket with room" became "an attachment bond's limb swings to the first empty socket", with `limbsSwung == 1`;
  - "a bridge with one socket with room, far along the search" became "a swing takes the first empty socket whether or not its limb has room; room is judged at placement" (`newCellClear` is false there);
  - "no socket with room anywhere" became "no empty socket";
  - the bud-site case: the first empty socket is the only bud site, and the bud site moves to the vacated socket.
- **Copy censuses that compare in the source's frames.** A swung limb is the one re-count that is not lossless, so:
  - `socket 2` and `law 3c` (template stacks) leave out copies with a swung limb;
  - `law 3c` no longer leaves out copies with any locus event or moved bond: those re-counts are lossless under `inSourceFrames`.
- **D99:**
  - `hand 2`: "a duplicate of any kite cell has no socket with room: the duplication is lost" became "is seated by the cell alone; its axons blocked by the diamond end at the cell that blocks them". Every duplicate is seated a diameter clear; every axon reaches its target or stops at a surface, at least one is blocked, none bonds (no free junction).
  - `hand 5`: an added locus must have room for itself and its seat, laid out without its other axons (was: every bone of it clear). A limb swing counts as a change after the seating, like a later removal.
  - `law 3` / `law 3b`: the census genome carries an unended axon gene besides the kite's twelve, so the walk covers a gene with no target (exact at rate 0; jittered by its rules).
- **Fixtures only:** the kite tables' local sockets are derived through `countSign` (no assertion changed); the world state hash includes `BudState::unseatedCell`.

**Suite (build3):** 252 cases plus 6 hidden (was 242 + 6: + `socket 7`, `grow 1`–`9`).
- **gate1:** 229, 226 pass; fails `law 2`, `steric 8`, `spawn pose: a budded child`, as before.
- **gate2:** 19, 11 pass; fails `budding 1`, `budding 2`, `continuity 1`, `continuity 3`, `growth 2`, `hand 5`, `push 8`, `socket 6`, as before:
  - `hand 5` fails 2 of its old 3 claims (`addedLoci > 50` now passes);
  - `continuity 1`: its eight streams now give 4 released children (3 not gestated, 1 not released; was 5 / 2 / 1). One newly released child (stream 3) also fails the per-tick jump bound (0.049 > 0.030) beside the known bone error.
- **gate3:** 4, all pass. In one of three runs, `law 1b` and `shore 8` failed in the same process with "built worlds differ … node y 0.12/0.05": the open flake of (a). Both passed alone and in the two reruns, and the pre-change binary passed its one run.
- Both smoke tests pass.

**Open (Paul):**
- **No duplicate is wired into its original.** "A junction faces it" never holds on a kite, because every junction holds its bond (D101). Duplicates end with loose wires at the original's surface, which no re-dock can take, and they are pruned. Should a held junction be able to take a second bond? Or a vent facing the ray? Or is pruning the intended outcome?
- **A dead cell's sticks are inherited** as unended genes: they are open axons too. Intended?
- **Content.** Axons hold no energon today, so pruning drains nothing. The drain-back is to be built with the bleed.
- **Entropy at release.** Axon structure (like a cell's shell, D55) loses the world entropy rate to heat at release. D38 (all entropy as free energon) is settled but not built.
- **An inserted cell with no room also kills the bud** (the same D67 seat). Paul's words named the duplication.
- **Swung limbs block 162 of 333 plans** in the 2,000-copy measure, and their loop-closing wires grow loose. This is the rule as stated; it is the largest source of blocked steps now.
- **Headless seed 42, 6,000 ticks (`--debug 1000`) crashes at tick 2,580.** A segfault from infinite recursion in `GridDistanceField::sample` (shore boundary, D97, `ShoreBoundary::sweepCell`) on a NaN cell position. The NaN comes from organism 14, which carries two grafted computers, one of which slowly folded onto its perceptor until the two coincided (from tick 750). The sample's boundary fallback recurses forever on NaN. Before the crash: pop / campers / degraded at 0.25…1.25 days 60/56/0, 57/52/1, 55/50/3, 55/49/4, 54/48/4. The shore merge has no log entry yet, so there is no shore-era baseline to compare with. A run with the old `countSign` sign took a different path and did not reach tick 2,580 in the time allowed. The fold and the NaN guard are not this change's; the guard belongs to the shore code's owner.

### 2026-11-28 (d) — The seed-42 crash: an on-edge recursion, not a NaN; the shore keeps a body's own cells apart; non-finite input is a reported bug

No protected constant was added or changed. No new tunable constant, threshold or gene. Nothing branches on a cell type.

**1. The crash (entry (c)'s open item).** `--headless --frames 6000 --seed 42 --debug 1000` segfaulted at tick 2,580 with `GridDistanceField::sample` recursing without end. Entry (c) put this down to a NaN cell position. That was wrong:
- every cell position was finite at the end of every tick up to the crash;
- every sweep in the crashing tick had finite input;
- the crash was a different body's shore pass. `sample` on a point exactly on a straight shore edge falls back to central differences of `distance`, and `distance` called `sample`. Both points of the difference are on the edge too, so the two recursed into each other until the stack ran out.

The order agent found the same bug at tick 5,825 in its copy. Its fix is taken verbatim, so the merge is clean: `distance` is now computed directly, and the value it returns is unchanged.

With that fix alone, the run completes with no non-finite position. But it showed a real fault behind entry (c)'s story:
- 2,224 pair-ticks with two cells of one body under 0.05 apart;
- 8,543 pair-ticks under half a diameter;
- one grafted computer and the perceptor of organism 14 sat on the same concave shore-corner point (75.6, −72.0) at tick 2,579.

None of these became a NaN: every normalisation in the engine and the sim already had a defined fallback (audited; none changed).

**2. Root cause of the coincidence: the shore pass had no excluded volume (D47 vs D97).** I traced it pass by pass, from the graft at tick 732 on. The body step resolved its overlaps, but `resolveShoreContacts` broke them again:
- it stopped each cell's own move on its own;
- it then alternated bone projections with shore stops, with the shore having the last word;
- the body's own exclusion was never in that solve.

So a cell that was stopped and a neighbour that went on could end up overlapping. In a concave corner, two cells driven into it both stopped at the one point a circle can occupy there.

**3. The fix (`src/sim/OrganismKinematics.cpp`, `resolveShoreContacts`; physics in the existing grammar).**
- **The exclusion is in the solve.** Each round now runs: bone projections, then the body's own exclusion, then shore stops; the shore still has the last word. The exclusion uses the body step's rules (`organismCollisionFilter`, cell circles and bone capsules, discrete at the pose).
- **A jam.** Sometimes the stops still press two cells of the body closer than the body step left them and closer than a diameter. Then the wall has jammed the body's change of shape. The body keeps its start-of-tick shape and moves by its root's travel alone, clipped rigidly at the shore, as a body without dynamics already is. That pose meets the shore and is no worse than the start for any pair. So the shore can never put two cells of one body closer than the body step and the start left them. The comparison is strict (no epsilon). Measured jams deepen an overlap by 0.003 to 0.3, never by float rounding (3,404 jams over 3,000 ticks: none under 1e-3).
- `ShoreBoundary::jamCount()` is new telemetry.

**4. Non-finite input is a bug signal, never physics.**
- **The field and sweep** (`engine/core/collision/GridDistanceField.*`): `cellIndexOf` asserts in a debug build. In a release build it maps a non-finite point to cell 0 instead of converting NaN to int, which is undefined. `distance`, `sample` and `solidAt` answer an infinity with normal +X, and `sweepCircle` returns a non-finite move unchanged and unblocked. The sweep's sphere trace always advances: a step below float resolution of its parameter takes `nextafter`, so a very long finite move cannot spin. Nothing recurses.
- **The broad phase** (`SpatialHash.cpp`): a box with a non-finite bound goes to the oversize list, where it overlaps nothing. It is no longer converted to cell indices.
- **The population** (`src/sim/NonFiniteWatch.hpp`, new, header-only): `CellPopulation` checks every body after each pass that can move a cell:
  - at the start of the tick;
  - inside locomotion, after tumble/stroke/drift, the body step, the map edge and the shore;
  - after the cross-body exclusion, the shore clip of shoves, reproduction, the dock (HGT) and the dead-tissue disposal.

  It records the first non-finite position (tick, organism, cell, pass) and writes it once to stderr. The headless debug session prints a summary line at the end. Nothing in the world reads the watch.

**5. Tests.** New `tests/unit/test_shore_integrity.cpp`; no existing assertion changed.
- `integrity 1` [part][gate1]: a kite in a concave shore corner of the seed-42 still world, driven in by 100 rigid turns and travels (5 headings × 5 turns × 4 travels). Every cell stays a radius off the waterline. No pair ends closer than min(diameter, what the move left it). 13 of the 100 moves jam. With the old pass the test fails: 18 assertions, a worst shortfall of 0.75, and 8 pairs under half a diameter.
- `integrity 2` [part][gate1, release only]: the field, the sweep and the spatial hash terminate on NaN and infinite input. An on-edge sample has the right normal. A 4×10⁷ move ends. A NaN box pairs with nothing.
- `integrity 3` [part][gate1, release only]: a NaN put into one cell of one body is reported as tick 6, that organism, that cell, "start of tick", and the run goes on.
- `integrity 4` [law][gate3]: the seed-42 headless world (60 campers, feedbag, population-scaled food), 6,000 ticks. No non-finite position, ledger drift 0, and no two cells of one body under 0.1 diameter (measured minimum 0.236 world units, 0.197 diameter). About 75 s.

**Suite (build3).**
- **gate1:** 232 cases, 229 pass (+3 new). Fails `law 2`, `steric 8` and `spawn pose: a budded child`, as before.
- **gate2:** 19 cases, 11 pass. Fails `budding 1`, `budding 2`, `continuity 1`, `continuity 3`, `growth 2`, `hand 5`, `push 8`, `socket 6`, as before.
- **gate3:** 5 cases, all pass (+`integrity 4`; 2 min 53 s in all). No law 1 flake in this run.

**World (seed 42, headless debug, 6,000 ticks).** It completes, with no non-finite position.

| | edge fix only | + this change |
|---|---|---|
| pop / campers at tick 1,000 | 57 / 52 | 58 / 50 |
| pop / campers at tick 3,000 | 55 / 47 | 55 / 47 |
| pop / campers at tick 6,000 | 40 / 32 | 38 / 26 |
| births | — | 0 |
| ledger drift | 0 | 0 |
| own-body pair-ticks under a diameter | 22,778 | 10,851 |
| own-body pair-ticks under half a diameter | 8,543 | 71 |
| own-body pair-ticks under 0.05 | 2,224 | 0 |
| minimum distance between two cells of one body | 0.000 | 0.236 |
| shore jams | — | 6,437 (about 2% of body-ticks) |
| `CellPopulation::tick` ms/tick | 12.2 | 11.8 |

**Open (Paul):**
- **D47 still does not hold in full.** What is left is the body step's own residue: the 2026-11-27 rule that bones get the last word, with overlap left visible. Its worst case is a kite turned inside out. Orgs 4 and 48 have their diagonals at about 0.8 instead of 1.78 for thousands of ticks (8,990 of the 10,851 pair-ticks above). It starts when a shore stop leaves bones stretched. The joint state is then measured within the joint limits, and the next FK rebuilds the body folded. The shore can no longer cause coincidence, but this fold is a kinematics decision: should a body step that cannot unfold keep its start shape, as the shore's jam does, or should the joint limits enter the position solve?
- **The jam is new physics in the stated grammar.** It is applied only when the shore and the body's own exclusion cannot both hold. In it, a body touching a concave shore keeps its shape and its yaw for that tick, about 2% of body-ticks on seed 42. It needs your yes or no.
- **The headless debug world gave no births in 6,000 ticks.**


### 2026-11-28 (e) — The shore is a collision boundary that only blocks; no freeze; tide as per-cell drag (D97)

*Built in a separate copy of the tree by a parallel agent and merged by the integrator; logged after entries (c) and (d), which landed on the main tree first.*
#### 2026-11-28: D97, the shore as a collision boundary (shore agent)

Built to claude/design/shore-collider-v1.md (Paul's decisions 1–6). Not committed.

**The problem it removes.** A body froze whole when its actuator's cell was dry: no stroke and
no tide. The flood carried bodies up to the dry edge (`shoreAdvection` drives dry edge cells
too), and the trailing actuator pushed the mouth ashore until it was dry as well. On seed 42 an
average of 36 of about 50 bodies had a dry actuator at any moment.

**Rules as built.**
- No whole-body freeze (decision 1). `lastInWater` is now only the actuator's own cell, and it
  gates only the actuator's work.
- The current (decision 2) acts per cell. Each wet cell gets its own flow (`shoreAdvection` at
  that cell, as energon gets). A dry cell gets none, even at the dry edge on the flood. The body
  step's floating base takes the mean over every cell, dry cells counted as zero (the resultant
  on the whole mass). Each non-root cell's drag takes its own flow
  (`ArticulatedStepParams::nodeMediumVelX/Z`, new and generic in the engine). The bones carry it
  to the rest of the body. It is free.
- Thrust needs water (decision 3): no stroke unless the actuator's cell is wet (as before).
- The shore (decision 4) is `engine::core::collision::GridDistanceField`, new and std-only: a
  signed distance field over the height grid's squares, solid = `!BarrenWorld::isWet`. It is
  exact point-to-square, using a feature transform over 3×3 neighbours. `sweepCircle` sphere
  traces the move, bisects to the first point where clearance drops below
  `min(clearance at start, 0)`, and slides the remainder (up to 2 slides). It never moves a
  circle its own move did not take it. `ShoreBoundary` (src/sim) rebuilds the field only when the
  wet mask changed. In still water it also skips the mask scan when the level is unchanged.
- A body's own move: in `runLocomotion`, after the body step and the map-edge clamp, every node
  is swept from its start-of-tick position (`resolveShoreContacts`). The stop is then carried
  through the bones: unpinned bone projections alternate with shore stops (up to
  `kBoneDistanceConstraintIterations` rounds), and the shore has the last word. After that the
  root yaw is re-fitted, the joint state is re-measured, and the root velocity into the shore is
  removed (an inelastic wall). A body without dynamics is clipped rigidly.
- Cross-body shoves: after the steric pass, every shoved body's rigid shove is clipped the same
  way (`clipRigidMoveAtShore`).
- Dry cells resist (decision 5). A dry cell takes no share of water-borne motion: the current,
  the stroke's glide and the tumble's turn are all scaled by the body's wet share (wet cells /
  all cells). The stroke costs the same bytes either way. No new constant. There is no existing
  land-friction term: carried root momentum decays by the same `kBodyLinearDrag` on land as in
  water.
- Decision 6 follows from the above. Stranding happens only when the waterline passes a cell,
  and a rising tide brings back the current.

**Numbers.** Seed 42, the visual app's world (60 campers, population-scaled food, no feedbag),
6,000 ticks. Probe source:
/tmp/claude-0/-home-claude/9c51dafc-e9b3-597e-8e8d-3367645158f2/scratchpad/shore/probe/world_probe.cpp

| | before | after |
|---|---|---|
| mean bodies with a dry actuator | 36.3 | 0.7 |
| mean bodies with any cell dry | 39.5 | 2.2 |
| mean bodies wholly dry | 33.3 | 0.1 |
| onsets of wholly dry | 1015 | 2 |
| alive at tick 3400 / 3600 / 6000 | 58 / 44 / 40 | 56 / 48 / 43 |
| births | 0 | 1 |
| ledger drift | 0 | 0 |
| `CellPopulation::tick` ms/tick | 8.6 | 12.7 (two runs, 12.65–12.81) |
| cross-body contact pairs / steric sub-steps per tick | 2.4 / 1.2 | 58.6 / 11.4 |

Most of the extra time is crowding, not the collider: bodies now pile up against the waterline
instead of lying spread on land. The field update costs
0.55 ms/tick, and it rebuilds on most tidal ticks.

**Tests.** tests/unit/test_shore_collider.cpp, `shore 1`–`7` in `[part][gate1]` and `shore 8` in
`[law][gate3]` (24 campers, 1,500 ticks, two runs; about 30 s). They cover:
- stop and slide at the waterline, with no gain;
- a thin spit;
- rebuild only on change;
- the ebb leaving a circle in place;
- the kite at the shore, head-on and at 0.6 rad;
- a dry actuator giving no thrust;
- a half-stranded kite dragging itself off at its wet share;
- the ebb stranding a still kite in place, and the flood floating it;
- the ebb carrying every cell seaward;
- ledger drift 0 every tick, and determinism.

There are no new failures in gate1, gate2 or gate3 beyond the known baseline.

**For Paul.**
1. A shore stop now lowers the actuator's resistance reading (actual / intended displacement), as
   any other obstruction does. That is proprioception, not a land sensor, but it is information
   about the shore that the body did not have before.
2. The tumble now needs a wet actuator and is scaled by the wet share. The decisions name only
   the stroke. Without this, a stranded body's free turns ratcheted against the wall: a dry cell
   may only move shallower. This needs your yes or no.
3. Land friction: none was added (it would be a new constant). Muscle flex on a stranded body
   can still ratchet it toward the water. Measured over 6,000 ticks: one body left wholly dry
   ground during an ebb.
4. Crowding at the waterline: the flood current presses bodies against the wall, which raises
   steric cost and contact.
5. tests/TEST_PLAN.md's gate table counts (gate1 cases, gate3 3 cases / 60 s) are now stale. I
   did not edit docs.


### 2026-11-28 (f) — The world is order-independent again: simultaneous steric pass and shore clip; id-ordered organism loops (law 2)

*Built in a separate copy of the tree by a parallel agent and merged by the integrator; logged after entries (c) and (d), which landed on the main tree first.*
#### 2026-11-28 — The world made order-independent again (law 2)

*By the order-independence coding agent, finishing an interrupted job in this copy. No constant,
socket, genome or placement code changed; nothing committed.*

**What depended on order, and how it is resolved**

- **Cross-body steric pass** (`resolvePopulationStericExclusion`, `OrganismKinematics.cpp`). It was a
  Gauss-Seidel sweep in contact-list order, and the colliders were built in population order, so
  with three or more bodies in contact the result depended on the order of the population (law 2's
  1e-3 at tick 42). It is now **simultaneous (Jacobi)**, like the push (D11): every response of a
  sweep is measured at one pose, and every body then moves at once by the sum of its pairs'
  responses. A pair of rigid bodies responds along its deepest contact. Its other contacts are the
  same overlap seen through other shapes, and summing them would push the pair apart several times.
  Colliders are built from keys, never list positions: bodies by organism id, then a body's cells
  by node id, its bones by (parent, child) node id, and its free tips by axon id. So the contact
  list and every float sum come out the same to the bit. The start pose is matched by organism id.
  The pass reports each organism's shove (`organismShoveX/Z`). Sub-stepping is unchanged.
- **Shore clip of shoves** (`clipRigidMoveAtShore` / `clipRigidTranslation`). The clip took the move
  from `nodes[0]`'s displacement (a list position) and clipped it cell by cell, each cell's clip
  feeding the next (an order-dependent slide). It now takes the shove the cross-body pass reports.
  Every cell is judged against the same move, and the move becomes the strictest allowance (the
  shortest; between equals, the lowest node id). This repeats until no cell blocks. The same
  function serves the own-move stop of bodies without dynamics.
- **Sequential world-sharing passes in `CellPopulation::tick`.** These were not in the diagnosis.
  Without the steric order dependence, law 2 (strengthened) fails at tick 205 on **bites on one
  string**: two mouths on one string, and whoever goes first gets the bytes. Mouth anchors and
  energy released to the field are ordered the same way. The per-organism loops (activations and
  receptors, mouth stickiness, ingestion with locomotion, push, upkeep, learning) now go through an
  index sorted by organism id. The vector itself is not reordered, so law 2 still tests the
  physics passes, which come in between.
  - Before the whole-population passes that resolve in vector order (budding with next ids,
    HGT docks and grafts, disposal with piece ids), the vector is put in id order. In a normal run
    it always is (newborns get higher ids and are appended), so this is one `is_sorted` a tick.
- **Kept from the previous agent:** the simultaneous steric pass, the id-ranked colliders, the
  shove-based clip, the `GridDistanceField::distance` fix, the law 2 strengthening and `steric 10`.
  **Replaced:** its blanket `stable_sort` of the population at the top of the tick. That made
  every later pass id-ordered, but it also erased law 2's permutation before any pass ran, so law 2
  could no longer catch an order-dependent physics pass.

**Two bugs found on the way (both pre-existing)**

- `GridDistanceField::distance` called `sample`, whose fallback on the waterline itself takes
  central differences of `distance`. Along a straight edge the two recursed into each other without
  end. The base copy segfaults on seed 42 at tick 5,825 (exit 139). `distance` now computes the
  signed distance alone; the value is unchanged. Pinned by a new section in `shore 1`.
- `makeHeightAtXZ` (`OrganismKinematics.cpp`) returned a lambda that captured its own by-value
  parameters `cellSize` and `heightScale` **by reference**, so it read a dead stack slot.
  Bodies posed by static forward kinematics (non-articulated, e.g. a one-cell piece) got a garbage
  `worldY` (1e37, -3000) that differed from run to run. It never reached x/z, so the dynamics and
  ledger matched, but the world state hash did not. Seed 42: two identical runs parted at tick 647
  (organism 49). Base shows the same kind of transient difference (tick 2,000). Valgrind does not
  see it. It now captures by value, and two seed-42 runs match every 100 ticks over 6,000. This is
  probably the open `law 1` flake of 2026-11-28 (a).

**Numbers (seed 42, 6,000 ticks, headless probe, `cells.tick` only; before = base + the distance
fix, since base crashes)**

| | before | after |
|---|---|---|
| ms/tick (two runs each, serial) | 12.57, 12.60 | 13.42, 13.06 (reversed every tick: 13.17) |
| worst audit drift | 0 | 0 |
| organisms at end | 37 | 39 |
| ticks with sub-steps / at the 64 clamp | 3,113 / 112 | 3,509 / 91 |

- Reversing the population before every tick gives the same world hash as the plain run.
- About 4–6% slower. The trajectories differ from base, so the sub-step tick counts differ as well.
- `steric 8`: unchanged. It still hits the clamp (64 sub-steps; gap 6.68, 82 crossings) and still
  fails `substeps < kMaxCrossBodySubsteps`. Sub-stepping and the clamp are untouched.

**Tests**

- `law 2`: the population is reversed on even ticks and randomly permuted on odd ones, for 400 ticks
  (was: reversed, 200). New: `contactTicks > 0` (bodies met: 398 ticks) and
  `fieldVectorOrderDiffers == 0` (was printed, not asserted). **Passes.** Mutation check: with the
  ingestion loop back in vector order, it fails at tick 205.
- `steric 10` (new, part): three kites driven into mutual contact. All 6 orderings, each also with
  every body's cells and axons reversed: identical to the bit, at two travels (4 and 47 sub-steps).
  **Passes.** Mutation check: the old Gauss-Seidel in list order gives 6/12 and 4/12.
- `shore 9` (new, part): 40 coast sites × 3 shove angles, cells as built vs reversed. All 120 are
  identical, the shove stays rigid, and no cell ends deeper onto land than it started. **Passes.**
  Mutation check: the old sequential clip gives 71/120.
- `shore 1`: a new section, a point on the waterline (distance 0, normal out of the land). Passes.
- Gates. All failures are the known baseline; none are new, and `law 2` now passes.
  - gate1: fails only `steric 8` and `spawn pose: a budded child`.
  - gate2: fails `budding 1`, `continuity 1`, `continuity 3` (both sections), `growth 2`,
    `hand 5`, `push 8`, `socket 6`. Its printed diagnostics are unchanged.
  - gate3: all pass, drift 0.
  - `steric 3` moved slightly but still passes: closestRoots 2.30 → 2.33, contactTicks 67 → 68 of
    89. Smoke passes.

**For Paul**

- **Contested bites (and docks, grafts, buds) are resolved by organism id: older first.** This is a
  stable key, not list position, but it is still a priority rule. Making them simultaneous too
  (a contested string shared by the mouths on it) would change ingestion and HGT semantics, so it
  is your call.
- Inside one body, the bone-distance solver and the own-move shore stop (`stopNodesAtShore` sums
  normals in cell order) are still Gauss-Seidel in skeleton or cell order. Law 2 permutes organisms
  only; whether a body's cell order should also be a law is open.
- The pair response along its deepest contact is a rule choice. It adds no constant or threshold.

### 2026-11-28 (g) — Heritable socket count (D92) and even spacing (D100): a copy duplicates, inserts or deletes a socket; n sockets sit 360/n apart

*By the socket-count coding agent. No protected constant was changed; no new tunable constant, threshold, gene type or special case; nothing branches on a cell type. Nothing committed.*

**Paul's decisions.** D92: "Socket count is heritable: 8 per cell is the base, and a copy can duplicate, insert or delete a socket at the entropy rate, like every other structural gene. An extra socket must be paid for; bad geometry is left to selection." D100: "Sockets stay evenly spaced: with n sockets they sit 360/n apart, counted from the attachment in the organism's handedness (D98). Membrane physics decides spacing, not a per-socket angle gene."

**1. The rule as built.**
- **The gene.** A cell's socket count is the length of its `LocusGenes::socketTypes` (now a vector). Every per-socket value follows it: each template's routing vector has n drives, its expected pattern n + 1 slots ([own, s0 .. s(n-1)]), and the register's input pattern is sized per cell (`RegisterInputs`). `kRegisterSocketCount` (8) is only the gen-0 seed and the default of a cell nothing seeded (`allVents()`). The socket rent (D93/D96) already counted the real count: `socketRentPerTick` = n × 0.03.
- **Geometry (D100, `LocalFrames.*`).** Socket i of n sits at the local turn i × 2π/n from socket 0, counted in the hand. A cell's frame now carries its count (`SocketFrame::count`; `cellSocketFrame` reads it off the cell, `genomeFrames` off the genes), so every socket-to-turn conversion uses the cell's own count: `socketLocalTurn(s, n)`, `socketLinkTurn`, `nearestFreeSocket(turn, n, taken)`, `socketAlongCount(s, k, n)`, and frame changes (re-counting rounds to the cell's own spacing). At n = 8 the expression is the old one to the bit (`kTwoPi / 8`), so gen-0 is unchanged. Every fixed `[8]` array in the sim (seating, migration, growth, HGT docks, the push, the placenta plan) is now sized by the cell.
- **The copy operators (`applySocketCountErrors`, Genome.cpp).** Appended after every other draw of the copy (after the grace genes), so no earlier draw moved. The records are the sockets: every socket of every cell (the loci in genome order, then the placenta's cell) has one chance at the structural rate (3%); when it fires the op is drawn with the existing structural mix (`drawStructuralOp`: deletion 0.5, duplication 0.35, insertion 0.15, the mix of loci and axons). Records added by an op are not drawn again. On socket k:
  - **duplication:** a copy of socket k at k + 1, with its type, its drive and its expected value in every template. Axon ends stay on the original, so the copy is empty (a held junction's copy is an empty junction).
  - **insertion:** a fresh socket at k + 1. Its type is drawn with equal odds over the four types (one draw: a flip's equal odds, with no old type to leave), its drive is 0 in every template (a closed valve, the empty-socket seed), and its expected value is redrawn over the byte scale in every template (one draw each, as an inserted template's pattern is).
  - **deletion:** socket k is removed, unless it is socket 0 (the attachment) or occupied (an axon end of the plan sits in it; on the placenta its planned cord and feed). Then the op is lost; the draw is still made. **Why lost rather than migrate:** a deletion that forced the bond to move would fold a second structural event (a migration) into the first. A held socket is anchored by its bone (D101: a held junction is occupied), and only free membrane can be lost.
  - Socket 0 is never moved: an insertion or duplication lands at k + 1 ≥ 1. **Minimum:** 1, structural (socket 0 cannot be deleted). **No maximum constant:** the only limit is the byte index (`kNoSocket` = 255); an op that would reach it is lost.
- **A count change swings the plan.** Every axon end stays in its socket, the record, with its index renumbered, so a bond's socket moves from i × 2π/n to i' × 2π/n'. The plan follows as with the limb swing of (c):
  - a cell Y hanging off X (its build-tree attachment): X's bones to Y turn by the socket's move in X's count. Y's frame faces X's socket (D98), so it follows, and Y with everything downstream swings about X as one rigid piece;
  - a loop bond (neither hangs off the other): no cell moves, and the bones are kept. Its end sits in its socket at the new angle, as a migrating loop bond's end does;
  - X's own attachment bond is in X's socket 0, which no op moves;
  - an unended axon (D102) keeps its bone: it is no bond.
  - No re-anchoring is needed: the build tree depends on lengths only. Room is judged at placement, as everywhere (D99): a swung limb with no room waits at its build step.
- **The 2D packing limit (D49: neighbours need about 57° under steric exclusion) is physics here, not a rule.** A rim with sockets closer than 57° can exist and is paid for, but two cells grown on neighbouring sockets at a nominal bone overlap, and the room test refuses the second. `sockets 4`: the kite's mouth at 16 sockets puts its three bonds 22.5° apart. The plan places 3 cells, then the next step waits.
- **The placenta** is a cell (type-blind): its socket list mutates like any other. Its cord is its socket 0. Its feed is the socket nearest the half-turn in its own count (`plannedPlacentaSockets`; socket 4 of 8; for an odd count the tie goes along the count). Its seeded feed drive sits on a socket record, so a count change can leave the feed on a socket with drive 0. That child is then not fed (bad geometry, left to selection).
- **Telemetry** (`GenomeCopyReport`): `socketsDuplicated`, `socketsInserted`, `socketsDeleted`, `socketDeletionsLost`, `socketListsChanged` (locus ids, 0 = placenta), `bondsTurnedByCount`, `limbsSwungByCount`. Test-exposed ops: `duplicateLocusSocket`, `insertLocusSocket`, `deleteLocusSocket`.
- **Unchanged:** the legacy hub-socket grammar (`WorldBinding`, stem BIND records, `NeuronStem`) stays at 8: it is the body-frame grammar of the legacy test morphologies. The cord's exit-socket gene still shifts within 0..7 and is read modulo the hub's count where it is used (only gen-0 seeding and the test-only forced start).

**2. Evidence.**
- **Even spacing (`sockets 1`):** for n = 5..12, both hands and three frame turns:
  - socket i is at turn + sign × i × 360/n, and socket 0 is the attachment;
  - neighbours along the count are one spacing apart, and every direction reads back as its socket;
  - moving any site but socket 0 off the even ring raises the 1/d repulsion energy;
  - at 8 every turn is bit-identical to before.
  - On the kite with its mouth at n = 5..12, each cell hanging off M faces its socket.
- **Operators at the dial (`sockets 2`, 6,000 copies of the 40 sockets):**
  - events 7,138 / 240,000 (0.0297);
  - deletions 3,572 (lost 1,371, the expected share of undeletable sockets: 15 of the kite's 40), duplications 2,429, insertions 1,137;
  - all within 5σ of the dial and the mix;
  - an inserted socket's type is uniform over the four types (8,000 draws);
  - the counts add up cell by cell;
  - every attachment stays in socket 0 and every bond on a junction.
  - Exact at rate 0, with no draw made.
- **In the copy (`law 3c`, 12,000 copies):** events 12,595 / 424,160 (0.0297); deletions 6,439, duplications 4,232, insertions 1,924; every per-socket gene sized to its cell.
- **Rent (`sockets 3`):** n × 0.03 for n = 1..16. A lone cell measured over 40,000 ticks pays 0.147 for 5 sockets and 0.357 for 12.
- **Swing and room (`sockets 4`):**
  - for n = 5..12, both hands, the build step places each cell hanging off M along M's socket at its new angle (1e-4), and its frame faces it;
  - M at 7 sockets builds all four cells, each placed along its new angle;
  - M at 16 places 3 cells and the next step waits;
  - no two cells overlap in either case.
- **Gen-0 unchanged (`sockets 5`):** 8 sockets per cell and on the placenta, registers 8 / 9, and a copy with no socket event keeps every count at 8. The kite tests, `frames 1`–`5` and the headless smoke checksum (107814) are unchanged.
- **Ledger and determinism (`sockets 6`):**
  - a child built from a genome with M at 7 and C at 9 is born with those counts, and energy is conserved across the birth;
  - a fed kite whose cells hold 9, 11, 12 and 9 sockets lives 1,000 ticks with world drift 0 every tick, and a twin run is bit-identical every tick.
- **2,000 gen-0 bud copies (`sockets 7`, gate2; hand 5's static gestation):**

  | | children | plans built | plans with a step that waits |
  |---|---|---|---|
  | a cell or the placenta not at 8 | **1,215** (a body cell: 1,028; only the placenta: 187) | **792** | **423** |
  | every count 8 | 785 | 630 | 155 |

  - 612 copies swing a limb by a count change, and 299 of those plans wait.
  - Cells by count: 6: 12, 7: 454, 8: 6,666, 9: 813, 10: 40, 11: 1.
  - The kite is tight: one socket more on M (9) brings A within 40° of C or P (1.15 apart, under a diameter of 1.2), so that step waits. One fewer (7) still builds.
- **`hand 5`:** plans with a blocked step 404 → 578. Unexplained 165 → 115, now that a limb swung by a count change counts as an explanation. It fails on the same two claims as before.
- **Headless seed 42, 6,000 ticks (`--debug 1000`):** no crash, no non-finite position. Pop / campers / degraded:

  | Days | Pop | Campers | Degraded |
  |---|---|---|---|
  | 0.25 | 60 | 58 | 0 |
  | 1.0 | 58 | 54 | 2 |
  | 1.75 | 57 | 53 | 2 |
  | 2.0 | 43 | 39 | 2 |
  | 3.25 | 39 | 35 | 1 |

  89 s on the shared machine, not compared with a base run.

**3. Tests.** New `tests/unit/test_socket_count.cpp`: `sockets 1`–`6` (gate1) and `sockets 7` (gate2). All pass.

**Changed assertions, each with its reason:**
- `law 3c`:
  - kCopies 4,000 → 12,000 (a sample guard: copies with a socket-count change are left out of the per-socket and per-record counts);
  - the placenta's flip census leaves out a changed placenta list;
  - the template-stack census leaves out a cell whose list changed, and copies with a limb swung by a count change (as it left out `limbsSwung`);
  - the axon-record, vent-flip and record checks leave out copies with any socket-list change (renumbered ends). The ops are the copy's last draws, so none of this biases the earlier counts;
  - **new:** the socket-count census (events at the dial, the op mix, the counts add up, every template sized).
- `law 3` / `law 3b` (the walk): new fields `.socketCount` and `.template.slots`, exact at the jitter dial. The template walk compares the shorter of two lists.
- `socket 2`:
  - kCopies 6,000 → 9,000 (the junction-flip sample guard, `total > 300`, fell to 270 once changed cells were left out);
  - cells whose socket list changed, and copies with a count-swung limb, are left out (they are renumbered).
- `socket 3` (the copy re-seats):
  - 400 → 600 copies (the `swapsChecked > 10` sample guard);
  - the type-multiset swap check leaves out copies with a socket-count change;
  - `s < kWorldHubSocketCount` → `s < the cell's count`.
- `socket 4`: copies with a socket-list change are skipped, as re-seats are (a renumbered seat).
- `push 11` (genome section): `socket < 8` → `< the cell's count`; `holder.size() < 8` → `< count`.
- `hand 5`: a limb swung by a count change counts as an explanation, like `limbsSwung`.
- **Fixtures only** (no assertion changed):
  - call signatures take the base count (`socketLocalTurn`, `socketAlongCount`, `nearestFreeSocket`);
  - `kAllVents` → `allVents()` (a dynamically initialised global raced static initialisation);
  - drive arrays → `SocketValues`;
  - `RegisterInputs` sized;
  - `t.drive = {}` → `fill(0)` in `rent 4` and `rent 9` (on a vector it emptied the drives);
  - default-constructed type maps sized (`kite` tables, `socket 1`);
  - the world state hash reads socket types by content (it hashed the fixed array's bytes).

**Suite (build3):**
- **gate1:** 240 cases (234 + 6 new), 238 pass. It fails `spawn pose: a budded child` and `steric 8` on the same assertions as the baseline binary.
- **gate2:** 20 cases (19 + 1), 12 pass. It fails `budding 1`, `budding 2`, `continuity 1`, `continuity 3`, `growth 2`, `hand 5`, `push 8` and `socket 6`, as before. **New inside `continuity 1`:** `releasedStreams >= 4` fails (3: copy 2 now carries a count change and its plan waits).
- **gate3:** 5 cases, all pass.
- Gate-not-empty checks and both smoke tests pass.

**Open (Paul):**
- **Rate per op.** Each socket has one chance at 3%, and the op comes from the existing mix, so a deletion fires at 1.5%, a duplication at 1.05% and an insertion at 0.45% per socket. The alternative is three independent draws per socket at 3% each.
- **Load.** 40 sockets × 3% is about 1.2 events per copy: 61% of children have some count other than 8, and 35% of those plans wait for room. Is that the intended dial?
- **The placenta's feed** is derived (the socket nearest the half-turn), not a record, so a count change on the placenta can move the feed off its seeded drive. Should the feed be its own socket record, so that it follows its socket?
- **Loop bonds and unended axons keep their bones** when their socket moves; only tree limbs swing (as in (c)). Swung kites then grow their loop wires by ray cast.
- **The planned layout** (`plannedLayout`, used for D67 seating) lays cells out along the kinematic tree (the shortest bones), and the build places them along the build tree. After a swing the two can disagree: on the kite, A comes off M in the build and off a side in the layout.
- **The cord's exit-socket gene** still shifts within 0..7 (read modulo the hub's count). It matters only for gen-0 seeding and the test-only forced start.

### 2026-11-28 (h) — Genome save and load (D59); life tests for rungs 1 and 4 and the two H1 objectives (D104)

*By the genome-file and life-test agent. No protected constant was changed. There is no new simulation constant, threshold, gene or special case, and nothing branches on a cell type. Nothing was committed.*

**1. Genome files (D59: "plans can be saved at the end of a run and reloaded to start the next").**
- **Code.** `src/sim/GenomeIO.{hpp,cpp}`: a hand-written JSON writer and a strict reader. No library is vendored, and none was added.
- **Format `evolab.genome/1`.** The top level holds `format`, an optional `note`, and the sections `loci`, `axons`, `organism`, `fruiting`, plus `assemblyRecords` (the legacy bind and chain records; a genome read off a body holds none).
  - Each locus and each axon is split into its **assembly** (how the part is put together) and its **component** (what the part is). A locus's assembly is its socket string, one letter per socket: J junction, V vent, B bud site, F flagellum; its length is the cell's socket count (D92). An axon's assembly is its two sockets and its bone (`boneRestLength`, `boneAngle`, `boneMuscle`). The components carry the per-cell and per-axon genes, with the register as a list of templates `{width, expected, drive}`.
  - Field names are the C++ names.
  - Id 0 and an unseated socket are written as `null`. An unended axon gene (D102) is `"dst": null`, `"dstSocket": null`.
  - Every socket, bone angle and cone direction is in its cell's local frame (D98), as the Genome holds it.
- **Bit-exact floats.** Each float is written as the shortest `%.Ng` (N = 1..9) that reads back to the same bits; a whole number is written without an exponent. -0 stays -0, and a non-finite value is refused. `genome io 1`: 199,230 random finite bit patterns all read back, along with min, denorm_min, max and next-after-1.
- **The reader is strict.** Every key is required; an unknown key, a duplicate key, a wrong type, an out-of-range integer, id 0 written as an integer, a bad socket letter, a non-finite number, a trailing comma or trailing content is refused with its path (`genome io 3`, 13 cases). On failure the output genome is unchanged.
- **Law 3 covers the file.** The writer and the reader unpack every Genome struct by a structured binding of its exact field count, so a new field does not compile in `GenomeIO.cpp` until it is written and read.
  - New `law 3d` (gate1): a scrambler, also by exact-count structured bindings, sets every field of 400 genomes to random values away from their defaults: any finite bit pattern, -0, denormals, ids 0 and kNoSocket, 0–12 sockets, 0–3 templates of 0–12 slots, 0–14 axons, bind and chain records, any build order. Each genome is saved, loaded and walked by law 3's census: **101 fields walked, every one exact**. Re-saving gives the same text.
  - `genome io 2`: gen-0 plus an unended gene, and 300 copies at the world's rates (225 with a structural change), each round-trips to the same text.
- **The gen-0 file.** `data/genomes/gen0-kite.json` is the kite as `seedCamperAt` spawns it with spawn seed 42, the clean room's: its seeds and spawn jitter are drawn on that stream, and the site does not enter the genome. New `gen0SpawnGenome(seed)` (CellPopulation.hpp) shares `seedCamperAt`'s draws (one helper, `spawnGen0Camper`, so the two cannot drift apart). Regenerate with `evo-lab --save-gen0-genome <path> --seed 42`. `genome io 4` checks that the file is the writer's text of today's gen-0, and that the clean room's own gen-0 body reads back as it. In this jittered kite, P and C hang off A (their A sides are the shortest), so their socket 0 faces A (P `JVVVVVJJ`, C `JJJVVBVV`). The authored table hangs them off M.
- **Spawning from a genome.** `spawnOrganismFromGenome` (StemBinding.hpp) goes through the gen-0 path:
  - `assembleOrganismFromGenome`: cells, axons grown at the plan, the build-plan records and sockets;
  - the world-given store (`storageBytes`, water-filled by the genome's own cap factors);
  - the D55 structure endowment (`Organism::endowGen0Structure`, split out of `finalizeSpawn` with no change to its draws).
  
  Nothing is seeded or jittered. The factory re-derives every bone from the plan records (one mean bone per recorded pair, the rest composed along them). That is right for gen-0's spawn jitter, but on a loaded genome it moved bones by float rounding (≈1e-7) and would replace an evolved pair's two bone genes with their mean. So each axon that grew to its target gets its own bone and socket genes back, as a born child has them (`buildAxon`). Measured in `genome io 4`:
  - the body spawned from the file reads back as the file, exactly;
  - its endowment and per-cell structure equal the gen-0 body's;
  - of 200 copies at the world's rates, saved, loaded and spawned, 152 read back exactly, and so do all 24 that are jitter-only. The rest change at placement (growth by ray cast, D99).
  - 200 fed ticks: world audit drift 0 on every tick.
- **CLI (headless).** `--genome <path>` seeds every organism from the file: seedCampers' sites and draws, `CellPopulation::seedGenomes` and `seedGenomeAt`. `--save-genomes <dir>` writes every live organism's genome to `<dir>/organism-<id>.json` at the end of the run (an attached bud is excluded). Either flag runs the population session (the `--debug` path) and needs `--headless`.
  - Measured: 12 campers from the gen-0 file for 900 ticks, saved; one saved genome reloaded for 300 ticks and saved again. Every saved file equals the gen-0 file below its note (no reproduction happened, so no genome changed).
  - The smoke checksum is unchanged (107814).
- **Telemetry (sim, no behaviour):** `NeuralAxon::lastDeliveredBytes`, the bytes that arrived after the hop loss in the last push (set in `stem::push`, reset with `lastCarriedBytes`; hashed by the world state hash). Also `placentaBuildBytes(cordLength)`, which exposes the sac's threshold for building a placenta (the existing `placentaBuildCeiling`).

**2. Life tests (tests/unit/test_life.cpp; the tank is `tests/support/CleanTank.hpp`).** Still water with tide advection off, constant sun 1.0, no world food, the feed bag at the mouth every tick. The gen-0 kite is loaded from its file, spawn seed 42. The world audit and every cell ledger are checked on every tick. Raw CSVs go to the working directory. Recording and the objectives: `src/harness/LifeObjectives.{hpp,cpp}` (`CellRecorder`, `rung1Regulation`, `ReproRecorder`, `rung4Progress`). Definitions: TEST_PLAN.md, "Regulated" and "The H1 objectives".

- **`life 1` (cornucopia, `[life1][gate2]`).** Horizon 3 days (5,400 ticks); steady-state window ticks 2,701–5,400. Ledger: drift 0 on all 5,400 ticks, and no cell ledger off. **It passes: rung 1 is met by the written definition.**

  | Cell | Store mean / cap | Fit over the window | Empty at (ticks) | Inflow | Rent | Debt | Verdict |
  |---|---|---|---|---|---|---|---|
  | M | 21.5 / 62 | 21.5 → 21.5 | 52 | 98,956 | 15,245 | 0 | regulated |
  | A | 13.8 / 32 | 13.8 → 13.8 | 215 | 42,349 | 14,443 | 0 | regulated |
  | P | 12.6 / 32 | 12.6 → 12.6 | 666 | 42,179 | 15,314 | 0 | regulated |
  | C | 206,619 / 349,650 | 196,259 → 216,979 | 0 | 125,857 | 15,776 | 0 | regulated |

  Score 1.000 (worst 1.000). **Control, the same body unfed:** M, A and P are regulated. C is not: it falls from 108,352 to 41,202, would be empty within another window, and the others' lines rise. Score 0.845 (worst 0.380), all alive. The fed and unfed bodies are told apart by C's trend alone.

- **`life 4` (fruiting, `[life4][gate2]`).** Parent horizon 3 days; child horizon 1 day after a birth (the run is extended to cover it). **It fails, as a measurement: the furthest stage is 0, no sac** (value 0). No bud started, no build step, the largest sac 0 of 24: gen-0's bud-site drives are 0. H1 objective 1 on the same run: 1.000.
- **`life 4b` (reference, `[life4][.measure]`).** The computer's bud-site drive is set to 1.0 in every template (a mutant gene value on the genome, as `budding 1` sets it on the body).
  - Tick 1: a sac at 21 of 24.
  - Tick 2: a placenta.
  - Ticks 4, 7, 10: three cells built. The copy added a locus, so the plan has 5.
  - Ticks 35 and 63: two of the three built cells starve (D89: the placenta feeds only the first cell).
  - Then the computer's step waits on its 171,907-byte starting store. The placenta holds 163,431 at day 3.
  - **Furthest: stage 2 at 2.60** (first at tick 34, before the second cell died).
  - The parent pays for it: C drains, its mean is 2,512 and its line falls to empty. P trends toward empty too. Objective 1 falls to 0.619 (worst 0.000). This is the trade-off the two objectives are meant to show.

**3. Tests.**
- New: `genome io 1`–`4` (gate1), `law 3d` (gate1), `life 1`, `life 4` (gate2) and `life 4b` (hidden).
- No existing assertion changed.
- Fixture change: `WorldStateHash` hashes `lastDeliveredBytes`.

**Suite (build3).**
- gate1: 245 cases, 243 pass; it fails `spawn pose: a budded child` and `steric 8`, as before (28.7 s on the shared machine).
- gate2: 22 cases, 13 pass; it fails `budding 1`, `budding 2`, `continuity 1`, `continuity 3`, `growth 2`, `hand 5`, `push 8` and `socket 6` as before, plus `life 4` (a measurement) (24 s).
- gate3: 5 cases, all pass (200 s).
- Smoke passes.

**Decisions for Paul.**
- **Rung 1 is met by the letter, and the kite is not obviously homeostatic.** The written bar ("pays its own rent from its own inflow, with no debt; does not trend toward empty while another fills") is read with nothing added (no fill fraction, reserve or significance threshold). The fed kite meets it. P ends the tick with an empty store on 25% of the window's ticks, living hand to mouth without debt. C keeps filling, +20,720 over the window, toward its 350 k cap. The peripheral caps are 32–62 bytes, about 6–11 ticks of their own rent, so no peripheral cell can hold a reserve. If "hoards while the others starve" should fail this body, the bar needs a criterion the letter does not give (for example, a cell's fill fraction against the others', or ticks at empty). That would be a new threshold, so it is Paul's call. Alternatively, the 2026-11-27 reading ("fails quietly") was about the torpedo's numbers and no longer applies.
- **"Another fills" is a sign test.** A line that rises by any amount counts. In the unfed control M's line rises by 0.4 bytes over the window, and that is what makes C's drain count. It decides the verdict only together with a cell projected to be empty within one more window, so noise cannot fail a steady body, but it can excuse a draining one when every other line falls by a hair. Keep the sign test, or require "fills" to be decisive the way "trends toward empty" is?
- **The 3-day horizon** separates fed from unfed only through C's trend: the unfed body is alive, debt-free and paying rent at day 3. Rung 2 (intermittent feeding) and a longer rung-1 horizon would test the same thing directly.
- **The file is one jittered gen-0 kite** (spawn seed 42), not the unjittered authored kite: the authored genome has no seeds (registers, taste, cones and the organism genes are applied at spawn). Is that the gen-0 Paul wants on file, or should an unjittered seed genome exist?
- **Spawning from a file restores the axons' own bone genes** after the factory's re-derivation (see 1). The gen-0 spawn is unchanged. Both an evolved genome's per-axon bones and a born child's (`buildAxon`) are genes, so this matches the birth path.
- **The "component/assembly split".** Paul's 2026-11-27 sketch was not on disk. The split as built is per part: assembly = sockets and bones, component = the part's working genes. If the sketch meant two top-level sections, that is a cheap change while the format is still at /1.
- **Rung 4's stage 2 counts live built cells.** A starved child cell is lost progress. Steps done is recorded too. Is that the slope wanted for the seed search?

### 2026-11-28 (i) — Contraction (D77, D60): a fibre shortens its bone by the energy flowing through it; the joint-bending muscle retires; a body's own solve is order-independent and turns it by nothing (D105)

*By the contraction coding agent. Protected constants: only the three approved world constants were added (`kContractionMax` = 1/3, `kContractionSigmoidCentre` = 0.5, `kContractionSigmoidSteepness` = 10, `CellConstants.hpp`). No other new constant, gene or threshold; nothing branches on a cell type. Not built here: signals, the flagellum, venting. Nothing committed.*

**1. The rule as built (`src/sim/Contraction.{hpp,cpp}`, new).**
- **Drive.** Every axon is a fibre of its bone. Its drive is the bytes it carried in the push (`lastCarriedBytes`) over the bandwidth it had in that push (`lastBandwidthBytes`, new telemetry on `NeuralAxon`, set in `stem::push` before feed-weight learning moves it; not a gene). Signals play no part.
- **The sigmoid.** contraction = kContractionMax × (L(d) − L(0)) / (L(1) − L(0)), L the logistic of centre 0.5 and steepness 10. Normalising over the drive's range makes zero flow exactly zero (the plain logistic would hold every idle fibre at 0.22% tonic contraction), full bandwidth exactly 1/3, and drive 0.5 exactly half the maximum (the logistic is point-symmetric about its centre, which is the middle of [0, 1]). No parameter beyond the three constants. No snapping.
- **Gate.** A fibre whose `boneMuscle` gene is false never contracts (kept as the gate: it is heritable; D90 makes every kite bone a muscle).
- **Bundle (D52).** A bone pair's target is its rest length less the mean of its fibres' shortening (each fibre's rest × its contraction; twins and the reverse axon each count, summed in axon-id order). Equal fibres give rest × (1 − mean contraction). Exactly the rest length when nothing contracts.
- **Contact (D47).** Two cells joined by a bone are solid: the target is never below the distance at which they touch (one cell diameter, the collision geometry). **This is a floor I added; see decision 1.**
- **Applied 1:1.** The target is the bone's length for the tick: tree edges are posed at it by FK, loop bones are held at it by the bone solve (`bondTargetLength` in `buildKinematicBonesFromRoot`, `buildAuthoredBones`, `heldLoopBones`). No lag filter. The joint-state graph key hashes rest lengths, not targets, so a contracting bone does not reset the joint state. **Timing:** the push runs after the body step in `CellPopulation::tick`, so a push's flow shapes the next tick's body step.
- **Free.** The body step moves no byte (tested). The price is the hop loss already paid on the flow.

**2. The joint-bending muscle retires (D60).** `buildMuscleCommands`, `campAxonBundleTension` and `applyCampJointFlexLimits` are gone from `NeuronMusculature.*` (only the stroke impulse is left). The body step passes no muscle commands, and every joint carries the engine's default free constraint: no ±0.38 rad limit and no 0.82 pull toward bind. The four retired constants (`kAxonBundleMaxFlexRad`, `kAxonBundleFlexGain`, `kAxonBundleFlexStiffness`, `kMusclePdDamping`) are unused but still in the protected file.

**3. A body's own solve: no spin, and no list order (D105).**
- **Found:** with contraction the kite's six held bones cannot all reach their targets at once (it is over-held: 6 bones on 4 cells). The pinned sequential solve then turned the body by the same angle every tick, a body spinning on its own strain: 0.047 rad/tick with the M–A diagonal at drive 0.5, 0.076 rad/tick with a side at drive 0.75. Zero flow gave no spin.
- **Fix (engine, generic):** `BoneDistanceConstraintParams::holdTurn`. The body's own solve (bones and excluded volume) removes its net turn about the pinned root: the least-squares (2D Kabsch) rotation from the pose it was given to the pose it reached. The FK re-pose at a changed bone length is a change of shape too, so `stepArticulatedBody` takes its net turn out against the start-of-step pose and re-measures the joint state (`ArticulatedStepParams::holdTurnInBoneSolve`, set by the sim's body step and its stroke re-solve). Drift with a strained kite held 200 ticks: 0 (diagonal), under 2e-5 rad (a side). A turn about the centroid was tried: it moved the root 0.036 per tick, a body swimming on its own strain, so it was dropped.
- **Order:** everything the body solve iterates now comes in id order. The bone graph walks axons by id (pairs by their first axon's id, each pair's means summed by axon id; for a list in id order, the usual case, this is the order of before). Free-tip sticks are sorted by axon id. The shore's normal sum runs by cell id. The stroking actuator is the live actuator with the lowest id (was the first in the list). The skeleton, the joints, the colliders and the sweeps follow from these, so the solve is the same to the bit whatever the order of the body's lists. **Residue:** the solve is still sequential (Gauss-Seidel) in an order derived from ids. That order is a digitisation, not simultaneous. A Jacobi sweep was built and measured. With the protected 16 iterations it left a passive kite's bones 1.4e-3 off rest (`kite 2`, bound 1e-3; the sequential solve leaves 2e-6), so it was removed.

**4. Evidence (`tests/unit/test_contraction.cpp`, new; all `[gate1]`).**
- `contraction 1`: zero flow gives 0 exactly; full bandwidth gives 1/3; drive 0.5 gives 1/6, the sigmoid's centre. It matches the formula computed in double at 101 drives, is monotone, and clamps outside [0, 1]. Drive = carried / bandwidth.
- `contraction 2`: zero flow gives every kite bone at its rest length exactly. Full flow on a 3.6 bone gives 2.4 (one third). Full flow on the kite's M–A diagonal (1.739; a third would be 1.159) gives 1.2, contact. Drive 0.5 on M–A gives 5/6 of rest. A bundle averages: one fibre at full flow and its twin idle give 1/6, and an added idle twin dilutes that to 1/9. A non-muscle bone never contracts, at full flow and after a body step.
- `contraction 3`: M–A at drive 0.5 (target 1.449 from 1.739) reaches 1.548 on the first tick and stays there. That is 66% of the commanded shortening; the frame's compromise takes the rest. The antagonist P–C stretches 1.774 → 1.931, the sides strain by up to 0.019, there is no drift over 200 ticks, and the kite is back at rest within 2e-3 when released. A side at drive 0.75 (M–P: rest 1.238, target 1.2 by contact) is held at 1.206, and the far side M–C gives (1.271 → 1.278). The long axis turns by only −1.4e-4 rad (M–C: +3.3e-4), with no drift.
- `contraction 4`: maximal signal traffic (states 0/7 across bones, believed bytes 7 at weight 1) and silence give bit-identical bodies over 60 ticks. Every bone is at rest and every joint is free.
- `contraction 5`: in 600 fed clean-room ticks, all 600 have a contracting fibre (the largest is 1/3). A body step on a copy moves no store, ledger or heat byte. World audit drift is 0 and no cell ledger is off. Bones end each tick from 4e-6 shorter to 0.134 longer than the targets the tick's step held.
- `law 5` (`[law]`): a kite and its copy with its cells and axons reversed every tick are identical by id on every tick. This holds (a) for 300 body steps under changing contraction, and (b) for 300 ticks of `runLocomotion` (stroke, tumble, body step, shore) pressed into a shore: 9,494 shore stops and 388 jams.
- `law 5b` (`[law][.measure]`, **fails, the documented residue**): the whole fed tick. It differs at tick 0 in the cells' upkeep: `payUpkeep` draws each cell's stochastic rounding from one stream in cell-list order (learn's cost draws run in axon-list order the same way). This is outside the body's physics.
- `continuity 5` (rewritten): a dead cell's bones do not contract. Its fibres carry nothing when every live socket drives at 1.0, and its pairs' targets are their rest lengths.

**Changed assertions, each with its reason:**
- `muscle bundle 1`, `2`, `4`: retired with the muscle (twins in the tension, every muscle bone driven, bend and return). `muscle bundle 3` (a wrapped angle measured the short way round) is kept; its fixture now sets its own ±0.38 arc, since `applyCampJointFlexLimits` is gone.
- `continuity 5`: "a dead cell's bones carry no muscle command" became "a dead cell's bones do not contract" (above).
- **Contraction held** (a fixture clears the recorded flows after each tick, so the case measures the passive frame it was written for). Without it, a fed kite's bones sit up to about 0.13–0.17 off rest by design.
  - `axon bones 1`: worst bone 6e-6.
  - `kite 2`, fed section: 2e-6; title says so.
  - `growth 4`, both sections: jumps 1.5e-5 and 2.6e-6.
  - `continuity 3` and `continuity 4` (`runWithDeadCell`, the re-root tank).
- `continuity 4`: a comment no longer credits the joint constraint's passive return.
- `push 8`: a failure message (tick, sac, placenta) only.
- **Fixtures:** `WorldStateHash` hashes `lastBandwidthBytes`.

**Suite (build3):**
- **gate1:** 248 cases (245 + 6 new − 3 retired), 246 pass. It fails `spawn pose: a budded child` (the same 33 assertions and values as the baseline binary) and `steric 8` (64 sub-steps), as before.
- **gate2:** 22 cases, 13 pass. It fails `budding 1`, `budding 2`, `continuity 1`, `continuity 3`, `growth 2`, `hand 5`, `push 8`, `socket 6` and `life 4`, each on the same assertion as the baseline binary. `continuity 3`'s per-tick jump is 1.2005, against 1.29/1.34 in the baseline, and still over 0.6. **`life 1` still passes.**
- **gate3:** 5 cases, all pass (2 min 21 s). `integrity 4`: the minimum distance between two cells of one body is 1.164 (baseline binary 0.319); shore jams 110,703 (baseline 3,540).
- Smoke passes (checksum 107814).

**5. World (seed 42, the headless debug session's world: feedbag on the first camper, population-scaled food; 6,000 ticks; probe `world_probe.cpp` in the agent's scratchpad, `cells.tick` timed).** "Held" is this build with every recorded flow cleared after each tick (no contraction), which separates the solver changes from contraction.

| | baseline | held | contraction |
|---|---|---|---|
| alive at 1,000 / 3,000 / 3,500 / 4,000 / 6,000 | 59 / 57 / 53 / 40 / 39 | 58 / 57 / 52 / 40 / 39 | 60 / 58 / 52 / 43 / 42 |
| births | 2 | 1 | 1 |
| worst audit drift | 0 | 0 | 0 |
| ms/tick | 10.10 | 8.91 | 9.45 |
| mean root step per body-tick | 0.0750 | 0.0572 | 0.0465 |
| mean turn per body-tick (rad) | 0.0651 | 0.0467 | 0.0293 |
| mean bone-pair deviation from rest | 0.0018 | 0.0005 | 0.0395 |
| largest bone-pair deviation from rest | 1.14 | 1.03 | 0.17 |
| kite diagonal skew \|d(M–A) − d(P–C)\| / diagonal | 0.016 | 0.015 | 0.142 |
| fibres carrying / mean flow fraction | 34% / 0.22 | – | 34% / 0.22 |
| mean / largest fibre contraction | – | – | 0.080 / 1/3 |

- Headless debug (`--headless --frames 6000 --seed 42 --debug 1000`), pop / campers:
  - baseline: 60/58 at 0.25 days, 58/54 at 1.0, 57/53 at 1.75, 43/39 at 2.0, 39/35 at 3.25 (61 s);
  - now: 60/59, 58/56, 58/54, 44/40, 42/37 (59 s).
  - No non-finite position.
- **Kites move differently.**
  - They change shape all the time: the diagonals skew 9× more on average.
  - The largest deviation of any bone from rest fell from 1.14 to 0.17: no inside-out kites.
  - They travel 38% less per tick and turn 55% less. About half of each drop is the solver (no spin from the pinned solve, free joints and no muscle wobble): held, −24% and −28%. The rest is contraction.
  - **Nothing here says contraction helps them move yet.** Their flows are their register's energy routing, not a gait.

**Decisions for Paul:**
1. **The contact floor.**
   - The kite's sides (1.23–1.27) are only 2–6% longer than a cell diameter (1.2). A third of a side would press two bonded cells into each other.
   - Without the floor, a contracted tree edge won over the excluded volume (the bones get the last word): a side ended at 0.854, cells overlapping by 0.35.
   - I floored the target at the two cells' contact. That is the collision geometry, not a new number, but it is a rule you did not state. Keep it? Or should the excluded volume win in the solve instead?
   - Either way, on the kite only the diagonals have room (down to about 1.2, i.e. 31–33%).
2. **`holdTurn`.**
   - The body's own solve now turns the body by nothing, about its root (the mouth). Without it a strained body spins on its strain.
   - It changes every body, the passive one included: its bones are more exact. Sequential solve here vs before: passive bone error 6e-6 in `axon bones 1` (the baseline also held it under 1e-3).
   - A momentum-true version would solve unpinned about the centroid. That moved the root here because the pin and the floating base stay. Is "the root holds, the solve turns nothing" the rule you want?
3. **An over-held kite barely skews from one side.** With both diagonals held, a side's contraction turns the long axis by about 1e-4 rad. One diagonal is the working muscle: at drive 0.5 it gets 66% of the way, and the other diagonal stretches 9%. Tree edges (FK-posed) reach their targets; loop bones compromise, so which bones the minimum spanning tree picks matters. D80's "one-sided contraction skews the body to turn" holds for a diagonal's shape change, not as a turn. Do you want a passive antagonist to yield (held only against stretching, or more compliant than an active fibre)?
4. **Timing.** The push runs after the body step, so the flow of tick t shapes tick t+1. Same-tick contraction would need the push before locomotion.
5. **Bandwidth** is the axon's own learned bandwidth (`feedWeight` × 64, at least 1), as D77 reads. A narrow fibre reaches full contraction with a few bytes. The alternative is a fraction of the channel's 64.
6. **Retired constants** (`kAxonBundleMaxFlexRad`, `kAxonBundleFlexGain`, `kAxonBundleFlexStiffness`, `kMusclePdDamping`) are still in `CellConstants.hpp`, unused. May I delete them?
7. **Shore jams** rose about 31× in `integrity 4` (3,540 → 110,703 over 6,000 ticks). A changing shape at the waterline often cannot both stop at the shore and keep its cells apart, so the jam keeps its start shape that tick. No cell came closer than 0.97 diameter (was 0.27).
8. **The whole-tick residue** (`law 5b`): upkeep and learning draw their stochastic rounding in list order. Keyed per-cell and per-axon streams (as the push's flows have) would close it. That changes every random trajectory.


### 2026-11-28 (j) — 64-level signals and the price of change, strict CMOS (D60, D62, D69)

*Built in a separate copy of the tree by a parallel agent and merged by the integrator after contraction (i).*
#### 2026-11-28 (signals): 64-level signals and the price of change (D60, D62, D69)

**What was built**

- **64 levels.** A cell's signal level is 6 bits of a byte, 0..63 (`kSignalLevelBits` = 6,
  `kSignalLevelMax` = 63, `src/sim/NeuronSignal.hpp`, static-asserted below the 0xA0 tag space).
  Everything that read the 0..7 scale now reads 0..63: the emitted level (`stemStateByte`), the
  alphabet check, `confidenceToUnit`, the short-term-plasticity clamp, the activation and
  plasticity deviations (`signalDeviation`, `learn`: both normalised, so unit-free), the
  photoreceptor's light sample, the register templates' pattern jitter, clamp and novel-template
  draws (`kByteScale` in Genome.cpp), the viewer (inspector labels, level/63) and the recorder.
- **The 3% loss** (`jitterSignalLevel`, applied by `transmitSignalLevel` in `emitSignals` to what
  arrives, after short-term plasticity): with probability kEntropyRate the delivered level moves
  one level, down or up with equal chance; a step past 0 or 63 reflects (0 -> 1, 63 -> 62). One
  draw per transmission, on a stream per axon keyed by its id (one seed taken off the organism's
  tick stream per emit phase). Why this rule: it needs no constant (the rate is the world's, the
  step is the alphabet's quantum, the direction a fair coin), every loss event moves the level by
  exactly one so the event rate is kEntropyRate at every level including the bounds, and
  reflection (as copyDrive's) does not pile values on a bound as a clamp would (a clamp would halve
  the rate at 0 and 63). The dead-cell silence (D66) is not a transmission and stays exact.
- **The price of change** (strict CMOS, world physics): a cell pays kEntropyRate per bit its 6-bit
  level flips (popcount(old XOR new), counted in `emitSignals`) and per valve whose setting changes
  when its winning template switches (`valveChanges` in `push`: sockets whose clamped drive differs
  between last tick's winner and this tick's). Charged in `payUpkeep` after the cell's other upkeep,
  in whole bytes by stochastic rounding on a stream keyed by the cell's id (a seed taken off the
  tick stream only on a tick with a change, so a steady body draws nothing extra); booked as spent
  (heat), like all upkeep in this copy; unpaid, it is debt by the existing rules. Telemetry:
  `SkeletonNode::changeCostPaidTotal`, and a `change_upkeep` column in the life-test cell CSVs.
  A cell born this tick changes from dark (level 0, as a dead cell's light goes out) and from
  every valve closed (no winner yet), so it pays once for powering up.
- **Gen-0 seeds**, carried over mechanically ×63/7 = 9 at the seeding site (`levelSeed` in
  Genome.cpp; the protected StemPhysicsConstants.hpp is unchanged): any-pattern expected 3.5 ->
  31.5, width 7 -> 63; computer and placenta own 3.5 -> 31.5, hungry 1 -> 9, full 3.5 -> 31.5,
  width 2 -> 18. Drives are not levels and are unchanged. `data/genomes/gen0-kite.json` was
  regenerated (`--save-gen0-genome --seed 42`): only the 7 template lines changed, each expected
  value and width exactly 9× the old (the spawn jitter is proportional to the scale and makes the
  same draws).

**Numbers** (gen-0 kite, cornucopia tank, seed 42, 5,400 ticks)

- The computer still switches template every tick (5,395 switches; 5,394 before), 3 valves each:
  it now pays 0.090 a tick in the mean for it (0.088 paid, 475 bytes over the run; its level moves
  26 times, 0.0003 a tick). Its rent is about 5.9 a tick, so the flip costs about 1.5% of it.
- Level changes (no template switches in M, A, P): M 2.24 bits a tick (0.067/tick), A 3.89 (0.117),
  P 3.12 (0.094). The body pays about 0.36 a tick in all.
- `life 1` still passes (rung 1 met): M 21.4 of 62 (empty at 47 window ticks), A 13.7 of 32 (255),
  P 12.5 of 32 (724), C rises 195,958 -> 216,388 of 349,650 over the window; no debt; rent over the
  window M 15,519 (was 15,245), A 14,685 (14,443), P 15,659 (15,314), C 15,956 (15,776); world drift 0
  every tick. Unfed control: C falls 107,322 -> 39,115 (fails, as before).
- The kite's cells emit 44 distinct levels over 600 ticks (6..51).

**Tests** (new file `tests/unit/test_signal_levels.cpp`, all `[signal][part][gate1]`)

- signals 1: levels 0..63 below the tag space; a fill-driven cell covers all 64 levels; the kite
  stays on the alphabet; ledger every tick.
- signals 2: the loss rate is 3% within 5σ at 31, 0 and 63; every event moves one level; fair
  direction mid-scale; reflection at 0 (always up) and 63 (always down); through an axon at rest.
- signals 3: 0->63 and 31->32 flip 6 bits, mean 0.1825 paid (0.18 ± 0.014); 0->1 one bit, 0.0294
  (0.03 ± 0.006); ledger balanced, energy conserved; unpaid becomes debt.
- signals 4: a switch changing 3 valves pays 0.0902 (0.09 ± 0.010); the same winner again: 0.
- signals 5: 2,000 steady ticks: 64 deliveries jittered, no template flip, 0 paid after the first.
- signals 6: on the 22 register patterns the computer met before the change (recorded from the
  0..7 build), read ×9, the rescaled genome picks the same template, match equal to 1e-5, drives
  the same; the file's expected values and widths are 9× the old.
- signals 7: the kite in the cornucopia tank for 900 ticks: ledger drift 0 every tick; prints the
  price paid per cell.
- Changed assertions: the law-3 census (`Census::field`, `Rule::Byte`, shared by law 3, 3b, 3c,
  3d) and its mid-range probe use the 0..63 scale (was kNeuronConfidenceMax, 7); push 10's jitter
  bound `r × 7` and range `<= 7` -> the 0..63 scale (it failed on the 9× wider jitter);
  sockets 2's novel-slot bound `<= kNeuronConfidenceMax` -> `kSignalLevelMax`; the STP tests and
  muscle bundle use kSignalLevelMax as the top level. deletion 9 passes an Rng to emitSignals
  (signature only). Law 4 perturbs and the state hash reads the three new node fields.
- gate1: 252 cases, only the known spawn pose and steric 8 fail. gate2: budding 2 now passes
  (the bud starves and is released at tick 2,010, the parent survives; before, both died at
  13,475): a trajectory change, not a fix. The other 8 known failures still fail; life 1 passes.
  gate3: all 5 pass (deletion 8 worst drift 0 over 3,449 ticks; law 1b 2,000 world ticks, no
  divergence, drift 0). Headless smoke (120 frames, seed 42) ok.

**For Paul**

1. `kSignalLevelBits`/`kSignalLevelMax` live in NeuronSignal.hpp because CellConstants.hpp is
   protected; move them there if you agree. `kNeuronConfidenceMax` (7) is now only the old seed
   scale; its comment there ("0–7 on the believe channel") is stale, `kComputerSatiationConfidence`
   (6, old scale) is unused, and `kNeuronConfidenceNeutral` (4) is only used as a store byte value.
2. Approve writing the gen-0 register seeds on the new scale in StemPhysicsConstants.hpp (31.5, 63,
   9, 31.5, 18) so the ×9 carry-over can go; its line-57 comment is stale.
3. The jitter rule (±1 level, fair coin, reflecting).
4. Power-up: a new cell pays for its first level from 0 and its first valves from closed (once,
   e.g. 5 bits for level 31). The alternative is to charge only from the second tick.
5. A valve "changes setting" when its drive differs at all (drives are continuous). If valves are
   meant as bits (open/closed), only 0 <-> >0 transitions would count; for the gen-0 computer both
   readings give 3 per switch.
6. The computer's every-tick flip now costs 0.09 a tick, too small to change gen-0's behaviour; it
   is selection's to act on (D68 seeds unchanged).
7. TEST_PLAN.md's gate sizes (gate1 245 cases) are not updated here (integrator).

### 2026-11-28 (k) — Adversarial QA review of the day (against daccdb5); open items carried to tomorrow

A fresh adversarial reviewer found 1 blocker, 7 majors, 17 minors and 5 nits; nothing was fixed tonight. What held: ledger drift 0 in every run, identical repeated seeds, order-independence across organisms (law 2), no type branches in the stem core, exact genome save/load (law 3d), only the approved contraction constants added to protected files, and the crash fix over 6,000 ticks.

Open, in order:
- **B-1:** a bud's genome is read off the parent's body (`OrganismParthenogenesis.cpp` ~613), so axon growth outcomes (a missed or blocked ray) are written back as unended genes with their target and muscle gene cleared: 24% of copies. This breaks D53 (pass on what you were passed) and genome-only inheritance; `law 4` cannot see it.
- **M-1:** socket-count mutations shift the placenta's feed drive off its feed socket: 8.5% of copies feed a zero-drive socket. QA M1 is not fully fixed.
- **M-2:** the shore jam fires on about 36% of body-ticks (2% when introduced), freezing shape and discarding contraction; not approved.
- **M-3:** rules live without approval: contraction's contact floor and spin fix, a one-tick contraction lag (D77 says none), the tumble's water gate, and the readings of the valve-change and power-up costs.
- **M-4:** `life 1`'s pass is not earned: "pays its own rent" counts circulating bytes, the unfed control is printed rather than asserted, and the perceptor sits empty a quarter of the time while the computer hoards.
- **M-5:** the README "Current snapshot" is stale against the code (signal scale, the fixed crash still listed, missing shore, order and signals entries, test counts). Treat the research log as the record until it is rewritten.
- **M-6:** about 40–45% slower than daccdb5 (10.6–11.0 against 7.6 ms per tick).
- **M-7:** use-after-free in two tests (`hand 2`, `hand 5`, `test_handedness.cpp`), found with AddressSanitizer.
- The venting copy (built 2026-11-28 in a separate tree, not merged) collides with today's tree (fixed 8-socket push, heat ledger removal, a new gene that breaks today's saved genomes) and makes mouths eat their own excretion; it needs reworking on top of this tree and Paul's decision on how waste leaves a cell.

Test state at commit: gate1 255 cases, 2 failing (spawn pose: a budded child; steric 8); gate2 22 cases, 8 failing (budding 1, continuity 1, continuity 3, growth 2, hand 5, push 8, socket 6, life 4); gate3 5 cases, all passing.

### 2026-11-29 (a) — Waste, entropy and the venting physics (D107, D108, D110, D118); the world's string is 64 bytes

*Built in separate copies by coding agents (venting) and merged by the integrator; agent notes in the session's work copies.*

- **Entropy consumes (D107).** Every cost (basal, rent, register, sensing, signal and valve changes, the work of a flagellum or vent) and every conversion's dial loss leaves the body's ledger as one line, `ledgerEntropy` (renamed from heat; the accounting is unchanged). There is no excretion of spent costs at the cell. The venting copy of 2026-11-28 (excretion released at the cell as hot bytes of 255) was reworked onto the merged tree: mouths had eaten their own excretion on 97.7% of mouth-ticks.
- **Vents and the flagellum (D71, D73, D74, D103).** A vent emits drive × 64 units of its cell's store a tick, less the 3% dial (entropy), as bytes in its winning template's emission pattern, energy conserved exactly (no per-byte floor, no hot remainder). Gen-0's pattern is (1, 1, 1): 0 is non-existence. Gen-0's actuator drives its flagellum on its 6 o'clock socket and two waste vents at 4:30 and 7:30 (bilateral symmetry); every other vent is sealed. The flagellum's units are entropy; 2% becomes thrust (wet only), queued for the next body step, and a one-cell wake parcel takes the equal and opposite impulse. The hand-built stroke and the tumble (a hand-authored reflex) are removed; their genes are inert.
- **Pellets (D110, D118).** A value-1 tape laid flat was about 15 world units a vent a tick (five body lengths), and in the 60-kite world every mouth was dead by tick 500 (it chews 32 bytes worth 0.07 each for 1 unit each). Waste, open-axon bleeds and the sac leak now leave as compact pellets of up to 64 bytes, each one byte pitch long (about 9% of the kite's 3-unit body; faeces run about 6-14% of body length, derived from Yang et al. 2017). The world's string cap `kEnergonMaxBytesPerBlob` went 32 → 64 (approved by Paul) to match the axon channel: the organism evolved in a 64-byte energon world.
- **One decay rate (D108).** Every free string in water cools one step every 3 ticks (the field's rate) whatever made it; the origin-based rates and the legacy Cloaca bands (`CloacaSignal.*`) are removed. A byte that rots to 0 splits its string; ligation reseals touching ends. Land decay (18x) is open (Q25).
- **Numbers.** Ledger and field ledger drift 0 every tick. World seed 42, 3,000 ticks after pellets everywhere: 17 of 60 alive (none before bleeds became pellets: long bleed strings poisoned mouths in a cascade). Mouths still die on other kites' pellets; no births.

### 2026-11-29 (b) — Prices: the mouth's gape, every specialty, sockets, the placenta (D111, D112, D117, D119, D125, D126, D128)

- **The bite is a heritable gene (D111):** seed 32 bytes, real-valued with its jitter (the bite uses the rounded whole bytes), on 1..64.
- **Every structure has a build price and an upkeep in proportion to its size (D112, D125, D126):** a capacity of S cell-equivalents costs 8 × S to build (held as structure, paid by the placenta, endowed for gen-0) and 1 × S a tick. S: gape / 32; a sense's area over the taste seed disc (stem taste, the perceptor cone); the actuator's receptor 1 (was free); a flagellum 1; a vent 0; a register slot 0.03; a socket 0.03 (build 0.24, rent unchanged). One helper, `capacity::specialtySize`, prices build, endowment and rent; the stem core stays type-blind.
- **Gen-0 is endowed as if born (D117):** cells, bones and gape booked as a placenta would have booked them, so a gen-0 death decays like a child's. **The placenta pays for its specialties too (D128).**
- **Numbers.** Gen-0 kite build 40 → 91 units, upkeep 9.4 → 11.4 a tick; placenta structure 8 → 18.4, sac threshold 24 → 35; placentas formed, completions and births unchanged over 2,000 bud starts. With vents sealed the gape's rent alone cut survivors at tick 6,000 from 42 to 3 (D119: the price stands; evolution must justify the gape).

### 2026-11-29 (c) — Heredity: the plan lives in every cell (QA B-1, M-1, M-7; D116, D120, D121, D122, D123, D129)

- **B-1 fixed:** a bud's genome is its budding cell's carried plan copied with entropy, never read off a body. Wiring drift from the plan (entropy off) 18.4% → 0 over 2,000 copies; law 6 checks 30 generations.
- **Every cell carries its own plan (D123):** a bud is the zygote; colonies' halves and grafted cells keep and pass on their own plans (laws 7, 7b).
- **The placenta is built from its plan (D122, QA M-1):** its feed socket is a live gene renumbered with its record; undriven feeds 8.2% → 0; about 18% of children grow swung 20-26°.
- **Valves are 6-bit registers (D116):** levels 0..63, drive = level / 63, mutation ±1 level reflecting, a change costs 0.03 per bit flipped. The gen-0 computer's flipping now costs 0.48 a tick (was 0.09). Genome files are format `evolab.genome/2`.
- **Power-up (D120):** a placenta-built cell pays once to switch on; gen-0 starts switched on. **Real genes are held to 6 decimals (D121).**
- **Identity and lineage (D129):** cells and axons carry world-unique ids for life; any split gives every piece a new organism id with its parent, origin and tick; plans carry their generation (a bud's is its parent plan's + 1), id and parent id.
- **M-7 fixed:** the use-after-free in `hand 2` and `hand 5` (ASan clean).

### 2026-11-29 (d) — Bodies: excluded volume, shearing, contraction rulings (D109, D113-D115, D124)

- **Excluded volume wins over the contact floor (D109):** the floor left contraction; every bone sweep in the engine solve holds a bone at no less than its two cells' contact (a literal collision-last solve made the over-held kite cycle shape every 4-5 ticks and turn).
- **Ruled as built:** the spin fix about the root as an artefact filter (D113; the momentum-true solve with per-cell water drag is deferred, X10); the one-tick lag (D114); the normalised sigmoid (D115).
- **Shearing (D124):** an axon's bone under tension breaks with chance 0.03 × max(0, length − rest) / rest a tick; the axon and bone detach and go to the water whole; the body splits if disconnected. The lone gen-0 kite loses its M–A diagonal around ticks 400-600 (its own fibre traffic holds it about 6% stretched); in the world every kite has lost a bone by tick 1,500. A "camper" is now a body with all four cell types alive.

### 2026-11-29 (e) — Taste senses worth (D127)

The receptor (stem taste and the perceptor's cone) sums each byte's value / 127.5 with the same distance attenuation and saturation, not the byte count. A 64-byte value-1 pellet at a mouth reads 0.016 (was 0.865); a fresh food string about 0.63 (unchanged). Signals are read as deviations from each axon's own recent mean, so a steady background reads as baseline (sensory adaptation already in the architecture).

### 2026-11-29 (f) — Stage 1 of the seed search: tools, the first pass, and what QA found (D106, D130)

- **Staged search (D106):** stage 1 is homeostasis alone, the lone clean-room kite with budding blocked by the harness fixture (genes untouched); objectives life 1 (fed every tick) and life 2 (fed 900 of each 1,800 ticks), NSGA-II over a draft gene list (`data/search/stage1-genes.json`, 490 entries, 241 searchable), target `evo-lab-search`. Life 1 now earns its pass (QA M-4: net income, the unfed control asserted to fail).
- **Gen-0 on the full tree:** life 1 0.849 (only C regulated: P, A and M go empty on 598, 993 and 33 ticks while C holds about 186,000); life 2 0.578. One evaluation (both lives) 1.35 s on one core.
- **Pass 1** (population 40, 40 generations, one seed, 2 threads, about 25 minutes): life 1 reached 1.0 (all four cells regulated) by generation 5; life 2 stuck at 0.75 (C's rent share scored 0 for any deficit; fed half the time the mouth eats about 30 a tick against upkeep about 22, so no genome can break even on that schedule). It narrowed the perceptor's cone (44° → 15° half-angle) and the gape (32 → 27).
- **QA 2026-11-29 (adversarial):** blocker: the pass optimised one noise sample (the winner fails at seed 43); majors: the score rewarded low stores, the emission genes were ranged 0..63 (an integration bug), no search guards, four merge regressions (steric 5, kite 3, budding 6, socket 5), stale docs, eviction by origin and a second time-to-live sink (D108 not quite one rate), overflow booked as entropy (D107), about 54% slower per live cell. Held: constants, single charging, one pricing path, type-blind core, determinism and order laws, heredity, the bud-off fixture, ASan/UBSan, search reproducibility; yesterday's B-1, M-1, M-4, M-7 fixed.
- **Fixes ruled (D130, D131):** several world seeds per genome scored on the worst; a graded rent share; no reward for low stores; emission genes on 1..255; search guards; overflow and refused pushes leave as waste through the vents (the vents' schedule stays: real animals shed faeces while fasting).

Test state (full tree before D130/D131): gate1 291 cases, 4 failing (spawn pose, steric 5, steric 8, kite 3); gate2 23 cases, 13 failing (budding 1, 2, 6; continuity 1, 3; growth 2; hand 5; life 1, 2, 4; push 8; socket 5, 6); gate3 5 pass.

### 2026-11-29 (g) — The score fixed (D130), no overflow to fix (D131), the viewer

- **Score (D130):** every evaluation runs 3 clean rooms (seeds 42, 43, 44: each room's whole randomness, terrain fixed at 42), each objective the worst room. A cell's rent share is min(1, I / (O + rent)) with I and O the positive and negative per-tick net income summed over the window (1 exactly when it pays its rent, graded below). A surplus is any byte held with no debt, so stores enter the score only through who is starving; a larger reserve never scores lower. Emission-pattern genes search 1..255. Individuals with drift, a cell-ledger mismatch or a fixture leak rank last; resume refuses mismatched settings. Gen-0 worst-of-3: 0.646 / 0.622 (room 43's actuator dies at tick 29; its computer spawned with 86,864 against 175,563); pass 1's best: 0.9998 / 0.732. One evaluation 6.8-7.5 s on one thread. Pass 2 (population 40, 40 generations, 3 rooms) started.
- **Overflow (D131):** no change needed. A bite is cut to the mouth's room and a push to the receiver's room, so nothing taken in is destroyed (QA major 7 was mistaken). The bite was room-limited on 4,609 of 5,112 food-contact ticks: a fed kite's intake is capped by its mouth's capacity.
- **Viewer:** the HUD shows the day number and a colour legend; energon colour is worth only (the red tint for released strings is gone), so waste pellets show dim dark blue.

### 2026-11-29 (h) — Cheap axons, grace by upkeep, the cheap flagellum, drawn rooms; pass 3 finds homeostasis (D132-D136)

- **Axons (D132):** axon rent was about 55% of a gen-0 kite's upkeep (12 axons at a whole cell's basal each). An axon now rents kEntropyRate x kStemCellBasalCostPerTick x length / 1.26 a tick (0.03 at nominal); its build price (D84) and hop loss (D86) are unchanged. Kite upkeep 24.8 -> 11.8 a tick. Resting muscle and bone run at about 12-13 kcal/kg/day against brain 240 (Elia 1992 via Wang et al. 2010).
- **Grace (D133, D134):** with grace counted in ticks of the new cheap rent, an axon could carry 0.24 bytes and gen-0 fell apart within tens of ticks (worst-of-3 0.437 / 0). Grace is now a heritable gene (seed 3) x the paying cell's total upkeep x length / 1.26 for axons, and the same gene x the cell's total upkeep for cells (replacing D3's fixed 8 ticks of basal).
- **Rooms (D135):** room 42 always, plus two drawn once per search from 1..128 by the search seed and recorded (`--rooms`, `--seeds`). `--measure` at seed 1 uses rooms 42, 90, 124.
- **Flagellum (D136):** build 0.24, upkeep 0.03 a tick (3% of a cell, as a socket); its drive's units are spent as before. One bacterial flagellum costs about 1.5% of an E. coli cell's budget to build and about the same to run (Schavemaker & Lynch 2022). Bones stay at D84.
- **Gen-0 on the merged tree:** 0.811 / 0.758 (rooms 42, 90, 124), every cell alive.
- **Pass 3** (population 40, 40 generations, rooms 42-44, D132-D134, flagellum at its old price): best life 1 / life 2 by generation 0.7355 / 0.2832 (gen 0), 1.0 / 0.9449 (gen 10), 1.0 / 0.9999 (gen 20-40); the front collapsed to 8 near-identical individuals. Its best, ind1578 (`data/genomes/library/stage1-pass3-ind1578.json`), on the latest physics: 0.999725 / 0.999818 in rooms 42, 90, 124; 0.999889 / 0.999886 in rooms 42-44; drift 0.

### 2026-11-30 (a) — Seven random worlds; homeostasis defined (D137); the entropy rate becomes a per-world setting (D138)

- **Spread (Paul: 7 rooms drawn at random from 0..255):** rooms 44, 51, 87, 92, 190, 205, 226 (`search-runs/spread7`). Gen-0 0.806 / 0.750 (worst), never regulated (hundreds of debt ticks in A and P). ind1578 0.99993 / 0.99943 (worst), every cell alive in every room. The strict bar (net income >= rent, no debt) was met by the whole body in 4 of 7 rooms in life 1 and 0 of 7 in life 2: cells missed by 1-14 units of about 9,000-13,000 (0.01-0.15%), and M or A spent 1-3 ticks at a debt of 1 in some rooms of life 2. The store trends are flat or rising in 13 of 14 runs (A 17.6 -> 17.6; M rising in all but room 44's life 1, 7.2 -> 6.1): endpoint noise, not drawdown. Last night's "every cell regulated" read the continuous score, not the strict bar.
- **Homeostasis defined (D137):** a body is homeostatic when each living cell keeps its energy store within its viable range, with no sustained decline, while its intake is perturbed, and returns to that range after the perturbation ends. Viable range from the physics (the death threshold D134, store capacity); decline judged by the store's trend. Sources: Cannon via Billman 2020; Modell et al. 2015; Ashby 1952; Di Paolo. The score change is not built. Evidence hoops for the proposal: project doc claude/design/evidence-hoops-v1.md.
- **Entropy dial (D138):** the entropy rate becomes a per-world experimental setting, swept between worlds, never tuned. Cost and variation stay on one dial (entropy is undifferentiated; copying accuracy is bought with dissipation, Hopfield 1974). Audit: kEntropyRate is a compile-time constant in Chaos.hpp. On the dial: hop loss, graft move, emission share, sac leak, axon/socket/register/flagellum rent and build, price of change, abscission failure, shearing, docking, gene and signal jitter, structural mutation, valve mutation, spawn heading jitter. Off the dial: free-energon decay (one step every 3 ticks), the dry multiplier (18, Q25), the separate time-to-live clock, the airborne time-to-live (120 s), the food routing multiplier (2.0), the flagellum's 2% efficiency, the base prices (cell basal 1, build 8, bone 8 x length). Unused: kEpsilonRandomMate, kMigrationRate, kMacromutationRate, kEpsilonRandomChild, kAxonHopEta.

Test state (merged tree, 2026-11-30): gate1 293 cases, 3 failing (spawn pose, steric 5, steric 8); gate2 23 cases, 10 failing (budding 1, 2; continuity 1; growth 2; hand 5; life 1, 2 on the gen-0 kite; life 4; push 8; socket 6); gate3 5 pass. Since 2026-11-29 kite 3, budding 6, continuity 3 and socket 5 pass.

### 2026-11-30 (b) — Consistent entropy: two world dials, rot by the dial, DEB prices, one structure rule, interoception; the floor rebuilt (D139-D150)

- **Two dials (D138, D141):** the world carries its entropy rate (`BarrenWorld::entropyRate()`, `--entropy-rate`; every loss, entropy-priced cost and copying chaos reads it; bit-identical at 0.03, worlds at different rates run side by side) and its supply (`--supply`: energon delivered a tick; the dormant population-scaled supply, fullness gate and night trickle removed). (The 'first measured effect of entropy' first written here, ind1578 life 2 0.9987 / 0.9998 / 0.929 at 1% / 3% / 6%, was measured in the entropy agent's copy before the rot, DEB prices and the reserve; corrected by QA 2026-11-30 B-1. On the final physics see the floor below.)
- **Rot (D139):** every free byte, wet or dry, whatever made it, loses max(1, the entropy rate's share of its worth) a tick; one quantum is the least entropy takes (Paul, from the garden: fast at first, then a long tail that is good for nature and bad for performance). The second (time-to-live) decay clock, the x18 dry rule (Q25 resolved), origin-ranked eviction and the fixed cooling period are gone; eviction at the cap takes the least valuable string. A fresh food string gone in about 100 ticks (half its worth in 23; was 739 / 223), a waste pellet in 1 (was 3). Pure 3% without the floor had evicted 3.06 million strings, 57 ms/tick, and killed every camper.
- **Time is real (D142):** a tick is 48 s (1 day = 1,800 ticks).
- **Construction by DEB (D143):** building costs a fixed number of days of its own maintenance: Daphnia magna's [E_G]/[p_M] = 3.67 days (Add-my-Pet), so a cell costs 6,600 to build (was 8); every frame by its volume against a cell's (a nominal bone 948, 14%). Sensitivity band 3.7-22 days (zebrafish), Lynch & Marinov 2015's 69 h as a cross-check.
- **Senses (D144):** the square rule stands (cost by area sampled; range grows linearly with sensor size in clear media).
- **Grafts (D145):** the bone is built at contact at the full DEB price, paid up front by the receiving cell; what it cannot pay is its debt. Chance joins are rare in nature and mostly harm the recipient; Paul: this is how parasitism can arise.
- **The sac (D146):** it lays the placenta down as tissue as bytes arrive; the tissue's upkeep is paid first from the sac's inflow and any shortfall is digested out of the tissue (B with resorption; DEB embryo accounting, Hydra bud resorption, fruit abortion). Fed at full push: placenta in 916 ticks, 3 of the child's 4 steps; weak pushes stall at inflow / upkeep (14%, 42%, 98% at levels 1, 3, 7). No birth yet: the child computer's step needs about 193,900, of which 172,738 is its starting store (a heritable gene, D33, gen-0 seed); the placenta peaked 876 short.
- **One structure rule (D147):** a gape is a bone of cartilage (the seed gape is one nominal bone; cartilage's earliest known forms hold feeding structures open); every frame rents the entropy rate's share of a cell's basal per cell's worth of volume (a nominal axon or seed gape 0.0043 a tick; were 0.03 and 1.0). Kite upkeep 10.8 -> 9.48 a tick; the four cells now cost 2.32-2.46 each (the mouth was 3.38 only because of its gape).
- **Interoception for activation (D148):** a cell's activation also reads its own state byte (fill mixed with its sense reading) through a heritable selfWeight seeded 0, a duplication of what its register already reads; positive means a falling state lowers the drive ('this is cold, bite less'). Probe on ind1578: +1 cuts cold-byte bites; -1 kills the mouth in the fasts.
- **Fed means fed:** the clean-room feed bag lays fresh food at the mouth every fed tick (it refilled only when nothing was in reach, so the mouth chewed its own pellets and rotting scraps; QA 2026-11-29 minor 11).
- **Retired and fixed:** D97 (5) retired (D149); the push reserve is the cell's whole upkeep and the dead stem-bind payment flag is gone (D150); 33 unused constants deleted (D140); the QA 2026-11-29 minors fixed (one release rule by stochastic rounding, valve spawn jitter by one level, flagellum thrust from a wet socket only, fresh books for every split piece, world-unique plan ids, the bud-off fixture restored on every piece, locale-free gene decimals, a whole-world smoke checksum, search output guards, and more; notes in wt/notes/AGENT-NOTES-fx-2026-11-30.md).
- **The 60-camper world on the final tree** (QA 2026-11-30, seed 42, 6,000 ticks): live campers 35 / 30 / 13 / 11 / 10 / 10 / 5 at 500, 1,000 and each 1,000 ticks (this morning's tree: 37 / 34 / 19 / 19 / 19 / 13 / 12); births 0; drift 0; re-docks 1,069 -> 2 and grafts 89 -> 70, as D145 rules (a bone now costs about 950 against about 50 in a receiving cell's store); 6.7 ms/tick (9.1 this morning, fewer bodies alive). The clean-room evaluation is 29-37% slower per tick than this morning.
- **The floor:** on the final physics ind1578 scored 0.9999 / 0.46 (the whole-upkeep reserve tipped its mouth into chewing cold bytes in the fasts). Pass 4 (population 40, 40 generations, seeded from ind1578, selfWeight searchable, rooms 42, 110, 95) reached life 1 1.0 and life 2 0.9999 by generation 8 and 0.99996 by generation 21. Its front ends as 22 tied individuals (the score saturates: QA M-4). Proof on 7 fresh rooms (5, 33, 91, 141, 164, 193, 198), worst room, life 1 / life 2: ind1349 0.9996 / 0.9986 at 1%, 0.9997 / 0.9994 at 3%, 0.9997 / 0.9925 at 6%, every cell alive in every run; its tied front-mate ind1561 0.9991 / 0.9990, 0.9995 / 0.9983, 0.9993 / 0.33; gen-0 0.88 / 0.24, 0.86 / 0.21, 0 / 0 (dies in room 141 at 6%). By D137's trend test ind1349's computer store declines slightly in the fasts (2 of 7 rooms at 3%, about 0.5% over the 2-day window; all 7 at 6%, about 0.8%): at 6% it buffers rather than holds. The first measured effect of entropy: more entropy separates genomes the search scored alike (ind1349 against ind1561) and kills the control. ind1349 is in the library.

Test state (merged tree, 2026-11-30 afternoon): gate1 301 cases, 2 failing (spawn pose, steric 8); gate2 23 cases, 10 failing (budding 1, budding 2, continuity 1, growth 2, hand 5, life 1, life 2 on gen-0, life 4, push 8, socket 6); gate3 5 pass. The names match this morning's but some fail differently (QA M-1): spawn pose now stops at its setup (the bud cannot start at the new placenta price), so its pose checks no longer run; push 8's premise (gen-0's empty-socket valves sealed) fails since valve spawn jitter; life 2 now also fails all-alive; budding 2 reports a drift of 5 from a test count (a mouth that bites and dies in one tick), not a leak (the world audit is 0). Open: rent 3's margin (0.01) no longer distinguishes the new axon rent (0.0043) from none (QA M-6). Four unread constants and two dead functions deleted after QA (M-5).

### 2026-11-30 (c) — The stage-1 score by D137's trend, at 3% and 6% (D137, D152)

- **Score:** each cell's store (minus debt) gets a least-squares line over the window; slope >= 0 scores 1, a decline scores T / (T + W), T the ticks until the line reaches the cell's death threshold (grace gene x whole upkeep, D134), W the window's length; cell score = alive share x trend x not-starved share x D130's rent share (the strict debt-free share is gone: debt within grace is inside the viable range). Regulated = alive the whole window, slope >= 0, never starving while another holds a surplus. Every evaluation runs its rooms at 3% and 6% (`--entropy-rates`, recorded; resume refused otherwise); each objective is the worst over rooms x rates. One evaluation 5.8 s -> 11.2 s.
- **Measured** (rooms 42, 110, 95; life 1 / life 2): ind1349 0.9912 / 0.9927; ind1561 0.9893 / 0.9935; ind1578 0.9893 / 0.2547; gen-0 0.8819 / 0. On these rooms the two pass-4 kites stay within 0.2% (a mouth holding about 6.5 bytes drifts down about half a byte in room 95); they split in room 198 at 6% (ind1561 0.317, ind1349 0.990), which the 6% rate shows under either score.
- **Open (agent notes ts):** the yes/no regulated flag turns on slopes of about 1e-5 for flat stores (12 of ind1349's 48 cell-windows); small stores are sensitive; the 6% is an absolute rate, not twice the world's; a cell that dies inside the window now scores 0.

### 2026-11-30 (d) — The stress follows the world; the child computer seeded at half its capacity; what really blocks birth (D153, D154)

- **Stress rate (D153):** the stage-1 search's second rate is twice the world's (`Stage1Params::worldAndStress`; `evo-lab-search --entropy-rate X` runs X and 2X; `--entropy-rates` stays for explicit measures). At the default 3% nothing changes (2 x 0.03f is exactly 0.06f). Paul also ruled ts's other two open points: no tolerance on the regulated flag (no new constant), and a cell that dies inside the window scores 0.
- **Child computer's starting store (D154):** seeded at 50% of the computer's store capacity for stage 2: `data/genomes/stage2-seed-ind1349.json` is ind1349 with that one gene changed, 172,738 -> 134,969 (capacity 269,939; the old value is gen-0's water-fill, 49.4% of gen-0's 349,650, left behind when stage 1 evolved the computer smaller). Stage-1 scores are unaffected (only a bud reads the gene). Gen-0 unchanged.
- **Probe (budding 1's fed clean room, drive at full, 100,000 ticks):** the seed file's child computer step is reached (bud 1 at +4,218, bud 2 at +9,497), but no birth, and the same holds for ind1349 unchanged and for gen-0. The endowment was not the blocker. **The blocker is gestation (X8):** the child's non-first cells (perceptor here; starting store 15) are built at about +1,577 and starve in about 18 ticks, since the placenta feeds only the child's first cell and nothing in the bud passes them energy; by the time the computer is built, the bud lacks the four types and dies unborn (viability: plan complete and four types). In some buds the copy also loses a locus (a three-step plan).

### 2026-11-30 (e) — Gestation as a program; every bone holds its rest angle (D155, D156)

- **Gestation and adult programs (D155, settled, not built):** each cell's plan will carry two register stacks; the child is built on its gestation stack and the plan's last instruction at birth writes the adult stack, then detaches (a failed switch, at the entropy rate, leaves the child on its gestation values). Probes on the stage-2 seed (fed budding room, drive at full): today's placenta passes about 4 of the 63 bytes a tick it receives (its full template shuts the feed whenever the mouth reads half full) and the perceptor (3.26 a tick) dies in about 18 ticks; with every child cell driving its junctions at 63 (the computer's distribute shape) the child's mouth and actuator live 33,000+ ticks; making the placenta a feed bag changed nothing.
- **Joints were free hinges:** since the joint muscles were retired (D60, D77) nothing held a joint's angle; shape came only from triangles. A half-built bud (cord, placenta, feed, M, A: no triangle) swung about 90 degrees onto its parent, and the perceptor's step stayed blocked for 33,000 ticks with its spot 0.21 from the parent's computer.
- **D156 (built):** every bone holds its rest angle by its fibres: each axon across the bone undoes the world's entropy rate of the bend each tick (a bundle of n keeps (1 - rate)^n; `jointBendKeptPerTick`, applied to the joint state before each body step in `stepCampBodyDynamics`). New test `joint rest 1/2` (gate1): a bent hinge chain keeps x0.544 of its bend over 10 ticks at 3% (0.9409^10) and all of it at a rate of 1e-6.
- **Measured:** ind1349 rooms 42, 110, 95 at 3% and 6%: life 1 0.9909, life 2 0.9908 (free hinges 0.9912 / 0.9927). Gestation probe: the perceptor's step is now placed in every full-plan bud (+6,391, +14,662, +34,500), but it dies within about 20 ticks and the actuator holds 4-7 bytes, while the placenta holds about 150,000 and passes 2-8 a tick; opening the placenta's valves changed nothing (suspect: the feed axon's own genes, feed weight 0.33 and short-term depression; not checked). No birth yet.
- Test state: gate1 304 cases, 2 failing (spawn pose, steric 8); gate2 23, the same 10 failing; gate3 5 pass.

### 2026-12-01 — Storage tanks, performance, body physics, land drag, senses (D157, D159-D163)

- **Storage grows as it fills (D157):** each cell has a built tank; bytes beyond it grow it at the DEB price (6,600 / 345,600 a byte), up to the cell's capacity; it rents by the structure rule; unpaid rent digests the tank, never debt; a cell launches with only the tank it holds. Computer tank grows to 269,920 and rents about 0.023 a tick.
- **Performance (bit-identical):** the organism deep copy per tick (CellPopulation), the impound pass at levels already applied (BarrenWorld), the bone-graph cache key, the food index buckets. Clean room 0.150 -> 0.097 ms a tick.
- **Stage-1 pass 5** (seeded from ind1349, rooms 42, 15, 45, 3% and 6%): life 2 worst 0.989 -> 0.9989; overfit (its best fails 1 of 14 fresh runs).
- **Stage 2 = behaviour (D158):** harness for test A (first steps) built in an agent copy (not merged). No kite reached food 4 units ahead: under thrust the kite spun about its mouth (about 100x D91), 0.001 units per byte.
- **Body physics (D159, D160):** water drag per wet cell kCellWaterDrag = 0.0055 (from Paramecium's swimming cost); the body moves by net force / total drag and turns by torque about its centre of mass / rotational drag; internal forces never move or turn it (D113's hold-turn about the mouth retired); old body constants deleted. Full flagellum swims 0.48 units a tick (0.16 body lengths), 0.048 units per byte; off-axis turn within 0.1% of prediction.
- **Land drag (D161):** a dry cell's drag is 12x a wet cell's (C. elegans tangential drag on wet agar against water); dry cells feel no current and give no thrust. A kite with one cell beached takes 33-74 ticks to get free.
- **Whole-body shore stop (D163):** the rigid move runs to the first contact; the rest loses only the push into the wall and the body slides; the wall never pushes or turns a body. Bones on a beach 0.002-0.005 -> 0.00002 off rest; 60-camper world live at 3,000 ticks 15 (old physics) -> 52.
- **Senses v1 (D162):** touch in every cell (hard contacts, n/(1+n)); the state byte mixes fill, taste, touch (and, on the perceptor, the cone's solid share and light) by heritable attention weights seeded to reproduce the old byte; the perceptor's cone reads solid, food or clear water; a light meter on the perceptor reads the sun. Touch and light at the cheap-specialty price (entropy rate x basal a tick, x a cell's build to build).
- **Measured:** ind1349 (rooms 42, 110, 95, 3% and 6%): life 1 0.990, life 2 0.980; world hash seed 42, 1,500 ticks 1bab0034d7558483.
- **Tests:** gate1 318 cases, 2 fail (spawn pose, steric 8); gate2 24, 10 fail (budding 1, budding 6, continuity 1, push 8, growth 2, hand 5, socket 6, life 1, life 2, life 4; budding 2 now passes); gate3 5 pass.

### 2026-12-02 — Stage-1 pass 6; the stage-2 harness merged (D158)

- **Pass 6** (current physics and senses, seeded from ind1349, rooms 42, 78, 75, 3% and 6%, cut to 26 generations): best life 1 0.99988, life 2 0.99643; front ind1068 (0.9977 / 0.9964), ind961, ind1013. On 7 fresh rooms (7, 51, 88, 103, 150, 177, 222) all three hold in 13 of 14 runs; all lose one cell in room 222, life 2 at 3% (X13, set aside).
- **Stage-2 harness merged** (`evo-lab-search --stage 2 --behaviour A|B --patch-distance d`): a clean room without the feed bag; one feed-bag string a tick laid in a disk of radius 1.2 at distance d (test A ahead of the mouth, test B on a bearing from the room seed); a one-day horizon. **Score (Paul 2026-12-02): the share of the gap to the patch edge closed** (30% closer grades 30%, reaching it grades 1); food eaten is reported, not scored (homeostasis is the second objective).
- First-steps search started from ind1068 (search-runs/stage2-A2).

### 2026-12-02 (b) — Bit-field signals and bitwise matching (D165)

- **Room 222:** the half-fed failure (X13) is a kite placed facing a nearby shore: it swims in and stays pinned; muscle contraction squeezes its M-A diagonal and stretches C-P about 15%; the stretched axon shears (D124) and the perceptor loses its only feed line. Physics, not a bug: a room this organism cannot yet live in. The actuator received every neighbour's "starving and touching" and could not act on it.
- **D165 (built):** a cell's 6-bit signal is 6 wires (bit 0 first: fill, taste, touch, acting, solid, light), each set when its reading reaches the cell's heritable threshold (seed 32; D162's attention weights removed); templates match bit by bit with a pattern and care mask per input (agreeing cared bits / cared bits; width gene removed; several axons in a socket OR together); activation reads bits, a learned weight per bit; genome format evolab.genome/3 (old /2 files convert). Signal entropy acts on each flip: each flipping bit faults at the entropy rate and keeps its old value, and the flip is still paid (D69); D60's +-1 level loss removed. The seed search gets the world's template duplication, deletion, insertion and copying and bit-flip mutation; template count searchable (581 genes listed, 281 searchable). Unused constants deleted: kPushAnyPatternWidthSeed 7.0, kPushComputerWidthSeed 2.0, kStemStateFuelWeightSeedPerceptor 0.8, kStemStateFuelWeightSeed 0.5.
- **All earlier optimisation is invalid** (Paul): converted genomes leave the computer's "full" template unreachable (a seeding problem); the base case is proved again by a new gen-0 / stage-1 search. continuity 4 waits on new seeds.
- **Tests:** gate1 326 cases, 2 fail (spawn pose, steric 8); gate2 23, 10 fail (budding 1, budding 6, continuity 1, continuity 4, push 8, growth 2, hand 5, socket 6, life 2, life 4); gate3 5 pass.

### 2026-12-02 (c) — Adversarial QA and its fixes (D166–D170)

**Why:** a fresh adversarial QA (three reviewers: tanks and performance, body physics and senses, bit-field signals) before the gen-0 search. Physics and the tank ledger held; one blocker and several defects were found. Paul ruled one question at a time.

**Rulings and fixes (merged):**
- **D166:** the axon's old Tsodyks–Markram short-term plasticity is removed: it scaled the delivered byte, which under bit fields rewrote which senses arrived (a held light bit 32 arrived as 21 = fill+touch+solid). Axons deliver the bits intact; the per-bit recent means on the axon and in the cell do the delta. New `signals 8`: all 64 bytes arrive exactly. `signals 2` now checks the delivered byte.
- **D167:** the seed search tunes values only: no structural operators, template count not searchable, thresholds searched numerically only, pattern and care bits by bit flips; a guard rejects any candidate whose architecture differs from the seed's (`bitfield 6`: 2,000 draws keep the seed's architecture). Standard NSGA-II stays. The 2026-12-02 (b) entry's search operators are retired.
- **D168:** stage 2 scores food eaten (`eatenShare`) and the gap closed (`approach`) as separate NSGA-II objectives, with life 2 as the third; no blend. The eaten share is small (the seed eats 1,333 of 691,200 laid in a day, then its store is full). Patch food dragged out on the mouth and eaten outside the zone mostly earns no credit; own pellets can over-credit about 5–12% (capped by real intake and the zone's drop). At distance 16 a patch centre can land on land (75 of 360 bearings); 4 and 8 are safe in rooms 42, 15, 77, 110.
- **D169:** touch is yes or no; the touch threshold gene is removed (5 thresholds per cell).
- **D170:** reproduction tests moved to the hidden `[aspire]` gate (16 cases); continuity 4 scoped to its re-root checks.
- **Plain bugs:** the impound latch reset on world regeneration (regenerated seed 43 impounded 0 cells against 598 fresh); `--entropy-rate` ≥ 0.5 and both entropy flags rejected at parse time; tank bytes in the determinism hash; a landing grows the tank to cover the whole store, tank structure rounds up (no free first bytes) and a fully digested tank is 0; the spatial index's empty fallback restored; `touchCostPerTick` deleted; the stuck sense compares the drag centre's actual move with its expected move (encoding kept: 0.5 moved as intended, near 0 held back); a jammed body no longer creeps by internal forces (probe: 0.77 over 190 jams, now 0); dead `selfMean`, the dead rootVel wall and stale comments removed; steric 8 rescaled to the physical top speed; tank tests no longer exempt the mouth or use impossible sizes.
- **Corrected claim:** 2026-12-02 (b) said continuity 4 waits on new seeds; it failed only a skeleton-check count when its mouthless body parked at the wall.
- **Data regenerated:** `data/genomes/gen0-kite.json` (seed 42; 3 fewer random draws per axon and 1 fewer per cell, so later genes move) and `data/search/stage1-genes.json`: 534 entries, 237 searchable (was 581 / 281).

**Left open:** `perceptorLightWeight` is still carried though never read (removal needs a GenomeIO change; to do); spawn pose now reaches birth and fails on the newborn's bones (up to 0.035 off rest); growth 1 (aspire) exposes the bud-site room check falling out of step when the body turns.

**Tests (merged tree):** gate1 327 cases, 4 fail, all budding: spawn pose, axon bones 7 (bud drag), grow 8 (bud copies), law 6 (germline); the last three move with the copy random stream. gate2 7 cases, 2 fail: life 1 and life 2 (the gen-0 kite under bit-field signals; waits on the new stage-1 search). gate3 not run.

### 2026-12-02 (d) — Stage-1 pass 7: the homeostasis floor under bit-field signals (D171)

**Why:** D165 invalidated every earlier seed; the base case is proved again from the gen-0 kite (Paul).

**Run:** `evo-lab-search`, population 40, search seed 7, rooms 42, 89, 14 at 3% and 6% (D153), values only (D167, 197 searchable genes), seeded from the regenerated `data/genomes/gen0-kite.json`; 16 generations, then resumed to 24 and 32 (Paul). About 3 minutes a generation on two threads.
- Life 1 (fed every tick): 0.991 at generation 0, 0.9998 by generation 18.
- Life 2 (fed half the time): 0.45 (gen 0), 0.54 (6), 0.71 (10), 0.74 (16), 0.78 (24), 0.793 (32); the front grew to 35 of 40 near-identical individuals by generation 32 (stalled).

**Chosen:** individual 1295 (`data/genomes/library/stage1-pass7-ind1295.json`): 0.9931 / 0.7934 in the search rooms. On 7 fresh rooms (153, 154, 159, 161, 170, 231, 234): life 1 0.993-0.9999; life 2 0.87-0.90 at 3%, 0.79-0.83 at 6%; every cell alive in all 28 runs; the strict body bar met in none. Front-mates: ind 1236 (balanced) slightly lower everywhere (life 2 worst 0.782); ind 1129 (life-1 specialist) lost cells in 5 of 28 runs.

**What limits life 2:** nothing dies; the computer is the reserve (about 200,000-300,000 bytes against about 15 in each peripheral cell) and feeds M, A and P through the fasts, giving out more than it gets back (rent share 0.32-0.54 in the worst rooms): it runs down about 5-10 a tick and would empty in about 20,000-40,000 ticks. The mouth's intake (about 16 a tick averaged over the half-fed days) exceeds the body's rent (about 11), so a balance exists; the gap is hop loss and venting. Pass 6 (pre-D165) reached 0.995 on the same budget.

### 2026-12-03 — Stage 2 pass 1: no steering, a better floor (D172)

**Baseline (ind1295, rooms 42, 89, 14, 3% and 6%):** test A (food dead ahead) at 4 and 8 units: gap closed 1.0 in every run, food eaten 0.12-0.28% of the patch (it stops biting when full). Test B (random bearing) at 4 and 8 units: gap closed 0 in 2 of 3 rooms. It swims straight and cannot turn.

**Search:** test B at 4 units, population 40, 16 generations, seed 8, rooms 42, 92, 4, values only, seeded from ind1295. Food eaten stayed 0 and the gap closed about 0.15 in the worst room throughout: with one centre-line flagellum the kite cannot turn, so the worst room (food behind or aside) gives no gradient. Life 2 rose instead: 0.83 (gen 0), 0.94 (6), 0.9986 (7), 0.9997 (12).

**Chosen floor:** ind 646 (`data/genomes/library/stage2-pass1-ind646.json`). On 7 fresh rooms (153, 154, 159, 161, 170, 231, 234): life 1 0.995-1.0, life 2 0.9994-0.99998 at 3% and 6%; every cell alive in 28 of 28 runs (ind1295: life 2 0.79-0.90).

**Ruling (Paul):** steering is for evolution. Swimming forward into food that drifts into range is the right level of adaptation for the seed; turning needs an uneven push (a second or off-centre flagellum, which only evolution's structural changes can add, D167, or uneven contraction).

### 2026-12-04 — The developmental genome, first step: the kite from a program (D173, D174)

**Why:** the evolutionary geneticist's review (claude/design/review-build-plan-geneticist-2026-12-04.md) found the plan is a blueprint (genome length grows with the body). Paul: a minimal Turing-complete genome whose halting problem is solved by entropy. Design: claude/design/developmental-genome-v1.md (project doc).

**Built (not wired into the world):** `src/sim/BuildProgram.hpp/.cpp`.
- A builder head (world physics, like a ribosome): cursor, socket pointer, one condition flag, loop marks.
- No variables, no functions. Go-to via Tierra-style 4-bit template labels; `LOOP n`.
- Operations: PTR, TO, BACK, GROW, WIRE, the tests BIT/IS/HAS/KIND/GE/RX (each IF/AND/OR, invertible), DO, JMP, JMP?, SET, ADD, LOOP, BIRTH. One instruction per step.
- Recipes are today's locus and axon genes. The kite program is data: 32 instructions, and gen-0 starts at its line 4.
- **Settable genes so far:** type[@], length[@], drive[t,@], threshold[sense]. The full list is still open (Paul).

**Equivalence (the gate):** running the program from line 4 on a fresh mouth builds exactly today's gen-0 kite. 0 differences in 8 runs: seeds 42, 7, 2026 and a fixed heading, each from the authored genome and from the world spawn's carried plan. Largest deviation: position 1.2e-6, bone 1.3e-6. Build: 151 instructions to the launch loop.

**Birth (forced-bud fixture):**
- The head stays on the mouth and reads what arrives on its sockets 3, 4, 5 (`RX fill`) and its own fill (`BIT fill`). One look is 14 instructions.
- With all fills set, BIRTH comes after 169 instructions: the child leaves with 4 cells and 12 axons, the placenta, cord and feed axon are reabsorbed (releaseBud), and the ledgers balance.
- With A, P or C hungry, there is no birth within 1,000 instructions.
- The D155 stack switch is an empty hook. GROW does not yet pay build prices or move starting stores, so children are born with empty stores.

**D174 (Paul):** a socket may host a reciprocal pair of one-way axons, like an electrical synapse carrying signals both ways through one junction. Without it the return wires stay loose and the mouth can never hear its cells. `WireRoom::SharePair` is the interpreter's default; the D99 ray cast as first built (`Strict`) is kept for comparison.

**Open:**
- Which genes are settable.
- The cost hook (instruction price and build prices).
- Carried plans whose build tree flips: jitter breaks the tie between equal sides, so seed 42's plan hangs P and C off A while the program grows them off M.
- Wiring the interpreter into world budding and the gen-0 factory.

**Tests:** `test_build_program.cpp` (9 cases, gate1). gate1: 336 cases, the same 4 known failures.

### 2026-12-04 (b) — The genome is recipes plus a program, and the builder head pays its way (D175-D178)

**Cost (agent "cost"):**
- Every executed instruction pays 0.03 (kEntropyRate × kStemCellBasalCostPerTick).
- GROW pays what tryBuildStep pays today (step cost, specialties, the joining axon and bone, the tank) and moves the recipe's starting store into the new cell. That move pays the hop loss (D176: nothing is born empty, no free lunch).
- WIRE pays its axon's length price. SET/ADD pay 0.03 per bit flipped; a real-valued length pays only the instruction price.
- An unaffordable instruction waits.
- Building a kite from a placenta costs 258,822 units: 86,013 structure, 167,615 moved into the cells, 5,194 entropy. The gen-0 endowment equals endowGen0Structure (77,919).

**Genome (agent "geno"):**
- The Genome holds a parts library (cell recipes = loci and the placenta cell; axon recipes = axon genes and the feed axon) plus the program.
- File format evolab.genome/4. /2 and /3 convert on load; all six genome files in data/genomes convert to the kite program with P and C re-expressed off M.
- The build tree comes from the program's GROW sequence (D177), not the shortest-bone guess. Jitter-only copies flip the tree 0 times in 100, against 37 (seed 42) and 51 (seed 7) under the guess.
- Program mutation runs per instruction per copy at the dial: point, duplication, deletion, insertion. Measured 0.0303 per instruction at 0.03.
- New: `data/genomes/library/stage2-pass1-ind646.v4.json`. Regenerated: gen0-kite.json and stage1-genes.json.

**Open:**
- The kite program wires all 12 axons with axon recipe 0, so a converted ind646 body carries one axon gene set on every axon; the general program would keep all 12.
- Mutation load: 332 of 400 single copies change the program, and 326 build a different body.
- The old structural paths (locus and axon duplication, deletion, reversal; junction migration) are still reachable alongside program mutation.
- Genome copy time is now about 160 µs (was 41).
- Budding and the gen-0 factory still use the old builder; the interpreter is wired in next.

**Tests:** gate1 348 cases, the same 4 known failures; gate2 7 cases, life 1 and life 2 failing as before.

### 2026-12-04 (c) — The program replaces the builder (D177-D184)

**Merged:** agents "unroll", "nohard", "wirein", "bins" and "fixup".

**The program builds everything.**
- Buds: the placenta's builder head runs the bud's program one instruction a tick, paid from the placenta. Birth happens only at BIRTH (releaseBud); the 3% failed cut stays.
- Gen-0 and file spawns: the program runs to the launch loop as if born. The D181 hook `applyAdultValuesAsIfBorn()` is in place and empty.
- Removed: the old builder (tryBuildStep, planNextStep and the rest) and the old direct structural mutations (D180).
- The search's architecture guard compares the program (D178).

**No hard-coded programs (D183).**
- No authored program remains in src/.
- Legacy files convert by one general rule: each cell grows off the first earlier cell with an axon gene to it, one instruction per axon, then a launch loop generated from the body.
- New `evo-lab --convert-genome IN OUT`.
- Founder program: 45 instructions, 12 of them the seeded launch loop.

**Copying in 64-instruction blocks (D184).**
- Each block gets one trial at the entropy rate. A breached block has every instruction checked at the rate, a coin then picking a point or a structural change.
- Measured: breach rate 0.031 for the 45-instruction founder, 0.089 for 130 instructions.
- 80% of founder copies build the 4-cell, 12-axon kite (2,000 copies). The program changed in only 30; almost all failures now come from the rest of the genome copy (socket counts, jittered lengths).

**World:** in the new bud world test (aspire), the bud grows M, A and P, waits about 1,780 ticks to afford C, and the placenta runs dry at tick 2,719. No birth yet.

**Open (Paul):**
- Bone angles: GROW and WIRE lay bones along socket directions, so bone-angle genes go unused. This decides budding 0, genome io 4 and frames 5.
- A GROW with no room is skipped; should it wait?
- Viability at BIRTH.
- Gen-0 entry rules.
- A socket-count mutation shifts relative pointers (sockets 2).
- A failed program can wire its placenta into the parent.

**Tests:** gate1 349 cases, 6 failing: axon bones 7, budding 0, frames 5, genome io 4, sockets 2, spawn pose. gate2 7 cases, life 1 and life 2 as before. aspire 16 cases, 11 failing.

### 2026-12-04 (d) — Radial bones, gen-0 by the child's path, the stage-3 harness, adult values by setters (D185-D190)

**Radial bones (D185):** GROW and WIRE lay every bone along its socket. The bone-angle gene is removed (old files are accepted and the angle ignored); stage1-genes.json went from 534 to 520 entries.

**Gen-0 by the child's path (D187):** a stand-in placenta runs the whole program as if born, then BIRTH runs. The entry/stop heuristic is gone. A program that yields no viable child spawns nothing.

**Socket-count mutations (D188):** accepted as a failure of geometry; sockets 2 restated.

**Stage-3 harness (D182, `--stage 3`):**
- Objectives: reproductive progress, graded from sac to placenta to GROWs executed to launch to BIRTH to a viable child alive after 1 day; and parent homeostasis.
- Budding is not blocked. Values only: recipes plus SET values (D190).
- ind646 baseline: no sac in any room (bud-site drives 0); homeostasis 0.9993 or better.

**Adult values by setters (D181):**
- Recipes hold the gestation values (every junction drive 63, D155 seed). After the launch loop, unrolled SETs lay in the adult drives, then BIRTH.
- Founder programs: gen-0 63 instructions (10 SETs), ind646.v4 65 (12 SETs). stage1-genes.json: 530 entries, 247 searchable.
- ind646 stage 1 is unchanged across the /3, old v4 and new v4 files.

**Probe (bud-site drives 63, computer starting store 200):**
- Launch reached with all four cells in 2 of 6 room × rate runs; BIRTH reached once but unviable (2 of 4 cells).
- Why BIRTH fails: the child computer's capacity is 347,813, so a store of about 30 never sets its fill bit (threshold 21 of 63).
- The trade-off: at the original starting store (172,738) the computer reads full but its GROW is unaffordable; at 200 it is affordable but never reads full.
- The capacity, fill threshold and starting store are all searchable values, so this is the stage-3 search's job.

**Other:** SeedSearch's CSV now quotes headers containing commas (SET paths). gate1: 355 cases, 5 failing (axon bones 7, joint rest 2, kite 3, shore 3, spawn pose).

### 2026-12-05 — Full during gestation (D191)

**Built:**
- Every cell recipe's fill threshold is the gestation value 16 (a quarter of 63, derived as lround(63/4)).
- After the launch loop, `SET threshold[fill] <adult>` resets each cell to its adult threshold with the adult valves.
- The launch loop reads the gestation thresholds.
- Program sizes: gen-0 67 instructions (14 SETs), ind646.v4 69 (16 SETs). stage1-genes.json: 534 entries, 251 searchable. ind646's stage 1 is unchanged.

**Probe (stage 3, rooms 42, 90, 124 at 0.03 and 0.06):** with the bud-site drives at 63 and the computer's starting store at 200, 30,000 or 90,000, no run reaches BIRTH with a viable child. M, A and P read full; the child computer does not.
- Its capacity is 347,813, so reading full at 16 needs about 85,600 bytes.
- With a starting store of 90,000 it reaches the launch at 83,208 (level 15) and drains about 25 a tick, while the placenta builds up a store it can only pass to the mouth.

**Note:** at 67 instructions the kite spans two 64-instruction copy blocks, so about 6% of copies are breached (was 3%).

### 2026-12-05 (b) — The gestating computer pushes less (D192)

**Built:** in the gestation seed the computer's junction drives are 21 (lround(63/3)), the other cells' 63; the adult SETs restore them. gen-0 70 instructions (17 SETs), ind646.v4 71 (18 SETs). ind646's stage 1 is unchanged.

**Probe:** still no viable birth (stages as in the D191 probe).
- With a starting store of 90,000, the child computer reaches the launch at 83,787 (level 15.18, needs 85,573). It drains about 15.5 a tick, half the earlier rate, while A and P run down.
- Energy flow: the placenta receives about 61 a tick from the parent's computer, passes 19-27 a tick to the child's mouth, spends about 2.4 and banks 35-39 a tick (72,155 by the end). The parent's computer drains about 35 a tick (118k to 16k).
- The bottleneck is the route from the placenta through the mouth to the computer, against the computer's large ceiling.

### 2026-12-05 (c) to 2026-12-06 — First births (D193-D201)

**Built:** stage 3 runs as a values-only search seeded from ind646 (D193); the store ceiling is a recipe gene with an adult `SET ceiling` at the launch (D194); only the mouth pushes during gestation, every other cell's junctions at 8 of 63 (D195); no budding, venting or swimming in the womb (D196); births scored as the mean over rooms and longer-lived children (D197), then by healthy ticks, all four cells alive (D198); the DEB maternal-effect seed (D199); the computer's not-full template copies the full one except its bud valve (D200); a three-state computer seed (D201).

**Result:** a parent carries a bud to term. Stage-3 pass 4's ind643 gives birth in all three test worlds at 3% with its own homeostasis at 0.998 or better. No child survives: newborns die 48-192 ticks after birth (one budded at once; one was born with almost no reserve and its computer hoarded while its other cells starved).

### 2026-12-06 (b) to 2026-12-07 — Graded signals, struts and an honest shore (D202-D212, D145a, D86a)

**Built:**
- Graded signals on a 32-bit Gray-coded axon word with a heritable per-axon layout and bore-priced build and rent; a cell hears what it sends (D202). Every existing genome converted exactly; searchable since agent sig5.
- Build each cell, then wire it (D203); the arriving cell pays to dock (D145a); the sending cell pays axon rent (D86a).
- Shear acts on the bundle (D204); an axon grows until it touches, its bone the span at contact (D205); axons grow over ticks as struts with a heritable growth share (D206, D207); GROW waits for room (D208).
- The shore: the jam test uses the touch tolerance (D209) and the re-solve uses the body step's own solve (D210). Bodies at a wall had been frozen on 86-97% of ticks (ind646 87% in stage 1); now 0-37%, and the world runs faster (8.6 -> 5.9 ms a tick).
- The birth score is plan progress plus child health (D211); the read head is confined to its own bud (D212).

**Finding:** every earlier birth came from a bud frozen by the shore bug; after D210 the laptop's births went from 11 of 17 to 0 of 17. The dry-dock stall (reciprocal axons as two bones with jittered rest lengths) was traced and removed by D204/D205.

### 2026-12-08 — Healthy children (D213-D223)

**Built:**
- A WIRE holds the read head until its axon is fully grown (D213). Noah: a fresh stage-3 starter from ind646, the old stage-3 genomes kept as a seed pool for diversity (D214).
- The bud keeps its shape: a bridge correction moves both sides by drag (D215), forward kinematics builds no bone shorter than contact (D216), the shore capsule fling is bounded (D217). Child bend 0-4 degrees (was 10-42), no NaNs.
- The growth law: an axon learns only once both ends are joined (D218); a loose cone is sealed (D219); an end never opened stays sealed, an end whose far cell died bleeds (D220). Adult stage-1 results bit-identical.

**The clock (5,400-tick lives):** Noah 3 was flat at 0.1019 for 16 generations. Traced: the nine WIREs needed 7,623 ticks of growth against a 5,400-tick run, and the child computer's GROW cost 179,742, mostly its gestation tank (172,738, read off a living adult when Noah was made).

**The tank probe (20,000 ticks):** bud48 as evolved births healthy children in 3 of 3 worlds (born at 12,984-15,217); with smaller computer tanks births come at about 7,600-10,400 but the newborn's life scales with the tank (2k about 150 ticks, 8k about 300, 32k about 1,080). The gestation tank is the birth price and the newborn's reserve.

**Breeder (D221; 24,000-tick lives, 80 x 8 generations, 3%, worlds 42, 59, 38):** the count of individuals with a healthy child in every world rose from 1 to 12 of 80. Generation 3's ind254 births healthy children in all three worlds with its own homeostasis at 0.9992 (its seed's parent: 0.74). On fresh worlds 7, 15, 77, 101: ind631 births healthy children in 3 of 4 with homeostasis 0.998 or better; ind254 2 of 4; the seed 2 of 4; ind651 (a perfect search score) 1 of 4, so the search overfits its own worlds somewhat.

**Copying errors (D222):** 4 of the 5 early stalls on fresh worlds are copy errors. The commonest: the mouth's copy gains a socket, the axon genes follow the renumbering but the program's relative pointer does not, so a GROW fizzles and the next WIRE waits for a cell that does not exist. The mouth's socket count changes in 13-16% of copies at 3%. A stopped bud stays attached and its parent buds no more (parents that gave birth budded 2-4 times). Accepted as the price paid; selection is left to find copy-robust lineages.

**Running:** Breeder 2 (D223) on 7 worlds (42 plus 85, 16, 186, 162, 60, 229, drawn once), seeded from ind631 and generation 8's best.

### 2026-12-09 — Overfitting, fresh dice and Breeder 5 (D224-D229)

**Breeder 2 and 3 (fixed rooms).** Breeder 2 (7 rooms: 42, 85, 16, 186, 162, 60, 229; stopped after generation 6): median 0.06, 0.07, 0.19, 0.35, 0.45, 0.40, 0.35; best ind290 0.872 (parent health 0.9992), a cross of ind709's line with a failed line. Breeder 3 (D225; the same 7 rooms, base ind631 with ind290, ind709, ind254, bud48, ind976): median 0.06 to 0.38 over 8 generations; ind681 scored 1.0 with parent health 0.999. The seed bank was cleaned: stage-3 seeds whose program structure differs from ind631's moved to `data/genomes/library/archive/` (D225).

**Overfitting, measured.** On 8 fresh rooms (7, 15, 77, 101, 147, 191, 214, 141) healthy births: ind631 4/8, ind593 4/8, ind290 3/8, ind588 3/8, ind681 2/8; every parent stayed at 0.98 or better. The cause is the copy's dice: the bud's copy RNG is a stream keyed on (world seed, tick, organism id), so in a fixed room the same parent budding on the same tick draws the same copy errors every generation, and the search selects genomes whose errors land harmlessly in its own rooms. ind290 and ind681 bud on the same tick in 6 of the 8 fresh rooms with identical copy errors. All 24 failed fresh runs carry a structural copy change: the placenta's socket count changed so the feed socket moved and the first GROWs fizzled (5; for example `JVVVJVVV` became `JVVJVVV`, the feed moved from socket 4 to 3, `PTR 4; GROW mouth` fizzled), the mouth's socket count changed (3), the mouth's junction copied as a vent (3; consistent with venting, not traced in the ledger), untraced (13). The adult homeostasis results are not affected: they were proved on fresh rooms.

**Fresh dice (D226).** The engine stays deterministic within a run. `engine::core::random` gains `freshSeed()` (operating-system entropy and the clock, reseeded on every call), used only by the search: `evo-lab-search --fresh-rooms N` draws N new rooms every generation (generation 0 included), re-evaluates the carried parents on them and re-ranks before making children, and records each generation's rooms in `state.txt` so any run replays with `--measure`. Refused with `--rooms`, `--seeds`, `--measure` and `--write-gene-list`. Test `stage1 11`.

**Early stop (D224, decided, not built):** the first 8 generations always run; a longer search stops from generation 8 on when the population median gains less than 0.03 in a generation; it never extends a search.

**Breeder 4 (D227; 7 fresh rooms):** generation 0 best ind593 0.606 (parent health 0.990), median 0.056; generation 1 best 0.622, median 0.066; stopped for the 3-room baseline.

**Breeder 5 (D228: 3 fresh rooms a generation, 8 generations, base ind631, pool ind290, ind709, ind254, bud48, ind976, ind593; population 80, seed 51; child bar 1 day).** From generation 1 each row covers 160 individuals (re-scored parents and children):

| Gen | Median | Healthy births (1 day) | Individuals with a healthy child | Children alive at day 3 (at most) | Parent health >= 0.98 | < 0.9 |
|---|---|---|---|---|---|---|
| 0 | 0.053 | 2.5% | 5/80 | 1 | 25/80 | 49/80 |
| 2 | 0.071 | 7.9% | 30 | 1 | 80 | 65 |
| 4 | 0.171 | 17.7% | 62 | 12 | 116 | 28 |
| 6 | 0.383 | 27.9% | 91 | 16 | 125 | 21 |
| 8 | 0.401 | 24.8% | 93 | 22 | 138 | 17 |

Reproduction and parent health rose together; parents were alive at the end of 4,078 of 4,080 room-runs (corrected 2026-12-10 after QA5; first given as 1,198 of 1,200). The gain is spread over many families (of generation 2's 30 individuals with a healthy child, 5 descend from ind290). Most attempts still stall while the placenta builds the child (stage 2). Over every fresh room each was scored in: ind354 7/9 healthy births (worst parent health 0.998), ind407 8/12, ind530 6/9, ind205 11/21, ind290 13/24. Saved: `stage3-breeder5-ind354/205/407/530.json`. These counts used D198's check, which also counted cells of a bud the child carried (fixed below); not re-scored.

**Children are not fed.** The harness puts the feed bag on the parent only; a child lives on its endowment. Of generation 6's 167 children healthy at 1 day, the median died at about 4,000 ticks (2.2 days); at most 16 were alive at day 3.

**Child bar raised to 3 days (D229).** A child is healthy if its four cell types are alive 5,400 ticks after birth (was 1,800). Reference: D21's famine, peripherals dead at about 6,700 ticks (3.7 days), hub 19,730 (torpedo body, pre-kite physics; not a reference for kites on current physics, and a kite famine reference is not yet measured). The health check now counts the child's own cells only (`nodeInBud` excluded; `ReproRecorder` in LifeObjectives.cpp), so a child that lost its mouth but carries a bud with one is not healthy. Breeder 6 runs on it (3 fresh rooms x 8, base ind354, seed 61).

**Machine resets (tooling).** The cloud machine running the searches restarted several times; a search saves only at the end of a generation. Resets came as events arrived while no background task was running; with a background watcher running there was no reset from 15:22 to 19:05.

### 2026-12-09 (b) — The second generation (life 4c, D230)

**Built:** `runSecondGeneration` (src/harness/Stage3.{hpp,cpp}): the stage-3 clean room (budding not blocked), the parent fed; every child of the parent wears the feed bag from its birth, grandchildren are not fed (D229). Lineage is read from the sim's records, not positions: a born organism has `origin == Birth` and `parentOrganismId`, the id its parent wore at the birth; each tracked organism is followed by `findByLineage` and every id a split gave it (D129) is kept. Each organism's own reproduction is read off its own body (sacs, buds by placenta id, the head on BIRTH when a bud goes), not from the population-wide pass report (ReproRecorder's counters and its first-child detection are population-wide, so they cannot be reused for a child while its parent and siblings also bud). Health (D229): all four cell types alive 5,400 ticks after birth, counting the organism's own cells only (a bud's placenta and cells excluded). Test `life 4c` (`[life4][.aspire]`, test_life.cpp) on `stage3-breeder2-ind290.json`, rooms 1001-8008 at 3%, up to 60,000 ticks; CSVs `life4c_second_generation.csv` (per room) and `life4c_second_generation_lineage.csv` (per organism). The same run on any genome: `evo-lab-gen2 --genome PATH [--rooms ...] [--csv PREFIX]` (src/app/Gen2Main.cpp).

**Results (ind290, 8 rooms, 3%, 60,000 ticks each, ledger drift 0 every tick):** parents alive 8/8. 4 of 8 parents gave birth (room 1001 four times, at about 14,000-tick intervals; 3003, 5005, 7007 once); the other 4 carry one bud stalled from about tick 1,300 to the end. 7 children: the 6 judged are all healthy at day 3 (one born at 56,928 is pending); all 7 formed a placenta; 2 gave birth (1001 at 18,310 ticks after its own birth, 7007 at 13,162). 2 grandchildren, neither healthy at day 3: unfed, each started a placenta about 1,300 ticks after birth and lost its mouth first, at ages 4,996 and 3,747 (dead at 7,998 and 3,847). No later generations.

**Buds carried at the end (15):** 3 are recent and moving (started in the last few thousand ticks). The other 12 are stalled: 6 on a GROW with no room for its cell (D208; 11,823-56,492 room waits; four of them at the same place, pc 9 with 2 of 4 cells built), 5 held on a WIRE whose axon never finishes growing (D213; 42,949-57,425 growth waits; in room 7007 the parent's bud with no cell built after 4 fizzled GROWs), 1 waiting for its placenta to pay (29,723 payment waits). 10 of the 12 stalled copies differ in structure from the budding cell's plan (program ops, loci or socket counts), 2 do not, so copy errors (D222) cover most stalls but not all. Causes beyond that classification are unmeasured.

**Breeder 5's winners on the same 8 rooms (2026-12-09 evening, `evo-lab-gen2`):**

| | ind290 | ind354 | ind407 | ind205 | ind530 |
|---|---|---|---|---|---|
| Rooms where the parent gave birth | 4 | 4 | 2 | 3 | 3 |
| Children (healthy at day 3 / judged) | 7 (6/6) | 8 (5/7) | 4 (4/4) | 4 (4/4) | 3 (3/3) |
| Children that built a placenta | 7 | 7 | 4 | 4 | 2 |
| Children that gave birth | 2 | 3 | 1 | 1 | 0 |
| Grandchildren (healthy at day 3) | 2 (0) | 3 (1) | 1 (0) | 2 (0) | 0 |

Parents alive 40/40, ledger drift 0. The first grandchild healthy at 3 days: ind354, room 6006, born at tick 25,718 to a child born at 13,255, alive to age 14,072 unfed, its perceptor lost first at 13,989; it never budded. Measured since (QA5, 2026-12-10): it was born with a store of 156,163 units, which fell by about 11.3 units a tick to 171 at age 14,000; it took 4,607 field bytes in its life and never made a sac. It lasted because it spent its endowment on upkeep alone, not because it coped. The grandchildren that never budded otherwise died at 2,474-3,104 ticks; most of those that budded at 4,250-4,600. For comparison, the founder ind354 unfed from tick 0 in the same room dies at 5,339 ticks because it buds. In half or more of the rooms every genome's first bud stalls (GROW without room, WIRE never finished).

### 2026-12-10 — Breeder 6 and 7 on the 3-day bar, the coven, and the open world (D229, D231, D232)

**Breeder 6** (3 fresh rooms x 8, base ind354, seed 61, child health counted on the child's own cells): median 0.054 -> 0.354 by generation 4, then 0.30-0.35; births 10 -> 179 a generation; 11 room-evaluations with a child alive and healthy at 3 days (`r_child_survived`; 10 distinct genomes, in 7 of 27 rooms; first reported as 5 by a count of `repro_progress >= 0.999`, which also requires the child's build to follow the plan); parents with worst-room health >= 0.98: 29/80 -> 139/160. The typical born child stayed healthy for about 72% of the 3 days throughout. Second generation (life 4c, rooms 1001-8008) on its 8 winners: 42/42 fed children healthy at day 3, 18 grandchildren, 1 healthy at 3 days (ind628, first cell lost at 5,424 ticks); ind628 gave birth in 6 of 8 rooms. Grandchildren's first cell loss mostly 4,000-4,700 ticks; most had started a bud, not all (b6 ind332's third grandchild in room 2002 made no sac and died at 3,104). Over all 12 genomes tested (Breeder 5 and 6 winners, 96 lineage-rooms): 24 grandchildren, 22 judged, 2 healthy at 3 days (ind354's, explained above by its endowment; ind628's, by a 24-tick margin), neither of which gave birth. The parent and children wear the harness feed bag; only the grandchildren are unfed, in a still clean room. So this is a fed lineage with an unfed third generation, not a line that breeds on.

**Breeder 7** (D231: base ind628, pool the other Breeder 6 winners and its last front, seed 71; 8 generations, then extended by resume from its own population, not re-seeded):

| Gen | 0 | 2 | 4 | 6 | 7 | 8 | 9 | 10 | 11 | 12 |
|---|---|---|---|---|---|---|---|---|---|---|
| Median | 0.043 | 0.074 | 0.323 | 0.346 | 0.396 | 0.358 | 0.359 | 0.369 | 0.364 | 0.313 |
| Children healthy at 3 days | 0 | 2 | 9 | 6 | 6 | 10 | 16 | 8 | 2 | 0 |
| Typical child's healthy share | 0.72 | 0.70 | 0.73 | 0.76 | 0.80 | 0.80 | 0.78 | 0.79 | 0.78 | 0.80 |
| Parent health >= 0.98 | 37/80 | 124 | 138 | 133 | 133 | 144 | 140 | 141 | 146 | 151 |

The children row counts room-evaluations with a child alive and healthy at 3 days (`r_child_survived`; corrected 2026-12-10 after QA5). Over the run: 65 room-evaluations (Breeder 6: 11), from 55 ids but 46 distinct genomes (byte-identical clones collapsed; 32 of the 65 are re-scores of carried parents), in 22 of 39 rooms; two rooms give 23 of the 65 (most genomes bud near tick 1,300, and the copy dice are keyed on room, tick and organism id, so genomes in one room share dice). Five distinct genomes had 3-day children in two or more generations: ind368 (= ind619, ind620), ind458, ind536 (= ind693, ind694, ind793; 3 rooms in 2 generations), ind555 (= ind676, ind794; ind676 is byte-identical to ind555), ind602 (= ind707). ind202's two hits were two rooms of one generation. Per-genome hit rates stay low (ind458 3 of 9 rooms, ind536 3 of 12, ind555 2 of 18). A label shuffle within generations (QA5, 2,000 permutations) puts that many repeats at p of about 0.004 to 0.02, so there is some heritable signal. ind536 is ind458's child. **Room noise:** the same genome re-scored on the next generation's fresh rooms correlates r = 0.54 (Breeder 5), 0.39 (6), 0.26 (7), with the difference's SD 0.25-0.32; with 3 rooms a generation, Breeder 7's selection was mostly on luck. The early stop (D232: from generation 8, a median gain below 0.01 in a generation; judged per generation; a review trigger, not an end) fired at generation 9 (0.358 -> 0.359); Paul extended three more generations, in which parent health rose to its best and the median held. Its 0.01 threshold is below the re-score noise above, so it fires on luck as often as on a plateau. Breeder 7 was resumed three times (gen 7, 8, 9); each resume draws new rooms, and every room uses terrain 42 (the same pond and site, different luck). Each re-seed restarts near 0.05 and spends about 4 generations recovering, so runs are now extended by resume.

**The coven** (shortlist, not locked; library README): ind536, ind816, ind555, ind368, ind458, ind676, ind202, ind348, ind1024 (Breeder 7); ind628, ind557 (Breeder 6); ind354 (Breeder 5); ind290 (Breeder 2). All share ind631's 91-instruction program.

**The perceptor has shrunk.** ind536's perceptor cone: reach factor 0.645 (seed 1.4; about 0.77 units, short of the mouth 1.26 away), half-angle 0.283 rad (seed 0.785). Where it came from (corrected 2026-12-10 after QA5): the range factor fell from 1.37 (gen-0) to 0.626 in stage-2 pass 1 (ind646, 3 December), a search whose objectives were food eaten and gap closed. The breeders inherited that allele: their pool members carried 0.626, and in Breeder 5 and 6 the population median fell to 0.63 by generation 4 as that family swept, not by a gradual shrink. Why stage 2 favoured a short cone is not measured. No later stage rewarded finding food (every reproduction search used the feed bag), which may explain why it was never restored.

**The open world (first look; corrected 2026-12-10 after QA5, the first version misread the run).** ind536 seeding the 60-camper world (headless debug session, seed 42, 12,000 ticks, 83 s). The debug session always puts the feed bag on its first camper (`SmokeTest.cpp`, `attachFirstCamper`), so the bag was on, for organism 1 only. Campers (four cell types alive) 60 at 0.25 days, 59 at 1.25, 42 at 1.5, 25 at 2.75, 2 at 3.5, 1 from day 4 to the end: that one is organism 1, the bag-fed camper. **0 of 59 unfed campers lived past day 4. Nothing was born:** 118 new organisms appeared, all splits, no births. 20 organisms were alive at the end (`pop=20`), every one but organism 1 a single-cell split fragment; "8" was the count of saved genomes (organisms still carrying a plan), and their "generation 1" is the carried plan's lineage number, not a birth. In the open world ind536 neither reproduces nor survives unfed. The debug session has no switch to turn the bag off yet. The deaths come in waves near 1.5, 2.5 and 3.5 days; the cause is not traced. Open with it: the rot rate of free energon (D139: a full byte gone in about 78 ticks; the per-unit-chance prototype in wt/rot2, X19) and steering (one fixed flagellum makes no torque on the kite's centre line).

### 2026-12-10 (b) — QA5, the rot rules merged, a drawn legend, and food straight ahead

**QA5 (adversarial review of 12-09 and 12-10).** Its corrections are folded into the entries above: the open world (bag on, no births), the grandchild base rate (2 of 22, neither reproducing), the counting rule (`r_child_survived`, clones and re-scores collapsed), the repeat parents, room noise and the early-stop threshold, the cone's origin, and two counts. Two method points stand as stated, not fixed (Paul: acceptable at this primordial stage): (1) every reproduction result so far rests on the harness (the bag on the parent, and in life 4c on the children; a still, single-site clean room on terrain 42) and on a values-only search of a fixed 91-instruction program; (2) half of the birth score (D211) is the child's build following the parent's plan, so the objective penalises heritable variation (a surviving child built from a deviant copy scores about 0.81). For a thesis on entropy in evolution this has to be stated with the method.

**Rot rules merged (review prototypes, default unchanged).** `EnergonRotRule` (src/sim/EnergonInformation.{hpp,cpp}, src/sim/Energon.{hpp,cpp}) selects how a free string rots, set once per process by the environment variable `EVOLAB_ROT_RULE`: FloorOfOne (default, D139: each byte loses max(1, rate x value) a tick); `unit` PerUnitChance (each byte loses Binomial(v, rate): a full byte lasts about 179-201 ticks at 3% against about 77-100 today, a waste pellet about 150 against 1); `string` StringBreak (byte values never cool; each string has a `rate` chance a tick of losing one whole byte at a uniform index, so an end shortens it and an interior loss splits it). Tests `emission 8b` and `8c` (gate1). In the 60-camper world the per-unit rule keeps the field at its string cap and costs 1.5-2.2x a tick (2026-12-06 probe). No ruling yet on which rule the world uses.

**A drawn legend in the viewer.** The text legend in the HUD is replaced by a drawn panel at the top left (src/game/GameLegend.{hpp,cpp}): each row is the world's own drawing of the thing (same shaders, same drawing functions, same colours, now named and shared in OrganismDrawer) beside a short label, in four groups: cells, body, the V overlay, energon. Energon drawing moved to src/game/EnergonDrawer.{hpp,cpp}, and a string is now coloured by the **mean of all its bytes** on the blue (0) to red (255) palette (was the two end bytes'; display only). The old text called the taste disc pale yellow; it is cyan. Sockets are not drawn in the world, so they have no row. The V-overlay rows are not yet checked against a live game. No simulation code touched; gate1 unchanged.

**Food straight ahead (stage-2 test A on the coven, measured 2026-12-10).** `evo-lab-search --measure --stage 2 --behaviour A` (patch 4 units ahead of the mouth, radius 1.2, one string a tick, one day), rooms 42, 101, 12, 100 at 3% and 6%:
- Sitters: ind536, ind816, ind555 (= ind676), ind628 close 2-4% of the gap in a day and never bite (ind816 was first listed as a mover by a misreading; its adult flagellum is 0, as ind536's).
- Movers: ind368, ind458, ind202, ind348, ind1024, ind557, ind354, ind290, the floor ind646 and gen-0 reach the patch in every room, first bite at ticks 57-106 (gen-0 23-41), and swim on through it, ending 9-23 units past; they eat about 0.5-1% of what is laid (gen-0 about 0.1%). Every genome ends at the same distance in a given room, which points to the tank wall stopping them (not checked).
- None stops at the food. Why the sitters do not move is not measured.

**A single template cannot stop.** `bestTemplate` (StemPhysics.cpp) has no threshold: the first template wins even at match 0, so a cell with one template holds its valves for life, and a one-template actuator's flagellum drive is fixed. The build program cannot change it mid-life (its cursor is bound to the bud). An indirect route is open and unmeasured: ind536's actuator tank holds 34 bytes while a flagellum asks up to 64 a tick, so the push may be limited by what flows into the actuator, which the mouth and computer set with their own templates.

**Zeus, the prototype (D233).** `data/genomes/library/zeus-v1.json`: ind368 with a two-template actuator (Rest first: mouth taste high and computer fill high; Move: both low; Rest differs only in the flagellum, 0 against the base's adult 1), M->A taste 3 bits and C->A fill 2 bits re-laid from dead and taste bits (bore unchanged), 7 adult SETs added (program 91 -> 98). No sim code changed; loads and saves byte-exact. ind816, the planned base, has adult flagellum 0 and never reached the food in 8 of 8 test-A runs. Test A (rooms 42, 101, 12, 100), base / Zeus:
- At 3%, in rooms 42, 101 and 100 Zeus switches to Rest within a few ticks of reaching the food, sits there for hundreds of ticks (room 42 about ticks 100-840, Rest 25-37% of the day), flickers between Rest and Move, and eats 4-8x its base (eaten share 0.0059 / 0.0483, 0.0065 / 0.0352, 0.0063 / 0.0343). Then it leaves: the computer's fill reads 1 of 3 at normal stores, so Rest needs the mouth's taste at 5 of 7 or more; a dip flips it to Move and the kite does not come back.
- In room 12, and at 6% everywhere, it hardly rests (0-3%): the mouth's taste at the food is mostly below its threshold at 6% (cause unmeasured); in room 12 the M->A axon is lost at tick 55, before it arrives.
- The M->A axon is lost early in every run (ticks 55-1,393), base and Zeus alike on the same ticks, both cells alive and no rent debt beforehand; shear (D124/D204) is the likely cause, not confirmed. Without it the actuator cannot hear the mouth and Zeus can never rest again.
Breeding (rooms 7, 15, 77 at 3%, 3-day bar): Zeus births one healthy child in room 77 (the base a colony), 0 elsewhere for both; birth score 0.139 / 0.358, but copy errors differ between the genomes, so the difference is not credited to the actuator. Homeostasis (rooms 42, 101, 12 at 3% and 6%, worst room): life 1 0.99709 / 0.99762, life 2 0.99707 / 0.99704.

### 2026-12-10 (c) — Bones flex before they shear (D234)

**Why it broke (measured).** The M-A axons Zeus lost were sheared (a replay of the shear draw over 40 runs predicted every loss, on the right tick and fibre, and nothing else). The cause is the kite's antagonist diagonals (D80): P and C trade about 16-18 bytes a tick, so the P-C diagonal contracts (target 1.774 -> about 1.36, held near 1.54) while the four sides cannot shorten (M-C and C-A at the contact floor, A-P and P-M at rest), which forces M-A to about 1.90 against its rest of 1.739: steady strain about 0.07, peak 0.093 in the first ticks. Swimming plays no part (a resting kite in a fed clean room has the same strain). Closing the P-C valves (probe only) puts M-A at rest and moves about 0.02 of strain to A-P.

**Ruling (Paul).** A bundle breaks with chance kEntropyRate x max(0, strain - kBoneYieldStrain) / n a tick, n its seated fibres: a yield plus load sharing. kBoneYieldStrain = 0.09 is a new world constant (CellConstants.hpp), the tensile yield strain of fibrocartilage (meniscus 0.09 +- 0.01, PMC4844065); muscle's eccentric-injury threshold is 12-20% (Tsuang et al. 2007, PMC2014739); articular cartilage fails at 24.5-30% (PMC2100232). Strain, the one keyed draw per bundle (D105) and the uniform choice of fibre (D204) are unchanged. Files: src/sim/CellConstants.hpp, StemPhysics.{hpp,cpp} (shearBones), CellPopulation.cpp (comment), tests/unit/test_shearing.cpp.

**Measured, before -> after** (rooms 42, 101, 12, 100 at 3% and 6%):
- Shear breaks: Zeus test A 17 -> 0; ind646 stage 1 24 -> 0. Zeus keeps its M-A axons through the day in 8 of 8 runs (0 before).
- Zeus Rest share: room 12 at 3% 0 -> 11%, room 100 at 6% 1.3 -> 10.2%; eaten share there 0.0090 -> 0.0167 and 0.0061 -> 0.0176; worst over rooms unchanged (0.0056 -> 0.0051). Zeus still leaves the patch (end gap 9-23 units everywhere): keeping the mouth's signal lets it rest longer, not stay.
- Stage-1 worst life 1 / life 2: ind368 0.99709 / 0.99707 -> 0.99848 / 0.99882; Zeus 0.99762 / 0.99704 -> 0.99946 / 0.99916.
- Stage 3 (Breeder 7's flags, rooms 7, 15, 77, 3-day bar): ind368 progress 0.139 -> 0.681 (viable children in rooms 77 and 7; room 7's dies 113 ticks short of 3 days); Zeus unchanged at 0.358. Room 15 stalls the same for both, before and after (placenta at 0.4 about tick 2,860; not shear).
- Zeus's M-A sits at the yield: past 0.09 on 7-14 ticks a test-A run, peak 0.11-0.12 (about a 0.5% chance of a break a day). ind646 peaks at 0.07.
- Tests: shear 1 gains "never breaks at or under the yield"; shear 2 checks rate x (strain - yield) / n for 1 and 2 fibres; shear 3 and 4 restated under the new rule (shear 4's rest from length/40 to length/100); new shear 5, order independence with every bundle stretched. gate1: only the 3 known failures.
- Every search result before this date was found under zero-tolerance shear.
- Stale comment (protected file, not edited): Chaos.hpp lines 41-43 still say the shear stream is forked per axon; it is per bundle since D204.

### 2026-12-10 (d) — Search A: the groovers (stage-2 test A, seeded from Zeus)

**Set-up.** Stage-2 test A (patch 4 units straight ahead, one fresh string a tick, one day, no feed bag), physics with D234. Seed Zeus (`zeus-v1.json`); pool the seven shortlist movers, each Zeus-ified (exactly Zeus's edit applied, so the transplant maps all 615 genes to their own meaning: before, the search refused every program value across the 91/98-instruction difference, so a mover kept only its recipe values). Gene list `data/search/stage2-genes-zeus.json` (Zeus's stage-2 draft, 615 searchable; the budding genes held, including the computer's adult bud-site SET held by hand). 80 x 8, `--fresh-rooms 7`, 3% only, objectives as built (eaten share, approach, life 2; each the worst over the 7 rooms), seed 12. About 14 minutes a generation on 2 threads.

| Gen | 0 | 2 | 4 | 5 | 6 | 7 |
|---|---|---|---|---|---|---|
| Eaten share, median | 0.0009 | 0.0074 | 0.032 | 0.103 | 0.124 | 0.132 |
| Eaten share, best | 0.124 | 0.135 | 0.148 | 0.147 | 0.149 | 0.150 |
| Life 2, median | 0.899 | 0.997 | 0.999 | 0.999 | 0.999 | 0.999 |
| Life 2 >= 0.99 | 14/80 | 92/160 | 155 | 157 | 157 | 160 |

The best at generation 0 was the Zeus-ified ind348 (0.124); the final front is one individual, ind622 (eaten 0.150, life 2 0.9997), of that line (ind253, best from generation 3 to 6, is its ancestor). **Held-out check** (rooms 42, 101, 12, 100 at 3%, never drawn by the search): ind622 eats 0.151-0.154 of what is laid and ends every run at the food (gap 0), first bite at ticks 87-100; the Zeus-ified ind348 0.125-0.129, also gap 0; Zeus 0.017-0.047, ending 11-20 units away. So the stopping came with ind348's values in Zeus's two-template actuator, before the search; the search raised the eaten share about 20% and made the population homeostatic. Why ind348's values stop where Zeus's do not is not measured. Breeding not re-checked (stage 2 blocks budding; the budding genes were held at Zeus's values). Saved: `data/genomes/library/stage2-groove1-ind622.json`, the pool in `data/genomes/library/zeus-pool/`.

### 2026-12-10 (e) — The patch-fed breeding test: a groover can feed itself, not yet a bud

**Built.** `evo-lab-search --stage 3 --feed bag|patch` (default `bag`, bit-identical to before): with `patch` the parent wears no feed bag; a food patch is placed as in stage-2 test A (from the parent's pose at spawn and the room seed, `--patch-distance` 4, radius 1.2) and lays one string a tick for the whole run (run length plus a child's horizon, as the bag feeds). Budding on, the birth score (D211), the 3-day child bar and parent homeostasis as stage 3; the child unfed in both modes. Recorded in state.txt (a resume with another feed is refused); per-room feed columns in population.csv and `P_rooms.csv` from `--measure --csv P`. Files: src/harness/Stage1.{hpp,cpp}, Stage3.{hpp,cpp}, FoodPatch.{hpp,cpp} (a zone test and an optional second body's credit), SeedSearch.cpp, src/app/SearchMain.cpp, tests/unit/test_stage3.cpp (new `stage3 9`, gate1), tests/TEST_PLAN.md. gate1: only the 3 known failures.

**Result** (rooms 7, 15, 77, 42, 101 at 3%, 24,000 ticks, child horizon 5,400; intake and time at the patch are means over rooms):

| Genome | Births bag / patch | Healthy at day 3 | Birth score bag / patch | Parents alive bag / patch | Parent intake a tick bag / patch | Time at the patch |
|---|---|---|---|---|---|---|
| ind622 | 0 / 0 | – | 0.090 / 0.076 | 5 / 1 | 70.8 / 22.1 | 0.40 |
| ind570 | 0 / 0 | – | 0.115 / 0.056 | 5 / 1 | 62.5 / 20.5 | 0.35 |
| ind583 | 0 / 0 | – | 0.141 / 0.069 | 5 / 0 | 62.6 / 9.7 | 0.20 |
| ind541 | 0 / 0 | – | 0.102 / 0.077 | 5 / 0 | 58.2 / 10.5 | 0.19 |
| Zeus | 1 / 0 | 1 of 1 | 0.226 / 0.066 | 5 / 0 | 55.8 / 2.5 | 0.06 |
| ind368 | 2 / 0 | 1 of 2 | 0.466 / 0.068 | 5 / 0 | 57.7 / 0.3 | 0.01 |
| ind536 | 4 / 0 | 1 of 4 | 0.767 / 0.071 | 5 / 0 | 56.4 / 0.1 | 0.00 |

No patch-fed parent bred (0 births in 35 rooms, against 7 on the bag). The breeders and Zeus barely reach the patch and starve. **Why the groovers die (ind622, room 7, measured):** with budding off it holds the patch for all 24,000 ticks and lives; with budding on it holds it while the sac and placenta fill (placenta about tick 1,710), then within about 100 ticks of the bud growing its first cell it drifts off (in the patch zone 26-44% of ticks, intake about 63 -> 15 a tick), while the bud keeps drawing about 48 a tick; the computer's 119k reserve runs out and all four cells die together at tick 4,846. So the trigger is the bud's growth, not time; whether the new cell pushes the body off or the actuator's decision changes is not measured. Exceptions: ind570 in room 42 never built a bud cell; ind622 in room 101 built all four and held the patch (99.7%) but never reached BIRTH (cause unmeasured). The groovers also breed worse on the bag than the breeders and Zeus (0 births in 20 rooms; birth score 0.09-0.14 against Zeus 0.23); cause not measured (search A held the budding genes at Zeus's values but selected everything else with budding blocked). Children on the bag eat 3,000-22,000 units though unfed (source unmeasured).

### 2026-12-10 (f) — The baby swims; gestation values fixed; the patch-fed breeding search

**What knocked the groover off its food (measured, ind622 patch-fed, rooms 7 and 77).** Neither the parent's decision nor the bud's growth: the bud's own cells swim. Once the bud builds a cell with a live flagellum, it strokes while attached and carries the whole body off the patch. Room 7: a copy error turned the bud mouth's socket 5 into a flagellum carrying that junction's valve 61; from the next tick it strokes about 27 units a tick, about 70x the parent's thrust (impulse 0.029 against 0.0004 a tick), and in one tick moves the parent 0.31 and turns it 0.78 rad; the parent's actuator was still at Rest and first chose Move after the mouth had lost the taste. Room 77: the bud's actuator strokes at valve 1 and creeps the body off. The bud's growth and the solves moved the parent only 0.02-0.06 units in 600 ticks. Forced (probe only): with the bud's flagellum valves held at 0 the parent keeps the patch 100% and is alive at tick 9,000 in both rooms, with 3 bud cells built. The computer's fill reading was already 0 before the bud, so hunger did not change at pregnancy.

**Why room 77's bud could swim: search A drifted the gestation values.** D196 seeds every child cell's flagellum, vent and bud-site valves at 0 in gestation; Zeus has them at 0 on its actuator; ind622 had flagellum 1 and vents 1. Stage 2 never gestates, so the recipe (gestation) drives were searched without ever being tested. Fixed: (1) `data/search/stage2-genes-zeus.json` now holds every recipe drive (46 genes; gestation-only, the adult values are the program's SETs), 569 searchable; (2) `*-d196.json` copies of ind622, ind570, ind583, ind541 and Zeus with every recipe template's vent, flagellum and bud-site drives set to 0 (D196); junction drives and everything else unchanged. Zeus itself carried two drifted gestation vents at 1 (perceptor and computer, from the breeders' stage-3 searches); zeroed too. Patch-fed check, ind622 before -> after (rooms 77, 15, 7): the parent survives and eats about 63 a tick in rooms 77 and 15 (was 9-23 a tick, dead), and its bud completes all four cells and reaches the launch (ticks 21,573 and 22,319) but is not born within 24,000 ticks; room 7 (the copy error's flagellum mouth) still dies.

**The patch-fed breeding search (Paul: 'evolution needs to start having a say').** Stage 3 with `--feed patch` (no feed bag; the parent must feed itself at the patch while it breeds), seed ind622-d196, pool ind570/583/541-d196 and zeus-v1-d196, gene list `data/search/stage3-genes-zeus.json` (gestation values searchable: stage 3 gestates), Breeder 7's settings: 3 fresh rooms a generation, population 80, 3%, 24,000 ticks, 3-day child bar, seed 13; run in legs of one or two generations (`--resume`, raising `--generations`) because a background task here is capped at two hours. Output `search-runs/breedfeed1`.

**Result, 8 generations (counts are room-runs: 3 fresh rooms a generation; from generation 1 each generation evaluates 160 individuals, parents and children).**

| Gen | Parent alive at the end | Births (genomes) | Child lived the 3 days | Repro progress median / best | Homeostasis median |
|---|---|---|---|---|---|
| 0 | 22 / 240 | 0 | 0 | 0.025 / 0.137 | 0 |
| 1 | 39 / 480 | 0 | 0 | 0.019 / 0.180 | 0 |
| 2 | 94 / 480 | 4 (4) | 0 | 0.040 / 0.399 | 0 |
| 3 | 228 / 480 | 2 (1) | 0 | 0.057 / 0.623 | 0 |
| 4 | 362 / 480 | 3 (3) | 0 | 0.079 / 0.360 | 0.749 |
| 5 | 416 / 480 | 17 (13) | 2 | 0.094 / 0.666 | 0.840 |
| 6 | 376 / 480 | 39 (27) | 2 | 0.097 / 0.947 | 0.427 |
| 7 | 428 / 480 | 63 (40) | 1 | 0.137 / 0.922 | 0.846 |

Selection fixed the parent's feeding first (parents alive 9% -> 89%) and births followed (0 in the patch-fed test's 35 rooms; 63 in 480 room-runs by generation 7). Every born child ate at the patch (`child_ate_patch` > 0 in all 128 births). Most children die before the 3-day bar: median child age at the run's end 4,202-4,878 ticks against the 5,400 bar; why is not yet traced. The 5 child survivals are 3 genome lines (ind316 = ind454 on one room in generation 5; ind493 in two rooms in generation 6; ind584 in generation 7).

**Saved to the library:** `stage3-breedfeed1-ind584.json` (generation 7 front: births in all 3 rooms, the parent alive in all 3, one child lived the 3 days; repro progress 0.846, homeostasis 0.999), `stage3-breedfeed1-ind627.json` (best repro progress, 0.922; births in all 3 rooms but the parent died in one; homeostasis 0.631) and `stage3-breedfeed1-ind535.json` (0.885 / 0.840; ind611 on the front is the same genome). Not yet run on held-out rooms.

**Eight more generations, unchanged settings (Paul: 'give this another 8 generations'), generations 8-15.**

| Gen | Parent alive at the end | Births (genomes) | Child lived the 3 days | Repro progress median / best | Homeostasis median |
|---|---|---|---|---|---|
| 8 | 411 / 480 | 81 (50) | 7 | 0.149 / 0.987 | 0.848 |
| 9 | 399 / 480 | 101 (70) | 14 | 0.155 / 1.000 | 0.900 |
| 10 | 408 / 480 | 153 (90) | 12 | 0.311 / 0.959 | 0.926 |
| 11 | 382 / 480 | 151 (95) | 19 | 0.318 / 0.944 | 0.872 |
| 12 | 417 / 480 | 134 (101) | 19 | 0.316 / 0.897 | 0.914 |
| 13 | 405 / 480 | 183 (111) | 23 | 0.339 / 0.971 | 0.872 |
| 14 | 431 / 480 | 198 (132) | 18 | 0.365 / 0.950 | 0.958 |
| 15 | 428 / 480 | 181 (122) | 18 | 0.349 / 0.969 | 0.957 |

Births rose about 3x and 3-day children from 1 to 18-23 a generation; the median child age at the run's end stays 4,174-4,765 ticks (the bar is 5,400), so most children still die before 3 days, and why is not yet traced. Robustness across fresh rooms (a survivor is re-evaluated on 3 new rooms every generation): ind1034 had a 3-day child in 4 of 12 rooms with the parent alive in 12 of 12 (generations 12-15); ind944 4 of 12 (parent 11 of 12); ind493 4 of 12 (parent 10 of 12); ind761 3 of 3 with the parent alive in all 3 and repro progress 1.0 in generation 9, then 0 of 3 in generation 10.

**Saved to the library:** `stage3-breedfeed1-ind1034.json`, `-ind944.json`, `-ind761.json` and `-ind1020.json` (generation 15 front, repro progress 0.969, homeostasis 0.929). Not yet run on held-out rooms.

## 2026-12-11 — Why the patch-fed children die, and staged death (D236)

**The children spend their inheritance on babies of their own** (trace, scratchpad `childdeath/`). From age 1 every child runs its parent's program, so its computer pumps about 45/63 into its own bud site; its own placenta forms at about age 1,700 and draws about 33 a tick. Of a birth endowment of about 210k units, 120-135k goes to that grandchild; the computer reaches 0 and the small cells die of debt past grace (the perceptor first, the smallest grace). Endowment / net burn (about 41 a tick) predicts death at 4,941-5,221 ticks; measured 4,896-5,198. With the child's bud-site drives held at 0, all four budding casualties are healthy at 5,400. ind1034's children make the bar because its sac bandwidth gene is half the others' (8 against 17-18), so their own placenta forms at about age 4,170, not because they eat more; no child got its mouth into the patch (the actuator chose Move 95-99% of ticks). ind1044's early death (3,030) is a copy error: an extra vent on the computer.

**Staged death (D236, Paul 2026-12-11: decay is the reverse of the build).** Built in `wt/death`:
- an axon whose rent is unpaid past grace withers: it detaches and retracts into its maker, refunding its structure at up to `kAxonRetractSpeedup` (3, new, in CellConstants.hpp) x its bandwidth a tick; judged every tick, so if the maker pays again it stops and may regrow and re-dock (D220 kept);
- the grace limit stays a cell's point of no return; past it a dying cell pushes its store by its frozen drives until a tick moves nothing, then its structure goes to the water (D35's one-tick recycling removed);
- the cord and placenta are the parent's machinery: a clean cut, a placenta death or an unpaid cord releases the child at once and withdraws both into the parent at 3 x the cord's bandwidth;
- a broken axon still sprays into the water; failed cuts (colonies) unchanged.

gate1 393/396 (the 3 known failures), gate2 5/7 (as the baseline), gate3 passes, smoke unchanged. Before/after, patch-fed at 3%: birth ticks identical; at birth the parent now gets back 28,062-34,551 units (before, 28,240-34,855 went to the water), over 252-2,885 ticks. ind1034 room 3892702741: the child still survives; ind1020's three children still miss the bar (5,074-5,400, one alive at the end but unhealthy). Why the child ages moved and why the withdrawals took 252-2,885 ticks is not measured.

## 2026-12-11 (b) — The scoring panel: Kolmogorov, Adami and MODES (measurement tool)

Paul: "Kolmogorov, Adami and MODES get to cast their vote." Built `evo-lab-panel` (src/harness/Panel.hpp,
src/app/PanelMain.cpp), a measurement tool: no sim or constant change. The three judges are reported separately,
never blended.
- **Canonical encoding:** one byte string per genome, every heritable value and nothing else (no note, name, plan
  lineage or report line), walked by exact-count structured bindings (law 3's idiom); layout and byte forms in
  Panel.hpp. ind622-d196 (the breedfeed1 seed): 3,143 bytes, 1,748 sites.
- **Kolmogorov** (Cilibrasi & Vitanyi 2005): C(x) and C(x|seed) = C(seed x) - C(seed), each the minimum over xz -9e,
  zstd -22 --long and bzip2 -9 (each optional at configure time; PPMd not built: no library offline), empty-input
  overhead subtracted. The seed given itself: 8 bytes; given the gen-0 kite: 1,288; C(seed) 1,708 bytes (4.35
  bits/byte), shuffled 1,947.
- **Adami** (Adami, Ofria & Collier 2000): sum over aligned sites of Hmax - H, plug-in and Miller-Madow; reals
  binned into 64 bins over the gene list's (else the seed catalog's) range. At 80 genomes uniform noise on 64
  symbols still scores about 0.26 bits a site after Miller-Madow (0.66 raw), so a noise floor of that size remains.
- **MODES** (Dolson et al. 2019): each of the stage-3 gene list's 901 searchable sites set to 0 clamped to its
  range (applied as the search applies a value), scored by the breedfeed1 stage-3 evaluation (patch, 3%, 24,000
  ticks, child horizon 5,400) in one room; informative if progress or homeostasis moves by more than the SD over
  that room and three others (the unmutated genome). Persistence filter over the search's parent ids.
- **Scorecard:** every assessment appends long-format rows to a CSV (`panel-scorecard.csv`), with a build stamp
  (`cmake/BuildStamp.cmake`: SHA-256 over `src/` and `engine/` with CRs removed, the git commit and dirty flag when
  git is there, platform, compiler, build type). The search now writes the same stamp into each generation's
  `state.txt` (`build_*` lines; not compared on resume).

First runs (this tree, `wt/death`, so D236 staged death is in the MODES scores):
- **breedfeed1, gen 0 -> 15** (80 genomes each, none excluded from alignment): median C(x|seed) 1,188 -> 892 (gen 5)
  -> 976 bytes; max 1,216 -> 1,084. Adami C_phys of the value sites (Miller-Madow) 5,260 -> 6,977 bits, all sites
  12,614 -> 14,331, rising fastest in gens 0-5. In a values-only search both mostly read the population
  converging (entropy falling), not new structure. [Corrected below: QA qa6.]
- **The 13 founders:** C(x) 1,704-1,740 bytes; C(x|seed) 912 (ind1165) to 1,096 (ind584).
- **MODES, ind1034, room 42** (all 901 sites; 165 already at their null): 117 informative (77 lower an objective,
  43 raise progress: in room 42 ind1034 only reaches 0.049, and with 34 of those knockouts it scores 1, a child healthy at the horizon; the other 9 score 0.75-0.81), 250 change
  something. Noise SD: progress 0.47, homeostasis 3.7e-5. One evaluation about 4.2 s alone (6.5 s in a room where
  a child is born); the sweep took 35 min on 2 threads on a shared machine. The unmutated genome scores the
  search's recorded progress in its three gen-15 rooms exactly (1, 0.0246, 0.0902).
- **MODES, ind1034, room 3892702741** (its gen-15 room with a healthy child; 200 sites sampled, seed 1): 49
  informative (29 lower an objective, 21 raise one), estimate 221 of 901 (95% Wilson 172-278). Not the full sweep
  (about 41 min at the measured 2.7 s a site).
- **Persistence:** ind1034 (born gen 12) or a descendant is in every population to gen 15 (the run's end).

**Correction (adversarial QA, qa6, 2026-12-11; report in the scratchpad `qa6/QA-REPORT.md`).** The readings above overstate what the panel measured:
- **The history is not "convergence".** breedfeed1's gen 0 is the 5 pool founders plus 75 randomised copies of the seed; by gen 15, 73 of 80 genomes are nearest the pool founder ind583, not the seed. C(x|seed) tracks how many sites differ from the seed (r = 0.96, about 1.5 bytes a site), so 1,188 -> 976 mostly records the random copies being purged. Of the 191 sites that became fixed, 180 were already shared by all 5 pool founders. Paul's reading (the defaults were more than needed) gets weak support at most; there is no no-selection control, so drift isn't ruled out, and the panel can't separate the readings by design.
- **Adami's totals are mostly construction:** 6,496 of the 7,354 constant bits come from 32-bit id, int and length fields, and 2,472 bits (47% of gen 0's value-site total) come from 412 sites the search can't change. Binning drives the real-gene change by 3.5x.
- **MODES "informative" is not a noise test:** the evaluation is deterministic, so the 0.47 threshold is the spread between rooms. In room 42 (base progress 0.049) no progress drop can pass it, so all 77 "lowers" are homeostasis changes of median 2.7e-4. Room 42 was never a selection room, and the 117 counts increases, which Dolson's definition excludes.
- **Also:** the shuffle control is passed by random genomes too; 112 scorecard rows now reproduce differently (SEP changed the encoding without a panel version bump); `--resume-detail` accepts another room's detail; the persistence filter passes every elitist survivor; the tests would pass several broken implementations.
- **Held up:** the encoding is complete and one-to-one (SEP included); ind986 = ind1141 (byte-identical files); the conditional's order; the Miller-Madow formula and the 0.26-bit floor; the 117/77/43 recounts.
The panel's numbers above stand as measurements; the interpretations don't. Fixes are pending Paul. [Fixed: entry (d), panel/2.]

## 2026-12-11 (c) — Founder sets, the live/headless hash stamp, and the SEP delimiter (D238)

**Founder sets.** `evo-lab --founders PATH` seeds each spawn position with a genome drawn uniformly from a founder set file (JSON: name, note, members) on a keyed stream from the world seed; a plain run is unchanged. First set: `data/genomes/founders/breedfeed1-top13.json` (the 7 genomes saved from breedfeed1 generations 7-15 plus the rest of the generation-15 front). Headless, seed 42, 600 ticks: all 13 members seeded (1-11 each), 60 of 60 campers alive at the end.

**The live app is the headless world.** `evo-lab --hash-at N` prints the world state hash after tick N in the visual app. On Paul's laptop (Windows, 2026-12-11): headless `--frames 600 --seed 42` and visual `--seed 42 --hash-at 600` both gave `state=2a75bd8a915e8abf`. The Linux build gives `2dce8d3e9f96f6c1` for the same run: hashes are comparable within a platform, not across.

**SEP (D238, Paul).** A new no-op instruction, separate from LABEL, paying the instruction price ("otherwise it's a free lunch"). It splits the program into segments, and the segments replace D184's fixed 64-instruction blocks as the copy bins (one breach trial per segment; `kProgramCopyBlock` removed, `kAxonChannelCapacity` unchanged); a program with no SEP is one segment. `evo-lab --add-seps IN OUT` adds a SEP before each GROW and before the first LABEL (a general rule). The 13 breedfeed1 genomes are converted (`*-sep.json`, 98 -> 103 instructions, 6 segments; founder set `breedfeed1-top13-sep.json`); each builds the same body as its original (genome program 17). ind1034 vs its SEP copy, seed 42 open world: identical hash to tick 4,172 (budding then runs and pays for the SEPs); at 9,000 ticks entropy is 0.27% higher. Patch-fed room 3892702741: birth at 23,805 against 23,775, the child still survives. SEP is groundwork for recombination (claude/design/recombination-v1.md); sexual reproduction itself is parked (X23) until the parthenogenesis + HGT baseline is in. File format: bumped to `evolab.genome/8` (Paul 2026-12-11, "Put it to version 8"), following the D202 /7 bump: the writer writes /8 only; the reader still takes /2 to /7 as before, and refuses a SEP in any file older than /8 with "SEP needs genome format /8; this file is /7" (an older build now meets an unknown format, not an unknown word). The 13 `*-sep.json` files are rewritten as /8 (only the format line changed; panel canonical hashes unchanged), and `stage2-pass1-ind646.v4.json` is regenerated by `--convert-genome` because genome program 3 compares it with the tool's output (note now says /8). Every SEP-free file stays /7, as D202 left the /6 files. New genome program 18 (a /8 file round-trips bit-exact, a /7 file with a SEP is refused, a /7 file without one loads); genome io 3 and bitfield 5 now pin /8. gate1 406 of 409 (the 3 known failures), smoke unchanged (600 frames, seed 42: 2dce8d3e9f96f6c1).

## 2026-12-11 (d) — The scoring panel after QA qa6: panel/2, no-selection controls, new readings (measurement tool)

Paul: "fix the panel." Every blocker and major of the adversarial QA (qa6, entry (b)'s correction) and the listed minors are fixed in `evo-lab-panel` (src/harness/Panel.{hpp,cpp}, PanelCompress.cpp, src/app/PanelMain.cpp, scripts/panel_plot.py). No sim, search-behaviour or constant change; the only change outside the panel is a printed warning in SeedSearch (m7). `panel_version` panel/2, `encoding_version` enc/2; every scorecard row now carries both (a new column, so a panel/1 scorecard file is refused, not mixed).
- **B1, MODES.** Dolson's sense only: a knockout counts if it *lowers* fitness. Fitness is the search's own two objectives, repro progress and homeostasis, each judged alone. The rooms are the genome's selection rooms (its generation's `state.txt` room_seeds, checked against `evaluated.csv`) plus held-out rooms, recorded with their roles. The evaluation is deterministic per room, so rooms are the replicates: a site is informative for an objective if its knockout lowers it in a majority of rooms and the mean decrease is above delta; counts are reported for delta 0, 0.001, 0.01, 0.05, 0.1 (a curve, no hidden threshold). Raises are reported apart and never counted. The old "noise SD" rule is gone; "any change in any room" is reported as what it is (`changed_any_room`). The sweep always runs in a random order (seed recorded), so a sweep stopped part way is a uniform random sample.
- **B2, the history.** Per generation: each genome's nearest founder (gen 0's seed and seed-pool members, Hamming on the searchable paths) and the share per founder; of the sites fixed since gen 0, how many all founders already shared, how many are on that shared value, a founder's value or a novel one; C(x|founders) beside C(x|seed). New `neutral` command: a control run from the same gen 0 (read from `gen-0000`), same size and generations, no fitness. Mode `world`: the world's copy (`copyGenomeWithEntropy` at `worldCopyRates` of the run's rate, 0.03; then `normaliseBuildOrder`, as `budGenome`; no placenta plan), parents drawn uniformly, keyed streams, non-overlapping generations. The world's copy is not the search's variation (it jitters every real and level by the rate and changes structure: socket counts, template stacks, the program), so mode `search-ops` is offered too: the search's own `makeOffspring` (SBX, polynomial mutation, the run's eta and probabilities) and `varyIndividual`, every parent equal in rank and crowding (uniform tournaments), survivors drawn uniformly from parents + children. The history takes the run and any controls and writes them side by side.
- **M1.** `encoding_version` bumped to enc/2 (SEP made the Op alphabet 21). `encodingFingerprint` (canonical bytes + version + the class alphabets) of ind622-d196 is pinned in Panel.hpp (`b3b01919ac78aa43`); test panel 7 fails on any encoding or alphabet change until the version is bumped. Settings record input file hashes (gene list, genome, reference, founder set, every population's files) and the alphabets.
- **M2.** A MODES detail file starts with a settings hash (genome, rooms and roles, objectives, evaluation settings, null rule, gene-list file hash, build source hash, panel and encoding versions); `--resume-detail` refuses any other. The QA's probe (room 42's sweep resumed as room 3892702741) is refused, as is any panel/1 file. Already-null sites are recomputed, never taken from the file.
- **M3, Adami by group.** (a) searchable sites, aligned by path (a member whose layout differs elsewhere still counts; missing paths are counted); (b) every other site the world's copy can change, aligned on the majority layout, C_phys for finite alphabets and entropy only for Int and Length (no finite alphabet: they no longer score 32 bits each); (c) ids, cell types, faces and the counts of loci, axons, morphology entries and build order, fixed by construction, reported as a count with a check that none varies (test panel 9: 300 chained copies at 10x the world's rate move 772 of 796 (b) paths and no (c) site). Real genes are binned in 16 bins by default (N/m >= 5 at 80 members) over fixed ranges (the gene list's, the reference's catalog, else the union over every population of the history, never per generation); the (a) reals are also reported at 16, 32, 64 and 128 bins.
- **M4, controls.** The shuffle check is gone. Kolmogorov places C(x) between its own layout with every value 0 and with uniformly random values (mean of 3 seeds): position = (C - C0) / (Crandom - C0). Adami gets a population of random-value genomes of the same size. The neutral runs (B2) are the drift controls.
- **M5.** Every MODES row's settings carry the panel build, the source run's build (from its `state.txt`, "unknown" when it has none, as for breedfeed1) and the match; the output warns when they differ or are unknown.
- **M6.** Twelve deliberate breakages, each rebuilt and run against `[panel]`, each caught: swapped conditional order and the wrong subtrahend (panel 2), Miller-Madow added in bits (panel 3), MODES counting both directions or without the room majority (panel 5), Wilson at z 1.645 and the exact interval one-sided (panel 6), persistence counting the member itself (panel 10), SEP encoding an argument and an alphabet change without a version bump (panel 7), a resume skipping its settings check (panel 8), xz framing taken from the empty stream (panel 2b). Unbroken and restored: all pass. Script and results in the scratchpad (`panelfix/mut/`).
- **M7, persistence.** A member of generation g persists at t if a *descendant* (through either parent; not itself, which elitism carries) is in the population of g + t. Its rows are judge `persistence`, not `modes`.
- **Minors.** m1: each compressor's framing is its output for a 1-byte input minus that byte (xz: 51 bytes, against 32 for its empty stream, which has no block). m2: zstd's parameter and compression return codes are checked; settings say level 22 and the long window are inert at genome size. m3: bzip2 is out of the conditional's minimum (its C(x|x) is ~470 bytes) and kept for C(x). m4: sampled MODES counts get an exact hypergeometric 95% interval with the finite population (49 of 200 of 901: 175-273), on the same rooms as a full sweep. m5: settings say a null is 0 clamped to the list's range, so where 0 is outside it is the range minimum. m7: `evo-lab-search --resume` prints a warning when the state's build differs or is unknown (no behaviour change). m9: every plot axis starts at 0.
- **Noted, not fixed (QA m6, m8).** The build stamp hashes `src/` and `engine/` only: not `data/` (gene lists; the settings now carry their file hashes), `tests/` or `cmake/`; it includes viewer code the panel never runs, and `dirty` counts untracked files. Adami (b) and (c) align by position on the majority layout: once structure changes under copying, members are dropped, not aligned. The world-copy control shows it: by gen 3 only 4 of 80 share a layout, so its (b) is not read. The founder set's SEP genomes show a related limit for (a): the catalog names program values by instruction index, so with SEPs inserted the 38 program values have other paths and drop out of (a) against the SEP-free gene list.

**Results** (this tree, `wt/death`, build 74642f2c…; scorecard and details in the scratchpad `panelfix/out/`).
- **breedfeed1 gen 0-15 against two no-selection controls** (80 genomes, 15 generations, seed 1; table `r20261211T065449Z-f36e53_history.csv`, plot `breedfeed1-panel2-history.png`; a rerun gave identical numbers).
  - *Composition.* Gen 0: 76 genomes nearest the seed (itself and the 75 random variants), 1 nearest each pool founder. The search: by gen 3, 26 seed, 22 ind583, 17 ind541, 15 ind570; gen 10, 6 / 39 ind583 / 34 ind541; gen 15, 73 ind583, 6 ind541, 1 seed. Both controls stay nearest the seed (gen 15: 74 and 80 of 80); in the search-ops control every pool founder's line is gone by gen 5.
  - *Fixation.* The search fixes 191 searchable sites by gen 15; 180 are sites where all 5 founders already agreed, all 180 fixed on that shared value, 11 on another founder's value, 0 novel. Neither control fixes a single site in 15 generations.
  - *Adami (a)*, Miller-Madow, 16 bins: search 2,740 -> 3,982 (gen 5) -> 4,199 bits; search-ops control 2,740 -> 3,194; world-copy control 2,740 -> 2,783. Random-value floor at 80 genomes: 160 bits. Reals at 16/32/64/128 bins, gen 0 -> 15: search +213/+343/+471/+563 bits, search-ops control +61/+107/+163/+210: the sign and the ordering of search above drift hold at every bin count, the size does not.
  - *Adami (b)*: 3,244 bits in every generation of the search and the search-ops control (0 varying sites: a values-only search cannot change them). (c): 51 sites, none varying anywhere.
  - *Kolmogorov.* Median C(x|seed): search 1,188 -> 892 (gen 5) -> 976; C(x|founders) 1,168 -> 722 -> 820. Search-ops control 1,188 -> 1,192 (flat); world-copy control 1,188 -> 1,524 (copy noise accumulates). Random-value genomes: 2,012. C(x) itself moves 1,741 -> 1,697 (position between the zero and random controls 0.722 -> 0.700).
- **The 13 founders** (`breedfeed1-top13-sep.json`, now with ind493 for ind1141): C(x) 1,685-1,725 bytes, C(x|seed) 936 (ind1165) to 1,116 (ind584); position 0.689-0.709 between C0 306 and Crandom 2,308. Adami over the 13: (a) 863 sites (38 program values missing, see above) 4,021 of Hmax 4,734 bits against a 1,303-bit random-value floor at 13 genomes; reals 563/688/816/940 at 16/32/64/128 bins; (b) 3,373 of 3,418; (c) 51, none varying.
- **Persistence** (descendants only): of each generation's 80, 36-59 pass at t = 1, 34-59 at t = 2, 27-55 at t = 4 (gens 0-11). ind1034 (born 12) has a descendant in the population to gen 15, the run's end, so t >= 4 is not measurable for it.
- **MODES, ind1034** (breedfeed1 gen 15; its selection rooms 3892702741, 1343811987, 2418672953 and held-out rooms 42 and 89; record `r20261211T084006Z-8a81f3`). The unmutated genome scores progress 1, 0.0246, 0.0902, 0.0492, 0.0082 and homeostasis 0.99993-0.99999 in those rooms (the three selection rooms reproduce the search's recorded scores; a repeat is identical). **A random sample, not the full sweep:** the sweep runs in a random order and was stopped by the 2-hour limit after 275 of 901 sites (50 already at their null); the counts below are of those 275, with the exact 95% interval for all 901.

  | delta | lowers progress | lowers homeostasis | raises progress | raises homeostasis |
  |---|---|---|---|---|
  | 0 | 6 (est. 20 of 901, 9-38) | 44 (144, 113-180) | 25 | 8 |
  | 0.001 | 6 (20, 9-38) | 27 (88, 64-119) | 25 | 0 |
  | 0.01 | 6 (20, 9-38) | 19 (62, 42-89) | 25 | 0 |
  | 0.05 | 6 (20, 9-38) | 18 (59, 39-86) | 21 | 0 |
  | 0.1 | 6 (20, 9-38) | 17 (56, 37-82) | 21 | 0 |

  6 sites lower both objectives; 90 of the 275 change something in some room. All 6 progress-lowering knockouts lose the healthy child in room 3892702741 (mean change about -0.2 over 5 rooms: the one room at 1 drops, the others drop a little); the homeostasis curve flattens above 0.01 because 17 of its 19 sites there have a mean decrease of 0.15 or more (the parent's score collapsing in one or more rooms; 4 of them 1, homeostasis 0 in every room). The 21-25 progress raises are knockouts that make a child where ind1034 makes none (higher in 4 of 5 rooms, never in 3892702741, where it is already at 1): ind1034 is not at an optimum for those rooms. Timing: one knockout in 5 rooms took 55 s median of one thread (63 s mean) on a shared machine (load 4-8 on 2 cores); 225 knockouts run in 2 hours on 2 threads; the full sweep would take about 6 hours more. The source run has no build stamp, so this build (with D236 staged death) cannot be checked against breedfeed1's: settings say `build_match=unknown`.

**What the panel can and cannot say now.** With the controls beside it, the history separates selection from drift in one respect: the search's founder takeover, its 191 fixed sites and its fall in C(x|founders) do not happen without fitness, with the world's copy or with the search's own operators. It still cannot say the organisms got more complex: in this values-only search (b) and (c) cannot move, 180 of the 191 fixed sites are values all founders already shared, no novel value fixed, and C(x) moved 2.5%. Adami's rise in (a) is entropy falling as the founders' shared values replace the random variants. MODES now measures what lowers the search's own objectives in its own rooms, but one genome's count is not a trend; a trend needs the same sweep on genomes of several generations, and comparing across builds needs the build recorded (breedfeed1 has none).

## 2026-12-11 (e) — Why the founders die in the open world; puberty; recoil for every pellet (D239); the falling-string teleport fix

**Open world, the founders (`breedfeed1-top13-sep`, seed 42, 7, 101):** campers 60 -> 1 by day 4-5 on all three seeds; the gen-0 kite keeps 42 of 60. Trace (scratchpad `owdeath/`, 177 deaths): budding drain 80% (the computer pushes about half its store into its own bud from spawn, about 39 units a tick, then the cells die of debt past grace, the perceptor first), beached 13% (put ashore by the tide or a push; they died the same way and at about the same time as those in water), other 7%. With only the computer's adult bud-site drive zeroed, seed 42 survival goes 60/60/42/40/36. The founders barely swim (flagellum drive 0-2 of 63) and eat about 1 unit a tick.

**Food (scratchpad `food/`):** under the rot in force (`FloorOfOne`, D139) a string lives a median 92-97 ticks after landing and loses half its value in 22; a camper moves 0.17-0.71 units in that time, inside its own mouth reach (0.78). 1.25% (founders) / 0.79% (kite) of the world's food value is eaten, 91-92% rots, 62% lands on dry land; the stage-2/3 patch puts about 900x as much value within reach. **Bug fixed:** falling food strings were spawned with head and tail at (0, 0), so a split in the air dropped both pieces at the world centre (9.4% of landed strings within 2 units of the origin; 0.05% after the fix, the patch's share of the area). Its test was retired with that food source (D244).

**Puberty (scratchpad `puberty/`).** Every cell's ceiling and fill threshold rise at birth, so a newborn is hungrier than in the womb (ind1034's computer about 79% -> 60%), but its computer's two templates both expected its own fill high, and the bud-driving one (T0) won on its neighbours' inputs whatever its fill: raising the fill threshold changed nothing. Variant C (a genome edit, Paul): T1 equals T0 except it expects own fill low and drives its bud site 0. The computer then switches both ways at fill level 39: the newborn holds its bud and keeps feeding its cells (healthy at 5,400 with 114,932 left against 46,963), the parent still breeds on time, the fed camper switches to budding once fed, and the open world (60 copies, seed 42) runs 60/60/42/42/42 against the original's 60/54/42/16/1. Saved as `stage3-breedfeed1-ind1034-sep-pubertyC.json`; founder set `breedfeed1-top13-sep-plus-pubertyC.json` (14 members). Nobody unfed eats: the remaining problem is food.

**Recoil for every pellet (D239, Paul).** Vents, open-axon bleeds and sac leaks: each pellet extruded into the water pushes its cell back by the extrusion distance (one pitch) times the pellet's drag (kCellWaterDrag x kEnergonSegmentUnitFactor x bytes/64); wet only, no extra cost, no new constant. A full pellet moves a 4-cell kite 0.0145 (0.0145 derived); one side vent turns it 0.13 rad. Today it is about 10-12% of the founders' and kite's thrust (they barely stroke). Recoil counts bytes, so low-value tape patterns push more per unit. Tests `emission 10`, `emission 11`; `kite 3` now allows float rounding in its overlap check, `stage3 9` re-pinned. Open world, seed 42: founders 60/42/21/1/1, kite unchanged.

**The unique 13.** ind1141 was heritably identical to ind986 (same panel hash, byte-identical files); replaced by ind493 (a 3-day child in 4 of 12 fresh rooms) in both founder sets.

**The puberty search (`/home/claude/search-runs/puberty1`):** stage 3, patch-fed, seeded from pubertyC with the 13 founders as the pool, gene list `data/search/stage3-genes-sep.json` (the SEP layout; 901 searchable, D196's stage-3 searchability kept), on the recoil + teleport-fix build. Running.

**The puberty search, results (`/home/claude/search-runs/puberty2`).** A first run seeded from pubertyC with the original 13 as the pool (`puberty1`) lost the switch: genomes whose hungry template expects low fill fell 67 -> 40 -> 10 of 80 in three generations, and none of its 3-day parents carried it (the founders, bred 16 generations in this test, won on fitness; the patch keeps the parent full, so it pays little). Paul: apply the switch to all 13 for the search only (`*-sep-puberty.json`, one rule, `breedfeed1-top13-sep-puberty.json`; the originals unchanged; the rule reproduces pubertyC exactly). Open world, seed 42: 60/60/42/39/34 campers by day against the originals' 60/42/24/2/1. `puberty2`, 8 generations (rooms fresh each generation; parents alive of 480 room-runs, births, 3-day children, homeostasis median, genomes carrying the switch of 80):

| Gen | Parents alive | Births (genomes) | 3-day children | Homeostasis | Switch |
|---|---|---|---|---|---|
| 0 | 9 / 240 | 1 (1) | 1 | 0 | 50 |
| 2 | 13 / 480 | 1 (1) | 1 | 0 | 38 |
| 5 | 110 / 480 | 15 (13) | 10 | 0.437 | 67 |
| 6 | 257 / 480 | 35 (31) | 18 | 0.555 | 64 |
| 7 | 334 / 480 | 90 (60) | 60 | 0.645 | 62 |
| 8 | 356 / 480 | 65 (56) | 47 | 0.668 | 60 |

Generations 0-2 collapsed before recovering (Paul: the integration cost of a new gene; not tested: the rooms also differ from puberty1's, and a same-room comparison of the originals and the puberty copies has not been run). From generation 6 most births reach the 3-day bar (60 of 90 in gen 7, 47 of 65 in gen 8; breedfeed1 gen 15: 18 of 181), and most 3-day children have a parent carrying the switch (46 of 60 in gen 7, 37 of 47 in gen 8). Saved: `stage3-puberty2-ind607/441/455/704/663.json` (ind607: a 3-day child in 4 of 6 rooms, the parent alive in 5; ind441 and ind455: 4 of 12, alive 9-10; ind704 and ind663 the generation-8 front, repro progress 0.727 and 0.697); founder set `puberty2-top5.json`. Open world, seed 42, 9,000 ticks: 60/60/50/42/42 campers by day.

## 2026-12-13 — Sea vents are the world's only food source (D243, D244)

**D244 (Paul, 2026-12-13): sunfall is retired; the sea vents are the world's only food source, unconditionally (no switch).**

**The food source.** Every strict local minimum of the heightmap is a vent (found once per terrain). A vent emits only while water covers it (`BarrenWorld::depthAt > 0`). The world's supply dial (D141) is the vents' total flux in field value units a tick, constant day and night, shared equally among the open vents; each open vent adds its share, as bytes uniform on 0..255 (`energonRandomByte`, mean `kMeanFieldByteValue` = 127.5), to the one string growing at its site, the fraction of a byte by stochastic rounding, until the string breaks off at 64 bytes as an ordinary free string. With no vent open the flux is lost. Each open vent pushes water outward as a 2D point source (the plume; `EVOLAB_VENT_PLUME=0` turns it off, for comparison). Paul: the plume carrying food ashore is fine, a natural cycle. The vents draw nothing about what lives in the world.

**D243, one dial.** The supply seed is `kSupplySeed` = 408,000 / pi, about 129,870 value units a tick (WorldConstants.hpp, pi as the simulation's float), about 10x the founders' measured spend. `--supply` sets the flux directly. The clean rooms run at supply 0 (D19): no vent extrudes, no draw is made, so every clean-room run is unchanged.

**Origins.** A vent's string has origin `Vent`. Food a harness places (the feed bag, the food patch, the cornucopia) has its own origin, `Feed`; both are edible and sticky to a mouth, count as wet edible bytes, and draw alike in the viewer. The field ledger's input is `ventIn`.

**Hash.** The seed-42 600-frame smoke state is `699d64f94bfca9f9` before and after (it was the vents-on world).

**Tests.** The test of the retired source's falling strings is deleted. "Indifferent vents" (the flux does not see the population or the field's fullness) and "Supply (D141)" (the vents deliver the supply in value on every tick a vent is open; worlds at different supplies side by side) are rewritten for the vents. World-scale laws (law 1, entropy 3, shore 8, emission 4, deletion 8, integrity 4, I1/I3) now run on the vents.

**D245 (Paul, 2026-12-13): the field's cap counts bytes, not strings.** `EnergonConfig::maxBytes` = the old string count x `kEnergonMaxBytesPerBlob` (`energonByteCap`; the worlds use max(4,000, 100 x campers) strings' worth, 384,000 bytes at 60 campers). Derived, not tuned. Over the cap the field evicts whole strings, least value first (the older on a tie), until it is back under; strings still growing at a vent and the cornucopia are exempt; eviction is booked as decay. Seed 42, 600 frames: the smoke state becomes `9ab9db7e599da8ad` (plumes off `c1ee3a42405f4933`). In that run the cap binds from tick 100 and evicts 239,291 strings (4.8 million value units); the field peaks at about 38,700 strings (most of them short pieces), against at most 6,000 under the string cap, and the smoke takes about 2.7x as long. A string's record is the same size whatever its length, so the byte cap bounds the field's bytes, not its memory or its cost.

**Viewer (2026-12-13).** Each sea vent is drawn on the sea floor as a small volcano (a dark four-sided cone with a red tip), built once per vent set, display only; the legend has a row for it. The HUD shows the supply, the vents open and the bytes they extruded last tick, and the byte cap.

## 2026-12-14 — One energon model: every free energon is a blob

**Paul (2026-12-14): "We can't be running two systems."** Poem objects (a side store, a disk) and ordinary strings (a 64-byte array, a head/tail segment, ligation) are replaced by one model, the blob:
- **Shape.** Variable-length bytes in order (byte 0 the reading start), stored alike for every blob and sized to what it holds. A ball of one byte pitch cubed a byte: radius = pitch x cbrt(3n / 4 pi), pitch = cellSize x `kEnergonSegmentUnitFactor`; drawn and touched as the disk of that radius at its centre (distances to its rim).
- **Eating and rot.** Bites take from byte 0; nothing splits a blob; rot (D242 byte deletion, wet `kFoodHalfLifeDays`, dry `kFoodDryHalfLifeHours`) leaves holes; an empty blob is removed.
- **Ruling consequence: ligation (D75, D75a) is retired.** Blobs do not join; the code is removed.
- **Producers.** Vents eject poems (credit and eject, unchanged); bodies' releases (`releaseUnitsToFieldAt`: dying cells, refunds), vent-socket tapes, bleeds, sac leaks and broken bones' structure (`injectTapeAt`) each make one blob per event, the same bytes as before (hot-byte packing, pattern tapes), no longer cut into 64-byte strings or pellets. A tape's blob lies with its rim at the socket and its centre one radius out. The feed bag, the food patch and the cornucopia make one blob each, as before.
- **Unchanged.** Vents, plumes, tide, wake, the D245 byte cap (eviction takes whole blobs, least value first), taste (a blob's whole worth at its rim's distance), mouth hold (the centre's offset, at most the radius), recoil (D239, per byte emitted).
- **Removed.** The 64-byte array and segment layout, the extrusion (`EVOLAB_VENT_PAYLOAD=strings`), `EVOLAB_ENERGON_NOSPLIT`, the remnant-to-string rule, splits and snips, ligation, the string rot rule (`EVOLAB_ROT_RULE=string`: one break per string a tick has no meaning for a blob of any length). The value rules (`value`, `unit`, `floor`) stay: they act per byte; a byte that reaches 0 is deleted (a hole). `kEnergonMaxBytesPerBlob` (64) stays as the bite's ceiling (the bite gene), the cornucopia's length and the D239 recoil's per-byte drag.
- **Hash.** The state hash now includes every blob's bytes. Seed-42 600-frame smoke: `975ed8a8b640d138` -> `220b5c73f1af734b`.

## 2026-12-16 — Camper checkpoint: save and restore the population (tool, no sim change)

**Paul (2026-12-16): long open-world runs must survive server restarts and the 2-hour job cap; save the population and restore it "pretty much perfectly", every byte of energon a body holds included.**
- **Code.** `src/sim/CamperCheckpoint.hpp/.cpp`: `saveCampers` / `loadCampers` (format `evolab.campers/1`, JSON). Every member of every organism, cell, axon, bud (genome, plan, builder head, library), sac, withdrawal, emission parcel and the body dynamics, and the population's own counters (next id, world ids, lineage roots, the retired ledger), each struct walked by a structured binding of its exact member count (a new member does not compile until it is listed). Stores, sac stores and tapes as their bytes; floats bit-exact; plans through GenomeIO, shared pointers kept shared. Not saved (Paul): the free field, the attached poops and their strands (booked as a "cleanup" line in the file; the population ledger never held them), the mouths' field anchors. The bone-graph cache is derived and rebuilds.
- **Tool.** `tools/longrun`: `--checkpoint-every DAYS`, `--checkpoint-dir DIR` (last 2 kept), `--resume FILE` (world rebuilt from its seed and ticked to the checkpoint, field fresh, CSVs appended; days.csv's `resumed_at_tick` marks the resume). `evo-lab-checkpoint-check`: the acceptance test.
- **Result (seed 42).** At ticks 1,400 (buds and attached poops), 9,000 (day 5, 19 buds building) and 54,000 (day 30) the campers' hash before the save equals the hash after the load, and the loaded population saves to the same bytes. A restored population swapped into the running world (same field) stays bit-identical to the unbroken run at every tick for 54,401 ticks. Resumed runs (day 5 -> 12, day 30 -> 37): drift 0, no non-finite value; they diverge from the unbroken runs from the first day (the field starts fresh).
- **Hash.** Smoke unchanged: `72e741517bd018d9`.

## 2026-12-24 — The two-socket placenta, and a price for waiting

**Paul (2026-12-24), two rulings.** 51 of 52 "empty" stuck pregnancies in ARK 9 had a placenta whose cord had moved off the socket its program turns to, so no child cell was ever grown and a later WIRE waited for ever, free.
- **Two sockets.** The default placenta has 2 sockets (`kPlacentaSocketSeed`): 0 the join, 1 the cord, both junctions, opposite each other (it had the base 8 and used 0 and 4). A seed only: count and types stay heritable. Genome files keep the placenta they carry.
- **Waiting costs.** Every step the builder head waits (a growing axon, D213; no room, D208; an unaffordable instruction) pays the instruction price from the placenta, by the same rounding, as entropy (`BuildMachine::payWait`). A payer without it pays and owes nothing; a halted head takes no step and is free. `ReproductionPassReport::waitUnits` counts it.
- **Converter.** `evo-lab-two-socket migrate OUTDIR FILE...` (`twoSocketPlacenta`, GenomeIO): keeps join and cord, drops the other sockets, re-aims the PTRs run on the placenta, checks the dry run, or refuses with a reason. The same tool measures copies, waits and as-born equality.
- **Measured.** Copies at 0.03 that cannot grow the mouth: 9.4-10.3% before, 1.5-1.7% after (5,000 each, the four voyage genomes). One pregnancy waits about 15,000 ticks, about 450 units. 28 days, voyage crew, one seed: births 31 -> 49, four-type 16 -> 26, empty pregnancies held on a WIRE 9 -> 0; drift 0 in both. Stuck pregnancies did not fall: those with an early fizzle that then waited over 5,000 ticks on a WIRE went 19 -> 22; they now hold some cells instead of none. One world each: not a test of birth rate.
- **Hash.** Smoke unchanged, `4915d79c7ac9722e` (no pregnancy starts in 600 ticks).

## 2026-12-24 (b) — The read head is the placenta's organ, with a decay molecule

**Paul (2026-12-24):** the read head is the placenta's specialisation, "easily an eye's worth of complexity": a structure cost, a cost to exist, and a heritable timeout.
- **The organ.** `SpecialtySize::readHead` = 1 (a seed sense, as the actuator's resistance), built with the placenta (6,600) and in its basal rent (1 a tick). `SkeletonNode::readHead` says it is there: set when a placenta is built, cleared by `releaseBud` whatever ended the bud, so a colony's leftover placenta has none and pays none.
- **The strand.** `PlacentaGenes::headStrand`, N bytes, copied like a level (one step at the jitter rate, no top). Built with the placenta, held in its structure. Each tick each byte is lost at free energon's rot chance (D242, `foodRotRate`), as entropy; a command done (executed, not fizzled; a WIRE when its axon is complete) makes the lost bytes again from the placenta's store. At 0 the bud goes by BIRTH's path (`BudEndReason::TimedOut`, "timed_out"). A genome file with no `headStrand` has no timeout and never gains one.
- **N = 789**, by Paul's rule on 122 four-type births (four 56-day worlds, seeds 1198606216, 1468702480, 11, 20261224): the longest gap between commands done ran 2.73 to 14.32 days (median 3.44); shortest + 2/3 of the way = 10.46 days. Without the one longest pregnancy the rule gives N = 293.
- **Open on purpose** (Paul: "compassion"): a launch loop keeps doing commands, so a child that never fills never times out. 4 of 154 pregnancies open at the end of those worlds.
- **Taste.** The default placenta's taste radius is the seed x sqrt(entropy rate): a disc costing 3% of a seed sense. Not 0: the gene copies by multiplication.
- **`data/genomes/gen0-kite.json` regenerated** with the two-socket placenta and the read head; the old file is `data/genomes/library/archive/gen0-kite-8socket-placenta.json`.
- **28 days, seed 1198606216** (voyage crew, two sockets; without -> with the read head): births 49 -> 36, four-type 26 -> 18, stuck pregnancies 22 -> 11, 11 timed out (one of them a four-type birth); drift 0. One world.
- **Hash.** Smoke `4915d79c7ac9722e` -> `c679f65d2dab1927` (bud sacs pay the placenta's upkeep, which the organ and the taste change).

## 2026-12-24 (c) — The placenta is the fifth cell type, and one rule set for every type

**Paul (2026-12-24):** "make this the fifth type"; then "one rule set for every cell type": budding, docking and recycling are generic. Four steps, each its own diff (`.snap-A` to `.snap-D` in the work tree).
- **A, the type.** `NeuronType::Placenta = 5` (0-4 keep their numbers; `None` is a blank cell, or a dead one of the other four types). `isPlacenta(node)`, `isBodyCellType(type)`. It keeps the type until it is gone. Rules that left it out because it had no type name it, with today's result. Checkpoints from before load: a bud's placenta, a withdrawn one and one at the end of a join take the type. `stemStoreCapacity` is `placentaStoreCapacity` (its checkpoint key stays). No behaviour change: 28 days, seed 1198606216, the checkpoints of days 21 and 28 are byte-identical with 5 written as 0.
- **B, KIND placenta.** The build program can ask for it; it no longer reads as `none`. KIND's operand steps over 0-5 (it was 0-4): the draws are the same, a step up from "actuator" now lands on "placenta" where it reflected. No locus can have the type and GROW never builds it.
- **C, docking.** A loose axon may dock into a placenta's free junction, as into any cell's. The cord's socket is free until the first GROW: a stranger there makes that GROW fizzle, so no child is built.
- **D, recycling.** When its pregnancy ends the placenta dies by the staged death of every cell (D236's withdrawal into the mother is removed, with `Withdrawn`, `withdrawPlacentas` and the colony's own reabsorption rule, D45): its store leaves by its frozen drives, down its open cord into the water, then what is left and its structure. The join is an ordinary axon of the mother's, open at a dead cell.
- **28 days, seed 1198606216, each step against the one before** (births / four-type / deaths / alive at the end; drift 0 in all): A 36 / 18 / 23 / 60; B identical to A, byte for byte; C 42 / 21 / 31 / 65; D 21 / 14 / 14 / 23.
- **What D does.** The mother keeps the join in her bud site, an open axon she pays for, so the site is not empty and cannot bud again: on day 28, 31 of 44 bud sites hold such an axon (24 of them docked elsewhere) and 5 a live pregnancy; pregnancies begun by week 115, 17, 12, 5 (C: 100, 49, 42, 40). The loose joins also dock: 146 fusions against 111, so the count of organisms falls faster than deaths. At a BIRTH the child has let go before the placenta's first dying push: none of the store reaches it; a median 68,000 units of store and 17,600 of structure go into the water. A day later the mothers hold no more than at the birth (161,700 -> 158,500; C: 176,000 -> 288,600) and their mouths took no more than in C (59,600; 70,900). One world.
- **Tests.** `tests/archive/unit/test_two_socket_placenta.cpp` (18 cases), `test_placenta_on_mother.cpp` (3, 4 and 5 rewritten for D), `test_hgt_fusion.cpp` (1b). `--trace-buds` also writes `after.csv`.
- **Out of date in protected files:** `CellConstants.hpp` line 17 ("undifferentiated stem cell's") and lines 100-101 (the withdrawn placenta).

## 2026-12-24 (d) — The join is part of the placenta (D2), and the timeout strand can evolve (E)

**Paul (2026-12-24, 15:56):** the death rule stays as in step D for every cell (a dying cell pushes along its own axons only; nothing goes back to the mother). An energon back-flow to the feeders was proposed and dropped before it was built. **Step D2, the only change:** the placenta's join is part of the placenta (his ruling of 2026-12-19): it does not dock, does not wither into the mother, and its structure goes into the water with the placenta (`disposeDeadCells`, `pruneAxons`, `tickHgtDockPass`, each keyed on `placentaJoin`). No other cell's death changes.
- **28 days, C against D2**, births / four-type / deaths / alive / fusions; drift 0. Seed 1198606216: 42 / 21 / 31 / 65 / 111 against 37 / 20 / 27 / 60 / 83. Seed 1468702480: 10 / 5 / 8 / 61 / 17 against 6 / 3 / 5 / 60 / 12. Slightly fewer births on both; two worlds cannot tell that from chance. Pregnancies begun by week 100, 49, 42, 40 against 90, 61, 46, 46, and 73, 48, 41, 40 against 63, 53, 67, 63. No bud site is blocked by a leftover join.
- **The first meal** (four-type births; D2; both seeds, day 1, 22 births): 830,000 units spilled; children took 70,000 with a piece of it at the mouth (16 of 22 children had some), mothers 77,000. A quarter day after birth some was still within 5 cell widths of a mouth at 17 of 23 births, at one day at 1 of 22. Complete children at day 1, 3, 7: C 11/26, 8/22, 4/16; D2 14/22, 10/19, 8/15.
- **The open join bleeds.** While her placenta dies (a median 6,670 ticks after a timeout, seed 1198606216) the mother goes on driving energon into the open join, and it goes into the water: 1.0 million units in the first world's followed day-long windows and longer, 0.56 million in the second. The ordinary rule for an axon open at a dead cell; not changed.
- **Step E.** `headStrand` is copied by a factor in [1 - r, 1 + r] at every copy, whole bytes by stochastic rounding; a 0 becomes 1 at the rate r (but a placenta built with 0 times out in its first tick, so no child is born with one). Cost and life of a strand (`evo-lab-two-socket strand`): N = 100, 789, 3,000, 10,000: build 100, 789, 3,000, 10,000 units; at most 74, 557, 2,070, 6,905 a day to remake; mean timeout 7.4, 10.5, 12.4, 14.2 days.
- **Measuring.** `--trace-buds` writes `meals.csv`; `after.csv` follows a placenta until it is gone and counts the join's bleed.

## 2026-12-24 (e) — Fixes after the QA review: records, tests, save format; no behaviour change

- **Left as they are (Paul 2026-12-24).** Worlds paused under the old rules are not reopened, so a join left mid-withdrawal in an old save is not repaired. A placenta that leaves in a split with its mother's dead computer behind it keeps its read head, pays its rent, runs out and dies.
- **The strand's 0 stays 0.** Step E's "a 0 becomes 1 at the rate r" is removed: it was not asked for.
- **Labels.** The pieces of a colony whose placenta died are `ColonySeparation` again (nothing had set it since step D). A pregnancy whose budding cell died and whose placenta left with the child ends as `hub_died`; it was `cord_torn_gone`.
- **Save format `evolab.campers/6`;** /5 still loads, and only /5 may lack `readHead` and `headStrand`. Any other format is refused by name.
- **Hash.** `readHead` (cell) and `headStrand` (bud) are in the state hash. Smoke `c679f65d2dab1927` -> `8c21b7acc2b671fc`; with the old hash code the new tree still gives the old value.
- **Tests.** The join never docks (fusion 1c), two bodies fuse while a placenta is dying (1d), a colony's unpaid join withers into the water (placenta 3c), the two labels (3d, 3e), the world's pass remakes the strand (read head 5b), the formats (checkpoint 6).
- **Proof.** Seed 1198606216, 28 days, against step E's run: every event, birth, death, ledger and snapshot file is identical; the checkpoints differ in the format name only. Neither changed label came up in that world.

## 2026-12-24 (f) — Game Ready Zero, and two live births watched from start to finish

- **Observation (Paul, live viewer, evening of 24 December).** Two complete live births seen in one run of `game-ready-zero.json`: placenta, mouth, actuator, perceptor, computer, wiring, BIRTH.
- **The organism.** ark8-gen09-b02 (62 of the 114 four-type births of ARK 9 world 1), converted for the new placenta, then edited by hand in two passes. This is an authored genome, not an evolved one. (1) Nine settings that drove an empty socket set to 0. (2) Actuator-to-perceptor feed weight 0.011706 -> 0.325137, computer starting store 108,774.5 -> 26,617, its womb ceiling 281,680 -> 26,617.
- **Why (2).** Seed 42, 25 days: the head waited a median 3.2 days on the starved wire (program line 22) and 1.9 days for the placenta to save the computer's starting store (line 26); 21 of the 36 pregnancies that stopped at three cells ended there. The wire alone did not help (4 complete children against 9); a smaller store under the old ceiling gave 18 complete children but 1 finished build, since the launch test waits for the computer to read full.
- **Test,** 60 bodies, 28 days, original / pass 1 / pass 2. Seed 1198606216: births 32 / 54 / 86, four-type 18 / 34 / 60, finished builds 13 / 21 / 41, alive 53 / 76 / 94. Seed 1468702480: 5 / 15 / 18, 2 / 7 / 16, 0 / 3 / 7, 55 / 59 / 61. Drift 0. Two seeds only, and seed 1198606216 was also used while designing the read head.
- **Mutation is real.** All 47 newborns in the weekly snapshots (41 and 6) differ from the founder, each in at least 239 of 1,342 genome values (medians 288 and 296). Seven four-type children in the first world had a mother born there.
- **Viewer.** The birth burst now marks only a birth whose program reached BIRTH; a complete child let go early (dead placenta, timeout) is born and counted without it (placenta 3f).
- **ARK 9, two three-year voyages** (old build, 60 bodies: 4 genomes x 15), scored by rules fixed before launch; both PARTIAL. World 1 (seed 1198606216): 37 alive, 203 births, 114 four-type (55 / 29 / 30 by year), 7 generations; final year 28 births to 8 mothers born there and 2 to a founder. World 2 (seed 1468702480): 46 alive, 168 births, 89 four-type (63 / 17 / 9), 5 generations; final year 3 births to 3 mothers born there and 6 to founders. At day 1,080, 23 of 26 and 36 of 41 pregnancies had lasted over 41 days, longer than any that succeeded; one founder carried an empty one for 942 days, and bore a complete child 18 days after it broke. The read head is the answer to that; it has not yet made a voyage.
- **Not shown.** That the population sustains itself, or that selection improves it.
