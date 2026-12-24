"""ARK 7: the lineage score (D261, Paul 2026-12-21) on the ARK 5 crew, 8 generations, as a baseline of the new
fitness. Copied from ark6.py (same worlds, crew, mutation, roomy-seed probe); only the score and pool change.

Each generation: 60 bodies (one genome each) in 3 open worlds on fresh seeds for 90 days (162,000 ticks),
entropy 0.03 (default), no feed bag, --end-dump and --save-births (every four-type newborn's genome).

Score (D261): survival is not scored, only breeding. A body's score = the total number of its viable
descendants in the world over all generations (viable = all four cell types as it appears, events.csv
four_types 1, origin birth). Lineage links run through every origin (a split piece or a fused body carries
its parent's line), but only four-type births are counted. No viable child, no score.
Next generation: 60 parents drawn with replacement, weighted by score, from every body with score >= 1: the
starting bodies (their starting genome) and in-world descendants (their genome saved at birth). Each new body =
a mutant of its parent (evo-lab-passage-mutate). No body >= 1: stop (extinction).

Resumable: a generation with result.json is skipped; a world with summary.txt (viable_end) is skipped.
Usage: ark7.py [--gens 8] [--deadline-secs S] [--par 2]   (no world is launched after S seconds)
"""
import csv, json, os, random, subprocess, sys, time, shutil, collections

WORK = os.environ.get("EVOLAB_WORK", "work")  # the folder that holds the runs and the source tree
ROOT = f"{WORK}/ark7"
DEATH = f"{WORK}/death"
LONGRUN = DEATH + "/build/tools/longrun/evo-lab-longrun"
MUTATE = DEATH + "/build/tools/longrun/evo-lab-passage-mutate"
GENES = f"{WORK}/ark7/genes/fresh.json"  # regenerated 2026-12-20 (genome /10); same 901 searchable genes as ARK 3 minus the cord length
LIST_SEED = DEATH + "/data/genomes/library/stage3-breedfeed1-ind584-sep.json"
LIB = DEATH + "/data/genomes/library/"
CREW_FILE = DEATH + "/data/genomes/founders/ark5-crew.json"
def _crew():
    import collections
    members = json.load(open(CREW_FILE))["members"]
    base = os.path.dirname(CREW_FILE)
    c = collections.OrderedDict()
    for m in members:
        p = os.path.normpath(os.path.join(base, m))
        c[p] = c.get(p, 0) + 1
    return [(os.path.basename(p)[:-5], p, k) for p, k in c.items()]
CREW = _crew()
LINES = [c[0] for c in CREW]
N = 60
WORLDS = 3
TICKS = 162000
NOTES = f"{WORK}/ark7/NOTES-ark7.md"
BASE_SEED = 20261221007


def arg(name, default):
    if name in sys.argv:
        return type(default)(sys.argv[sys.argv.index(name) + 1])
    return default


def gdir(g):
    return f"{ROOT}/gens/gen-{g:02d}"


def world_seed(g, w, attempt=0):
    # attempt 0 is the original seed (gens 0-16 all used it); later attempts only when a world has
    # fewer camper sites than bodies (2026-12-21: gen 17 w0's seed held 6 sites).
    key = BASE_SEED * 1000 + g * 10 + w + (attempt * 7919 if attempt else 0)
    return random.Random(key).randrange(1, 2**31 - 1)


def roomy_seed(g, w, wd):
    """The first seed (attempt 0, 1, ...) whose world has a site for every body, by a one-tick probe."""
    import re
    for attempt in range(20):
        seed = world_seed(g, w, attempt)
        probe = wd + f".probe{attempt}"
        shutil.rmtree(probe, ignore_errors=True)
        out = subprocess.run([LONGRUN, "--bodies", gdir(g) + "/bodies.txt", "--seed", str(seed), "--ticks", "1",
                              "--out", probe], cwd=DEATH, capture_output=True, text=True).stdout
        shutil.rmtree(probe, ignore_errors=True)
        m = re.search(r"sites (\d+)", out)
        sites = int(m.group(1)) if m else 0
        if sites >= N:
            if attempt:
                print(f"  gen {g} w{w}: seed attempt {attempt} ({seed}); earlier seeds had too few sites", flush=True)
            return seed
        print(f"  gen {g} w{w}: seed {seed} has {sites} sites of {N}; drawing another", flush=True)
    raise RuntimeError(f"gen {g} w{w}: no roomy seed in 20 attempts")


