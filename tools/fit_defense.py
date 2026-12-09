#!/usr/bin/env python3
"""Defense D1 phase 3: fit the danger / payment model on the
phase-2 teacher labels (docs/defense-v0-plan-2026-12-08.md
section 4 phase 3; spec sections 3-4).

    python3 tools/fit_defense.py [labels_dir] [logs_dir]

labels_dir defaults to ~/workspace/defense-labels-out-v2 (the
regeneration whose labels.jsonl is byte-identical to phase 2 and
which adds features.jsonl: per-decision public-count snapshots).
logs_dir defaults to ~/workspace/gokujan/logs (only used for the
ura-uplift estimation on actual riichi rons).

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
        logs' actual riichi rons (labels exclude ura).

Validation is on the held-out game-level validation split and
compares against two baselines (see the results doc). Grouped
5-fold CV on the train pool selects the regularization strength.

Outputs:
  engine/defense_params.h          (generated coefficient tables)
  tests/defense_model_fixtures.h   (generated C++/Python agreement
                                    fixtures)
  tools/defense-phase3-results.json (every number for the doc)
"""

import csv
import json
import math
import os
import sys
from collections import defaultdict

import numpy as np
from scipy.optimize import minimize

LABELS_DIR = sys.argv[1] if len(sys.argv) > 1 else os.path.expanduser(
    "~/workspace/defense-labels-out-v2")
LOGS_DIR = sys.argv[2] if len(sys.argv) > 2 else os.path.expanduser(
    "~/workspace/gokujan/logs")
REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

HONOR_IDX = {"E": 27, "S": 28, "W": 29, "N": 30, "P": 31, "F": 32,
             "C": 33}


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
# Dataset construction
# ------------------------------------------------------------------

def load_pairs():
    """Returns a list of pair dicts (one per decision x candidate x
    opponent) plus the reconstruction-check mismatch count."""
    manifest = {}
    with open(os.path.join(LABELS_DIR, "manifest.csv")) as f:
        for row in csv.DictReader(f):
            manifest[row["review_id"]] = row
    feats = {}
    with open(os.path.join(LABELS_DIR, "features.jsonl")) as f:
        for line in f:
            d = json.loads(line)
            feats[(d["review_id"], d["decision_id"])] = d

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
                recon_total += 1
                if 4 - pub[t] - self_counts[t] != opp["unseen"]:
                    recon_bad += 1
                pairs.append({
                    "review": head["review_id"],
                    "split": manifest[head["review_id"]]["split"],
                    "pool": manifest[head["review_id"]]["rules_tag"],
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
                    "opp_river": [tile_index(n) for n in opp["river"]],
                    "opp_passed": [tile_index(n)
                                   for n in opp["passed"]],
                    "tenpai": opp["tenpai"],
                    "legal_ron": opp["legal_ron"],
                    "ron_points": opp["ron_points"],
                    "safe": opp["exactly_safe"],
                    "unseen_label": opp["unseen"],
                })

    with open(os.path.join(LABELS_DIR, "labels.jsonl")) as fh:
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


# ------------------------------------------------------------------
# Logistic regression (L2 on non-intercept weights)
# ------------------------------------------------------------------

def fit_logistic(X, y, lam, nonneg_cols=()):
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
    return res.x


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


