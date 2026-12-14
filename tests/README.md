# Tests

The unit-test suite is archived (Paul, 2026-12-14). Since the vent, poem and one-energon-model changes (D242–D248), much of it describes an older world. `archive/` keeps it for inspiration and possible revival; it is not built.

The baseline test of the current world is the **barnacle test**, `evo-lab-barnacle` (source and usage in `tools/barnacle/README.md`). It is built by default alongside `evo-lab`. One body is placed alone in an empty world, with its mouth on a sea vent (the deepest or the median-depth always-open vent), for N ticks. It runs in one of two modes:

- **passive:** the body's own genome, free to drift;
- **pinned:** the labelled tool cheat. The whole body is held at its start position, the true-barnacle upper bound.

It reports whether the body can live on what the vent ejects: net, intake and spend a tick, the vent's output and the share of it eaten, meals, death, births and buds, and distance from the vent.

Reference runs (2026-12-14, 9,000 ticks, deep vent, pinned):

```powershell
.\build\tools\barnacle\evo-lab-barnacle.exe --body data\genomes\library\stage3-puberty2-ind607.json --seed 3 --pin
.\build\tools\barnacle\evo-lab-barnacle.exe --body data\genomes\gen0-kite.json --seed 42 --pin
```

The headless smoke (`evo-lab --headless --frames 600 --seed 42 --exit`) checks that the world is deterministic. Its state hash changes only when sim behaviour changes.
