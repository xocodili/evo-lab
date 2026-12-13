# Energon taste grid (removed 2026-11-25)

## What it was

`EnergonTasteSensoryGrid` (`src/sim/EnergonTasteSensory.{hpp,cpp}`) was a world-engine spatial
index for chemical sensing. It bucketed the energon field into a coarse density map, so a sense
query could read a few grid cells instead of scanning every blob. It was owned by `EnergonField`
(`tasteSensoryGrid_`).

It was added on 2026-08-30 for the mouth's old extra-oral taste, which steered toward the peak
coarse cell within its taste radius (see RESEARCH-LOG, "Coarse taste sensory layer").

## Why it was removed

It was removed on 2026-11-25 (decision D43, Paul). By then nothing read it. Passive stem taste
(`capacity::taste`) and the perceptor's cone both call `energonReceptorIntensity`, which walks
blobs through `EnergonSpatialIndex::forEachNear`. The grid's three queries (`queryTasteSensoryPeak`,
`queryTasteResultantMagSq` and `queryTasteCellBytes`) had no callers. It was still rebuilt every
tick, so it was pure per-tick cost.

## When to rebuild it

Rebuild it if per-cell sense scans become expensive. That can happen if the heritable taste radius
(`tasteRadiusFactor`) evolves large, if many more cells taste, or if the blob count grows, so that
`forEachNear` over the radius dominates the tick. A coarse grid makes a query cost scale with the
area of the radius in grid cells, not with the number of blobs in it.

## Layout

- **Extent:** a square over the world, `[-halfExtent, +halfExtent]` in X and Z (`halfExtent` is
  the world half extent from `prepareSpatialQueries`). Origin is `(-halfExtent, -halfExtent)`.
- **Resolution:** `kMouthTasteSensoryGridResolution = 256` cells per side (65,536 floats).
  Grid cell size = `2 * halfExtent / 256`, which is independent of the terrain cell size.
- **Storage:** `std::vector<float> density_`, row-major, index `iz * resolution + ix`, with
  `ix = floor((x - originX) / gridCell)`. Points outside the extent were dropped.
- **Content:** each grid cell held a weighted "information mass". For every eligible blob, each
  remaining byte `i` was placed at its position along the string (`t = i / (remaining - 1)`
  from tail to head, or 0.5 for a single byte). It added
  `energonInformationValue(byte) * weight(blob)` to the grid cell containing that point.
  Deposits on dry terrain (`!world.isWetWorld`) were skipped.
- **Eligibility and weights:** only blobs that are grounded, on wet terrain and still have bytes.
  - World food and cornucopia: weight 1.0.
  - Fragment: weight 0.85.
  - Cloaca in the distress band: weight 0.12.
  - Cloaca in the baseline band: weight 0.05.
  - Mate-band cloaca, Waste and Signal: weight 0, so they were never added.
  These were `kMouthTaste*GridWeight` in `CellConstants.hpp`. They were removed with the grid.

## Update cadence

- The grid was cleared and rebuilt from scratch in `EnergonField::prepareSpatialQueries` once per
  tick. It was rebuilt right after `EnergonSpatialIndex::rebuild`, at the start of
  `CellPopulation::tick` and before any receptor runs.
- It was never updated incrementally, so within a tick it showed the field as it stood at the
  start of the tick. Bites taken later in that tick did not show until the next rebuild.
- If you rebuild it, keep the same point in the tick. Passing `const BarrenWorld&` to
  `prepareSpatialQueries` is still part of its signature, for the wet test.

## Queries it offered

All three queries tested reachability per grid cell (cell centre on wet terrain) and used a
circular radius test on grid cell centres.

- **`peakInRadius(x, z, r)`:** the grid cell with the most mass within `r`. Ties went to the
  nearer cell, then to the lower `ix` and `iz`.
- **`resultantVectorMagSqInRadius(x, z, r)`:** a mass-weighted mean offset. It returned
  `|Σ m·d / Σ m|²`, which is 0 for a symmetric ring.
- **`cellBytesAtWorld(x, z)`:** the mass in the grid cell under a point.

The original was about 250 lines (header and source). The description above is enough to rebuild
it.
