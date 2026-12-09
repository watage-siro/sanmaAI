# Defense D1 phase 3: danger / payment model -- fit and validation

Date: 2026-12-09. Base: HEAD `31e3c0a` (phases 1-2 + the
Codex-verified score.cpp fixes). Plan: `defense-v0-plan-2026-12-08.md`
section 4 phase 3 and section 5(b); spec: `defense-v0-spec-2026-12-08.md`
sections 3-4. This phase fits and validates the model only; **no
decision path calls it yet** (phase 4 wires `V = A - L`).

**Closure note (2026-12-09):** the original phase-3 commit
(`00a7f35`) was held by two independent verifications -- a GPT
external audit (`docs/consult-gpt-phase3-audit-2026-12-09.md`,
7 must-fixes) and a Codex verification
(`docs/consult-codex-phase3-verify-2026-12-09.md`, 2 must-fixes).
Both confirmed the danger model's adoption; every finding was in
the fitting / documentation layer. This document is the
post-closure version: all of its numeric blocks are **generated
by the fit run itself** (spliced between GEN markers from the
same results JSON that produces the header and fixtures), and
section 10 maps each audit finding to its fix.

Reproduce everything with:

```
make build/defense_labels
./build/defense_labels ../gokujan/logs ../gokujan/corpus-index.csv \
    ~/workspace/defense-labels-out-v3
python3 tools/fit_defense.py               # deterministic
python3 tools/fit_defense.py --selftest    # closure regressions
```

`fit_defense.py` reads `~/workspace/defense-labels-out-v3/`
(labels + features sidecar), writes
`tools/defense-phase3-results.json`, and regenerates
`engine/defense_params.h`, `tests/defense_model_fixtures.h`,
and the numeric blocks of this document.

## 1. Inputs, pools, and the features sidecar