def mutate(jobs, logpath):
    jf = logpath + ".jobs"
    with open(jf, "w") as f:
        for parent, out, seed in jobs:
            f.write(f"{parent} {out} {seed}\n")
    subprocess.run([MUTATE, "mutate", "--genes", GENES, "--list-seed", LIST_SEED, "--jobs", jf,
                    "--log", logpath], check=True, stdout=subprocess.DEVNULL)


def make_generation(g, parents):
    """parents: list of (path, line, kind) of length N. Writes genomes, bodies.txt, lineage.csv."""
    d = gdir(g)
    tmp = d + ".tmp"
    shutil.rmtree(tmp, ignore_errors=True)
    os.makedirs(tmp + "/genomes")
    rng = random.Random(BASE_SEED + 7 * g)
    jobs = [(p, f"{tmp}/genomes/b{k:02d}.json", rng.randrange(1, 2**62)) for k, (p, _, _) in enumerate(parents)]
    mutate(jobs, tmp + "/mutate.csv")
    with open(tmp + "/lineage.csv", "w") as f:
        f.write("body,line,kind,parent\n")
        for k, (p, line, kind) in enumerate(parents):
            f.write(f"{k},{line},{kind},{p}\n")
    with open(tmp + "/bodies.txt", "w") as f:
        for k in range(N):
            f.write(f"{d}/genomes/b{k:02d}.json\n")
    os.rename(tmp, d)


def world_done(wd):
    s = wd + "/summary.txt"
    return os.path.exists(s) and "viable_end" in open(s).read() and os.path.exists(wd + "/end.csv")


def run_worlds(g, par, t0, deadline):
    d = gdir(g)
    todo = []
    for w in range(WORLDS):
        wd = f"{d}/w{w}"
        if not world_done(wd):
            shutil.rmtree(wd, ignore_errors=True)
            todo.append((w, wd))
    running = []
    while todo or running:
        while todo and len(running) < par:
            if time.time() - t0 > deadline:
                if not running:
                    return False
                break
            w, wd = todo.pop(0)
            cmd = ["nice", LONGRUN, "--bodies", d + "/bodies.txt", "--seed", str(roomy_seed(g, w, wd)),
                   "--ticks", str(TICKS), "--snap-days", "30", "--end-dump", "--save-births",
                   "--out", wd]
            log = open(wd + ".log", "w")
            print(f"  launch gen {g} w{w}", flush=True)
            running.append((w, wd, subprocess.Popen(cmd, cwd=DEATH, stdout=log, stderr=subprocess.STDOUT)))
        time.sleep(10)
        for item in list(running):
            if item[2].poll() is not None:
                running.remove(item)
                if item[2].returncode != 0 or not world_done(item[1]):
                    raise RuntimeError(f"world {item[1]} failed ({item[2].returncode})")
                print(f"  done gen {g} w{item[0]} ({time.time() - t0:.0f} s into batch)", flush=True)
        if not running and todo and time.time() - t0 > deadline:
            return False
    return True


def read_genes(paths, out):
    lf = out + ".list"
    open(lf, "w").write("\n".join(paths) + "\n")
    subprocess.run([MUTATE, "read", "--genes", GENES, "--list-seed", LIST_SEED, "--list", lf, "--csv", out],
                   check=True)
    rows = list(csv.reader(open(out)))
    return rows[0][1:], {r[0]: [float(x) if x != "" else None for x in r[1:]] for r in rows[1:]}


RANGES = {}
for _g in json.load(open(GENES))["genes"]:
    if _g.get("searchable"):
        RANGES[_g["path"]] = (float(_g["range"][0]), float(_g["range"][1]))


def diversity(names, vecs):
    uniq = len({tuple(v) for v in vecs})
    span = [max(RANGES[n][1] - RANGES[n][0], 1e-12) for n in names]
    tot, cnt = 0.0, 0
    for i in range(len(vecs)):
        for j in range(i + 1, len(vecs)):
            a, b = vecs[i], vecs[j]
            dd = [abs(x - y) / s for x, y, s in zip(a, b, span) if x is not None and y is not None]
            tot += sum(dd) / len(dd)
            cnt += 1
    return uniq, (tot / cnt if cnt else 0.0)


