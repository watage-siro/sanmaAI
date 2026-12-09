#!/usr/bin/env python3
"""Defense D1 phase 3: fit the danger / payment model on the
phase-2 teacher labels (docs/defense-v0-plan-2026-12-08.md
section 4 phase 3; spec sections 3-4).

    python3 tools/fit_defense.py [labels_dir] [logs_dir]
    python3 tools/fit_defense.py --selftest [labels_dir] [logs_dir]

labels_dir defaults to ~/workspace/defense-labels-out-v3 (the
regeneration whose labels.jsonl is byte-identical to phase 2 and
whose features.jsonl sidecar + manifest carry the labeler's
per-log honba rate). logs_dir defaults to ~/workspace/gokujan/logs
(only used for the ura-uplift estimation on actual riichi rons).

Model (structure fixed by the spec; only weights fitted):
  p_i(t) = pi_i * r_i(t)
  pi  : opponent tenpai probability. Riichi accepted -> pi = 1
        (structural). Otherwise a regularized logistic regression
        on [remaining_draws, opponent draws, meld count].
  r   : legal-ron probability given tenpai, over pairs that are
        NOT exactly safe (exactly-safe pairs are structural
        zeros). Regularized logistic regression on [suji class,
        kabe class, unseen count, tile class].
  C_i : expected payment given legal ron, bucketed by
        (dealer/child) x (riichi/open/dama) x (public dora band),
        conditional means shrunk toward parent means; the riichi
        buckets carry an ura uplift ratio estimated from the
        logs' actual riichi rons (labels exclude ura). Payment
        state uses TRUE openness (meld kinds): an ankan-only
        hand is menzen (dama), not open.

Pools (phase-3 closure of the GPT/Codex verification findings):
  * The manifest is validated against an allowlist of
    (rules_tag, split) combinations, fail-closed; CV folds are
    built by group_id.
  * Payment and ura are fitted ONLY on Majsoul-confirmed ranked
    train logs (platform == Majsoul): their honba rate and
    scoring rules are certain. The ranked train pool also
    contains one Tenhou log and one unknown-platform log; the
    danger model keeps them unless the pre-registered
    sensitivity comparison says otherwise (see the results doc).
  * pi is fitted either per candidate pair (candidate-count
    weighted) or per unique (decision, opponent) slot; both
    variants are fitted and compared on validation under the
    pre-registered rule recorded in the progress file.

Validation is on the held-out game-level validation split and
compares against two baselines (see the results doc). Grouped
5-fold CV on the train pool selects the regularization strength.

Outputs:
  engine/defense_params.h          (generated coefficient tables)
  tests/defense_model_fixtures.h   (generated C++/Python agreement
                                    fixtures)
  tools/defense-phase3-results.json (every number for the doc)
  docs/defense-phase3-model-2026-12-09.md (generated numeric
                                    blocks spliced between
                                    GEN markers)

--selftest runs the regression tests for the closure fixes
(manifest validation, payment-state classification, the
honba-stripped ura estimand on synthetic records, and the
tournament-invariance of every fitted quantity) and writes no
outputs.
"""

import csv
import json
import math
import os
import sys
import tempfile
from collections import defaultdict

import numpy as np
from scipy.optimize import minimize

_POSARGS = [a for a in sys.argv[1:] if not a.startswith("--")]
SELFTEST = "--selftest" in sys.argv
EXTEND = "--extend-results" in sys.argv
LABELS_DIR = _POSARGS[0] if len(_POSARGS) > 0 else os.path.expanduser(
    "~/workspace/defense-labels-out-v3")
LOGS_DIR = _POSARGS[1] if len(_POSARGS) > 1 else os.path.expanduser(
    "~/workspace/gokujan/logs")
REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

HONOR_IDX = {"E": 27, "S": 28, "W": 29, "N": 30, "P": 31, "F": 32,
             "C": 33}

MAJSOUL = "雀魂"

# The only (rules_tag, split) combinations the pipeline accepts.
# Anything else in a manifest is a data error and fails closed:
# a mistagged tournament log must never silently enter training.
ALLOWED_TAG_SPLIT = {
    ("ranked", "train"),
    ("ranked", "validation"),
    ("ranked-gold", "auxiliary"),
    ("tournament", "excluded"),
}

# Meld kinds that make a hand open. Kakan is a converted pon, so
# a meld list containing it is open; ankan is not in this set.
OPEN_MELD_KINDS = {"pon", "chi", "daiminkan", "kakan"}

# Every meld kind the pipeline recognizes (closure-2, GPT
# reaudit item 6): an unrecognized kind would silently count
# toward opp_melds while never opening the hand in opp_is_open,
# so loading fails closed on anything outside this set.
MELD_KINDS = {"pon", "chi", "ankan", "daiminkan", "kakan"}


def validate_meld_kinds(melds, where):
    for m in melds:
        if m["kind"] not in MELD_KINDS:
            raise ValueError(
                f"unknown meld kind {m['kind']!r} at {where}")


def tile_index(name):
    if name in HONOR_IDX:
        return HONOR_IDX[name]
    if len(name) == 3 and name[2] == "r":  # red five: "5pr" / "5sr"
        name = name[:2]
    return "mps".index(name[1]) * 9 + (int(name[0]) - 1)


def dora_from_indicator(ind):
    if ind < 27:
        suit, num = ind // 9, ind % 9
        if suit == 0 and num == 0:
            return 8  # 1m -> 9m (sanma cycle)
        return suit * 9 + (num + 1) % 9
    if ind < 31:
        return 27 + (ind - 27 + 1) % 4
    return 31 + (ind - 31 + 1) % 3


# ------------------------------------------------------------------
# Manifest validation (split hardening; fail closed)
# ------------------------------------------------------------------

def validate_manifest(manifest):
    """manifest: review_id -> row dict. Raises ValueError on any
    combination the pipeline does not explicitly allow, on a
    group whose members disagree on the split, or on malformed
    fields."""
    group_split = {}
    for rid, row in manifest.items():
        combo = (row["rules_tag"], row["split"])
        if combo not in ALLOWED_TAG_SPLIT:
            raise ValueError(
                f"manifest: disallowed (rules_tag, split) {combo} "
                f"for review {rid}")
        gid = row["group_id"]
        if gid in group_split and group_split[gid] != row["split"]:
            raise ValueError(
                f"manifest: group {gid} spans splits "
                f"{group_split[gid]} and {row['split']}")
        group_split[gid] = row["split"]
        int(row["honba_rate"])  # must parse


# ------------------------------------------------------------------
# Dataset construction
# ------------------------------------------------------------------

def load_pairs(labels_dir):
    """Returns (pairs, recon_bad, recon_total). One pair dict per
    decision x candidate x opponent. The reconstruction counts are
    a LABELER diagnostic over the whole corpus (all pools,
    tournament included) and are reported separately from every
    model diagnostic."""
    manifest = {}
    with open(os.path.join(labels_dir, "manifest.csv")) as f:
        for row in csv.DictReader(f):
            if row["review_id"] in manifest:
                raise ValueError(
                    f"manifest: duplicate review {row['review_id']}")
            manifest[row["review_id"]] = row
    validate_manifest(manifest)
    feats = {}
    with open(os.path.join(labels_dir, "features.jsonl")) as f:
        for line in f:
            d = json.loads(line)
            key = (d["review_id"], d["decision_id"])
            if key in feats:
                raise ValueError(f"features: duplicate key {key}")
            feats[key] = d

    pairs = []
    recon_bad = 0
    recon_total = 0
    cur_key = None
    cur_rows = []

    def flush(rows):
        nonlocal recon_bad, recon_total
        if not rows:
            return
        head = rows[0]
        key = (head["review_id"], head["decision_id"])
        f = feats[key]
        mrow = manifest[head["review_id"]]
        honba_rate = int(mrow["honba_rate"])
        if "honba_rate" in f and int(f["honba_rate"]) != honba_rate:
            raise ValueError(
                f"honba_rate disagreement at {key}: manifest "
                f"{honba_rate} vs sidecar {f['honba_rate']}")
        pub = f["pub"]
        # The discarder's closed-hand counts come from the sidecar:
        # candidate rows enumerate the hand only for non-riichi
        # decisions (a riichi discarder's sole candidate is the
        # drawn tile, while the labeler's selfCounts is the full
        # closed hand).
        self_counts = f["self"]
        row_counts = [0] * 34
        for r in rows:
            row_counts[r["tile_type"]] += 1
        if any(row_counts[t] > self_counts[t] for t in range(34)):
            raise ValueError(f"row counts exceed self counts at {key}")
        # Strict subsets are legitimate in exactly two cases: a
        # riichi discarder (only the drawn tile is a candidate) and
        # the kuikae bar after a call (the called type is excluded
        # this turn). Both are counted in the load report.
        indicators = [tile_index(n) for n in head["dora_indicators"]]
        for r in rows:
            t = r["tile_type"]
            for opp in r["opponents"]:
                validate_meld_kinds(opp["melds"], key)
                recon_total += 1
                if 4 - pub[t] - self_counts[t] != opp["unseen"]:
                    recon_bad += 1
                pairs.append({
                    "review": head["review_id"],
                    "decision": head["decision_id"],
                    "group": mrow["group_id"],
                    "split": mrow["split"],
                    "pool": mrow["rules_tag"],
                    "platform": mrow["platform"],
                    "honba_rate": honba_rate,
                    "event_index": head["event_index"],
                    "honba": head["honba"],
                    "oya": head["oya"],
                    "discarder": head["discarder"],
                    "remaining_draws": head["remaining_draws"],
                    "actual": r["actual"],
                    "tile": t,
                    "pub": pub,
                    "nuki": f["nuki"],
                    "indicators": indicators,
                    "self_counts": self_counts,
                    "opp_seat": opp["seat"],
                    "opp_draws": opp["draws"],
                    "opp_riichi": opp["riichi"],
                    "opp_melds": len(opp["melds"]),
                    "opp_open": opp_is_open(opp["melds"]),
                    "opp_river": [tile_index(n) for n in opp["river"]],
                    "opp_passed": [tile_index(n)
                                   for n in opp["passed"]],
                    "tenpai": opp["tenpai"],
                    "legal_ron": opp["legal_ron"],
                    "ron_points": opp["ron_points"],
                    "safe": opp["exactly_safe"],
                    "unseen_label": opp["unseen"],
                })

    with open(os.path.join(labels_dir, "labels.jsonl")) as fh:
        for line in fh:
            r = json.loads(line)
            key = (r["review_id"], r["decision_id"])
            if key != cur_key:
                flush(cur_rows)
                cur_rows = []
                cur_key = key
            cur_rows.append(r)
    flush(cur_rows)
    return pairs, recon_bad, recon_total


def opp_is_open(melds):
    """True iff the meld list contains a meld that opens the
    hand. `melds` is the label row's per-opponent meld list of
    {"kind", "tiles"} dicts. Ankan-only is closed (menzen);
    kakan sits in the list as a converted pon and is open;
    nukidora is not a meld and never appears here."""
    return any(m["kind"] in OPEN_MELD_KINDS for m in melds)


# ------------------------------------------------------------------
# Features (mirror of the C++ evaluator in engine/defense.cpp --
# any change here must be mirrored there and vice versa)
# ------------------------------------------------------------------

def tile_class(t):
    if t >= 27:
        return 0  # honor
    rank = t % 9 + 1
    if rank in (1, 9):
        return 1  # terminal
    if rank in (2, 8):
        return 2  # near-terminal
    return 3      # middle


