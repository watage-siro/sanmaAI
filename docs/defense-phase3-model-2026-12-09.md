# Defense D1 phase 3: danger / payment model -- fit and validation

Date: 2026-12-09. Base: HEAD `31e3c0a` (phases 1-2 + the
Codex-verified score.cpp fixes). Plan: `defense-v0-plan-2026-12-08.md`
section 4 phase 3 and section 5(b); spec: `defense-v0-spec-2026-12-08.md`
sections 3-4. This phase fits and validates the model only; **no
decision path calls it yet** (phase 4 wires `V = A - L`).

Reproduce everything with:

```
make build/defense_labels
./build/defense_labels ../gokujan/logs/*.jsonl <out-dir>
python3 tools/fit_defense.py               # ~85 s, deterministic
```

`fit_defense.py` reads `~/workspace/defense-labels-out-v2/`
(labels + features sidecar), writes
`tools/defense-phase3-results.json`, and regenerates
`engine/defense_params.h` and `tests/defense_model_fixtures.h`.

## 1. Inputs and the features sidecar

The phase-2 label rows carry per-pair features but not the raw
public counts the shared C++ evaluator needs (unseen counts are
computed against the *whole* hand, and riichi decisions list only
the drawn tile as a candidate, so the rows alone undercount the
discarder's hand). The labeler therefore gained a third output,
`features.jsonl`: per decision point, the public counts `pub[34]`,
the discarder's closed-hand counts `self[34]`, and the seat's
nukidora counts, snapshotted at exactly the program point the
rows are emitted from. Gates on the regeneration:

- `labels.jsonl` md5 unchanged: `980e57f10c1aa0621daa987c3ab05e6a`;
  `manifest.csv` byte-identical to phase 2.
- The phase-2 audit reproduces (200 ron records, 198 exact, the
  same 2 explained anomalies).
- Reconstruction check inside the fit: for every one of the
  346,258 label rows, `unseen == 4 - pub[t] - self[t]` -- **0
  mismatches**. (Two legitimate row-subset cases exist: riichi
  decisions list only the drawn tile; post-call decisions bar the
  kuikae type. Both keep rows a subset of the hand.)

Definitions (shared by labeler, fit, and C++):

- `pub[t]` = every publicly known copy of type t: all seats'
  discard histories (called-away tiles included), all meld
  tiles, dora indicators, nukied Norths.
- `unseen(t) = 4 - pub[t] - self[t]`, where `self` is the
  discarder's closed hand.

## 2. Danger model form

Per opponent i and candidate tile t (spec section 3):

```
p_i(t) = pi_i * r_i(t)
```

- **pi (tenpai probability)**: logistic on
  `[1, remainingDraws/55, oppDraws/19, oppMelds]`, fitted on
  non-riichi opponent slots (182,762 train-pool pairs at
  decision level: 26 ranked games). Riichi accepted => pi = 1
  structurally (verified in the labels: tenpai rate of
  riichi-accepted opponents is exactly 1.0). Meld count follows
  the tracker: pon/daiminkan/ankan count, kakan adds none,
  **nukidora does not count** (plan 5(b)9).
- **r (legal-ron probability given tenpai)**: logistic on
  `[1, sujiPartial, sujiFull, kabeOneChance, kabeNoChance,
  unseen, terminal, nearTerminal, middle]`, reference cell =
  kabe open + honor. Fitted on tenpai, non-exactly-safe pairs
  (26,214 train pairs). Feature definitions:
  - suji: partners t-3 / t+3 in pinzu/souzu (manzu has no
    sequences); a partner counts as covered when it appears in
    the opponent's own discard history (full river, furiten
    logic). Class: none / partial / full.
  - kabe: the ryanmen/penchan shapes (t-2,t-1) and (t+1,t+2);
    a shape's state comes from the scarcer component's unseen
    count (0 copies = blocked, 1 = one-chance, >= 2 = open);
    the candidate takes its best shape's class. Honors, manzu,
    and shapeless tiles take the no-chance class.
  - tile class: honor / terminal (1,9) / near (2,8) / middle.
    Red fives are the same type as normal fives.
- **Exactly-safe pairs are structural zeros**: excluded from
  the r fit, and `dealInProb` returns 0 before any model call.
- Regularization: L2, lambda chosen by game-grouped 5-fold CV
  on the train split (pi: lambda = 10, CV log-loss 0.2253;
  r: lambda = 30, CV log-loss 0.3517). Optimizer: scipy
  L-BFGS-B on the exact penalized objective; deterministic.
