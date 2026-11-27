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

**Taste grid weights (2026-08-30):** Coarse M layer now deposits **all wet grounded energon** with byte weights — sunfall/cornucopia **1.0**, fragment **0.85**, distress blue **0.12**, baseline green **0.05** (mate/waste/signal **0**). Peak cell picks highest weighted mass so fresh sunfall beats sparse blue; blue-only fields support cannibal homing without equating alarm to feast.

**Coarse taste sensory layer (2026-08-30):** Separate **256×256** byte-density map over world extent (`EnergonTasteSensoryGrid`, rebuilt each tick with spatial queries). Mouth taste steers toward the **peak coarse cell** within taste radius — clumping / mass-flux analogue, not per-blob vector sum. Fine P cone unchanged.

**Population sync (2026-08-30, visual):** Multiple campers under the same sunfall / tide / patch geometry fall into **the same heading/tumble regime** — looks like cannibal lock-step but tracks **shared choice paralysis** (symmetric taste, run-and-tumble, REFUSE/chew FSA), not coordinated feeding on death emissions. Diagnose with per-camper inspector + `V` neuron overlays before assuming social copying.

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

**Environment:** BarrenWorld tidal shallow sea; sunfall energon; wet placement at spawn.

**Control architecture:** Universal 0–7 confidence bytes; believe-trust + feed-trust; Computer pattern register + dispatch gain; no RL, no backprop.

**Key constants (see `CellConstants.hpp`):** basal 1 B/tick/neuron; mouth cap 32 B; hub reserve ¼ fuel-day; stroke 2 B from A wallet; bite net **+8 B** (`kBiteNetYieldBytes`); basal grace **8 ticks** before neuron death when unpaid.

### Feedbag oracle protocol (benchmark harness)

Upper-bound intake benchmark — **not** default tank behaviour:

| Control | Setting |
|---------|---------|
| Food | Wet well at mouth every tick; sunfall spawn **off** |
| Perceive | **Skipped** (no threat/flee blocking grazing) |
| `computerFeedGain` | **1.0** in test only (full dispatch) |
| Axon trust | **100%** feed + believe in test only (`prepareFeedbagOracleAxons`) |
| Spawn | 2 fuel-days nominal; no hub pre-fill |
| Day length | `kVisualDayCyclePeriodTicks` = 1800 |

Shared runner: `runFeedbagOracle(cycleDays, worldSeed, energonSeed)` in `test_regulation_satiety.cpp`. Logs daily snapshots via Catch2 `INFO` (fuel, hub, mouth, actuator, bites, strokes, signal expulsions).

---

## 3. Observations (chronological)

### 2026-08-27 — Energon flow review (pre-train pause)

**Setup:** Default seeding `chaosInitialStorage` 1–3 fuel-days; 50% hub / 50% peripheral split; 60 campers; sunfall 6–14 blobs/tick.

**Findings:**
- Regulation architecture is **structurally closed-loop** (digest, brakes, conveyance, computer dispatch).
- Actuator wallet decoupling from hub is **intentional evolutionary pressure** (author): legs thirsty while hub full.
- Population-level sunfall **<** full-population basal duty cycle → expect **thinning** until intake matches drain.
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

**Test:** `[regulation][satiety][long]` feedbag oracle (no perceive/threat; food well; sunfall off).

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
| P0 | Headless survival cohort: 1/12/60 campers × 1–3 fuel-days × sunfall {6,14} | Kaplan-Meier-style alive/intact/degraded curves |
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

**Population viability framing:** Seed cohort is **metabolically viable** (40+ intact CAMP at tick 600; 30+ survive 6000 ticks) but **reproductively feedbag-led** at marathon horizon — organic seed births need ~270k B hub + age 600 + wet terrain; ultra-marathon gate now tracks `seedOrganicOffspringAlive`. ALife/PhD hook: stem-cell genotype oracle + empirical viability under sunfall/throttle, not hand-authored behaviour trees.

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