def suji_info(t, river_counts):
    """(covered, partners): suji partners t-3 / t+3 within the
    pinzu/souzu suits (manzu has no sequences in sanma)."""
    suit, rank = t // 9, t % 9 + 1
    if suit not in (1, 2):
        return 0, 0
    partners = []
    if rank >= 4:
        partners.append(t - 3)
    if rank <= 6:
        partners.append(t + 3)
    covered = sum(1 for p in partners if river_counts[p] > 0)
    return covered, len(partners)


def kabe_class(t, unseen_of):
    """0 = some ryanmen/penchan shape fully open, 1 = best shape
    is one-chance, 2 = no shape possible / all blocked. Honors
    and manzu have no shapes -> 2."""
    suit, rank = t // 9, t % 9 + 1
    if suit not in (1, 2):
        return 2
    shapes = []
    if rank >= 3:
        shapes.append((t - 2, t - 1))
    if rank <= 7:
        shapes.append((t + 1, t + 2))
    if not shapes:
        return 2
    best = 2
    for a, b in shapes:
        u = min(unseen_of(a), unseen_of(b))
        state = 2 if u == 0 else (1 if u == 1 else 0)
        best = min(best, state)
    return best


def pair_features(p):
    """All features of one pair, computed once."""
    pub, selfc = p["pub"], p["self_counts"]
    unseen_of = lambda x: 4 - pub[x] - selfc[x]
    river_counts = [0] * 34
    for x in p["opp_river"]:
        river_counts[x] += 1
    cov, npart = suji_info(p["tile"], river_counts)
    return {
        "unseen": unseen_of(p["tile"]),
        "suji_covered": cov,
        "suji_partners": npart,
        "suji_class": 0 if cov == 0 else (2 if cov == npart else 1),
        "kabe": kabe_class(p["tile"], unseen_of),
        "tclass": tile_class(p["tile"]),
        "river_counts": river_counts,
    }


def pi_design(p):
    return np.array([1.0, p["remaining_draws"] / 55.0,
                     p["opp_draws"] / 19.0, float(p["opp_melds"])])


def r_design(f):
    return np.array([
        1.0,
        1.0 if f["suji_class"] == 1 else 0.0,   # suji partial
        1.0 if f["suji_class"] == 2 else 0.0,   # suji full
        1.0 if f["kabe"] == 1 else 0.0,         # one-chance
        1.0 if f["kabe"] == 2 else 0.0,         # no-chance / none
        float(f["unseen"]),                     # unseen copies
        1.0 if f["tclass"] == 1 else 0.0,       # terminal
        1.0 if f["tclass"] == 2 else 0.0,       # near-terminal
        1.0 if f["tclass"] == 3 else 0.0,       # middle
    ])  # reference: kabe open, honor


def dedup_slots(rows):
    """Collapse candidate pairs to one row per (review, decision,
    opponent) slot. All pi inputs (remaining draws, opponent
    draws, meld count, riichi, tenpai) are slot-level, so the
    rows of a slot must agree exactly; a disagreement is a data
    error and raises."""
    slots = {}
    for p in rows:
        key = (p["review"], p["decision"], p["opp_seat"])
        if key in slots:
            q = slots[key]
            if (q["tenpai"] != p["tenpai"]
                    or q["remaining_draws"] != p["remaining_draws"]
                    or q["opp_draws"] != p["opp_draws"]
                    or q["opp_melds"] != p["opp_melds"]
                    or q["opp_riichi"] != p["opp_riichi"]):
                raise ValueError(f"slot disagreement at {key}")
        else:
            slots[key] = p
    return list(slots.values())


# ------------------------------------------------------------------
# Logistic regression (L2 on non-intercept weights)
# ------------------------------------------------------------------

def fit_logistic(X, y, lam, nonneg_cols=()):
    """Returns (weights, info). Fails closed: a non-converged or
    non-finite result raises instead of silently shipping."""
    def nll(w):
        z = X @ w
        # stable log-likelihood
        ll = np.sum(y * z - np.logaddexp(0.0, z))
        pen = lam * np.sum(w[1:] ** 2)
        return -(ll - pen)

    def grad(w):
        z = X @ w
        pr = 1.0 / (1.0 + np.exp(-z))
        g = -(X.T @ (y - pr))
        g[1:] += 2.0 * lam * w[1:]
        return g

    bounds = [(None, None)] * X.shape[1]
    for c in nonneg_cols:
        bounds[c] = (0.0, None)
    res = minimize(nll, np.zeros(X.shape[1]), jac=grad,
                   method="L-BFGS-B", bounds=bounds)
    info = {"success": bool(res.success), "status": int(res.status),
            "nit": int(res.nit), "fun": float(res.fun),
            "message": str(res.message)}
    if not res.success or not np.all(np.isfinite(res.x)):
        raise RuntimeError(f"fit_logistic failed to converge: {info}")
    return res.x, info


def predict_logistic(X, w):
    z = X @ w
    return 1.0 / (1.0 + np.exp(-z))


def brier(y, pr):
    return float(np.mean((pr - y) ** 2))


def logloss(y, pr):
    pr = np.clip(pr, 1e-9, 1 - 1e-9)
    return float(-np.mean(y * np.log(pr) + (1 - y) * np.log(1 - pr)))


def smoothed_rate(n_pos, n, prior, strength=20.0):
    return (n_pos + strength * prior) / (n + strength)


def calibration_table(y, pr, bins=10):
    """Decile calibration: rows of (lo, hi, n, mean_pred, realized)."""
    order = np.argsort(pr)
    ys, ps = y[order], pr[order]
    out = []
    n = len(y)
    for b in range(bins):
        lo, hi = b * n // bins, (b + 1) * n // bins
        if hi <= lo:
            continue
        out.append({
            "bin": b, "n": int(hi - lo),
            "mean_pred": float(np.mean(ps[lo:hi])),
            "realized": float(np.mean(ys[lo:hi])),
        })
    return out


# ------------------------------------------------------------------
# Baselines
# ------------------------------------------------------------------

def fit_baseline_a(train_pairs):
    ns = [p for p in train_pairs if not p["safe"]]
    rate = sum(p["legal_ron"] for p in ns) / max(1, len(ns))
    all_rate = sum(p["legal_ron"] for p in train_pairs) / max(
        1, len(train_pairs))
    return {"c": smoothed_rate(sum(p["legal_ron"] for p in ns),
                               len(ns), all_rate)}


def pred_baseline_a(model, p):
    return 0.0 if p["safe"] else model["c"]


def _rd_band(rd):
    return 0 if rd >= 28 else (1 if rd >= 14 else 2)


def fit_baseline_b(train_pairs, pi_unit="pairs"):
    """pi_unit: "pairs" fits the pi buckets on candidate pairs
    (candidate-count weighted, the originally shipped form);
    "slots" fits them on deduplicated (decision, opponent)
    slots. The r-by-suji part is per-candidate in both forms."""
    if pi_unit == "slots":
        slot_rows = dedup_slots(
            [p for p in train_pairs if not p["opp_riichi"]])
    elif pi_unit == "pairs":
        slot_rows = [p for p in train_pairs if not p["opp_riichi"]]
    else:
        raise ValueError(f"unknown pi_unit {pi_unit}")
    marg_pi = np.mean([p["tenpai"] for p in slot_rows])
    buckets = {}
    for meld_cap in (0, 1, 2):
        for band in (0, 1, 2):
            sel = [p for p in slot_rows
                   if min(p["opp_melds"], 2) == meld_cap
                   and _rd_band(p["remaining_draws"]) == band]
            buckets[(meld_cap, band)] = smoothed_rate(
                sum(p["tenpai"] for p in sel), len(sel), marg_pi)
    ten = [p for p in train_pairs if p["tenpai"] and not p["safe"]]
    marg_r = np.mean([p["legal_ron"] for p in ten]) if ten else 0.0
    r_by_suji = {}
    for sc in (0, 1, 2):
        sel = [p for p in ten if p["_feat"]["suji_class"] == sc]
        r_by_suji[sc] = smoothed_rate(
            sum(p["legal_ron"] for p in sel), len(sel), marg_r)
    return {"pi_buckets": buckets, "r_by_suji": r_by_suji,
            "pi_unit": pi_unit}


def pred_baseline_b(model, p):
    if p["safe"]:
        return 0.0
    if p["opp_riichi"]:
        pi = 1.0
    else:
        pi = model["pi_buckets"][(min(p["opp_melds"], 2),
                                  _rd_band(p["remaining_draws"]))]
    return pi * model["r_by_suji"][p["_feat"]["suji_class"]]


# ------------------------------------------------------------------
# Ura uplift (from the logs' actual riichi rons, Majsoul ranked
# train games only)
# ------------------------------------------------------------------

def load_log_events(path):
    """The log's event list with the labeler's indexing: the
    leading review_meta record (and any blank/unparseable line)
    is NOT an event, exactly as tools/defense_labels.cpp builds
    its events array. Label event_index values index THIS list."""
    events = []
    with open(path) as f:
        for line in f:
            line = line.strip()
            if not line:
                continue
            try:
                e = json.loads(line)
            except json.JSONDecodeError:
                continue
            if e.get("type") == "review_meta":
                continue
            events.append(e)
    return events


def scan_actual_payment(events, p):
    """The discarder's realized payment for the actual ron of
    pair p, or None if the ron window closes without p's
    opponent winning. The scan is anchored explicitly at the
    labeler's event_index: that event must BE the dahai that
    opened the decision (same actor, same tile) -- a misalignment
    raises instead of silently scanning the wrong window."""
    i0 = p["event_index"]
    if i0 < 0 or i0 >= len(events):
        raise ValueError(
            f"event_index {i0} out of range for review {p['review']}")
    e0 = events[i0]
    if (e0.get("type") != "dahai"
            or e0.get("actor") != p["discarder"]
            or tile_index(e0.get("pai", "")) != p["tile"]):
        raise ValueError(
            f"event_index anchor mismatch for review {p['review']} "
            f"decision {p['decision']}: expected the discarder's "
            f"dahai of tile {p['tile']}, got {e0.get('type')} "
            f"actor={e0.get('actor')} pai={e0.get('pai')}")
    i = i0 + 1
    while i < len(events) and i <= i0 + 10:
        e = events[i]
        if e["type"] == "hora":
            if (e.get("actor") == p["opp_seat"]
                    and e.get("target") == p["discarder"]):
                return -e["deltas"][p["discarder"]]
            i += 1
            continue
        if e["type"] in ("reach", "reach_accepted", "dora"):
            i += 1
            continue
        break
    return None


