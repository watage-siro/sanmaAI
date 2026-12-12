#!/usr/bin/env python3
"""Phase 6 paired CRN report. See docs/phase6-manifest.md for the input contract."""
import argparse
from collections import Counter
import filecmp
import json
import math
from pathlib import Path
import re
import statistics
import sys
import tempfile

STEP = 7919
FLAGS = dict(VALIDATE="1", DEFENSE="1", COMMON_TURN_CAP="1", COMMON_TURN="1",
             EV_LATENCY="0", NUKI_VALUE="1", NUKI_LOG="0", L0_PHASE5="1",
             DEFENSE_TRACE="0")


def require(ok, message):
    if not ok:
        raise ValueError(message)


def dan_pt(place, score):
    return (175, 0, -205)[place - 1] - ((35000 - score) // 1000)


def critical(df):
    """t(.975), t(.95). Small-df table, then third-order Cornish-Fisher."""
    table = [(12.7062, 6.3138), (4.3027, 2.9200), (3.1824, 2.3534),
             (2.7764, 2.1318), (2.5706, 2.0150), (2.4469, 1.9432),
             (2.3646, 1.8946), (2.3060, 1.8595), (2.2622, 1.8331)]
    if df <= len(table):
        return table[df - 1]

    def t(z):
        return (z + (z**3 + z)/(4*df)
                + (5*z**5 + 16*z**3 + 3*z)/(96*df**2)
                + (3*z**7 + 19*z**5 + 17*z**3 - 15*z)/(384*df**3))
    # df >= 100: excess over normal critical values <= 0.0241 / 0.0155.
    return t(1.959963985), t(1.644853627)


def chunk_files(root, base, count):
    pattern = re.compile(rf"measure-{base}-chunk([0-9]+)\.(jsonl|log)")
    files = {}
    for path in Path(root).rglob(f"measure-{base}-chunk*"):
        match = pattern.fullmatch(path.name)
        if not match:
            continue
        idx, kind = match.groups()
        key = int(idx), kind
        require(int(idx) < count, f"unexpected chunk {path}")
        if key in files:
            require(filecmp.cmp(files[key], path, shallow=False),
                    f"conflicting copies of chunk {idx}: {path}")
        files[key] = path
    missing = [f"{i}.{k}" for i in range(count) for k in ("log", "jsonl")
               if (i, k) not in files]
    require(not missing, f"{root}: missing chunks {missing}")
    return files


def check_log(path, idx, start, size, seed, env, arm):
    lines = path.read_text().splitlines()

    def unique(prefix):
        rows = [line for line in lines if line.startswith(prefix)]
        require(len(rows) == 1, f"{path}: expected one {prefix} line")
        return rows[0]

    header = f"=== chunk {idx}: sets {start}..{start+size-1} seed={seed} games={size} ==="
    require(lines and lines[0] == header and lines[-1] == f"=== chunk {idx} done exit=0 ===",
            f"{path}: chunk range or exit mismatch")
    expected = dict(FLAGS, ENVIRONMENT=env, PHASE5=str(arm))
    flags = unique("VALIDATE=").split()
    require(sorted(flags) == sorted(f"{k}={v}" for k, v in expected.items()),
            f"{path}: flag mismatch {flags}")
    require(unique("environment=") == f"environment={env}", f"{path}: environment mismatch")
    row = unique("games=")
    match = re.fullmatch(r"games=(\d+) profile=sim crn=1 seed=(\d+)\s+"
                         r"[\d.]+s\s+[\d.]+ hanchan/s\s+violations=(\d+) fallbacks=(\d+)", row)
    require(match, f"{path}: invalid summary {row}")
    games, actual_seed, violations, fallbacks = map(int, match.groups())
    require(games == 3*size and actual_seed == seed, f"{path}: games/seed mismatch {row}")
    return Counter(games=games, violations=violations, fallbacks=fallbacks)


def read_sets(path, start, size, base):
    sets = []
    active = in_hand = False
    games = 0
    with path.open() as stream:
        for lineno, line in enumerate(stream, 1):
            event = json.loads(line)
            kind = event["type"]
            if kind == "start_game":
                require(not active and games < size*3, f"{path}:{lineno}: unexpected start")
                offset, seat = divmod(games, 3)
                seed = base + (start + offset)*STEP
                require(event["seed"] == seed and event["ev_seat"] == seat,
                        f"{path}:{lineno}: expected seed={seed} ev_seat={seat}")
                if seat == 0:
                    metrics = Counter()
                active = True
                hands = 0
                continue
            require(active, f"{path}:{lineno}: outside game")
            if kind == "start_kyoku":
                require(not in_hand, f"{path}:{lineno}: nested hand")
                in_hand = True
                dealt = resolved = False
                hands += 1
                metrics["hands"] += 1
            elif kind == "end_game":
                require(hands and not in_hand, f"{path}:{lineno}: incomplete game")
                scores = event["scores"]
                require(len(scores) == 3 and all(type(x) is int for x in scores),
                        f"{path}:{lineno}: invalid scores")
                place = sorted(range(3), key=lambda s: (-scores[s], s)).index(seat) + 1
                metrics[place] += 1
                metrics["place"] += place
                metrics["dan"] += dan_pt(place, scores[seat])
                if seat == 2:
                    sets.append(metrics)
                active = False
                games += 1
            else:
                require(in_hand, f"{path}:{lineno}: outside hand")
                if kind == "reach" and event["actor"] == seat:
                    metrics["riichi"] += 1
                elif kind == "hora":
                    resolved = True
                    if event["actor"] == seat:
                        metrics["wins"] += 1
                        metrics["delta"] += event["deltas"][seat]
                    elif event["target"] == seat and not dealt:
                        metrics["deal"] += 1
                        dealt = True
                elif kind == "ryukyoku":
                    resolved = True
                elif kind == "end_kyoku":
                    require(resolved, f"{path}:{lineno}: missing hand outcome")
                    in_hand = False
    require(not active and len(sets) == size, f"{path}: incomplete sets {len(sets)}/{size}")
    return sets


def load_arm(root, base, nsets, chunk, env, arm):
    count = (nsets + chunk - 1) // chunk
    files = chunk_files(root, base, count)
    totals = Counter()
    sets = []
    for idx in range(count):
        start = idx * chunk
        size = min(chunk, nsets - start)
        totals.update(check_log(files[idx, "log"], idx, start, size,
                                base + start*STEP, env, arm))
        sets.extend(read_sets(files[idx, "jsonl"], start, size, base))
    require(len(sets) == nsets and totals["games"] == 3*nsets
            and not totals["violations"] and not totals["fallbacks"],
            f"{root}: invalid totals {dict(totals)}")
    return sets, totals


def estimate(values):
    mean = statistics.mean(values)
    if len(values) == 1:
        return mean, None, f"mean={mean:.4f} sd=NA SE=NA CI95=NA lower95=NA"
    sd = statistics.stdev(values)
    se = sd / math.sqrt(len(values))
    two, one = critical(len(values)-1)
    return mean, se, (f"mean={mean:.4f} sd={sd:.4f} SE={se:.4f} "
                      f"CI95=[{mean-two*se:.4f},{mean+two*se:.4f}] "
                      f"lower95={mean-one*se:.4f}")


def auxiliary(sets):
    counts = Counter()
    for metrics in sets:
        counts.update(metrics)
    games = 3*len(sets)
    hands = counts["hands"]
    rates = "/".join(f"{counts[i]/games:.4%}" for i in (1, 2, 3))
    delta = f'{counts["delta"]/counts["wins"]:.2f}' if counts["wins"] else "NA"
    return (f'avgPlace={counts["place"]/games:.4f} ranks={rates} hands={hands} '
            f'win={counts["wins"]/hands:.4%} dealIn={counts["deal"]/hands:.4%} '
            f'riichi={counts["riichi"]/hands:.4%} wins={counts["wins"]} avgWinDelta={delta}')


def report(configs):
    results = {}
    seeds = set()
    for env, args in configs.items():
        off, on, base, nsets, chunk = args
        base, nsets, chunk = map(int, (base, nsets, chunk))
        require(base >= 0 and nsets > 0 and chunk > 0, "invalid seed or set count")
        walls = range(base, base+nsets*STEP, STEP)
        require(seeds.isdisjoint(walls), "L0/L1 wall seeds overlap")
        seeds.update(walls)
        results[env] = [load_arm(root, base, nsets, chunk, env, arm)
                        for arm, root in enumerate((off, on))]

    # Do not disclose partial estimates if an integrity check failed.
    effects = {}
    lines = []
    for env, arms in results.items():
        values = []
        for label, (sets, totals) in zip(("OFF", "ON"), arms):
            values.append([s["dan"]/3 for s in sets])
            lines.append(f'{env} {label} sets={len(sets)} games={totals["games"]} '
                         f'violations={totals["violations"]} fallbacks={totals["fallbacks"]} '
                         f'danPt/hanchan {estimate(values[-1])[2]}')
            lines.append("  " + auxiliary(sets))
        mean, se, summary = estimate([b-a for a, b in zip(*values)])
        effects[env] = mean, se
        lines.append(f"{env} paired ON-OFF danPt/hanchan {summary}")
    if len(effects) == 2:
        a, sa = effects["l0"]
        b, sb = effects["l1"]
        se = "NA" if None in (sa, sb) else f"{math.hypot(sa, sb):.4f}"
        lines.append(f"heterogeneity L1-L0 (ON-OFF) danPt/hanchan mean={b-a:.4f} independent_SE={se}")
    return "\n".join(lines)


def self_test():
    require([dan_pt(2, x) for x in (33999, 34000, 34999, 35000, 35001, 36000)]
            == [-1, -1, 0, 0, 1, 1], "ceil")
    require(dan_pt(1, 35000) == 175 and dan_pt(3, 35000) == -205, "rank")
    with tempfile.TemporaryDirectory() as tmp:
        configs = {}
        for base, env in enumerate(("l0", "l1"), 10):
            roots = [Path(tmp)/env/str(arm) for arm in range(2)]
            configs[env] = (*roots, base, 3, 2)
            for arm, root in enumerate(roots):
                for idx, size in enumerate((2, 1)):
                    start = 2*idx
                    seed = base + start*STEP
                    folder = root/str(idx)
                    folder.mkdir(parents=True)
                    prefix = folder/f"measure-{base}-chunk{idx}"
                    flags = dict(FLAGS, ENVIRONMENT=env, PHASE5=str(arm))
                    prefix.with_suffix(".log").write_text(
                        f"=== chunk {idx}: sets {start}..{start+size-1} seed={seed} games={size} ===\n"
                        + " ".join(f"{k}={v}" for k, v in flags.items())
                        + f"\ngames={3*size} profile=sim crn=1 seed={seed}  1.00s  1.00 hanchan/s"
                        f"  violations=0 fallbacks=0\nenvironment={env}\n=== chunk {idx} done exit=0 ===\n")
                    path = prefix.with_suffix(".jsonl")
                    with path.open("w") as out:
                        for i in range(start, start+size):
                            for seat in range(3):
                                scores = [45000, 45000, 45000]
                                scores[seat] = 15000 + arm*(i*1000+100)
                                scores[(seat+1)%3] -= arm*(i*1000+100)
                                for e in (dict(type="start_game", seed=base+i*STEP, ev_seat=seat),
                                          dict(type="start_kyoku"), dict(type="ryukyoku"),
                                          dict(type="end_kyoku"), dict(type="end_game", scores=scores)):
                                    print(json.dumps(e), file=out)
        output = report(configs)
        require(output.count("paired ON-OFF danPt/hanchan mean=2.0000 sd=1.0000") == 2
                and "independent_SE=0.8165" in output, output)
        original = path.read_text()
        def reject(file, content, expected):
            if content is None:
                file.unlink()
            else:
                file.write_text(content)
            try:
                report(configs)
            except ValueError as error:
                require(expected in str(error), str(error))
                return
            raise AssertionError(f"expected {expected}")

        log = path.with_suffix(".log")
        summary = log.read_text()
        for before, after, expected in (
                ("PHASE5=1", "PHASE5=0", "flag mismatch"),
                ("games=3", "games=2", "games/seed mismatch"),
                ("violations=0", "violations=1", "invalid totals"),
                ("fallbacks=0", "fallbacks=1", "invalid totals")):
            reject(log, summary.replace(before, after, 1), expected)
        log.write_text(summary)
        reject(path, original.replace(f'"seed": {seed}', '"seed": 1', 1), "expected seed")
        reject(path, original.replace('"ev_seat": 0', '"ev_seat": 1', 1), "ev_seat")
        reject(path, "", "incomplete sets")
        reject(path, None, "missing chunks")
    print("self-test passed")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--self-test", action="store_true")
    for env in ("l0", "l1"):
        parser.add_argument("--"+env, nargs=5,
                            metavar=("OFF_DIR", "ON_DIR", "BASE_SEED", "NSETS", "GAMES_PER_CHUNK"))
    args = parser.parse_args()
    if args.self_test:
        self_test()
        return 0
    configs = {env: getattr(args, env) for env in ("l0", "l1") if getattr(args, env)}
    if not configs:
        parser.error("provide --l0 and/or --l1")
    try:
        print(report(configs))
    except (ValueError, OSError, KeyError, TypeError, IndexError, OverflowError) as error:
        print(f"PROBLEM: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