The phase-2 label rows carry per-pair features but not the raw
public counts the shared C++ evaluator needs (unseen counts are
computed against the *whole* hand, and riichi decisions list only
the drawn tile as a candidate, so the rows alone undercount the
discarder's hand). The labeler therefore emits a third output,
`features.jsonl`: per decision point, the public counts `pub[34]`,
the discarder's closed-hand counts `self[34]`, the seat's
nukidora counts, and -- since the closure -- the log's **honba
rate** (the labeler's per-file ron honba charge: 1000 for
tournament logs, 200 otherwise), snapshotted at exactly the
program point the rows are emitted from. The manifest carries
the same rate per review. Gates on the v3 regeneration:

- `labels.jsonl` md5 unchanged: `980e57f10c1aa0621daa987c3ab05e6a`;
  the manifest is identical to v2 except the added `honba_rate`
  column.
- The phase-2 audit reproduces (200 ron records, 198 exact, the
  same 2 explained anomalies).
- Reconstruction check inside the fit: for every one of the
  346,258 row x opponent pairs, `unseen == 4 - pub[t] - self[t]`
  -- **0 mismatches**. This is a corpus-wide *labeler* diagnostic (all
  pools, tournament included) and is reported separately from
  every model diagnostic; tournament rows feed no model number
  anywhere (the fit's `--selftest` proves this by scrambling
  tournament contents and requiring every fitted quantity to be
  bit-identical).

Definitions (shared by labeler, fit, and C++):

- `pub[t]` = every publicly known copy of type t: all seats'
  discard histories (called-away tiles included), all meld
  tiles, dora indicators, nukied Norths.
- `unseen(t) = 4 - pub[t] - self[t]`, where `self` is the
  discarder's closed hand.

The manifest is validated fail-closed against an allowlist of
(rules_tag, split) combinations -- (ranked, train),
(ranked, validation), (ranked-gold, auxiliary),
(tournament, excluded) -- and CV folds are built by `group_id`,
so a mistagged or duplicated log cannot silently enter a fit.
Label invariants are asserted over the model pools: no
exactly-safe pair is a legal ron, no legal ron is non-tenpai,
no riichi-accepted opponent is non-tenpai (all counts 0).

Pool composition (generated from the manifest; the earlier
"one player's Jade-room games" description was wrong for the
train pool and is corrected here):

<!-- GEN:pools -->
| pool | games | decisions | candidate pairs |
|---|---|---|---|
| ranked train | 26 (unknown 1, 天鳳 1, 雀魂 24) | 7366 | 182762 |
| ranked train, Majsoul-confirmed only | 24 (雀魂 24) | 6861 | 170012 |
| ranked validation | 7 (雀魂 7) | 2026 | 50376 |
| ranked-gold auxiliary | 6 (雀魂 6) | 1308 | 32344 |
| tournament (excluded) | 9 (雀魂 9) | 3324 | 80776 |
<!-- /GEN:pools -->

The ranked train pool is 24 Majsoul (Jade room) games plus one
Tenhou log (`81ced4b28eb6de9c`) and one log of unknown platform
(`6c7c2bfab0f08b45`). Consequences, settled in the closure:

- **Payment and ura** are fitted on the Majsoul-confirmed
  ranked train games only (24), because their honba rate and
  scoring rules are certain there.
- **Danger** keeps all 26 unless the pre-registered sensitivity
  check (section 3) shows a material difference.

## 2. Danger model form

Per opponent i and candidate tile t (spec section 3):

```
p_i(t) = pi_i * r_i(t)
```

- **pi (tenpai probability)**: logistic on
  `[1, remainingDraws/55, oppDraws/19, oppMelds]`. Riichi
  accepted => pi = 1 structurally (verified in the labels:
  tenpai rate of riichi-accepted opponents is exactly 1.0).
  Meld count follows the tracker: pon/daiminkan/ankan count,
  kakan adds none, **nukidora does not count** (plan 5(b)9) --
  pinned by a C++ test that nukidora changes neither pi nor p.
  **Sample unit (closure fix):** pi is a property of a
  (decision, opponent) slot, not of a candidate pair; the
  original fit silently weighted slots by their candidate
  count. Both weightings were fitted and compared under a
  pre-registered rule (adopt the deduplicated fit iff it beats
  the pair-weighted fit on both combined-p validation
  metrics). Both counts are reported in the generated block
  below and in the results JSON.
- **r (legal-ron probability given tenpai)**: logistic on
  `[1, sujiPartial, sujiFull, kabeOneChance, kabeNoChance,
  unseen, terminal, nearTerminal, middle]`, reference cell =
  kabe open + honor. Fitted on tenpai, non-exactly-safe pairs.
  Feature definitions:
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
- Regularization: L2, lambda chosen by game-grouped
  (group_id) 5-fold CV on the train split. Optimizer: scipy
  L-BFGS-B on the exact penalized objective; deterministic,
  and it **fails closed** -- a non-converged or non-finite fit
  raises, and every fit's convergence record lands in the
  results JSON.
- Monotonicity: the unseen coefficient is checked after every
  fit; if it came out negative the fit is redone with the
  coefficient bounded >= 0 (not needed in this run). Unit tests
  pin the monotonicity plus the suji/kabe orderings.

Fitted weights (adopted model):

<!-- GEN:weights -->
```
pi: [-3.1137, -1.7428, +3.0745, +1.9243]
r:  [-2.3234, -0.1040, -0.4713, -0.1236, -0.6541, +0.1024, -0.1281, +0.1257, +0.3449]
```

pi unit adopted: **slots** (train non-riichi rows: 166248 candidate pairs = 13367 unique (decision, opponent) slots). lambda: pi = 1.0 (CV log-loss 0.2401), r = 30.0 (CV log-loss 0.3517).
<!-- /GEN:weights -->

## 3. Validation (ranked validation split: 7 games, 50,376 pairs)

Combined p over all candidate pairs (the honest headline; the
actual-discard subset is reported in the same block):

<!-- GEN:validation -->
| model | Brier | log-loss |
|---|---|---|
| fitted logistic (26 games, slot pi) **(adopted)** | 0.013432 | 0.053569 |
| fitted logistic (final pool + gold) | 0.013440 | 0.053670 |
| fitted logistic (26 games, pair-weighted pi) | 0.013439 | 0.053633 |
| fitted logistic (Majsoul-only 24 games) | 0.013412 | 0.053470 |
| baseline B (genbutsu/suji naive, pair pi) | 0.013533 | 0.055042 |
| baseline B (genbutsu/suji naive, slot pi) | 0.013525 | 0.054971 |
| baseline A (exact-safety only) | 0.014800 | 0.076553 |

Actual-discard-only subset (n = 4052): adopted model Brier 0.008347, log-loss 0.033762 (per-variant values in the results JSON).

Combined-p calibration (adopted model, deciles):

| bin | n | mean predicted | realized |
|---|---|---|---|
| 0 | 5037 | 0.0000 | 0.0000 |
| 1 | 5038 | 0.0007 | 0.0000 |
| 2 | 5037 | 0.0013 | 0.0000 |
| 3 | 5038 | 0.0019 | 0.0000 |
| 4 | 5038 | 0.0027 | 0.0000 |
| 5 | 5037 | 0.0038 | 0.0002 |
| 6 | 5038 | 0.0061 | 0.0020 |
| 7 | 5037 | 0.0116 | 0.0091 |
| 8 | 5038 | 0.0313 | 0.0236 |
| 9 | 5038 | 0.1064 | 0.1155 |

Stage metrics (adopted model, validation): pi on unique slots n = 3689: Brier 0.0663, log-loss 0.2272; pi on candidate pairs n = 46011: Brier 0.0623, log-loss 0.2143; r n = 7022: Brier 0.0954, log-loss 0.3371.
<!-- /GEN:validation -->

**Adoption gate: passed.** The fitted model beats baseline A
and both baseline-B pi forms on both metrics, so the fitted
logistic ships as the model (`kDefenseModelKind =
FittedLogistic`). The margin over the naive baseline B is
modest -- baseline B is a strong naive model because most pairs
are far from tenpai threats; the fitted model's edge is finer
pi gradation plus the kabe/unseen terms. The pool sensitivity
check (Majsoul-only 24 vs the full 26, same pi unit) improved
both metrics by only ~0.1-0.2% relative, below the
pre-registered 0.5% materiality threshold, so the danger pool
stays at 26 games: the Tenhou and unknown-platform logs are not
measurably hurting the danger fit. Exact figures:
`pool_sensitivity` in the results JSON.

On calibration: the combined-p deciles (in the generated
block) track well at the dangerous end and overpredict
somewhat in the mid deciles. pi's deciles track closely. r's
deciles are noisy (its predictions span a narrow band while
realized rates bounce around it): r's within-tenpai ranking
signal is weak and most of its value is level-setting. This is
stated plainly: r is the model's soft spot, and phase 4's
behavior should be sanity-checked against it. Full calibration
tables: `tools/defense-phase3-results.json`.

## 4. Gold-pool decision

<!-- GEN:gold -->
Final pool: Brier 0.013432, log-loss 0.053569. Final pool + gold: Brier 0.013440, log-loss 0.053670. gold_helps = false; adopted pool = ranked26.
<!-- /GEN:gold -->

**Decision: train pool only** (the adopted danger pool, without
gold). Wording corrected in the closure: the pre-fit design
note said "adopt the better-supported pool; ties go to
train-only" -- it did not literally pre-register a both-metrics
rule. The implementation gate does require both metrics to
improve, and gold in fact worsened **both** metrics, so the
outcome is the same under any reading of the rule. Gold stays
an auxiliary pool for future, larger refits.

## 5. Payment model

Buckets: (opponent dealer/child) x (riichi / open / dama) x
(public dora band 0 / 1 / 2+), over the positive (legal-ron)
pairs of the **Majsoul-confirmed ranked train games only**
(24 games; the Tenhou and unknown-platform logs are excluded
because their honba rate and scoring rules are not certain).
The bucket value is the mean **base** payment (label
`ron_points` with the honba charge stripped at each log's own
rate: base = ron_points - honba_rate * honba; inference
re-adds 200 * honba, the Majsoul rate the C++ evaluator
serves). Shrinkage: bucket means shrink toward their
(dealer x state) parent means with k = 10 pseudo-counts;
parents shrink toward the global mean the same way.

**State classification (closure fix):** state is riichi first,
then *true openness* from the meld kinds -- an opponent whose
only meld is an ankan is **dama (menzen)**, not open; kakan
keeps its pon's openness; nukidora never opens. The C++ side
mirrors this exactly (`SeatPublicInfo.openMeldCount`,
`paymentStateOf()`), with tracker-level regression tests for
ankan-only / pon / kakan / nuki.

Public dora count = public copies of dora types + 1 per nukied
North (a nukied North under a North-pointing indicator counts
twice, matching the scoring rule fixed in the score.cpp pass).

<!-- GEN:payment -->
Positive (legal-ron) pairs in the payment pool: 2989 over 24 games; global mean base payment 8737.8.

```
counts [dealer][state][band 0/1/2+]:
  child: dama (2, 21, 273)  open (10, 20, 479)  riichi (19, 76, 804)
  dealer: dama (0, 6, 158)  open (12, 31, 314)  riichi (0, 18, 746)
table (points, base + ura uplift on riichi rows):
  child: dama (6861, 7356, 7990)  open (5156, 5211, 7489)  riichi (6694, 9654, 9472)
  dealer: dama (10897, 11311, 10986)  open (5555, 9061, 8942)  riichi (14002, 10903, 14156)
```
<!-- /GEN:payment -->

Thin cells (n <= ~30) are shrinkage-dominated and should be
read as "parent mean, weakly adjusted", not as measurements.
Band 0 is nearly empty because rons happen late, when much is
public.

### Validation of the frozen table (closure-2)

The table above and rho were frozen after the fit and then
scored, unchanged, on the ranked validation games (7 games;
GPT reaudit item 7.3). Two estimands, matching the two ways
the table is used:

- (a) every positive legal-ron pair: predicted **base**
  (riichi rows divided back by rho -- the uplift is not part
  of the base estimand) vs the label base (honba stripped at
  each log's own rate).
- (b) every actual ron: predicted payment **with** the ura
  uplift (the table as shipped) plus the honba charge at the
  log's own rate, vs the discarder's realized payment from
  the log's hora deltas (kyotaku excluded on both sides --
  the discarder never pays the pool). Pairs whose opponent
  did not actually ron this discard are unmatched and
  excluded.

<!-- GEN:payment_validation -->
(a) Positive legal-ron pairs, base estimand: n = 758; predicted mean 8917, realized mean 8837, MAE 2890.

| dealer | state | n | pred mean | realized mean | MAE |
|---|---|---|---|---|---|
| child | dama | 46 | 7907 | 7070 | 2412 |
| child | open | 127 | 7435 | 5646 | 3648 |
| child | riichi | 241 | 7479 | 8398 | 2553 |
| dealer | dama | 32 | 10986 | 12003 | 2865 |
| dealer | open | 85 | 8942 | 7540 | 3604 |
| dealer | riichi | 227 | 11177 | 11486 | 2658 |

(b) Actual rons, uplifted estimand: n = 37 (unmatched 1); predicted mean 9852, realized mean 7586, MAE 3620.

| dealer | state | n | pred mean | realized mean | MAE |
|---|---|---|---|---|---|
| child | dama | 3 | 8057 | 3933 | 4130 |
| child | open | 10 | 7709 | 7090 | 2754 |
| child | riichi | 10 | 9592 | 8100 | 2503 |
| dealer | dama | 0 | -- | -- | -- |
| dealer | open | 6 | 9009 | 6283 | 4497 |
| dealer | riichi | 8 | 14162 | 9912 | 5249 |
<!-- /GEN:payment_validation -->

Read the cells with their n: several are thin, and (b)'s
counts are the validation games' actual ron counts, not a
sample under our control. No pass threshold is imposed post
hoc; the numbers are reported so phase 4 can judge how much
trust C deserves. The C++ inference path over the same table
is pinned by a generated fixture grid
(`tests/defense_payment_fixtures.h`: dealer x state x band x
honba), checked in test_defense.

## 6. Ura decision

Labels exclude ura (a counterfactual discard's ura is
unknowable), so riichi buckets are uplifted by a factor rho
estimated from the corpus's **actual** riichi rons in the
Majsoul ranked train games: for each, the discarder's realized
payment (from the log's hora deltas) over the label's
ron_points for the actual tile.

**Estimand (closure fix):** rho is a ratio of sums over
**honba-stripped** amounts on both sides --
(realized - rate*honba) / (label - rate*honba), each log at
its own rate -- because rho scales the base-payment table
(honba is re-added at inference). The pre-closure fit divided
honba-*included* amounts and applied the result to the
honba-stripped table: a mismatched estimand (the error is
small at these honba counts, but it was the wrong quantity).
The log scan is anchored explicitly at the labeler's
`event_index` (which indexes the event list *without* the
leading `review_meta` record): the anchored event must be the
discarder's dahai of the actual tile, and a misalignment
raises instead of scanning a shifted window.

<!-- GEN:ura -->
Riichi rons: n = 42 (unmatched 0, excluded non-positive base 0). Honba-stripped sums: paid 501900 / label 396300 -> ratio-of-sums **1.2665** (adopted rho). Mean-of-ratios 1.3281, median 1.0000. Dealer split 1.3617 (n = 17), child split 1.1293 (n = 25) -- reported, not adopted. Honba-included ratio-of-sums (the pre-closure, wrong estimand): 1.2633.
Control (non-riichi): n = 50, honba-stripped ratio-of-sums **1.0000** -- exactly 1.000, as required (the fit raises otherwise).
<!-- /GEN:ura -->

Modeling choice, stated as such: rho scales the riichi bucket
means in `kDefensePaymentBase`; non-riichi buckets are
unscaled. The dealer/child split is reported in the generated
block but **not** adopted (too thin to split on). rho should
be re-estimated when the corpus grows.

## 7. Deliverables in the tree

- `engine/defense_params.h` -- generated parameters (pi/r
  weights, baseline A/B parameters for the fallback path,
  payment table, rho, adopted-model selector).
- `engine/defense.h/.cpp` -- `dangerFeatures`, `tenpaiProb`,
  `ronProbGivenTenpai`, `dealInProb`, `publicDoraCount`,
  `expectedRonPayment`, and (closure) `paymentStateOf` with
  `SeatPublicInfo.openMeldCount` / `CallKind` tracker support.
  No decision path calls them.
- `tests/defense_model_fixtures.h` -- generated fixtures
  (raw public inputs + Python pi/r/p); `test_defense` pins
  C++/Python agreement within 1e-6, exact-safety = 0,
  riichi pi = 1, unseen monotonicity (direct and end-to-end),
  suji/kabe orderings, payment honba/dora behavior, the
  payment-state classification, nuki-invariance of pi, and
  (closure) fixture finiteness / [0,1] range -- a NaN must
  fail, not slip past the tolerance check.
- `tools/fit_defense.py` + `tools/defense-phase3-results.json`
  -- the reproducible fit, its full numeric record, and
  `--selftest` (manifest validation, payment-state
  classification, the honba-stripped ura estimand on synthetic
  records including a 1000-rate log, anchored-scan refusal,
  and tournament-content invariance of every fitted quantity).
- `tools/defense_labels.cpp` -- the features sidecar (labels
  output unchanged, md5-pinned above) and the manifest's
  honba_rate column.

## 8. Gates

Closure run, all green:

- make test: shanten 76, score 122, ev 107, defense 66,
  bot_tracker 15, sim 107 -- all pass (test_defense 53 -> 66
  with the classification / invariance / finiteness checks).
- scripts/bot_test.py: 47/47.
- defense_oracle over all 48 logs: 48/48 clean, 441 kyoku,
  32,751 prefixes, 0 mismatches (the oracle's independent
  recomputation now also covers openMeldCount).
- fuzz: 2,003 kyoku, violations 0, fallbacks 0.
- evcorpus bitwise check vs the post-scorefix reference:
  **PASS, bitwise identical (380/380, mismatches 0)**; user
  CPU 1,307 s. Expected -- the closure touches no EV decision
  code -- but the gate was run, not assumed.
- fit --selftest: 8 groups passed, including the full-pipeline
  tournament-invariance run.

Closure-2 run, all green:

- make test: shanten 76, score 122, ev 107, defense 67
  (66 + the payment fixture-grid check), bot_tracker 15,
  sim 107 -- all pass.
- scripts/bot_test.py: 47/47.
- defense_oracle over all 48 logs: 48/48 clean, 0 mismatches.
- fit --selftest: 11 groups (8 + meld-kind allowlist + the
  two forced fallback-emitter directions).
- Labeler rerun with the meld audit: labels.jsonl md5
  unchanged (980e57f10c1aa0621daa987c3ab05e6a),
  features.jsonl and manifest.csv byte-identical to v3; the
  audit's only diff vs v3 is the new meld-audit line.
- evcorpus was NOT rerun: closure-2 touches no C++ decision
  code (labeler tool, fit script, tests, docs only), so the
  closure-1 bitwise result stands.

## 9. Known limitations

- **Selection bias (inherited from phase 2)**: the candidate
  *sets* are all legal discards, but the positions and hands
  that produce them are human-shaped -- humans rarely reach
  the states where the most dangerous tiles must be chosen,
  so the top of the danger range is thinly sampled (the top
  p decile is well calibrated on what exists). The
  all-pairs validation mitigates but cannot remove this.
- r's ranking signal within tenpai pairs is weak (section 3).
- Payment band 0 is nearly empty (section 5); rho rests on a
  small n (section 6). Payment predictions are now scored on
  the validation split (section 5, closure-2), but the
  actual-ron cells rest on the validation games' ron counts,
  so C's calibration is coarsely verified, not precise.
- pi's features are progression-only; opponent hand-shape
  signals beyond meld count (e.g. discard composition) are
  phase-4+ refinements, not fitted here.
- Validation rests on 7 independent games; pair counts are
  not independent samples (within-game correlation), so the
  metric gaps should be read as directional, not as precise
  effect sizes. The legal-ron label means "could legally
  ron", not "would have ronned" (a pass is always possible);
  phase 4 must treat `p * C` as an approximation of expected
  loss on that basis.
- Transfer beyond this corpus's population (mostly one
  player's Majsoul Jade games) is unvalidated.

## 10. Closure record (audit findings -> fixes)

GPT audit (`docs/consult-gpt-phase3-audit-2026-12-09.md`):

1. Ura estimand included honba -> recomputed honba-stripped
   at per-log rates, sums/counts/control recorded, synthetic
   honba>0 regression tests (section 6).
2. Payment table in the doc disagreed with the JSON/header in
   all 18 cells -> doc, JSON, and header are now generated
   from ONE fit run; the doc's tables are spliced from the
   results JSON (this section's GEN blocks).
3. Non-Majsoul logs in the payment pool with an assumed
   200 rate -> payment/ura restricted to Majsoul-confirmed
   logs; per-log rates surfaced in sidecar + manifest; pool
   composition documented (section 1).
4. pi's sample unit misdescribed -> deduplicated variant
   fitted and adopted under the pre-registered rule; both
   counts reported (section 2).
5. Split hardening -> (rules_tag, split) allowlist fail-closed,
   group_id CV folds, tournament excluded from all model
   diagnostics, tournament-invariance regression test
   (section 1).
6. Ankan misclassified as open in payment state -> true
   is_open from meld kinds in the fit; `openMeldCount` +
   `paymentStateOf` in C++; regression tests on both sides
   (section 5).
7. (P2, cheap items) `fit_logistic` now fails closed on
   non-convergence and records convergence; fixture tests
   assert finiteness and [0,1] range.

Codex verification
(`docs/consult-codex-phase3-verify-2026-12-09.md`):

1. Ura scan relied on the metadata-row offset -> the scan is
   anchored explicitly at the labeler's event indexing and
   asserts the anchored event is the decision's dahai
   (section 6). Its reference numbers (honba-included 1.250984
   vs honba-stripped 1.254043 on the old 26-game pool) are
   superseded by the corrected-pool recomputation in
   section 6.
2. Gold "pre-registered" wording -> corrected (section 4);
   the outcome is unchanged (gold lost on both metrics).

Closure-2 (Codex re-verification,
`docs/consult-codex-phase3-reverify-2026-12-09.md`; GPT
reaudit, `docs/consult-gpt-phase3-reaudit-2026-12-09.md`):
the reaudit closed 6 of the 8 items above; the remaining
three are closed here.

1. Baseline-B fallback emitter (the Codex must-fix; GPT
   7.2): the emitted baseline B was chosen by the *fitted*
   model's pi unit, and `emit_params` re-picked the fitted
   diagnostic weights by validation log-loss -- a future B
   win could have shipped a different model than the JSON
   records. All generated artifacts are now driven by the
   recorded selections: a winning B form emits *that* form,
   and the diagnostic fitted weights are the recorded
   fitted variant's. Regression tests force B wins in both
   unit directions against sentinel values and assert
   header / fixture / record coherence (fit --selftest).
2. Meld-count direct audit (GPT item 6 remainder): the
   labeler cross-checks, at every decision snapshot, its
   own meld list -- the list serialized into the label
   rows -- against the PublicTracker fed the same stream:
   21,400 decision x opponent comparisons over the model
   pools (ranked + ranked-gold), **0 mismatches**;
   corpus-wide 28,048 / 0, including 4,293 checks over
   seats holding melds and 14,172 over seats with
   nukidora. Mismatches are anomalies and fail the labeler
   run. The fit also fails closed on unknown meld kinds.
3. Payment validation (GPT 7.3): section 5's frozen-table
   scores. (a) is the estimand the table was built for and
   is level-calibrated overall (8,917 vs 8,837); its
   largest cell errors are child open (overpredicts:
   7,435 vs 5,646) and child riichi base (underpredicts:
   7,479 vs 8,398). (b) overpredicts (9,852 vs 7,586), but
   it conditions on the ron actually occurring on the
   human-chosen discard and rests on 37 rons, so its level
   gap is a small-n, selection-flavored reading. Nothing
   was refitted or tuned on validation.

Regeneration note: a full refit in *this* environment
reproduces the committed weights only to ~1e-13 relative
(scipy optimizer last-bit drift against the environment
that generated the closure-1 artifacts; decile bins of
near-constant predictors also shift by tie order). The
unmodified pre-closure-2 code drifts identically, and the
fixed code's output is byte-identical to the unmodified
code's output here, so the drift is pre-existing and not
an effect of these fixes. The committed artifacts keep
their closure-1 bytes; item 3's section was added by
scoring the frozen committed table (`--extend-results`),
not by a refit.

Closure-3 (test adequacy only; Codex reverify3's single
must-fix, also GPT reaudit2's non-blocking note): the two
opposite-unit sentinel selftests previously re-derived the
B selection inline before building the emit stash, so they
would still have passed had the production selection
regressed to the fitted unit. The selection is now a single
shared function, `select_bb_emit()`, called verbatim by
`compute_results` and by both sentinel cases. Mutation
evidence: reverting `select_bb_emit` to the pre-closure-2
fitted-unit behavior makes BOTH sentinel cases fail (each
mutation run aborted with AssertionError at the header
B-unit assertion; the case order was swapped for the
second run so each case was exercised first), and
restoring the selector returns the selftest to 11/11
groups. Also folded in from GPT reaudit2: `extend_results`
skips a stale `payment_validation` block when inserting
the fresh evaluation after `payment`, and
`payment_validation`'s scope string takes the validation
game count from its input instead of a hard-coded 7 (the
committed JSON keeps its current scope text, correct for
the present corpus; the fix governs future runs). No
shipped artifact changed: `defense_params.h`,
`defense_model_fixtures.h`, and the results JSON are
byte-identical to closure-2.