def ura_uplift(pool_pairs, logs_dir):
    """Ratio-of-sums ura uplift over actual riichi rons in the
    given pool (Majsoul ranked train pairs).

    Estimand (closure fix 1): BOTH sides are honba-stripped with
    each log's own honba rate -- the realized payment minus
    rate*honba over the label payment minus rate*honba -- so rho
    estimates the ura multiplier of the BASE payment, which is
    what the payment table stores (inference re-adds the honba
    charge). The honba-included ratio is recorded alongside for
    comparison. The non-riichi control, computed identically,
    must come out exactly 1.000 (the labeler's delta
    interpretation is exact there); anything else raises.

    Returns (rho, detail). Fails closed on empty/degenerate
    input."""
    reviews = sorted({p["review"] for p in pool_pairs})
    events = {}
    for rev in reviews:
        events[rev] = load_log_events(
            os.path.join(logs_dir, rev + ".jsonl"))

    out = {}
    for label, want_riichi in (("riichi", True), ("non_riichi", False)):
        ratios_base = []
        sum_paid = sum_label = 0.0          # honba included
        sum_paid_b = sum_label_b = 0.0      # honba stripped
        n_unmatched = 0
        excluded = 0
        per_dealer = {True: [0.0, 0.0, 0], False: [0.0, 0.0, 0]}
        for p in pool_pairs:
            if not (p["actual"] and p["legal_ron"]
                    and p["opp_riichi"] == want_riichi
                    and p["ron_points"] > 0):
                continue
            paid = scan_actual_payment(events[p["review"]], p)
            if paid is None:
                n_unmatched += 1
                continue
            h = p["honba_rate"] * p["honba"]
            paid_b = paid - h
            label_b = p["ron_points"] - h
            if paid_b <= 0 or label_b <= 0:
                excluded += 1
                continue
            ratios_base.append(paid_b / label_b)
            sum_paid += paid
            sum_label += p["ron_points"]
            sum_paid_b += paid_b
            sum_label_b += label_b
            d = per_dealer[p["opp_seat"] == p["oya"]]
            d[0] += paid_b
            d[1] += label_b
            d[2] += 1
        n = len(ratios_base)
        entry = {
            "n": n,
            "n_unmatched": n_unmatched,
            "n_excluded_nonpositive_base": excluded,
            "sum_paid_honba_included": sum_paid,
            "sum_label_honba_included": sum_label,
            "sum_paid_base": sum_paid_b,
            "sum_label_base": sum_label_b,
            "sum_ratio_honba_included":
                (sum_paid / sum_label) if sum_label else None,
            "mean_ratio_base":
                float(np.mean(ratios_base)) if n else None,
            "median_ratio_base":
                float(np.median(ratios_base)) if n else None,
            "sum_ratio_base":
                (sum_paid_b / sum_label_b) if sum_label_b > 0 else None,
            "dealer": {"n": per_dealer[True][2],
                       "sum_ratio_base": (per_dealer[True][0]
                                          / per_dealer[True][1])
                       if per_dealer[True][1] > 0 else None},
            "child": {"n": per_dealer[False][2],
                      "sum_ratio_base": (per_dealer[False][0]
                                         / per_dealer[False][1])
                      if per_dealer[False][1] > 0 else None},
        }
        out[label] = entry

    ctrl = out["non_riichi"]["sum_ratio_base"]
    if ctrl is None or abs(ctrl - 1.0) > 1e-9:
        raise RuntimeError(
            f"ura control (non-riichi, honba-stripped) must be "
            f"exactly 1.000, got {ctrl}")
    rho = out["riichi"]["sum_ratio_base"]
    if rho is None or not math.isfinite(rho) or out["riichi"]["n"] == 0:
        raise RuntimeError("ura uplift undefined: no usable riichi "
                           "rons in the pool")
    return rho, out


# ------------------------------------------------------------------
# Payment model
# ------------------------------------------------------------------

def public_dora_count(p):
    dora_types = {dora_from_indicator(i) for i in p["indicators"]}
    n = sum(p["pub"][t] for t in dora_types)
    n += sum(p["nuki"])  # flat nukidora, one per nukied North
    return n


def opp_state(p):
    """Payment state: riichi first, then TRUE openness (meld
    kinds). An ankan-only opponent is state 0 (dama/menzen);
    nukidora never opens. Mirrors paymentStateOf() in
    engine/defense.cpp."""
    if p["opp_riichi"]:
        return 2
    return 1 if p["opp_open"] else 0


def fit_payment(pool_pairs, rho, k=10.0):
    pos = [p for p in pool_pairs if p["legal_ron"]]
    for p in pos:
        p["_pay_base"] = p["ron_points"] - p["honba_rate"] * p["honba"]
        p["_pay_dealer"] = 1 if p["opp_seat"] == p["oya"] else 0
        p["_pay_band"] = min(public_dora_count(p), 2)
    glob = float(np.mean([p["_pay_base"] for p in pos]))
    parent = {}
    for d in (0, 1):
        for s in (0, 1, 2):
            sel = [p["_pay_base"] for p in pos
                   if p["_pay_dealer"] == d and opp_state(p) == s]
            parent[(d, s)] = ((sum(sel) + k * glob)
                              / (len(sel) + k) if sel else glob)
    table = np.zeros((2, 3, 3))
    counts = {}
    for d in (0, 1):
        for s in (0, 1, 2):
            for b in (0, 1, 2):
                sel = [p["_pay_base"] for p in pos
                       if p["_pay_dealer"] == d and opp_state(p) == s
                       and p["_pay_band"] == b]
                counts[(d, s, b)] = len(sel)
                m = (sum(sel) + k * parent[(d, s)]) / (len(sel) + k)
                if s == 2:
                    m *= rho
                table[d, s, b] = m
    return table, counts, glob, parent


def payment_validation(valid_pairs, table, rho, logs_dir):
    """Closure-2 (GPT reaudit 7.3): score the FROZEN payment
    table on the ranked validation games. Nothing is refitted
    or tuned here; `table` and `rho` are taken as given (in the
    --extend-results path they come from the committed results
    JSON, byte for byte the shipped model).

    (a) Positive legal-ron pairs: predicted BASE -- the table's
        riichi rows divided back by rho, because the uplift is
        not part of the base estimand -- vs the label base
        (ron_points - honba_rate * honba). The realized side is
        honba-stripped; the predicted side carries no honba.
    (b) Actual rons: predicted payment WITH the ura uplift
        (the table as shipped) plus the honba charge at the
        log's own rate, vs the discarder's realized payment
        from the log's hora deltas. The discarder's delta
        excludes kyotaku (the discarder never pays the pool),
        and so does the prediction. Pairs whose opponent did
        not actually ron this discard (a pass, or the other
        opponent ronned) are unmatched and excluded.
    Cells are (dealer, state); thin cells keep their n and are
    reported as-is."""
    def cell():
        return {"n": 0, "sum_pred": 0.0, "sum_real": 0.0,
                "sum_abs": 0.0}

    def add(c, pred, real):
        c["n"] += 1
        c["sum_pred"] += pred
        c["sum_real"] += real
        c["sum_abs"] += abs(pred - real)

    def finish(c):
        n = c["n"]
        return {"n": n,
                "pred_mean": (c["sum_pred"] / n) if n else None,
                "realized_mean": (c["sum_real"] / n) if n else None,
                "mae": (c["sum_abs"] / n) if n else None}

    def summarize(cells, overall):
        return {"overall": finish(overall),
                "cells": {f"{d},{s}": finish(cells[(d, s)])
                          for d in (0, 1) for s in (0, 1, 2)}}

    # (a) positive legal-ron pairs, base estimand.
    cells = {(d, s): cell() for d in (0, 1) for s in (0, 1, 2)}
    overall = cell()
    for p in valid_pairs:
        if not p["legal_ron"]:
            continue
        d = 1 if p["opp_seat"] == p["oya"] else 0
        s = opp_state(p)
        b = min(public_dora_count(p), 2)
        pred = float(table[d][s][b])
        if s == 2:
            pred /= rho
        real = p["ron_points"] - p["honba_rate"] * p["honba"]
        add(cells[(d, s)], pred, real)
        add(overall, pred, real)
    pairs_base = summarize(cells, overall)

    # (b) actual rons, uplifted estimand.
    cells = {(d, s): cell() for d in (0, 1) for s in (0, 1, 2)}
    overall = cell()
    cand = [p for p in valid_pairs
            if p["actual"] and p["legal_ron"]]
    events = {}
    for rev in sorted({p["review"] for p in cand}):
        events[rev] = load_log_events(
            os.path.join(logs_dir, rev + ".jsonl"))
    n_unmatched = 0
    for p in cand:
        paid = scan_actual_payment(events[p["review"]], p)
        if paid is None:
            n_unmatched += 1
            continue
        d = 1 if p["opp_seat"] == p["oya"] else 0
        s = opp_state(p)
        b = min(public_dora_count(p), 2)
        pred = float(table[d][s][b]) + p["honba_rate"] * p["honba"]
        add(cells[(d, s)], pred, paid)
        add(overall, pred, paid)
    actual_rons = summarize(cells, overall)
    actual_rons["n_unmatched"] = n_unmatched

    n_games = len({p["review"] for p in valid_pairs})
    return {"scope": f"ranked validation split ({n_games} games); "
                     "frozen table and rho, no refitting or tuning",
            "pairs_base": pairs_base,
            "actual_rons": actual_rons}


# ------------------------------------------------------------------
# Main pipeline
# ------------------------------------------------------------------

def evaluate_probs(pairs, prob_fn):
    y = np.array([p["legal_ron"] for p in pairs], dtype=float)
    pr = np.array([prob_fn(p) for p in pairs])
    return y, pr


def stage_metrics(pairs, pi_fn, r_fn):
    """pi / r stage metrics. pi is reported on BOTH units: the
    unique (decision, opponent) slots (its honest sample unit)
    and the candidate pairs (candidate-count weighted)."""
    nr_pairs = [p for p in pairs if not p["opp_riichi"]]
    slots = dedup_slots(nr_pairs)
    out = {}
    for name, rows in (("pi_slots", slots), ("pi_pairs", nr_pairs)):
        y = np.array([p["tenpai"] for p in rows], dtype=float)
        pr = np.array([pi_fn(p) for p in rows])
        out[name] = {"n": len(rows), "brier": brier(y, pr),
                     "logloss": logloss(y, pr),
                     "calibration": calibration_table(y, pr)}
    ten = [p for p in pairs if p["tenpai"] and not p["safe"]]
    y_r = np.array([p["legal_ron"] for p in ten], dtype=float)
    pr_r = np.array([r_fn(p) for p in ten])
    out["r"] = {"n": len(ten), "brier": brier(y_r, pr_r),
                "logloss": logloss(y_r, pr_r),
                "calibration": calibration_table(y_r, pr_r)}
    return out


PI_MASK = lambda p: not p["opp_riichi"]
R_MASK = lambda p: p["tenpai"] and not p["safe"]


def select_bb_emit(adopted, fitted_pi_unit, bb_pairs, bb_slots):
    """The single production rule for which baseline-B form is
    emitted (closure-2 emitter fix; closure-3: shared verbatim
    by compute_results and the fallback-emitter selftests, so
    the tests exercise THIS selection and not a copy of it).
    A winning B form is emitted as-is; only when the fitted
    model wins does the diagnostic B follow the fitted model's
    pi unit."""
    if adopted == "baseline_b_pairs":
        return bb_pairs
    if adopted == "baseline_b_slots":
        return bb_slots
    return bb_slots if fitted_pi_unit == "slots" else bb_pairs