def score_world(wd):
    """D261: per organism id, the number of its four-type descendants (all generations, links through any
    origin). Returns (count by id, founder organism id by body, events rows).
    D263 (pedigree): a birth row links to its pedigree_parent (the creature that owned the budding computer)
    when non-zero, instead of parent; every other row keeps parent."""
    ev = list(csv.DictReader(open(wd + "/events.csv")))
    parent = {r["id"]: (r["pedigree_parent"] if r["origin"] == "birth" and r.get("pedigree_parent") not in (None, "", "0")
                        else r["parent"]) for r in ev}
    count = collections.Counter()
    for r in ev:
        if r["origin"] == "birth" and r.get("four_types") == "1":
            p, seen = parent.get(r["id"]), set()
            while p and p != "0" and p not in seen:
                seen.add(p)
                count[p] += 1
                p = parent.get(p)
    founder_id = {int(r["founder"]): r["id"] for r in ev if r["origin"] == "gen0"}
    return count, founder_id, ev


def finish_generation(g):
    d = gdir(g)
    lineage = {int(r["body"]): r for r in csv.DictReader(open(d + "/lineage.csv"))}
    res = {"gen": g, "seeds": [], "births": [], "viable_births": [], "breeders": [], "lineage_total": [],
           "best": [], "max_gen": [], "alive": [], "score_bands_w": []}
    pool, rows = [], []
    for w in range(WORLDS):
        wd = f"{d}/w{w}"
        summ = dict(l.split(" ", 1) for l in open(wd + "/summary.txt").read().strip().split("\n"))
        count, fid, ev = score_world(wd)
        res["seeds"].append(int(summ["seed"]))
        res["births"].append(int(summ["births"]))
        res["alive"].append(int(summ["alive_end"]))
        res["max_gen"].append(max(int(r["generation"]) for r in ev))
        vb = [r for r in ev if r["origin"] == "birth" and r.get("four_types") == "1"]
        res["viable_births"].append(len(vb))
        bands = [0, 0, 0, 0]  # 0, 1, 2-4, 5+
        total = 0
        for k in range(N):
            sc = count.get(fid.get(k, "-"), 0)
            total += sc
            bands[0 if sc == 0 else 1 if sc == 1 else 2 if sc <= 4 else 3] += 1
            rows.append(dict(world=w, body=k, line=lineage[k]["line"], id=fid.get(k, ""), kind="body", score=sc))
            if sc >= 1:
                pool.append(dict(path=f"{d}/genomes/b{k:02d}.json", line=lineage[k]["line"], weight=sc,
                                 kind="body", world=w, body=k, id=fid.get(k, "")))
        for r in vb:
            sc = count.get(r["id"], 0)
            k = int(r["founder"])
            rows.append(dict(world=w, body=k, line=lineage[k]["line"] if k in lineage else "", id=r["id"],
                             kind="child", score=sc))
            path = f"{wd}/births/ind-{r['id']}.json"
            if sc >= 1 and os.path.exists(path) and k in lineage:
                pool.append(dict(path=path, line=lineage[k]["line"], weight=sc, kind="child", world=w, body=k,
                                 id=r["id"]))
        res["breeders"].append(sum(1 for k in range(N) if count.get(fid.get(k, "-"), 0) >= 1))
        res["lineage_total"].append(total)
        res["best"].append(max([count.get(fid.get(k, "-"), 0) for k in range(N)] or [0]))
        res["score_bands_w"].append(bands)
    with open(d + "/scores.csv", "w") as f:
        wr = csv.DictWriter(f, fieldnames=["world", "body", "line", "id", "kind", "score"])
        wr.writeheader(); wr.writerows(rows)
    with open(d + "/pool.csv", "w") as f:
        wr = csv.DictWriter(f, fieldnames=["path", "line", "weight", "kind", "world", "body", "id"])
        wr.writeheader(); wr.writerows(pool)
    res["score_bands"] = [sum(b[i] for b in res["score_bands_w"]) for i in range(4)]
    res["lineage_mean"] = sum(res["lineage_total"]) / (WORLDS * N)
    res["births_total"] = sum(res["births"])
    res["pool"] = len(pool)
    res["pool_weight"] = sum(p["weight"] for p in pool)
    res["pool_children"] = sum(1 for p in pool if p["kind"] == "child")
    res["start_line_share"] = {n: sum(1 for k in range(N) if lineage[k]["line"] == n) / N for n in LINES}
    tw = res["pool_weight"] or 1
    res["pool_line_share"] = {n: sum(p["weight"] for p in pool if p["line"] == n) / tw for n in LINES}
    starts = [f"{d}/genomes/b{k:02d}.json" for k in range(N)]
    names, vals = read_genes(starts + [p["path"] for p in pool], d + "/genes.csv")
    res["start_unique"], res["start_dist"] = diversity(names, [vals[s_] for s_ in starts])
    if pool:
        res["pool_unique"], res["pool_dist"] = diversity(names, [vals[p["path"]] for p in pool])
    else:
        res["pool_unique"], res["pool_dist"] = 0, 0.0
    mlog = list(csv.DictReader(open(d + "/mutate.csv")))
    res["mut_genes_mean"] = sum(int(r["genes_changed"]) for r in mlog) / len(mlog)
    res["wall_secs"] = [float(dict(l.split(" ", 1) for l in open(f"{d}/w{w}/summary.txt").read().strip()
                                   .split("\n"))["wall_secs"]) for w in range(WORLDS)]
    json.dump(res, open(d + "/result.json", "w"), indent=1)
    return res, pool