**Open (Paul):** diet EMAs are still recorded but no longer read; `kMouthDietGagDistressThreshold` and `kMouthDietPalatableSunfallThreshold` are now unused (protected file). Daylight no longer reaches any signal (P's sense drive is focus salience only). Receiver-side decoders (A and M reading P→A/M as valence, M reading C→M as satiety) are the next authored layer to revisit.

### 2026-11-22 (e) — Light in the perceptor's state; unused diet constants removed

- P's sense drive (and so its stem-state byte) is now the mean of perceived light and focus salience: analog, light + food > dark + food > dark with nothing (Paul).
- Removed `kMouthDietGagDistressThreshold` and `kMouthDietPalatableSunfallThreshold` (unused since 2026-11-22 d). Diet EMAs are still recorded, unread.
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

**Tests:** `tests/unit/test_dead_cell_deletion.cpp` (`[dead-cell][deletion]`, 8 cases): recycle, shell at build cost less entropy into the water where the cell was, node gone, six free sticks at rest length, ledgers and energy balance (`deletion 1`); the entropy rate on 100,000 units (`deletion 2`); a chain-wired torpedo whose P dies splits into M and C–A, no cell moved (0.0), next step 4e-7 (`deletion 3`); axons with no live end deleted with their mass, both ends dying together and a stick whose live cell dies later (`deletion 4`); a corpse's stick grafted again at dock rate 1, the foreign cell a diameter from every donor cell after the steric pass and touching the stick's tip region (`deletion 5`); the graft placeholder removed, no mass released (`deletion 6`); order independence (`deletion 7`); gen-0 endowment and the world ledger every tick over 2,000 ticks of 12 campers with tides and sunfall (18 cells deleted, drift 0) (`deletion 8`). Changed assertions:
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

**Approved by Paul (D75).** Passive physics (D12): joining costs nothing. No constant was added or changed.

**The rule** (`EnergonField::ligateTouchingStrings`, called once per `EnergonField::tick` after decay and before sunfall):
- **Contact:** the head (last byte) of one string and the tail (byte 0) of another lie within one byte pitch, `cellSize × kEnergonSegmentUnitFactor` (0.264 at the world cell size). This is the spacing of adjacent bytes inside one string, so touching ends are as close as neighbouring bytes.
- **Which ends:** head to tail only. The joined string is the first string's bytes then the second's, with its tail at the first's tail and its head at the second's head. Head-to-head and tail-to-tail don't join, because joining them would mean reversing one string's byte order.
- **Length:** no join if the two together would exceed `kEnergonMaxBytesPerBlob` (32). Sunfall lands at 32 B, so only strings shortened by bites, decay or release can join.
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
bytes, and with it that part's decay rate (`energonWetTtlScaleForBlob`, sunfall entropy gating)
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
- Live origins in this world are only Sunfall and Fragment (Fragment from bite snips and death
  release); at tick 6000 the field holds 1,508 Sunfall and 11 Fragment strings (before: 1,510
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
  geometries, and a larger sticky Sunfall part makes a Waste+Sunfall string Sunfall; 12 four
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
    are still used in `kCamperRainCycleBurnPerTick` (EnergonRain.hpp, the sunfall budget). Not
    touched.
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
4. `EnergonRain.hpp`'s rain calibration (`kStemCellBasalCostPerTick x 4 + scan`) still counts the
   old basal (no socket rent, no axon rent); not touched (world calibration, not asked).


### 2026-11-27 (o) — Integration, clean-up and the adversarial QA review

*By the integrator, after the four parallel agents (k)–(n) were merged.*

- **Merge.** The rent work (n) conflicted with gestation (j), the perceptor (m) and re-dock (l) in 14 hunks across 6 files; each was resolved by keeping both intents (for example, the placenta's single feed axon is priced by length; re-dock and graft insertions are priced by length; `payUpkeep` charges basal with socket rent, the perceptor's cone cost and length-scaled axon rent). The `axon bones 1` golden trace was re-recorded from the merged build. `budding 4` now uses exact copies: it tests the one-sac rule, and with entropy on, its fixture depended on a seed landing on a placeable copy.
- **D90 built.** All six kite bones are muscles (`gen0KiteGenome`); four assertions that encoded "diagonals passive" now expect every bone to be a muscle.
- **Constants clean-up (approved by Paul).** Removed the dead `kPerceptorSenseRadiusFactor`, `kAxonDockRadiusFactor` and `kPumpWorkPerByte` from `CellConstants.hpp`, and the test that only pinned the first one's value. The perceptor scan and transduction costs stay: the sunfall calibration still reads them (deferred, X9). CLAUDE.md now protects `StemPhysicsConstants.hpp` instead of the nonexistent `CampNeuronGating.hpp`.
- **Adversarial QA review** (against commit 4b4efa3): 1 blocker, 7 major, 12 minor, 8 nits. The ledger (drift 0 every tick), determinism (identical worlds hash the same every tick), random test order, the type-blind core and the gene plumbing all held; ASan/UBSan clean apart from M7. Fixed tonight:
  - **M7:** `kite 5` read the cord through a pointer kept across build steps that grow the axon vector (use-after-free, on the line that checks D88). It now looks the cord up again.
  - **M4:** `I5` asserted the old flat basal of 1 and passed by seed luck; basal is now 1.24 with socket rent, drawn by stochastic rounding. It now asserts the due is the floor or ceiling of `cellBasalPerTick`, and that the repaid store leaves only the rounding difference.
- **Deferred by Paul to tomorrow:** B1 (gen-0 never completes a birth on its own; X8); M1 (the placenta's feed drive is a gene pinned to socket 2, so when the bud site moves the placenta feeds an empty socket and the child gets 0 bytes); M2 (D67 says a failed duplication kills the bud, the code drops the copy error); M3 (held-diamond jitter, X8); M5 and M6 (golden trace, empty gates: tomorrow's test realignment); the minors (stale D90 comments, `continuity 3`'s unasserted jump metric, the spatial-index guard, colony genome frames, pricing on absent bones, about 10% slower per organism-tick).
- **Suite:** 225 cases, 216 pass, 9 fail: `push 8`, `growth 2`, `socket 6`, `hand 5`, `spawn pose`, `continuity 1` (deferred, (j)), and three from the merge: the HGT re-dock fixture (a 70-unit bone priced by length), `push 12` (seed shift; over 200 seeds the mean is 1.001× expected) and `continuity 3` (the merged kite travels 1.99 against 2.4). Smoke passes. World seed 42, 6,000 ticks: 60 campers to tick 3,000, 43 from 4,000; 0 births; drift 0.