def compute_results(pairs, logs_dir):
    """The whole fit, pure over the loaded pairs (plus the logs
    for the ura scan). Returns (results, emit_stash)."""
    for p in pairs:
        p["_feat"] = pair_features(p)

    results = {}
    convergence = {}

    train = [p for p in pairs if p["split"] == "train"]
    gold = [p for p in pairs if p["split"] == "auxiliary"]
    valid = [p for p in pairs if p["split"] == "validation"]
    train_ms = [p for p in train if p["platform"] == MAJSOUL]

    # ---- pool composition (the record the doc is generated from)
    def pool_record(rows):
        games = {}
        for p in rows:
            games.setdefault(p["review"], p["platform"])
        by_platform = defaultdict(int)
        for plat in games.values():
            by_platform[plat] += 1
        return {
            "games": len(games),
            "games_by_platform": dict(by_platform),
            "decisions": len({(p["review"], p["decision"])
                              for p in rows}),
            "pairs": len(rows),
        }
    results["pool_composition"] = {
        "train": pool_record(train),
        "train_majsoul_only": pool_record(train_ms),
        "validation": pool_record(valid),
        "gold_auxiliary": pool_record(gold),
        "tournament_excluded": pool_record(
            [p for p in pairs if p["split"] == "excluded"]),
    }
    results["pool_sizes"] = {
        "train_pairs": len(train), "gold_pairs": len(gold),
        "validation_pairs": len(valid),
        "train_games": len({p["review"] for p in train}),
        "validation_games": len({p["review"] for p in valid}),
    }

    # ---- label invariants over the MODEL pools (ranked +
    # ranked-gold; tournament rows feed no model diagnostic) ----
    model_pairs = [p for p in pairs
                   if p["pool"] in ("ranked", "ranked-gold")]
    inv = {
        "safe_and_legal_ron": sum(
            1 for p in model_pairs if p["safe"] and p["legal_ron"]),
        "legal_ron_and_not_tenpai": sum(
            1 for p in model_pairs
            if p["legal_ron"] and not p["tenpai"]),
        "riichi_and_not_tenpai": sum(
            1 for p in model_pairs
            if p["opp_riichi"] and not p["tenpai"]),
    }
    if any(inv.values()):
        raise RuntimeError(f"label invariants violated: {inv}")
    results["invariants"] = inv

    # ---- grouped (by group_id) 5-fold CV on the 26-game train
    # pool; lambdas are then reused for every pool variant, as in
    # the original fit ------------------------------------------
    groups = sorted({p["group"] for p in train})
    fold_of = {g: i % 5 for i, g in enumerate(groups)}
    lam_grid = [0.3, 1.0, 3.0, 10.0, 30.0, 100.0, 300.0]

    def cv_lambda(rows, design_fn, y_fn):
        best = None
        for lam in lam_grid:
            lls = []
            for fold in range(5):
                tr = [p for p in rows
                      if fold_of[p["group"]] != fold]
                te = [p for p in rows
                      if fold_of[p["group"]] == fold]
                if not tr or not te:
                    continue
                X = np.array([design_fn(p) for p in tr])
                y = np.array([y_fn(p) for p in tr], dtype=float)
                w, _info = fit_logistic(X, y, lam)
                Xt = np.array([design_fn(p) for p in te])
                yt = np.array([y_fn(p) for p in te], dtype=float)
                lls.append(logloss(yt, predict_logistic(Xt, w)))
            m = float(np.mean(lls))
            if best is None or m < best[1]:
                best = (lam, m)
        return best

    train_pi_pairs = [p for p in train if PI_MASK(p)]
    train_pi_slots = dedup_slots(train_pi_pairs)
    train_r_rows = [p for p in train if R_MASK(p)]
    lam_pi_pairs = cv_lambda(train_pi_pairs, pi_design,
                             lambda p: float(p["tenpai"]))
    lam_pi_slots = cv_lambda(train_pi_slots, pi_design,
                             lambda p: float(p["tenpai"]))
    lam_r = cv_lambda(train_r_rows,
                      lambda p: r_design(p["_feat"]),
                      lambda p: float(p["legal_ron"]))
    results["cv"] = {"lambda_pi_pairs": lam_pi_pairs,
                     "lambda_pi_slots": lam_pi_slots,
                     "lambda_r": lam_r}
    results["pi_units"] = {
        "train_weighted_pairs": len(train_pi_pairs),
        "train_unique_slots": len(train_pi_slots),
        "train_r_pairs": len(train_r_rows),
        "validation_weighted_pairs":
            len([p for p in valid if PI_MASK(p)]),
        "validation_unique_slots":
            len(dedup_slots([p for p in valid if PI_MASK(p)])),
    }
    print("CV lambda pi(pairs):", lam_pi_pairs,
          " pi(slots):", lam_pi_slots, " r:", lam_r)

    # ---- fit helpers ----------------------------------------------
    def fit_pi_on(pool, weighting):
        rows = [p for p in pool if PI_MASK(p)]
        if weighting == "slots":
            rows = dedup_slots(rows)
            lam = lam_pi_slots[0]
        else:
            lam = lam_pi_pairs[0]
        X = np.array([pi_design(p) for p in rows])
        y = np.array([p["tenpai"] for p in rows], dtype=float)
        w, info = fit_logistic(X, y, lam)
        return w, info

    def fit_r_on(pool):
        rows = [p for p in pool if R_MASK(p)]
        X = np.array([r_design(p["_feat"]) for p in rows])
        y = np.array([p["legal_ron"] for p in rows], dtype=float)
        w, info = fit_logistic(X, y, lam_r[0])
        mono_fixed = False
        if w[5] < 0:  # unseen coefficient must not be negative
            w, info = fit_logistic(X, y, lam_r[0],
                                   nonneg_cols=(5,))
            mono_fixed = True
        return w, mono_fixed, info

    def make_prob_fns(w_pi, w_r):
        def pi_fn(p):
            if p["opp_riichi"]:
                return 1.0
            return float(predict_logistic(
                pi_design(p).reshape(1, -1), w_pi)[0])

        def r_fn(p):
            return float(predict_logistic(
                r_design(p["_feat"]).reshape(1, -1), w_r)[0])

        def p_fn(p):
            if p["safe"]:
                return 0.0
            return pi_fn(p) * r_fn(p)

        return pi_fn, r_fn, p_fn

    def variant_metrics(w_pi, w_r):
        pi_fn, r_fn, p_fn = make_prob_fns(w_pi, w_r)
        yv, prv = evaluate_probs(valid, p_fn)
        return {"brier": brier(yv, prv), "logloss": logloss(yv, prv),
                "calibration": calibration_table(yv, prv)}

    variants = {}

    def add_fitted_variant(name, pool, weighting):
        w_pi, info_pi = fit_pi_on(pool, weighting)
        w_r, mono, info_r = fit_r_on(pool)
        variants[name] = {
            "w_pi": w_pi, "w_r": w_r, "mono_fixed": mono,
            "pi_unit": weighting,
            "validation_p": variant_metrics(w_pi, w_r),
        }
        convergence[name] = {"pi": info_pi, "r": info_r}
        m = variants[name]["validation_p"]
        print(name, "validation p: brier", m["brier"],
              "logloss", m["logloss"])
        return variants[name]

    # Step 1: pi unit on the 26-game pool, r held identical.
    w_r_train, mono_train, info_r_train = fit_r_on(train)
    for weighting, vname in (("pairs", "fitted_pairs26"),
                             ("slots", "fitted_slots26")):
        w_pi, info_pi = fit_pi_on(train, weighting)
        variants[vname] = {
            "w_pi": w_pi, "w_r": w_r_train,
            "mono_fixed": mono_train, "pi_unit": weighting,
            "validation_p": variant_metrics(w_pi, w_r_train),
        }
        convergence[vname] = {"pi": info_pi, "r": info_r_train}
        m = variants[vname]["validation_p"]
        print(vname, "validation p: brier", m["brier"],
              "logloss", m["logloss"])

    def both_better(a, b):
        return (a["brier"] < b["brier"]
                and a["logloss"] < b["logloss"])

    pi_unit = ("slots"
               if both_better(variants["fitted_slots26"]
                              ["validation_p"],
                              variants["fitted_pairs26"]
                              ["validation_p"])
               else "pairs")
    fitted26_name = ("fitted_slots26" if pi_unit == "slots"
                     else "fitted_pairs26")
    results["pi_unit_decision"] = {
        "adopted_unit": pi_unit,
        "pairs26": variants["fitted_pairs26"]["validation_p"],
        "slots26": variants["fitted_slots26"]["validation_p"],
        "rule": "deduped pi adopted iff it beats pair-weighted pi "
                "on BOTH combined-p validation metrics; otherwise "
                "the shipped pair weighting stays (incumbent)",
    }
    print("pi unit adopted:", pi_unit)

    # Step 2: pool sensitivity, same pi unit. Switch to the
    # Majsoul-only 24 iff it beats the 26-game fit on BOTH
    # metrics by > 0.5% relative each (pre-registered).
    fitted24_name = "fitted_majsoul24"
    add_fitted_variant(fitted24_name, train_ms, pi_unit)
    m26 = variants[fitted26_name]["validation_p"]
    m24 = variants[fitted24_name]["validation_p"]
    rel_b = (m26["brier"] - m24["brier"]) / m26["brier"]
    rel_l = (m26["logloss"] - m24["logloss"]) / m26["logloss"]
    pool_switched = rel_b > 0.005 and rel_l > 0.005
    danger_pool = train_ms if pool_switched else train
    danger_pool_name = ("majsoul24" if pool_switched else "ranked26")
    fitted_pool_name = (fitted24_name if pool_switched
                        else fitted26_name)
    results["pool_sensitivity"] = {
        "switched_to_majsoul24": bool(pool_switched),
        "rel_brier_improvement": rel_b,
        "rel_logloss_improvement": rel_l,
        "rule": "switch iff BOTH metrics improve by > 0.5% "
                "relative; otherwise keep the 26-game pool",
        "majsoul24": m24, "ranked26": m26,
    }
    print("danger pool:", danger_pool_name,
          "(rel improvements brier %.4f logloss %.4f)" % (rel_b, rel_l))

    # Step 3: gold re-evaluated on the final danger form.
    gold_name = "fitted_final_plus_gold"
    add_fitted_variant(gold_name, danger_pool + gold, pi_unit)
    gold_helps = both_better(variants[gold_name]["validation_p"],
                             variants[fitted_pool_name]
                             ["validation_p"])
    adopted_pool = danger_pool + gold if gold_helps else danger_pool
    adopted_pool_desc = (danger_pool_name
                         + ("+gold" if gold_helps else ""))
    fitted_name = gold_name if gold_helps else fitted_pool_name
    results["gold_decision"] = {
        "gold_helps": bool(gold_helps),
        "adopted_pool": adopted_pool_desc,
        "final_pool_p": variants[fitted_pool_name]["validation_p"],
        "final_plus_gold_p": variants[gold_name]["validation_p"],
    }
    print("gold helps:", gold_helps, "| fitted variant:", fitted_name)

    # Step 4: baselines on the adopted pool; the gate must beat
    # baseline A and BOTH baseline-B pi forms.
    ba = fit_baseline_a(adopted_pool)
    bb_pairs = fit_baseline_b(adopted_pool, "pairs")
    bb_slots = fit_baseline_b(adopted_pool, "slots")
    base_metrics = {}
    for name, fn in (
            ("baseline_a", lambda p: pred_baseline_a(ba, p)),
            ("baseline_b_pairs",
             lambda p: pred_baseline_b(bb_pairs, p)),
            ("baseline_b_slots",
             lambda p: pred_baseline_b(bb_slots, p))):
        yv, prv = evaluate_probs(valid, fn)
        base_metrics[name] = {"brier": brier(yv, prv),
                              "logloss": logloss(yv, prv),
                              "calibration":
                                  calibration_table(yv, prv)}
        print(name, "validation p: brier", base_metrics[name]["brier"],
              "logloss", base_metrics[name]["logloss"])
    fm = variants[fitted_name]["validation_p"]
    beats_all = (both_better(fm, base_metrics["baseline_a"])
                 and both_better(fm, base_metrics["baseline_b_pairs"])
                 and both_better(fm, base_metrics["baseline_b_slots"]))
    adopted = fitted_name
    if not beats_all:
        cand = sorted(base_metrics.items(),
                      key=lambda kv: kv[1]["logloss"])
        adopted = cand[0][0]
    results["adoption"] = {
        "fitted_beats_both_baselines": bool(beats_all),
        "adopted_model": adopted,
        "fitted_variant": fitted_name,
        "adopted_pool": adopted_pool_desc,
        "pi_unit": pi_unit,
        "baselines": base_metrics,
    }
    print("adopted:", adopted)

    # ---- stage + actual-only metrics for the adopted model ------
    if adopted in variants:
        pi_fn, r_fn, p_fn = make_prob_fns(variants[adopted]["w_pi"],
                                          variants[adopted]["w_r"])
    elif adopted == "baseline_b_pairs":
        p_fn = lambda p: pred_baseline_b(bb_pairs, p)
        pi_fn = lambda p: 1.0 if p["opp_riichi"] else \
            bb_pairs["pi_buckets"][(min(p["opp_melds"], 2),
                                    _rd_band(p["remaining_draws"]))]
        r_fn = lambda p: bb_pairs["r_by_suji"][p["_feat"]["suji_class"]]
    elif adopted == "baseline_b_slots":
        p_fn = lambda p: pred_baseline_b(bb_slots, p)
        pi_fn = lambda p: 1.0 if p["opp_riichi"] else \
            bb_slots["pi_buckets"][(min(p["opp_melds"], 2),
                                    _rd_band(p["remaining_draws"]))]
        r_fn = lambda p: bb_slots["r_by_suji"][p["_feat"]["suji_class"]]
    else:
        p_fn = lambda p: pred_baseline_a(ba, p)
        pi_fn = lambda p: 1.0
        r_fn = lambda p: ba["c"]
    results["validation_stages_adopted"] = stage_metrics(
        valid, pi_fn, r_fn)
    va = [p for p in valid if p["actual"]]
    ya, pra = evaluate_probs(va, p_fn)
    results["validation_actual_only"] = {
        "n": len(va), "brier": brier(ya, pra),
        "logloss": logloss(ya, pra)}
    results["validation_actual_only_all"] = {}
    for name, v in variants.items():
        _, _, pf = make_prob_fns(v["w_pi"], v["w_r"])
        yy, pp = evaluate_probs(va, pf)
        results["validation_actual_only_all"][name] = {
            "brier": brier(yy, pp), "logloss": logloss(yy, pp)}
    for name, fn in (
            ("baseline_a", lambda p: pred_baseline_a(ba, p)),
            ("baseline_b_pairs",
             lambda p: pred_baseline_b(bb_pairs, p)),
            ("baseline_b_slots",
             lambda p: pred_baseline_b(bb_slots, p))):
        yy, pp = evaluate_probs(va, fn)
        results["validation_actual_only_all"][name] = {
            "brier": brier(yy, pp), "logloss": logloss(yy, pp)}

    # ---- ura + payment: Majsoul ranked train ONLY, regardless
    # of the danger-pool / gold outcomes (rules certainty) -------
    rho, ura_detail = ura_uplift(train_ms, logs_dir)
    results["ura"] = {"rho": rho, "detail": ura_detail,
                      "pool": "Majsoul-confirmed ranked train "
                              "games only"}
    print("ura rho (honba-stripped, Majsoul train):", rho)

    table, counts, glob, parent = fit_payment(train_ms, rho)
    results["payment"] = {
        "global_mean_base": glob,
        "bucket_counts": {str(k): v for k, v in counts.items()},
        "table_base_plus_ura": table.tolist(),
        "pool": "Majsoul-confirmed ranked train games only",
        "pool_games": len({p["review"] for p in train_ms}),
        "n_positive_pairs": int(sum(counts.values())),
    }

    # ---- payment validation: the frozen table scored on the
    # validation games (closure-2; no refitting) ---------------
    results["payment_validation"] = payment_validation(
        valid, table, rho, logs_dir)
    pv = results["payment_validation"]
    print("payment validation (a) pairs base: n",
          pv["pairs_base"]["overall"]["n"], "mae",
          pv["pairs_base"]["overall"]["mae"],
          "| (b) actual rons: n",
          pv["actual_rons"]["overall"]["n"], "mae",
          pv["actual_rons"]["overall"]["mae"])

    # ---- fitted weights of the adopted-pool fitted model --------
    fw = variants[fitted_name]
    results["fitted_weights"] = {
        "pool": adopted_pool_desc,
        "pi_unit": pi_unit,
        "w_pi": [float(x) for x in fw["w_pi"]],
        "w_r": [float(x) for x in fw["w_r"]],
        "baseline_a_c": ba["c"],
        "baseline_b_pairs_pi_buckets":
            {str(k): v for k, v in bb_pairs["pi_buckets"].items()},
        "baseline_b_pairs_r_by_suji":
            {str(k): v for k, v in bb_pairs["r_by_suji"].items()},
        "baseline_b_slots_pi_buckets":
            {str(k): v for k, v in bb_slots["pi_buckets"].items()},
        "baseline_b_slots_r_by_suji":
            {str(k): v for k, v in bb_slots["r_by_suji"].items()},
    }
    results["convergence"] = convergence

    # riichi => tenpai sanity over the ranked pools (model
    # diagnostic; tournament rows excluded).
    rslots = [p for p in pairs if p["opp_riichi"]
              and p["pool"] in ("ranked", "ranked-gold")]
    results["riichi_tenpai_rate"] = float(
        np.mean([p["tenpai"] for p in rslots]))

    results["variants"] = {}
    for name, v in variants.items():
        results["variants"][name] = {
            "validation_p": v["validation_p"],
            "mono_fixed": v["mono_fixed"],
            "pi_unit": v["pi_unit"],
        }

    # Closure-2 (Codex reverify + GPT reaudit 7.2): EVERY
    # generated artifact is driven by the selections recorded
    # above, never re-derived from a related-but-different key.
    # The emitted baseline B is the form the gate adopted when a
    # B form wins; only when the fitted model wins does the
    # diagnostic B follow the fitted model's pi unit. The fitted
    # diagnostic weights are the recorded fitted variant's
    # (fitted_name), whose pi unit also fixes the emitted lambda.
    bb_emit = select_bb_emit(adopted, pi_unit, bb_pairs, bb_slots)
    fitted_unit = variants[fitted_name]["pi_unit"]
    emit = {
        "adopted": adopted, "fitted_name": fitted_name,
        "variants": variants, "ba": ba,
        "bb": bb_emit, "payment_table": table, "rho": rho,
        "lam_pi": (lam_pi_slots[0] if fitted_unit == "slots"
                   else lam_pi_pairs[0]),
        "lam_r": lam_r[0],
        "adopted_pool_desc": adopted_pool_desc,
        "pi_unit": pi_unit,
        "pairs": pairs,
        "make_prob_fns": make_prob_fns,
    }
    return results, emit