- Monotonicity: the unseen coefficient fitted **positive**
  (+0.102) with no constraint needed, so r is non-decreasing in
  unseen copies by construction; unit tests pin this plus the
  suji/kabe orderings.

Fitted weights (train-only pool):

```
pi: [-3.1943, -1.8027 (remaining), +3.4869 (opp draws),
     +1.8796 (melds)]
r:  [-2.3234, -0.1040 (suji partial), -0.4713 (suji full),
     -0.1236 (kabe one-chance), -0.6541 (kabe no-chance),
     +0.1024 (per unseen copy), -0.1281 (terminal),
     +0.1257 (near-terminal), +0.3449 (middle)]
```

All signs match mahjong structure: more draws / melds / fewer
remaining draws raise tenpai odds; full suji and blocked shapes
lower ron odds; middle tiles are the most dangerous class.

## 3. Validation (ranked validation split: 7 games, 50,376 pairs)

Combined p, all candidate pairs (the honest headline; the
actual-discard subset is reported separately below):

| model | Brier | log-loss |
|---|---|---|
| **fitted logistic (train-only)** | **0.013439** | **0.053633** |
| fitted logistic (train+gold) | 0.013449 | 0.053761 |
| baseline B (genbutsu/suji naive) | 0.013533 | 0.055042 |
| baseline A (exact-safety only) | 0.014800 | 0.076553 |

**Adoption gate: passed.** The fitted model beats both
baselines on both metrics, so the fitted logistic ships as the
model (`kDefenseModelKind = FittedLogistic`). The margin over
the naive baseline B is modest (Brier -0.7% relative, log-loss
-2.6% relative) -- baseline B is a strong naive model because
most pairs are far from tenpai threats; the fitted model's edge
is finer pi gradation plus the kabe/unseen terms. On the
actual-discarded tiles only (n = 4,052) the ordering is the
same: fitted 0.008353 / 0.033824, B 0.008545 / 0.036042,
A 0.009293 / 0.051254.

Stage metrics (validation):

- pi: n = 46,011 non-riichi slots, Brier 0.0624, LL 0.2139.
- r: n = 7,022 tenpai non-safe pairs, Brier 0.0954, LL 0.3371.

Calibration (equal-count deciles, predicted vs realized):

- combined p tracks well where it matters: top decile 0.107
  predicted vs 0.115 realized; the mid deciles overpredict
  somewhat (bin 8: 0.0327 vs 0.0234; bin 6: 0.0063 vs 0.0024),
  and the lowest deciles predict ~0.001-0.003 with ~0 realized.
  Read: the model slightly overprices very safe and mid-range
  tiles and is accurate at the dangerous end.
- pi deciles track closely (top 0.528 vs 0.507; bottom 0.008
  vs 0.000).
- r deciles are noisy (predictions span only 0.05-0.16;
  realized rates bounce 0.04-0.17). r's within-tenpai ranking
  signal is weak; most of its value is level-setting. This is
  stated plainly: r is the model's soft spot, and phase 4's
  behavior should be sanity-checked against it.

Full calibration tables and per-variant numbers:
`tools/defense-phase3-results.json`.

## 4. Gold-pool decision

Fit on train-only (26 ranked games) vs train+gold (+6 Gold-room
sub-account games, 32,344 extra pairs), compared on the ranked
validation split: gold is slightly **worse** on both metrics
(Brier 0.013449 vs 0.013439; LL 0.053761 vs 0.053633).
**Decision: train-only.** The differences are small, but the
pre-registered rule was "adopt gold only if it improves both
metrics"; it does not, and the ranked pool is also the cleaner
population (same room, same account). Gold stays an auxiliary
pool for future, larger refits.

## 5. Payment model

Buckets: (opponent dealer/child) x (riichi / open / dama) x
(public dora band 0 / 1 / 2+), over the 3,173 positive
(legal-ron) train pairs. The bucket value is the mean **base**
payment (label `ron_points` with the honba charge stripped:
base = ron_points - 200 * honba; inference re-adds
200 * honba). Shrinkage: bucket means shrink toward their
(dealer x state) parent means with k = 10 pseudo-counts;
parents shrink toward the global mean (8,680.5) the same way.

Public dora count = public copies of dora types + 1 per nukied
North (a nukied North under a North-pointing indicator counts
twice, matching the scoring rule fixed in the score.cpp pass).