def gen0_parents():
    parents = []
    for name, path, k in CREW:
        parents += [(path, name, "crew")] * k
    assert len(parents) == N, len(parents)
    return parents


def notes(res):
    if not os.path.exists(NOTES):
        open(NOTES, "w").write(
            "# NOTES: ARK 7, the lineage score (D261) on the ARK 5 crew (2026-12-21)\n\n"
            "Driver ark7/scripts/ark7.py (resumable). Tree death, smoke\n"
            "4915d79c7ac9722e. Score = viable descendants (four types at birth), all generations; pool = every\n"
            "body with score >= 1 (starting bodies and in-world descendants), weight = score.\n"
            "Bands: bodies scoring 0 / 1 / 2-4 / 5+ (of 180).\n\n")
    ls = " ".join(f"{k}:{v:.2f}" for k, v in res["pool_line_share"].items() if v > 0)
    with open(NOTES, "a") as f:
        f.write(f"- gen {res['gen']}: bands {res['score_bands']} (per world {res['score_bands_w']}); breeders "
                f"{res['breeders']}; lineage total {res['lineage_total']} (mean per body {res['lineage_mean']:.3f}); "
                f"best {res['best']}; viable births {res['viable_births']}; births {res['births']}; max gen "
                f"{res['max_gen']}; pool {res['pool']} (children {res['pool_children']}, weight {res['pool_weight']}); "
                f"start unique {res['start_unique']} dist {res['start_dist']:.4f}; pool unique {res['pool_unique']} "
                f"dist {res['pool_dist']:.4f}; pool lines {ls}; seeds {res['seeds']}; "
                f"wall {[round(x) for x in res['wall_secs']]}\n")


def main():
    gens = arg("--gens", 8)
    deadline = arg("--deadline-secs", 4300.0)
    par = arg("--par", 2)
    t0 = time.time()
    os.makedirs(ROOT + "/gens", exist_ok=True)
    pool = None
    for g in range(gens):
        d = gdir(g)
        if os.path.exists(d + "/result.json"):
            res = json.load(open(d + "/result.json"))
            pool = list(csv.DictReader(open(d + "/pool.csv")))
            print(f"gen {g}: done (bands {res['score_bands']}, pool {res['pool']})", flush=True)
            if not pool:
                print("no body scored >= 1: stop", flush=True)
                return
            continue
        if time.time() - t0 > deadline:
            print(f"deadline: stopping before gen {g}", flush=True)
            return
        if not os.path.exists(d):
            if g == 0:
                parents = gen0_parents()
            else:
                rng = random.Random(BASE_SEED + 1000 + g)
                ch = rng.choices(pool, weights=[float(p["weight"]) for p in pool], k=N)
                parents = [(p["path"], p["line"], p["kind"]) for p in ch]
            make_generation(g, parents)
        tg = time.time()
        if not run_worlds(g, par, t0, deadline):
            print(f"deadline: gen {g} worlds left for the next batch", flush=True)
            return
        res, pool = finish_generation(g)
        notes(res)
        print(f"gen {g}: bands {res['score_bands']} viable births {res['viable_births']} lineage mean {res['lineage_mean']:.3f} "
              f"pool {res['pool']} ({time.time() - tg:.0f} s)", flush=True)
        if not pool:
            print("no body scored >= 1: stop", flush=True)
            return
    print("all generations done", flush=True)


if __name__ == "__main__":
    main()