def main():
    pairs, recon_bad, recon_total = load_pairs(LABELS_DIR)
    print(f"pairs: {len(pairs)}, unseen reconstruction mismatches: "
          f"{recon_bad} / {recon_total}")
    assert recon_bad == 0, "unseen reconstruction failed"
    results, emit = compute_results(pairs, LOGS_DIR)
    results["labeler_diagnostics"] = {
        "reconstruction": {"mismatches": recon_bad,
                           "checked": recon_total},
        "scope": "corpus-wide labeler check over ALL pools "
                 "(tournament included); a labeler diagnostic, "
                 "not a model diagnostic",
    }
    with open(os.path.join(REPO, "tools",
                           "defense-phase3-results.json"), "w") as f:
        json.dump(results, f, indent=1, default=float)
    print("results written")
    emit_params(emit)
    emit_fixtures(emit)
    emit_payment_fixtures(emit)
    splice_doc(results)
    return results


def extend_results():
    """--extend-results: score the COMMITTED (frozen) payment
    table on the validation split and add the payment_validation
    section to the results JSON + doc, WITHOUT refitting
    anything. The table and rho are read from the committed
    results JSON, so every previously recorded number stays
    byte-identical; only the new section is added. (A full
    main() run computes the same section from its fresh fit;
    the two paths share payment_validation().)"""
    path = os.path.join(REPO, "tools",
                        "defense-phase3-results.json")
    with open(path) as f:
        results = json.load(f)
    pairs, recon_bad, recon_total = load_pairs(LABELS_DIR)
    assert recon_bad == 0, "unseen reconstruction failed"
    valid = [p for p in pairs if p["split"] == "validation"]
    table = results["payment"]["table_base_plus_ura"]
    rho = results["ura"]["rho"]
    pval = payment_validation(valid, table, rho, LOGS_DIR)
    out = {}
    for k, v in results.items():
        if k == "payment_validation":
            # Skip a stale block from a previous extend run:
            # the fresh evaluation is inserted after "payment"
            # below and must not be overwritten by the copy.
            continue
        out[k] = v
        if k == "payment":
            out["payment_validation"] = pval
    if "payment_validation" not in out:
        out["payment_validation"] = pval
    with open(path, "w") as f:
        json.dump(out, f, indent=1, default=float)
    print("results extended with payment_validation")
    emit_payment_fixtures({"payment_table": table})
    splice_doc(out)
    return out


# ------------------------------------------------------------------
# Emitters: engine/defense_params.h + tests/defense_model_fixtures.h
# ------------------------------------------------------------------

def _fmt(x):
    return repr(float(x))