Bucket counts are heavily skewed -- rons happen late, when
much is public, so band 2+ dominates and band 0 is nearly empty
(dealer-riichi band 0 has n = 0 and is purely the parent value):

```
counts [dealer][state][band]:
  child: dama (2, 21, 273)   open (12, 30, 489)   riichi (19, 76, 848)
  dealer: dama (0, 7, 185)   open (12, 31, 324)   riichi (0, 39, 805)
table (points, riichi rows include the ura uplift of sec. 6):
  child: dama (7459, 6653, 8024)  open (5004, 6210, 7473)
         riichi (9482, 10047, 11496)
  dealer: dama (8681, 10374, 11686) open (8429, 9237, 11653)
          riichi (13533, 13073, 13761)
```

Thin cells (n <= ~30) are shrinkage-dominated and should be
read as "parent mean, weakly adjusted", not as measurements.

## 6. Ura decision

Labels exclude ura (a counterfactual discard's ura is
unknowable), so riichi buckets are uplifted by a factor rho
estimated from the corpus's **actual** riichi rons in the
ranked train games: for each, the discarder's realized payment
(from the log's hora deltas, honba stripped) over the label's
ron_points for the actual tile.

- Control: non-riichi rons give ratio **exactly 1.000**
  (n = 56, mean and sum) -- the delta interpretation is exact,
  so the riichi excess over 1.0 measures the ura uplift on
  realized payments (the label value for the actual tile is
  its no-ura ron_points by construction).
- Riichi rons (n = 46): mean-of-ratios 1.282, median 1.000,
  **ratio-of-sums 1.2510 -- adopted** (the plug-in consistent
  with scaling a bucket mean). Dealer/child split (1.496,
  n = 17 / 1.157, n = 29) is reported but **not** adopted:
  too thin to split on.

Modeling choice, stated as such: rho scales the riichi bucket
means in `kDefensePaymentBase`; non-riichi buckets are
unscaled. n = 46 is small; rho should be re-estimated when the
corpus grows.

## 7. Deliverables in the tree

- `engine/defense_params.h` -- generated parameters (pi/r
  weights, baseline A/B parameters for the fallback path,
  payment table, rho, adopted-model selector).
- `engine/defense.h/.cpp` -- `dangerFeatures`, `tenpaiProb`,
  `ronProbGivenTenpai`, `dealInProb`, `publicDoraCount`,
  `expectedRonPayment`. No decision path calls them.
- `tests/defense_model_fixtures.h` -- 22 generated fixtures
  (raw public inputs + Python pi/r/p); `test_defense` pins
  C++/Python agreement within 1e-6, exact-safety = 0,
  riichi pi = 1, unseen monotonicity (direct and end-to-end),
  suji/kabe orderings, payment honba/dora behavior.
  test_defense: 36 -> 53 checks.
- `tools/fit_defense.py` + `tools/defense-phase3-results.json`
  -- the reproducible fit and its full numeric record.
- `tools/defense_labels.cpp` -- the features sidecar (labels
  output unchanged, md5-pinned above).

## 8. Gates

- make test: shanten 76, score 122, ev 107, defense 53,
  bot_tracker 15, sim 107 -- all pass.
- scripts/bot_test.py: 47/47.
- defense_oracle over all 48 logs: 48/48 clean, 441 kyoku,
  32,751 prefixes, 0 mismatches.
- fuzz: 2,003 kyoku, violations 0, fallbacks 0.
- evcorpus bitwise check vs the current (post-scorefix)
  reference: **PASS, bitwise identical (380/380)**. The first
  run was killed by a VM restart after ~21 min; the detached
  re-run completed (user CPU 1,286 s). As expected -- phase 3
  touches no evaluator code and evcorpus does not link
  defense.cpp -- but the gate was run, not assumed.

## 9. Known limitations

- **Selection bias (inherited from phase 2)**: labels come
  from human discards; the candidate distribution is
  human-chosen tiles, not uniform counterfactuals. The
  all-pairs validation above mitigates but cannot remove it:
  humans rarely discard the most dangerous tiles, so the top
  of the danger range is thinly sampled (the top p decile is
  well calibrated on what exists).
- r's ranking signal within tenpai pairs is weak (section 3).
- Payment band 0 is nearly empty (section 5); rho rests on
  n = 46 (section 6).
- pi's features are progression-only; opponent hand-shape
  signals beyond meld count (e.g. discard composition) are
  phase-4+ refinements, not fitted here.
- The model is fit on one player's Jade-room games (plus the
  rejected gold pool); transfer to other populations is
  unvalidated.