def fit_baseline_b(train_pairs):
    slots = [p for p in train_pairs if not p["opp_riichi"]]
    marg_pi = np.mean([p["tenpai"] for p in slots])
    buckets = {}
    for meld_cap in (0, 1, 2):
        for band in (0, 1, 2):
            sel = [p for p in slots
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
    return {"pi_buckets": buckets, "r_by_suji": r_by_suji}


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
# Ura uplift (from the logs' actual riichi rons, train games only)
# ------------------------------------------------------------------

def ura_uplift(pairs, adopted_note):
    """For actual riichi rons in ranked TRAIN games: ratio of the
    true payment (hora delta, ura included) to the label payment
    (ura excluded). Returns (rho, details)."""
    train_reviews = sorted({p["review"] for p in pairs
                            if p["pool"] == "ranked"
                            and p["split"] == "train"})
    events = {}
    for rev in train_reviews:
        path = os.path.join(LOGS_DIR, rev + ".jsonl")
        with open(path) as f:
            events[rev] = [json.loads(line) for line in f]

    def scan(p):
        # labels' event_index is the TSUMO that opened the
        # decision; the dahai follows it, then the ron window
        # (reach_accepted / dora are transparent inside it).
        evs = events[p["review"]]
        i = p["event_index"] + 1
        while i < len(evs) and i <= p["event_index"] + 10:
            e = evs[i]
            if e["type"] == "hora":
                if (e.get("actor") == p["opp_seat"]
                        and e.get("target") == p["discarder"]):
                    return -e["deltas"][p["discarder"]]
                i += 1
                continue
            if e["type"] in ("dahai", "reach", "reach_accepted",
                             "dora"):
                i += 1
                continue
            break
        return None

    out = {}
    for label, want_riichi in (("riichi", True), ("non_riichi", False)):
        ratios, ratios_dealer, ratios_child = [], [], []
        sum_paid = sum_label = 0.0
        for p in pairs:
            if not (p["pool"] == "ranked" and p["split"] == "train"
                    and p["actual"] and p["legal_ron"]
                    and p["opp_riichi"] == want_riichi
                    and p["ron_points"] > 0):
                continue
            paid = scan(p)
            if paid is None:
                continue
            r = paid / p["ron_points"]
            ratios.append(r)
            sum_paid += paid
            sum_label += p["ron_points"]
            (ratios_dealer if p["opp_seat"] == p["oya"]
             else ratios_child).append(r)
        out[label] = {
            "n": len(ratios),
            "mean_ratio": float(np.mean(ratios)) if ratios else None,
            "median_ratio": float(np.median(ratios)) if ratios else None,
            # ratio of sums: the plug-in estimator consistent with
            # scaling a bucket MEAN payment (mean-of-ratios would
            # overweight small payments). This is the adopted rho.
            "sum_ratio": (sum_paid / sum_label) if sum_label else None,
            "dealer": {"n": len(ratios_dealer),
                       "mean_ratio": (float(np.mean(ratios_dealer))
                                      if ratios_dealer else None)},
            "child": {"n": len(ratios_child),
                      "mean_ratio": (float(np.mean(ratios_child))
                                     if ratios_child else None)},
        }
    rho = out["riichi"]["sum_ratio"]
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
    if p["opp_riichi"]:
        return 2
    return 1 if p["opp_melds"] > 0 else 0


def fit_payment(pool_pairs, rho, k=10.0):
    pos = [p for p in pool_pairs if p["legal_ron"]]
    for p in pos:
        p["_pay_base"] = p["ron_points"] - 200 * p["honba"]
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


# ------------------------------------------------------------------
# Main pipeline
# ------------------------------------------------------------------

def evaluate_probs(pairs, prob_fn):
    y = np.array([p["legal_ron"] for p in pairs], dtype=float)
    pr = np.array([prob_fn(p) for p in pairs])
    return y, pr


def stage_metrics(pairs, pi_fn, r_fn):
    """pi / r stage metrics on the given pair subset."""
    slots = [p for p in pairs if not p["opp_riichi"]]
    y_pi = np.array([p["tenpai"] for p in slots], dtype=float)
    pr_pi = np.array([pi_fn(p) for p in slots])
    ten = [p for p in pairs if p["tenpai"] and not p["safe"]]
    y_r = np.array([p["legal_ron"] for p in ten], dtype=float)
    pr_r = np.array([r_fn(p) for p in ten])
    return {
        "pi": {"n": len(slots), "brier": brier(y_pi, pr_pi),
               "logloss": logloss(y_pi, pr_pi),
               "calibration": calibration_table(y_pi, pr_pi)},
        "r": {"n": len(ten), "brier": brier(y_r, pr_r),
              "logloss": logloss(y_r, pr_r),
              "calibration": calibration_table(y_r, pr_r)},
    }


def main():
    pairs, recon_bad, recon_total = load_pairs()
    print(f"pairs: {len(pairs)}, unseen reconstruction mismatches: "
          f"{recon_bad} / {recon_total}")
    assert recon_bad == 0, "unseen reconstruction failed"
    for p in pairs:
        p["_feat"] = pair_features(p)

    results = {"reconstruction": {"mismatches": recon_bad,
                                  "checked": recon_total}}

    train = [p for p in pairs if p["split"] == "train"]
    gold = [p for p in pairs if p["split"] == "auxiliary"]
    valid = [p for p in pairs if p["split"] == "validation"]
    results["pool_sizes"] = {
        "train_pairs": len(train), "gold_pairs": len(gold),
        "validation_pairs": len(valid),
        "train_games": len({p["review"] for p in train}),
        "validation_games": len({p["review"] for p in valid}),
    }

    # ---- grouped 5-fold CV on the train pool (lambda selection) --
    games = sorted({p["review"] for p in train})
    fold_of = {g: i % 5 for i, g in enumerate(games)}
    lam_grid = [0.3, 1.0, 3.0, 10.0, 30.0, 100.0, 300.0]

    def cv_lambda(pool, design_fn, mask_fn, y_fn):
        best = None
        for lam in lam_grid:
            lls = []
            for fold in range(5):
                tr = [p for p in pool
                      if fold_of[p["review"]] != fold and mask_fn(p)]
                te = [p for p in pool
                      if fold_of[p["review"]] == fold and mask_fn(p)]
                if not tr or not te:
                    continue
                X = np.array([design_fn(p) for p in tr])
                y = np.array([y_fn(p) for p in tr], dtype=float)
                w = fit_logistic(X, y, lam)
                Xt = np.array([design_fn(p) for p in te])
                yt = np.array([y_fn(p) for p in te], dtype=float)
                lls.append(logloss(yt, predict_logistic(Xt, w)))
            m = float(np.mean(lls))
            if best is None or m < best[1]:
                best = (lam, m)
        return best

    pi_mask = lambda p: not p["opp_riichi"]
    r_mask = lambda p: p["tenpai"] and not p["safe"]
    lam_pi = cv_lambda(train, pi_design, pi_mask,
                       lambda p: float(p["tenpai"]))
    lam_r = cv_lambda(train, lambda p: r_design(p["_feat"]), r_mask,
                      lambda p: float(p["legal_ron"]))
    results["cv"] = {"lambda_pi": lam_pi, "lambda_r": lam_r}
    print("CV lambda pi:", lam_pi, " lambda r:", lam_r)

    # ---- fit a danger model on a given pool ----------------------
    def fit_danger(pool):
        Xp = np.array([pi_design(p) for p in pool if pi_mask(p)])
        yp = np.array([p["tenpai"] for p in pool if pi_mask(p)],
                      dtype=float)
        w_pi = fit_logistic(Xp, yp, lam_pi[0])
        Xr = np.array([r_design(p["_feat"]) for p in pool
                       if r_mask(p)])
        yr = np.array([p["legal_ron"] for p in pool if r_mask(p)],
                      dtype=float)
        w_r = fit_logistic(Xr, yr, lam_r[0])
        mono_fixed = False
        if w_r[5] < 0:  # unseen coefficient must not be negative
            w_r = fit_logistic(Xr, yr, lam_r[0], nonneg_cols=(5,))
            mono_fixed = True
        return w_pi, w_r, mono_fixed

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

    variants = {}
    for name, pool in (("train_only", train),
                       ("train_plus_gold", train + gold)):
        w_pi, w_r, mono = fit_danger(pool)
        pi_fn, r_fn, p_fn = make_prob_fns(w_pi, w_r)
        yv, prv = evaluate_probs(valid, p_fn)
        sm = stage_metrics(valid, pi_fn, r_fn)
        variants[name] = {
            "w_pi": w_pi, "w_r": w_r, "mono_fixed": mono,
            "validation_p": {"brier": brier(yv, prv),
                             "logloss": logloss(yv, prv),
                             "calibration":
                                 calibration_table(yv, prv)},
            "validation_stages": sm,
        }
        print(name, "validation p: brier", brier(yv, prv),
              "logloss", logloss(yv, prv))

    # ---- baselines on validation ---------------------------------
    ba = fit_baseline_a(train)
    bb = fit_baseline_b(train)
    for name, fn in (("baseline_a", lambda p: pred_baseline_a(ba, p)),
                     ("baseline_b", lambda p: pred_baseline_b(bb, p))):
        yv, prv = evaluate_probs(valid, fn)
        variants[name] = {
            "validation_p": {"brier": brier(yv, prv),
                             "logloss": logloss(yv, prv),
                             "calibration":
                                 calibration_table(yv, prv)},
        }
        print(name, "validation p: brier", brier(yv, prv),
              "logloss", logloss(yv, prv))

    # ---- adoption gate --------------------------------------------
    def beats(model, base):
        m, b = (variants[model]["validation_p"],
                variants[base]["validation_p"])
        return m["brier"] < b["brier"] and m["logloss"] < b["logloss"]

    gold_helps = (
        variants["train_plus_gold"]["validation_p"]["logloss"]
        < variants["train_only"]["validation_p"]["logloss"]
        and variants["train_plus_gold"]["validation_p"]["brier"]
        < variants["train_only"]["validation_p"]["brier"])
    adopted_pool_name = "train_plus_gold" if gold_helps else "train_only"
    fitted_name = adopted_pool_name
    adopted = fitted_name
    if not (beats(fitted_name, "baseline_a")
            and beats(fitted_name, "baseline_b")):
        adopted = ("baseline_b"
                   if variants["baseline_b"]["validation_p"]["logloss"]
                   < variants["baseline_a"]["validation_p"]["logloss"]
                   else "baseline_a")
    results["gold_decision"] = {
        "gold_helps": bool(gold_helps),
        "adopted_pool": adopted_pool_name,
        "train_only_p": variants["train_only"]["validation_p"],
        "train_plus_gold_p": variants["train_plus_gold"]["validation_p"],
    }
    results["adoption"] = {
        "fitted_beats_both_baselines": bool(
            beats(fitted_name, "baseline_a")
            and beats(fitted_name, "baseline_b")),
        "adopted_model": adopted,
    }
    print("gold helps:", gold_helps, "| adopted:", adopted)

    # ---- ura + payment --------------------------------------------
    rho, ura_detail = ura_uplift(pairs, adopted_pool_name)
    results["ura"] = {"rho": rho, "detail": ura_detail}
    print("ura rho:", rho, ura_detail)

    pay_pool = train + gold if adopted_pool_name == "train_plus_gold" \
        else train
    table, counts, glob, parent = fit_payment(pay_pool, rho)
    results["payment"] = {
        "global_mean_base": glob,
        "bucket_counts": {str(k): v for k, v in counts.items()},
        "table_base_plus_ura": table.tolist(),
        "pool": adopted_pool_name,
        "n_positive_pairs": int(sum(counts.values())),
    }

    # ---- actual-discard-only validation metrics -------------------
    va = [p for p in valid if p["actual"]]
    if adopted in ("train_only", "train_plus_gold"):
        pi_fn, r_fn, p_fn = make_prob_fns(variants[adopted]["w_pi"],
                                          variants[adopted]["w_r"])
    elif adopted == "baseline_b":
        p_fn = lambda p: pred_baseline_b(bb, p)
    else:
        p_fn = lambda p: pred_baseline_a(ba, p)
    ya, pra = evaluate_probs(va, p_fn)
    results["validation_actual_only"] = {
        "n": len(va), "brier": brier(ya, pra),
        "logloss": logloss(ya, pra)}
    # actual-only metrics for every variant (doc completeness)
    results["validation_actual_only_all"] = {}
    for name in ("train_only", "train_plus_gold"):
        _, _, pf = make_prob_fns(variants[name]["w_pi"],
                                 variants[name]["w_r"])
        yy, pp = evaluate_probs(va, pf)
        results["validation_actual_only_all"][name] = {
            "brier": brier(yy, pp), "logloss": logloss(yy, pp)}
    for name, mdl in (("baseline_a", ba), ("baseline_b", bb)):
        fn = (lambda p: pred_baseline_a(mdl, p)) if name == "baseline_a" \
            else (lambda p: pred_baseline_b(mdl, p))
        yy, pp = evaluate_probs(va, fn)
        results["validation_actual_only_all"][name] = {
            "brier": brier(yy, pp), "logloss": logloss(yy, pp)}
    # fitted weights of the adopted-pool model, for the doc
    results["fitted_weights"] = {
        "pool": adopted_pool_name,
        "w_pi": [float(x) for x in variants[adopted_pool_name]["w_pi"]],
        "w_r": [float(x) for x in variants[adopted_pool_name]["w_r"]],
        "baseline_a_c": ba["c"],
        "baseline_b_pi_buckets":
            {str(k): v for k, v in bb["pi_buckets"].items()},
        "baseline_b_r_by_suji":
            {str(k): v for k, v in bb["r_by_suji"].items()},
    }

    # riichi tenpai sanity: labels must show riichi => tenpai
    rslots = [p for p in pairs if p["opp_riichi"]]
    results["riichi_tenpai_rate"] = float(
        np.mean([p["tenpai"] for p in rslots]))

    results["variants"] = {}
    for name, v in variants.items():
        entry = {"validation_p": v["validation_p"]}
        if "validation_stages" in v:
            entry["validation_stages"] = v["validation_stages"]
            entry["mono_fixed"] = v["mono_fixed"]
        results["variants"][name] = entry

    with open(os.path.join(REPO, "tools",
                           "defense-phase3-results.json"), "w") as f:
        json.dump(results, f, indent=1, default=float)

    # stash what the emitters need
    global _EMIT
    _EMIT = {
        "adopted": adopted, "variants": variants, "ba": ba, "bb": bb,
        "payment_table": table, "rho": rho,
        "lam_pi": lam_pi[0], "lam_r": lam_r[0],
        "adopted_pool_name": adopted_pool_name, "pairs": pairs,
        "make_prob_fns": make_prob_fns,
    }
    print("results written")
    emit_params(_EMIT)
    emit_fixtures(_EMIT)
    return results


# ------------------------------------------------------------------
# Emitters: engine/defense_params.h + tests/defense_model_fixtures.h
# ------------------------------------------------------------------

def _fmt(x):
    return repr(float(x))


def emit_params(emit):
    adopted = emit["adopted"]
    kind = {"train_only": "FittedLogistic",
            "train_plus_gold": "FittedLogistic",
            "baseline_b": "BaselineB",
            "baseline_a": "BaselineA"}[adopted]
    pool_name = emit["adopted_pool_name"]
    w_pi = emit["variants"][pool_name]["w_pi"]
    w_r = emit["variants"][pool_name]["w_r"]
    ba, bb = emit["ba"], emit["bb"]
    table = emit["payment_table"]
    lines = []
    lines.append("#pragma once")
    lines.append("")
    lines.append("// GENERATED by tools/fit_defense.py (defense D1 "
                 "phase 3) -- do not edit by hand. Regenerate with:")
    lines.append("//   python3 tools/fit_defense.py")
    lines.append("// Fit pool: %s (adopted model: %s). Full record:"
                 % (pool_name, adopted))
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
    lines.append("// r by suji class [none, partial, full].")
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
    lines.append("// ranked train games; labels exclude ura).")
    lines.append("inline constexpr double kDefenseUraUplift = %s;"
                 % _fmt(emit["rho"]))
    lines.append("// Expected ron payment BASE (honba excluded; add")
    lines.append("// 200 * honba at use). Indexed [oppIsDealer]")
    lines.append("// [state: 0 dama, 1 open, 2 riichi] [public dora")
    lines.append("// band 0 / 1 / 2+]. Riichi rows already include")
    lines.append("// the ura uplift. Bucket means shrunk toward")
    lines.append("// (dealer x state) parent means, k = 10.")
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
    path = os.path.join(REPO, "engine", "defense_params.h")
    with open(path, "w") as f:
        f.write("\n".join(lines) + "\n")
    print("wrote", path)


def emit_fixtures(emit):
    pairs = emit["pairs"]
    valid = [p for p in pairs if p["split"] == "validation"]
    if emit["adopted"] in ("train_only", "train_plus_gold"):
        pi_fn, r_fn, p_fn = emit["make_prob_fns"](
            emit["variants"][emit["adopted"]]["w_pi"],
            emit["variants"][emit["adopted"]]["w_r"])
    elif emit["adopted"] == "baseline_b":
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
    path = os.path.join(REPO, "tests", "defense_model_fixtures.h")
    with open(path, "w") as f:
        f.write("\n".join(lines) + "\n")
    print("wrote", path, "fixtures:", len(picked))


if __name__ == "__main__":
    main()