def emit_params(emit, out_path=None):
    adopted = emit["adopted"]
    kind = {"baseline_b_pairs": "BaselineB",
            "baseline_b_slots": "BaselineB",
            "baseline_a": "BaselineA"}.get(adopted, "FittedLogistic")
    pool_desc = emit["adopted_pool_desc"]
    # The emitted pi/r weights are those of the RECORDED fitted
    # variant (emit["fitted_name"] -- the adopted pool's fitted
    # model, the same one results["fitted_weights"] records);
    # the fallback baselines ship alongside, and when a baseline
    # is adopted, kind selects it in the C++ evaluator. (The
    # pre-closure-2 code re-picked the min-logloss fitted
    # variant here, which could disagree with the JSON.)
    fitted_name = emit["fitted_name"]
    w_pi = emit["variants"][fitted_name]["w_pi"]
    w_r = emit["variants"][fitted_name]["w_r"]
    ba, bb = emit["ba"], emit["bb"]
    table = emit["payment_table"]
    lines = []
    lines.append("#pragma once")
    lines.append("")
    lines.append("// GENERATED by tools/fit_defense.py (defense D1 "
                 "phase 3) -- do not edit by hand. Regenerate with:")
    lines.append("//   python3 tools/fit_defense.py")
    lines.append("// Fit pool: %s (adopted model: %s; pi unit: %s)."
                 % (pool_desc, adopted, emit["pi_unit"]))
    lines.append("// Full record:")
    lines.append("// docs/defense-phase3-model-2026-12-09.md and")
    lines.append("// tools/defense-phase3-results.json.")
    lines.append("")
    lines.append("namespace sanma {")
    lines.append("")
    lines.append("enum class DefenseModelKind { FittedLogistic, "
                 "BaselineB, BaselineA };")
    lines.append("inline constexpr DefenseModelKind kDefenseModelKind =")
    lines.append("    DefenseModelKind::%s;" % kind)
    lines.append("")
    lines.append("// pi (tenpai) logistic weights for features")
    lines.append("// [1, remainingDraws/55, oppDraws/19, oppMelds];")
    lines.append("// lambda = %s (grouped 5-fold CV)." % emit["lam_pi"])
    lines.append("inline constexpr double kDefensePiWeights[4] = {")
    lines.append("    " + ", ".join(_fmt(x) for x in w_pi) + "};")
    lines.append("// r (ron | tenpai) logistic weights for features")
    lines.append("// [1, sujiPartial, sujiFull, kabeOneChance,")
    lines.append("//  kabeNoChance, unseen, terminal, nearTerminal,")
    lines.append("//  middle] (reference: kabe open, honor);")
    lines.append("// lambda = %s (grouped 5-fold CV)." % emit["lam_r"])
    lines.append("inline constexpr double kDefenseRWeights[9] = {")
    lines.append("    " + ", ".join(_fmt(x) for x in w_r) + "};")
    lines.append("")
    lines.append("// Baseline A: single smoothed rate for non-safe "
                 "pairs.")
    lines.append("inline constexpr double kDefenseBaselineAC = %s;"
                 % _fmt(ba["c"]))
    lines.append("// Baseline B: pi buckets [meldCap 0/1/2+][rd band "
                 ">=28 / 14-27 / <14],")
    lines.append("// r by suji class [none, partial, full]. Its pi "
                 "buckets are")
    lines.append("// fitted on the %s unit, matching the adopted "
                 "model." % bb["pi_unit"])
    lines.append("inline constexpr double kDefenseBaselineBPi[3][3] = {")
    for mc in range(3):
        row = ", ".join(_fmt(bb["pi_buckets"][(mc, b)])
                        for b in range(3))
        lines.append("    {%s}," % row)
    lines.append("};")
    lines.append("inline constexpr double kDefenseBaselineBR[3] = {")
    lines.append("    " + ", ".join(_fmt(bb["r_by_suji"][s])
                                     for s in range(3)) + "};")
    lines.append("")
    lines.append("// Ura uplift applied to riichi payment buckets")
    lines.append("// (ratio of sums over actual riichi rons in the")
    lines.append("// Majsoul ranked train games, honba stripped on")
    lines.append("// both sides; labels exclude ura).")
    lines.append("inline constexpr double kDefenseUraUplift = %s;"
                 % _fmt(emit["rho"]))
    lines.append("// Expected ron payment BASE (honba excluded; add")
    lines.append("// 200 * honba at use). Indexed [oppIsDealer]")
    lines.append("// [state: 0 dama, 1 open, 2 riichi] [public dora")
    lines.append("// band 0 / 1 / 2+]. Riichi rows already include")
    lines.append("// the ura uplift. Bucket means shrunk toward")
    lines.append("// (dealer x state) parent means, k = 10. Fitted")
    lines.append("// on Majsoul-confirmed ranked train games only;")
    lines.append("// state uses true openness (ankan-only = dama).")
    lines.append("inline constexpr double kDefensePaymentBase[2][3][3]"
                 " = {")
    for d in range(2):
        lines.append("    {  // dealer" if d else "    {  // child")
        for s in range(3):
            row = ", ".join(_fmt(table[d][s][b]) for b in range(3))
            lines.append("        {%s}," % row)
        lines.append("    },")
    lines.append("};")
    lines.append("")
    lines.append("} // namespace sanma")
    path = out_path or os.path.join(REPO, "engine",
                                     "defense_params.h")
    with open(path, "w") as f:
        f.write("\n".join(lines) + "\n")
    print("wrote", path)


