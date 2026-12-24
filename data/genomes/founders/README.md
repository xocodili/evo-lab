# Founder sets

A founder set is a named list of genome files that a world's gen 0 is drawn from
(`evo-lab --founders PATH`, 2026-12-11). Each spawn position takes one member drawn uniformly at
random on a stream forked from the world seed, so the same `--seed` and set give the same members
at the same positions. `--founders` is an alternative to `--genome`.

Format (JSON):

```json
{ "name": "...", "note": "...", "members": ["../library/a.json", "..."] }
```

A relative member path is relative to this folder (the founder set file's own folder); an absolute
path is used as it is. Every member must load, or the run stops with the bad file named.

| File | Members |
|------|---------|
| `breedfeed1-top13.json` | The patch-fed breeding search breedfeed1: the 7 genomes saved from generations 7-15 plus the rest of the generation-15 front (13 genomes in `../library/`). |
| `breedfeed1-top13-sep.json` | The same 13, each converted by `evo-lab --add-seps` (D238, 2026-12-11: a SEP before each GROW and before the first LABEL; 98 -> 103 instructions, 6 segments, the copy bins): `../library/stage3-breedfeed1-ind*-sep.json`. Each builds the same body as its original. |
| `ark5-crew.json` | The ARK 5 crew (2026-12-17), the best open-world crew so far: the breeding master's preferred 60 (32 bodies of the ARK 3 704 family, 28 from the 944, 1165/607, 493, 627 and 584 clades), members repeated by body count. The ARK 3 genomes are in `../library/ark5/`. 3 years on seed 42: 60 -> 23 alive, 17 births. |
| `kite-crew.json` | The kite crew (2026-12-24): three proven breeders with one identical kite structure (four cells, twelve axons, one flagellum, one bud site, a two-socket placenta with the read head), differing only in heritable values. In `../library/kites/`: ark8-gen09-b02, its descendant ind1190 (born in ARK 9 world 1) and the ARK 7 gold medal, converted for the placenta as the fifth cell type. 60 bodies, seed 1198606216, 28 days: 38 births, 19 with all four cell types, 64 alive. |
| `game-ready-zero.json` | Game Ready Zero (Paul, 2026-12-24), the prospective organism, in `../library/game-ready-zero.json`: ark8-gen09-b02 with every valve that fed an empty socket set to 0 (nine settings), and three values that stalled the build before the computer put back: the actuator-to-perceptor wire's flow (gen-0's), the computer's starting store (26,617) and its womb ceiling to match. 60 bodies, 28 days, original kite -> this: seed 1198606216 births 32 -> 86, four-type 18 -> 60, alive 53 -> 94; seed 1468702480 births 5 -> 18, four-type 2 -> 16, alive 55 -> 61. |