def emit_fixtures(emit, out_path=None):
    pairs = emit["pairs"]
    valid = [p for p in pairs if p["split"] == "validation"]
    if emit["adopted"] in emit["variants"]:
        pi_fn, r_fn, p_fn = emit["make_prob_fns"](
            emit["variants"][emit["adopted"]]["w_pi"],
            emit["variants"][emit["adopted"]]["w_r"])
    elif emit["adopted"] in ("baseline_b_pairs", "baseline_b_slots"):
        bb = emit["bb"]
        pi_fn = lambda p: 1.0 if p["opp_riichi"] else bb["pi_buckets"][
            (min(p["opp_melds"], 2),
             _rd_band(p["remaining_draws"]))]
        r_fn = lambda p: bb["r_by_suji"][p["_feat"]["suji_class"]]
        p_fn = lambda p: 0.0 if p["safe"] else pi_fn(p) * r_fn(p)
    else:
        ba = emit["ba"]
        pi_fn = lambda p: 1.0
        r_fn = lambda p: ba["c"]
        p_fn = lambda p: 0.0 if p["safe"] else ba["c"]

    def river_counts(p):
        rc = [0] * 34
        for x in p["opp_river"]:
            rc[x] += 1
        return rc

    criteria = [
        ("genbutsu", lambda p: p["safe"] and p["tile"] in p["opp_river"]),
        ("passed-safe", lambda p: p["safe"] and p["opp_riichi"]
         and p["tile"] in p["opp_passed"]
         and p["tile"] not in p["opp_river"]),
        ("riichi honor", lambda p: p["opp_riichi"]
         and tile_class(p["tile"]) == 0),
        ("riichi middle", lambda p: p["opp_riichi"]
         and tile_class(p["tile"]) == 3),
        ("melds>=2 late", lambda p: not p["opp_riichi"]
         and p["opp_melds"] >= 2 and p["remaining_draws"] < 14),
        ("melds0 early", lambda p: not p["opp_riichi"]
         and p["opp_melds"] == 0 and p["remaining_draws"] >= 40),
        ("suji full", lambda p: p["_feat"]["suji_class"] == 2),
        ("suji partial", lambda p: p["_feat"]["suji_class"] == 1),
        ("kabe open unseen>=3", lambda p: p["_feat"]["kabe"] == 0
         and p["_feat"]["unseen"] >= 3),
        ("kabe one-chance", lambda p: p["_feat"]["kabe"] == 1),
        ("kabe no-chance suited", lambda p: p["_feat"]["kabe"] == 2
         and tile_class(p["tile"]) in (1, 2, 3)),
        ("unseen 0 suited", lambda p: p["_feat"]["unseen"] == 0
         and tile_class(p["tile"]) == 3),
        ("unseen 4", lambda p: p["_feat"]["unseen"] == 4),
        ("terminal melds1", lambda p: tile_class(p["tile"]) == 1
         and p["opp_melds"] == 1 and not p["opp_riichi"]),
        ("near-terminal", lambda p: tile_class(p["tile"]) == 2),
        ("honor closed", lambda p: tile_class(p["tile"]) == 0
         and not p["opp_riichi"]),
    ]
    picked, used = [], set()
    for name, crit in criteria:
        for i, p in enumerate(valid):
            if i not in used and crit(p):
                picked.append((name, p))
                used.add(i)
                break
    step = max(1, len(valid) // 8)
    for i in range(0, len(valid), step):
        if len(picked) >= 24:
            break
        if i not in used:
            picked.append(("spread", valid[i]))
            used.add(i)

    def arr(vals):
        return "{" + ",".join(str(int(v)) for v in vals) + "}"

    lines = []
    lines.append("#pragma once")
    lines.append("")
    lines.append("// GENERATED by tools/fit_defense.py (defense D1 "
                 "phase 3) -- do not edit by hand.")
    lines.append("// Agreement fixtures: raw public inputs plus the")
    lines.append("// Python model's pi / r / p for the adopted model")
    lines.append("// (%s). The C++ evaluator must reproduce them"
                 % emit["adopted"])
    lines.append("// within 1e-6 (see tests/test_defense.cpp).")
    lines.append("")
    lines.append("#include <array>")
    lines.append("")
    lines.append("namespace sanma {")
    lines.append("")
    lines.append("struct DefenseFixture {")
    lines.append("    std::array<int, 34> pub;")
    lines.append("    std::array<int, 34> own;")
    lines.append("    std::array<int, 34> oppRiver;")
    lines.append("    std::array<int, 34> oppPassed;")
    lines.append("    bool oppRiichi;")
    lines.append("    int oppMelds;")
    lines.append("    int remainingDraws;")
    lines.append("    int oppDraws;")
    lines.append("    int tile;")
    lines.append("    double pi, r, p;")
    lines.append("};")
    lines.append("")
    lines.append("inline constexpr DefenseFixture "
                 "kDefenseFixtures[] = {")
    for name, p in picked:
        passed = [0] * 34
        for x in p["opp_passed"]:
            passed[x] = 1
        lines.append("    // %s" % name)
        lines.append("    {%s," % arr(p["pub"]))
        lines.append("     %s," % arr(p["self_counts"]))
        lines.append("     %s," % arr(river_counts(p)))
        lines.append("     %s," % arr(passed))
        lines.append("     %s, %d, %d, %d, %d, %s, %s, %s},"
                     % ("true" if p["opp_riichi"] else "false",
                        p["opp_melds"], p["remaining_draws"],
                        p["opp_draws"], p["tile"],
                        _fmt(pi_fn(p)), _fmt(r_fn(p)), _fmt(p_fn(p))))
    lines.append("};")
    lines.append("")
    lines.append("} // namespace sanma")
    path = out_path or os.path.join(REPO, "tests",
                                     "defense_model_fixtures.h")
    with open(path, "w") as f:
        f.write("\n".join(lines) + "\n")
    print("wrote", path, "fixtures:", len(picked))


def emit_payment_fixtures(emit, out_path=None):
    """Closure-2 (GPT reaudit 7.3): a (dealer, state, band,
    honba) grid of Python-predicted expected ron payments --
    frozen table value + 200 * honba, the C++ evaluator's
    Majsoul convention -- for tests/test_defense.cpp to check
    expectedRonPayment against. The values come from the fit's
    table object, NOT from the generated C++ header, so the
    check binds the inference path (state/band indexing and
    the honba addition), not the header against itself."""
    table = emit["payment_table"]
    lines = []
    lines.append("#pragma once")
    lines.append("")
    lines.append("// GENERATED by tools/fit_defense.py (defense D1 "
                 "phase 3) -- do not edit by hand.")
    lines.append("// Python-predicted expected ron payments over a")
    lines.append("// (dealer, state, dora band, honba) grid: frozen")
    lines.append("// table value + 200 * honba. The C++ evaluator")
    lines.append("// must reproduce them within 1e-9 (see")
    lines.append("// tests/test_defense.cpp).")
    lines.append("")
    lines.append("namespace sanma {")
    lines.append("")
    lines.append("struct DefensePaymentFixture {")
    lines.append("    bool dealer;")
    lines.append("    int state;")
    lines.append("    int band;")
    lines.append("    int honba;")
    lines.append("    double expected;")
    lines.append("};")
    lines.append("")
    lines.append("inline constexpr DefensePaymentFixture "
                 "kDefensePaymentFixtures[] = {")
    for d in (0, 1):
        for s in range(3):
            for b in range(3):
                for h in (0, 1, 2, 5):
                    exp = float(table[d][s][b]) + 200.0 * h
                    lines.append("    {%s, %d, %d, %d, %s},"
                                 % ("true" if d else "false",
                                    s, b, h, _fmt(exp)))
    lines.append("};")
    lines.append("")
    lines.append("} // namespace sanma")
    path = out_path or os.path.join(REPO, "tests",
                                    "defense_payment_fixtures.h")
    with open(path, "w") as f:
        f.write("\n".join(lines) + "\n")
    print("wrote", path)


# ------------------------------------------------------------------
# Doc generation: the results doc's numeric blocks are spliced
# from the results dict of the SAME fit run, between GEN markers
# (closure fix 3: no hand-copied numbers anywhere in the doc).
# ------------------------------------------------------------------

_VARIANT_LABEL = {
    "fitted_pairs26": "fitted logistic (26 games, pair-weighted pi)",
    "fitted_slots26": "fitted logistic (26 games, slot pi)",
    "fitted_majsoul24": "fitted logistic (Majsoul-only 24 games)",
    "fitted_final_plus_gold": "fitted logistic (final pool + gold)",
    "baseline_a": "baseline A (exact-safety only)",
    "baseline_b_pairs": "baseline B (genbutsu/suji naive, pair pi)",
    "baseline_b_slots": "baseline B (genbutsu/suji naive, slot pi)",
}


def _m6(x):
    return f"{x:.6f}"


def render_blocks(results):
    blocks = {}

    comp = results["pool_composition"]
    lines = ["| pool | games | decisions | candidate pairs |",
             "|---|---|---|---|"]
    for key, label in (("train", "ranked train"),
                       ("train_majsoul_only", "ranked train, "
                        "Majsoul-confirmed only"),
                       ("validation", "ranked validation"),
                       ("gold_auxiliary", "ranked-gold auxiliary"),
                       ("tournament_excluded", "tournament (excluded)")):
        c = comp[key]
        plats = ", ".join(f"{k} {v}"
                          for k, v in sorted(
                              c["games_by_platform"].items()))
        lines.append(f"| {label} | {c['games']} ({plats}) | "
                     f"{c['decisions']} | {c['pairs']} |")
    blocks["pools"] = "\n".join(lines)

    fw = results["fitted_weights"]
    units = results["pi_units"]
    cv = results["cv"]
    lam_pi = (cv["lambda_pi_slots"] if fw["pi_unit"] == "slots"
              else cv["lambda_pi_pairs"])
    lines = ["```",
             "pi: [" + ", ".join(f"{x:+.4f}" for x in fw["w_pi"])
             + "]",
             "r:  [" + ", ".join(f"{x:+.4f}" for x in fw["w_r"])
             + "]",
             "```",
             "",
             f"pi unit adopted: **{fw['pi_unit']}** "
             f"(train non-riichi rows: {units['train_weighted_pairs']} "
             f"candidate pairs = {units['train_unique_slots']} unique "
             f"(decision, opponent) slots). lambda: pi = {lam_pi[0]} "
             f"(CV log-loss {lam_pi[1]:.4f}), r = {cv['lambda_r'][0]} "
             f"(CV log-loss {cv['lambda_r'][1]:.4f})."]
    blocks["weights"] = "\n".join(lines)

    adopted = results["adoption"]["adopted_model"]
    fitted_name = results["adoption"]["fitted_variant"]
    lines = ["| model | Brier | log-loss |", "|---|---|---|"]
    order = [fitted_name, "fitted_final_plus_gold", "fitted_pairs26",
             "fitted_slots26", "fitted_majsoul24"]
    seen = []
    for name in order:
        if name in results["variants"] and name not in seen:
            seen.append(name)
            m = results["variants"][name]["validation_p"]
            mark = " **(adopted)**" if name == adopted else ""
            lines.append(f"| {_VARIANT_LABEL[name]}{mark} | "
                         f"{_m6(m['brier'])} | {_m6(m['logloss'])} |")
    for name in ("baseline_b_pairs", "baseline_b_slots",
                 "baseline_a"):
        m = results["adoption"]["baselines"][name]
        mark = " **(adopted)**" if name == adopted else ""
        lines.append(f"| {_VARIANT_LABEL[name]}{mark} | "
                     f"{_m6(m['brier'])} | {_m6(m['logloss'])} |")
    ao = results["validation_actual_only"]
    lines += ["",
              f"Actual-discard-only subset (n = {ao['n']}): adopted "
              f"model Brier {_m6(ao['brier'])}, log-loss "
              f"{_m6(ao['logloss'])} (per-variant values in the "
              f"results JSON).",
              ""]
    if adopted in results["variants"]:
        cal = results["variants"][adopted]["validation_p"][
            "calibration"]
    else:
        cal = results["adoption"]["baselines"][adopted][
            "calibration"]
    lines.append("Combined-p calibration (adopted model, deciles):")
    lines.append("")
    lines.append("| bin | n | mean predicted | realized |")
    lines.append("|---|---|---|---|")
    for row in cal:
        lines.append(f"| {row['bin']} | {row['n']} | "
                     f"{row['mean_pred']:.4f} | "
                     f"{row['realized']:.4f} |")
    lines.append("")
    st = results["validation_stages_adopted"]
    lines.append(
        f"Stage metrics (adopted model, validation): pi on unique "
        f"slots n = {st['pi_slots']['n']}: Brier "
        f"{st['pi_slots']['brier']:.4f}, log-loss "
        f"{st['pi_slots']['logloss']:.4f}; pi on candidate pairs "
        f"n = {st['pi_pairs']['n']}: Brier "
        f"{st['pi_pairs']['brier']:.4f}, log-loss "
        f"{st['pi_pairs']['logloss']:.4f}; r n = {st['r']['n']}: "
        f"Brier {st['r']['brier']:.4f}, log-loss "
        f"{st['r']['logloss']:.4f}.")
    blocks["validation"] = "\n".join(lines)

    gd = results["gold_decision"]
    a, b = gd["final_pool_p"], gd["final_plus_gold_p"]
    lines = [f"Final pool: Brier {_m6(a['brier'])}, log-loss "
             f"{_m6(a['logloss'])}. Final pool + gold: Brier "
             f"{_m6(b['brier'])}, log-loss {_m6(b['logloss'])}. "
             f"gold_helps = {str(gd['gold_helps']).lower()}; adopted "
             f"pool = {gd['adopted_pool']}."]
    blocks["gold"] = "\n".join(lines)

    pay = results["payment"]
    counts = {eval(k): v for k, v in pay["bucket_counts"].items()}
    table = pay["table_base_plus_ura"]
    state_names = ("dama", "open", "riichi")
    lines = [f"Positive (legal-ron) pairs in the payment pool: "
             f"{pay['n_positive_pairs']} over {pay['pool_games']} "
             f"games; global mean base payment "
             f"{pay['global_mean_base']:.1f}.",
             "",
             "```",
             "counts [dealer][state][band 0/1/2+]:"]
    for d, dname in ((0, "child"), (1, "dealer")):
        cells = []
        for s in range(3):
            cells.append(f"{state_names[s]} "
                         f"({counts[(d, s, 0)]}, {counts[(d, s, 1)]}, "
                         f"{counts[(d, s, 2)]})")
        lines.append(f"  {dname}: " + "  ".join(cells))
    lines.append("table (points, base + ura uplift on riichi rows):")
    for d, dname in ((0, "child"), (1, "dealer")):
        cells = []
        for s in range(3):
            cells.append(f"{state_names[s]} "
                         f"({table[d][s][0]:.0f}, "
                         f"{table[d][s][1]:.0f}, "
                         f"{table[d][s][2]:.0f})")
        lines.append(f"  {dname}: " + "  ".join(cells))
    lines.append("```")
    blocks["payment"] = "\n".join(lines)

    if "payment_validation" in results:
        pvv = results["payment_validation"]

        def _pv_table(part):
            rows = ["| dealer | state | n | pred mean | "
                    "realized mean | MAE |",
                    "|---|---|---|---|---|---|"]
            for d, dname in ((0, "child"), (1, "dealer")):
                for s in range(3):
                    c = part["cells"][f"{d},{s}"]
                    if c["n"]:
                        rows.append(
                            f"| {dname} | {state_names[s]} | "
                            f"{c['n']} | {c['pred_mean']:.0f} | "
                            f"{c['realized_mean']:.0f} | "
                            f"{c['mae']:.0f} |")
                    else:
                        rows.append(
                            f"| {dname} | {state_names[s]} | 0 "
                            f"| -- | -- | -- |")
            return rows

        a = pvv["pairs_base"]["overall"]
        b = pvv["actual_rons"]["overall"]
        lines = [
            f"(a) Positive legal-ron pairs, base estimand: "
            f"n = {a['n']}; predicted mean "
            f"{a['pred_mean']:.0f}, realized mean "
            f"{a['realized_mean']:.0f}, MAE {a['mae']:.0f}.",
            "",
        ] + _pv_table(pvv["pairs_base"]) + [
            "",
            f"(b) Actual rons, uplifted estimand: "
            f"n = {b['n']} (unmatched "
            f"{pvv['actual_rons']['n_unmatched']}); predicted "
            f"mean {b['pred_mean']:.0f}, realized mean "
            f"{b['realized_mean']:.0f}, MAE {b['mae']:.0f}.",
            "",
        ] + _pv_table(pvv["actual_rons"])
        blocks["payment_validation"] = "\n".join(lines)

    u = results["ura"]["detail"]
    r_, c_ = u["riichi"], u["non_riichi"]
    lines = [
        f"Riichi rons: n = {r_['n']} (unmatched "
        f"{r_['n_unmatched']}, excluded non-positive base "
        f"{r_['n_excluded_nonpositive_base']}). Honba-stripped "
        f"sums: paid {r_['sum_paid_base']:.0f} / label "
        f"{r_['sum_label_base']:.0f} -> ratio-of-sums "
        f"**{r_['sum_ratio_base']:.4f}** (adopted rho). "
        f"Mean-of-ratios {r_['mean_ratio_base']:.4f}, median "
        f"{r_['median_ratio_base']:.4f}. Dealer split "
        f"{r_['dealer']['sum_ratio_base']:.4f} (n = "
        f"{r_['dealer']['n']}), child split "
        f"{r_['child']['sum_ratio_base']:.4f} (n = "
        f"{r_['child']['n']}) -- reported, not adopted. "
        f"Honba-included ratio-of-sums (the pre-closure, wrong "
        f"estimand): {r_['sum_ratio_honba_included']:.4f}.",
        f"Control (non-riichi): n = {c_['n']}, honba-stripped "
        f"ratio-of-sums **{c_['sum_ratio_base']:.4f}** -- exactly "
        f"1.000, as required (the fit raises otherwise).",
    ]
    blocks["ura"] = "\n".join(lines)
    return blocks


def splice_doc(results):
    path = os.path.join(REPO, "docs",
                        "defense-phase3-model-2026-12-09.md")
    if not os.path.exists(path):
        print("doc not found, skipping splice:", path)
        return
    with open(path) as f:
        text = f.read()
    blocks = render_blocks(results)
    for name, body in blocks.items():
        begin = f"<!-- GEN:{name} -->"
        end = f"<!-- /GEN:{name} -->"
        i = text.find(begin)
        j = text.find(end)
        if i < 0 or j < 0 or j < i:
            print(f"WARNING: GEN markers for {name} not found in "
                  f"the doc; block not spliced")
            continue
        text = text[:i + len(begin)] + "\n" + body + "\n" + text[j:]
    with open(path, "w") as f:
        f.write(text)
    print("doc blocks spliced:", ", ".join(blocks))


# ------------------------------------------------------------------
# Selftest (regression tests for the phase-3 closure fixes)
# ------------------------------------------------------------------

def _expect_raises(fn, what):
    try:
        fn()
    except Exception:
        return
    raise AssertionError(f"expected failure: {what}")


def selftest():
    n_pass = 0

    def ok(name):
        nonlocal n_pass
        n_pass += 1
        print(f"PASS {name}")

    # -- fix 5: manifest validation --------------------------------
    good = {"r1": {"rules_tag": "ranked", "split": "train",
                   "group_id": "r1", "honba_rate": "200"},
            "r2": {"rules_tag": "tournament", "split": "excluded",
                   "group_id": "r2", "honba_rate": "1000"}}
    validate_manifest(good)
    ok("manifest: allowed combinations pass")
    bad = dict(good)
    bad["r3"] = {"rules_tag": "tournament", "split": "train",
                 "group_id": "r3", "honba_rate": "1000"}
    _expect_raises(lambda: validate_manifest(bad),
                   "tournament tagged train must fail closed")
    ok("manifest: tournament/train fails closed")
    bad2 = {"a": {"rules_tag": "ranked", "split": "train",
                  "group_id": "g", "honba_rate": "200"},
            "b": {"rules_tag": "ranked", "split": "validation",
                  "group_id": "g", "honba_rate": "200"}}
    _expect_raises(lambda: validate_manifest(bad2),
                   "group spanning splits must fail")
    ok("manifest: group spanning splits fails")

    # -- fix 6: payment-state classification -----------------------
    def M(kind):
        return {"kind": kind, "tiles": []}
    assert not opp_is_open([])
    assert not opp_is_open([M("ankan")])
    assert not opp_is_open([M("ankan"), M("ankan")])
    assert opp_is_open([M("pon")])
    assert opp_is_open([M("daiminkan")])
    assert opp_is_open([M("kakan")])  # converted pon: open
    assert opp_is_open([M("ankan"), M("pon")])
    ok("opp_is_open: ankan-only closed; pon/daiminkan/kakan open")
    assert opp_state({"opp_riichi": True, "opp_open": False}) == 2
    assert opp_state({"opp_riichi": False, "opp_open": False}) == 0
    assert opp_state({"opp_riichi": False, "opp_open": True}) == 1
    assert opp_state({"opp_riichi": True, "opp_open": True}) == 2
    ok("opp_state: riichi first, then true openness")

    # -- closure-2: meld-kind allowlist ----------------------------
    for kind in ("pon", "chi", "ankan", "daiminkan", "kakan"):
        validate_meld_kinds([M(kind)], "selftest")
    _expect_raises(
        lambda: validate_meld_kinds([M("nukidora")], "selftest"),
        "unknown meld kind must fail closed")
    ok("meld kinds: known kinds pass, unknown kind fails closed")

    # -- fix 1: ura estimand on synthetic records ------------------
    with tempfile.TemporaryDirectory() as td:
        def write_log(rev, events):
            with open(os.path.join(td, rev + ".jsonl"), "w") as f:
                f.write(json.dumps(
                    {"type": "review_meta", "review_id": rev}) + "\n")
                for e in events:
                    f.write(json.dumps(e) + "\n")

        def ron_log(paid):
            # Filtered indexing (review_meta skipped): dahai at
            # index 3, hora at index 5.
            return [
                {"type": "start_game"},
                {"type": "start_kyoku"},
                {"type": "tsumo", "actor": 0},
                {"type": "dahai", "actor": 0, "pai": "5p"},
                {"type": "reach_accepted", "actor": 1},
                {"type": "hora", "actor": 1, "target": 0,
                 "deltas": [-paid, paid, 0]},
            ]

        def mkpair(rev, paid, ron_points, honba, rate, riichi):
            return {"review": rev, "decision": 0, "actual": True,
                    "legal_ron": True, "opp_riichi": riichi,
                    "ron_points": ron_points, "honba": honba,
                    "honba_rate": rate, "event_index": 3,
                    "opp_seat": 1, "discarder": 0,
                    "tile": tile_index("5p"), "oya": 2}

        # Riichi ron A: rate 200, honba 2. Label 8400 = base 8000
        # + 400 honba; paid 12400 = base 12000 + 400 honba.
        write_log("synA", ron_log(12400))
        # Riichi ron B: rate 1000, honba 1. Label 10000 = base
        # 9000 + 1000; paid 14500 = base 13500 + 1000.
        write_log("synB", ron_log(14500))
        # Control: non-riichi, paid == label exactly.
        write_log("synC", ron_log(8200))
        pool = [mkpair("synA", 12400, 8400, 2, 200, True),
                mkpair("synB", 14500, 10000, 1, 1000, True),
                mkpair("synC", 8200, 8200, 1, 200, False)]
        rho, detail = ura_uplift(pool, td)
        # (12000 + 13500) / (8000 + 9000) = 1.5 exactly; with the
        # honba included it would be 26900 / 18400 = 1.4620.
        assert abs(rho - 1.5) < 1e-12, rho
        assert detail["riichi"]["sum_paid_base"] == 25500
        assert detail["riichi"]["sum_label_base"] == 17000
        assert detail["non_riichi"]["sum_ratio_base"] == 1.0
        ok("ura: honba-stripped ratio-of-sums honors per-log rates")
        # The anchored scan must refuse a misaligned index.
        bad_pair = mkpair("synA", 12400, 8400, 2, 200, True)
        bad_pair["event_index"] = 2  # the tsumo, not the dahai
        evs = load_log_events(os.path.join(td, "synA.jsonl"))
        assert evs[3]["type"] == "dahai"  # meta line skipped
        _expect_raises(lambda: scan_actual_payment(evs, bad_pair),
                       "misaligned event_index must raise")
        ok("ura: scan anchored at the dahai (meta row skipped)")

    # -- closure-2: fallback emitter coherence ---------------------
    # Force a baseline-B win whose pi unit DIFFERS from the
    # fitted model's unit, in both directions, and assert the
    # header, the fixtures, and the recorded selections agree:
    # the emitted B is the WINNING B form (not the fitted unit's
    # form), the header's B-unit comment names that form's unit,
    # and the diagnostic fitted weights are the recorded
    # fitted variant's -- even though the OTHER fitted variant
    # has the better validation log-loss (the pre-fix re-pick
    # would have shipped it instead).
    def fake_bb(unit, pi_v, r_v):
        return {"pi_buckets": {(mc, b): pi_v
                                for mc in range(3)
                                for b in range(3)},
                "r_by_suji": {s: r_v for s in range(3)},
                "pi_unit": unit}

    def fake_pair(**kw):
        p = {"split": "validation", "safe": False, "tile": 13,
             "opp_river": [], "opp_passed": [], "opp_riichi": False,
             "opp_melds": 0, "remaining_draws": 50, "opp_draws": 5,
             "pub": [0] * 34, "self_counts": [0] * 34,
             "_feat": {"suji_class": 1, "kabe": 0, "unseen": 2}}
        p.update(kw)
        return p

    fake_pairs = [
        fake_pair(),  # melds0 early, suji partial
        fake_pair(tile=30, opp_riichi=True, opp_melds=1,
                  remaining_draws=20, opp_draws=9,
                  _feat={"suji_class": 0, "kabe": 2, "unseen": 1}),
        fake_pair(safe=True, opp_river=[13], remaining_draws=30,
                  opp_draws=3,
                  _feat={"suji_class": 2, "kabe": 0, "unseen": 0}),
    ]
    table = [[[1000.0 + 100 * d + 10 * s + b for b in range(3)]
              for s in range(3)] for d in range(2)]
    for adopted_b, fitted_unit, fitted_name, other_name in (
            ("baseline_b_pairs", "slots", "fitted_slots26",
             "fitted_pairs26"),
            ("baseline_b_slots", "pairs", "fitted_pairs26",
             "fitted_slots26")):
        bb_pairs = fake_bb("pairs", 0.111, 0.222)
        bb_slots = fake_bb("slots", 0.333, 0.444)
        variants = {
            fitted_name: {
                "w_pi": [9.101, 9.102, 9.103, 9.104],
                "w_r": [7.201] * 9, "pi_unit": fitted_unit,
                "validation_p": {"brier": 0.02, "logloss": 0.09}},
            other_name: {
                "w_pi": [8.101, 8.102, 8.103, 8.104],
                "w_r": [6.201] * 9,
                "pi_unit": "pairs" if fitted_unit == "slots"
                           else "slots",
                "validation_p": {"brier": 0.01, "logloss": 0.05}},
        }
        # Closure-3 (Codex reverify3 must-fix): the selection
        # goes through the PRODUCTION selector, not a manual
        # re-derivation -- reverting select_bb_emit to the old
        # fitted-unit behavior makes both cases below fail
        # (mutation-checked, see PROGRESS-d1-phase3.md).
        bb_emit = select_bb_emit(adopted_b, fitted_unit,
                                 bb_pairs, bb_slots)
        stash = {
            "adopted": adopted_b, "fitted_name": fitted_name,
            "variants": variants, "ba": {"c": 0.05}, "bb": bb_emit,
            "payment_table": table, "rho": 1.25,
            "lam_pi": 3.3, "lam_r": 4.4,
            "adopted_pool_desc": "ranked26", "pi_unit": fitted_unit,
            "pairs": fake_pairs,
            "make_prob_fns": lambda a, b: (_ for _ in ()).throw(
                AssertionError("fitted fns used for a B win")),
        }
        with tempfile.TemporaryDirectory() as td:
            hp = os.path.join(td, "params.h")
            fp = os.path.join(td, "fixtures.h")
            emit_params(stash, hp)
            emit_fixtures(stash, fp)
            header = open(hp).read()
            fixtures = open(fp).read()
        assert f"adopted model: {adopted_b}" in header
        assert "DefenseModelKind::BaselineB" in header
        win_unit = ("pairs" if adopted_b == "baseline_b_pairs"
                    else "slots")
        assert f"fitted on the {win_unit} unit" in header
        if adopted_b == "baseline_b_pairs":
            assert "0.111" in header and "0.333" not in header
            assert "0.111" in fixtures and "0.024642" in fixtures
            assert "0.333" not in fixtures
            assert "0.444" not in fixtures
            assert "0.147852" not in fixtures
        else:
            assert "0.333" in header and "0.111" not in header
            assert "0.333" in fixtures and "0.147852" in fixtures
            assert "0.111" not in fixtures
            assert "0.222" not in fixtures
            assert "0.024642" not in fixtures
        # Diagnostic fitted weights = the recorded variant's.
        assert "9.101" in header and "7.201" in header
        assert "8.101" not in header and "6.201" not in header
        ok(f"fallback emitter: {adopted_b} wins over a "
           f"{fitted_unit}-unit fitted model; header, fixtures "
           f"and recorded selections agree")

    # -- fix 5: tournament invariance -------------------------------
    pairs, recon_bad, recon_total = load_pairs(LABELS_DIR)
    assert recon_bad == 0
    res1, _ = compute_results(pairs, LOGS_DIR)
    scrambled = []
    for p in pairs:
        q = dict(p)
        if q["pool"] == "tournament":
            q["legal_ron"] = not q["legal_ron"]
            q["tenpai"] = not q["tenpai"]
            q["safe"] = not q["safe"]
            q["actual"] = not q["actual"]
            q["ron_points"] = 123456
            q["remaining_draws"] = 3
            q["opp_melds"] = 2
            q["honba"] = 7
            q["event_index"] = 0
        scrambled.append(q)
    res2, _ = compute_results(scrambled, LOGS_DIR)
    for key in ("fitted_weights", "adoption", "variants",
                "gold_decision", "pool_sensitivity",
                "validation_actual_only"):
        assert res1[key] == res2[key], f"tournament leak in {key}"
    assert (res1["payment"]["table_base_plus_ura"]
            == res2["payment"]["table_base_plus_ura"])
    assert res1["ura"]["rho"] == res2["ura"]["rho"]
    ok("invariance: tournament contents change no fitted quantity")

    print(f"selftest: {n_pass} groups passed")


if __name__ == "__main__":
    if SELFTEST:
        selftest()
    elif EXTEND:
        extend_results()
    else:
        main()
