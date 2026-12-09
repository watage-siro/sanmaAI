# Defense D1 phase 2: log replay, teacher data, legality audit

Implements phase 2 of `docs/defense-v0-plan-2026-12-08.md`
(section 4): an all-seats replay of the real Majsoul sanma logs
that emits teacher rows for the phase-3 danger-model fit, plus a
legality audit of the generator against the logs' own hora
records. No gameplay code was changed in this phase; the only
new code is the tool itself.

## Tool

`tools/defense_labels.cpp` (Makefile target
`build/defense_labels`):

```
build/defense_labels <logs-dir> <corpus-index.csv> <out-dir>
```

Outputs in `<out-dir>`: `labels.jsonl` (teacher rows),
`manifest.csv` (game-level split). The audit report is printed
to stdout; the exit status is nonzero while unexplained
anomalies remain. `tools/calibrate.cpp` was deliberately not
reused (target-seat only, melds as counts without composition,
post-discard sampling, target-only furiten — plan section 2.3).

The replay tracks every seat with physical tiles (red fives
separated), full meld composition, whole-hand river furiten per
seat (mirroring the sim's `legalRon` / `evalWin` / pass-furiten
semantics), ippatsu windows, situational yaku (houtei on the
last discard, chankan on kakan, kokushi-only on ankan), and
double ron (both opponents evaluated independently at every
window). Public features come from the phase-1
`PublicTracker` (`engine/defense.h`), snapshotted BEFORE the
discard is applied. Rows of one decision are buffered until its
ron window resolves, so the realized outcome (who actually
ronned the actual discard) is written into the rows themselves.

Corpus: all 48 logs in `~/workspace/gokujan/logs/` (index
`~/workspace/gokujan/corpus-index.csv`): 33 ranked (Jade room,
main account), 6 ranked-gold (Gold room, sub-account), 9
tournament. A full run takes ~40 s locally, so no Actions run
was needed.

## Row schema (labels.jsonl, one JSON object per row)

One row per (discard decision × physical candidate tile of the
discarder). Rows of a decision share the decision-level fields.

Decision level:

| field | meaning |
|---|---|
| `review_id` | corpus review id of the hanchan |
| `decision_id` | per-file sequential decision counter |
| `kyoku_index` | kyoku within the hanchan (0-based) |
| `event_index` | index of the dahai event in the log stream |
| `honba`, `oya`, `round_wind` | kyoku state (round wind as tile index, 27=E) |
| `discarder` | seat making the decision |
| `scores` | the three seats' scores at the decision |
| `kyotaku_pool` | riichi sticks on the table |
| `remaining_draws` | draws left in the wall (primary progression axis) |
| `draws` | per-seat draw counts so far this kyoku |
| `dora_indicators` | indicator tile names so far |
| `discarder_riichi`, `discarder_melds` | discarder's own state |
| `is_riichi_declaration` | this decision is a riichi declaration discard |
| `tsumogiri` | the actual discard was tsumogiri |
| `outcome_ron_by` | seats that actually ronned the actual discard ([] if none) |

Candidate level:

| field | meaning |
|---|---|
| `tile`, `tile_type`, `red` | the candidate discard (name, tile index, red-five flag) |
| `actual` | this candidate is the tile actually discarded |

Per-opponent level (`opponents`, one entry per other seat):

| field | meaning |
|---|---|
| `seat`, `draws`, `dahai_count` | opponent identity and progression |
| `riichi`, `dbl_riichi` | opponent riichi state |
| `decl_tile`, `decl_ordinal` | riichi declaration tile and its discard ordinal (null / -1 if none) |
| `nuki_count` | opponent's nukied Norths |
| `melds` | opponent's melds as `{kind, tiles[]}` (composition, not counts) |
| `river` | opponent's discard history (tile names, in order) |
| `passed` | tiles the opponent passed after their riichi was accepted |
| `tenpai` | GROUND TRUTH: opponent was actually tenpai at this moment |
| `legal_ron` | GROUND TRUTH: opponent would legally ron this candidate (furiten- and yaku-exact, situational yaku included) |
| `ron_points` | payment if ronned: `paymentsFor().ron + honba_rate × honba`, kyotaku excluded, ura dora NOT counted (unknowable counterfactually; plan 5(b)4 leaves ura treatment to phase 3). `honba_rate` is 200 for ranked / Gold-room games and 1000 for tournament games (see audit) |
| `ron_han`, `ron_fu` | the winning hand's han / fu under the same convention |
| `exactly_safe` | phase-1 exactly-safe predicate (own-river genbutsu or passed-after-riichi) against this opponent |
| `unseen` | unseen count of the candidate tile type (wall + opponents' hands, from public information) |

Labels (`tenpai`, `legal_ron`, `ron_points`) are Majsoul-truth:
they include the labeler-side adjustments of the audit section
below (ittsu / shousangen / doukou and nukied-North indicator
dora), because phase 3 must fit against the real game's
payments, not against the engine's current scoring gaps.

## Headline counts (48 logs, 441 kyokus)

| | combined | ranked (Jade) | ranked-gold | tournament |
|---|---:|---:|---:|---:|
| games | 48 | 33 | 6 | 9 |
| kyokus | 441 | 298 | 40 | 103 |
| decision points | 14,024 | 9,392 | 1,308 | 3,324 |
| with ≥ 1 tenpai opponent | 4,717 (33.6%) | 3,087 (32.9%) | 464 (35.5%) | 1,166 (35.1%) |
| under threat (opp riichi accepted or ≥ 2 melds) | 3,343 (23.8%) | 2,155 (22.9%) | 314 (24.0%) | 874 (26.3%) |
| candidate rows | 173,129 | 116,569 | 16,172 | 40,388 |
| label positives (row × opponent legal ron) | 6,050 | 3,931 | 547 | 1,572 |
| ron hora records | 200 | 140 | 19 | 41 |

- **Decision points with at least one tenpai opponent:
  4,717** — the figure the plan previously only bounded below
  by 2,079, now exact (ranked pool alone: 3,087 of 9,392 =
  32.9%). Decision × opponent slots: 28,048, of which tenpai
  slots 5,519 (19.7%).
- Label positive rate: 6,050 / 346,258 row × opponent pairs
  (1.75%).
- Decisions under an accepted opponent riichi: 2,533.
- Actual ron hora records: 200 (198 ronned decisions, 1
  double-ron window); tsumo hora records: 192.
- Exactly-safe false positives: **0** (the phase-1 gate holds
  on real logs at full scale).
- Duplicate reviews (identical event stream): **0 groups** —
  no hanchan appears twice in the corpus.

## Split manifest (manifest.csv)

Game-level split by hanchan, never by decision point
(`review_id, rules_tag, platform, split, group_id,
kyoku_count, decision_points`):

- `ranked` (Jade) is the primary training pool: 26 games /
  7,366 decisions train, 7 games / 2,026 decisions validation
  (validation share 21.6% of ranked decisions).
- `ranked-gold` is a separate auxiliary pool (split =
  `auxiliary`, 6 games / 1,308 decisions): different opponent
  level (Gold room, 雀傑★1–3); phase 3 decides whether to
  include it, possibly with a room indicator. It is NOT merged
  into the primary pool.
- `tournament` is excluded from training (9 games / 3,324
  decisions), per the plan (different rules: honba 1000, see
  below).

## Legality audit

Every actual ron in the corpus (200 hora records) was checked
at its decision point: the labeler must predict the ron legal,
and the payment must equal the recorded deltas exactly
(winner = ron payment + honba charge + kyotaku collected;
discarder = −ron payment; bystanders = 0), with the hora
record's `ura_markers` applied. Tsumo payments and score /
kyotaku continuity are checked at every `start_kyoku`.

First run: 26 ron payment mismatches (13 events) + 3 score
discontinuities. All were diagnosed to ground truth; the
diagnosis found three genuine scoring gaps in
`engine/score.cpp` and one corpus-rules fact:

1. **Tournament honba is 1000 per honba** (ranked / Gold:
   200). Five-plus ron records fit exactly only at 1000
   (e.g. 51edce21829cfbb2 @103: 2000 + 1000×1 = 3000;
   @782: 12000 + 1000×4 = 16000). The tool takes the rate from
   the corpus index tag. This halved the mismatches (52 → 26
   lines).
2. **`score.cpp` has no ikkitsuukan.** 7 rons were underpriced
   by exactly the ittsu han: 2a290c08e49fe4ed @571,
   8564a9a7f4da2aa2 @392, 8c2f66c60f870cbf @560,
   c8a5d4e2ec5c6645 @558 and @621, e7d1e12f139d7b48 @246,
   f6143c985a36e4ee @455. The check is decomposition-aware:
   a chinitsu hand whose counts contain 1–9 but whose valid
   decompositions never use the straight (51edce21829cfbb2
   @782) matched unadjusted, as it should.
3. **`score.cpp` has no shousangen** (nor sanshoku doukou;
   no corpus instance of the latter). 1 ron:
   683af4f95e793878 @346 (chun triplet + hatsu triplet + haku
   pair, +2 han → baiman).
4. **Nukied Norths also count as dora under indicators.**
   Majsoul scans the nukied Norths for indicator dora, on top
   of the flat nukidora bonus: whenever a regular or ura
   indicator points at North, each nukied North is one more
   dora. 4 rons: 100bb68995669c99 @776 (+4 han → kazoe
   yakuman), c3019082641262b0 @448 (+1, via ura),
   e59866ad3d55c352 @453 (+2, via ura) and @655 (+1).

Items 2–4 are implemented as labeler-side adjustments inside
the tool only (`missingYakuBonus` decomposition enumerator +
`nukiIndicatorDora` in `evalRon`), so the emitted labels carry
the real game's payments. `engine/score.cpp` itself was NOT
modified: it is gameplay code, and changing it is outside
phase-2 scope (see Findings).

After the adjustments: **198 of 200 ron records match
exactly, zero new mismatches, legality 200/200, exactly-safe
false positives 0, tile conservation clean in all 441
kyokus.** Two anomaly events remain, both explained external
artifacts (kept visible in the audit output on purpose):

- `51edce21829cfbb2 @372` — ron payment 7700 predicted vs
  8000 recorded for a 4-han 30-fu hand. The ranked corpus
  proves ranked Majsoul has NO kiriage mangan (several
  4-han 30-fu rons match at exactly 7700); this tournament
  game's ruleset evidently rounds 4-han 30-fu up to mangan.
  Single instance, no contradicting instance in that game.
  The labeler keeps standard scoring; the affected candidate
  rows are confined to that one game.
- `e904d9238e37ecc5 @367` — one tsumo whose hora deltas in
  the log (−3100 / −6100 / +9200) disagree with the log's own
  next `start_kyoku` scores (−3500 / −6500 / +10000) by
  exactly 400 per payer: a log-internal data artifact (all
  other 391 hora records are internally consistent). The
  tool reports it and resyncs scores from `start_kyoku`, so
  nothing cascades and no label rows are affected (the kyoku
  ends at that tsumo).

## Self-consistency fixture (sim-generated log)

`sim_run --games 6 --seed 777 --log` produced 6 hanchan
(47 kyokus, 38 ron records), split per game and replayed with
the same tool. The sim log format differs from Majsoul logs in
three accounting ways, all verified mechanically:

- hora `deltas` exclude kyotaku transfers (they live in the
  sim's `hora_scores` events): every score discontinuity in
  the fixture (41 lines) is a positive pool multiple
  (+1000…+5000) in the recorded direction, nothing else.
- sim logs do not emit `ura_markers`: of the 38 ron records,
  21 match the labeler's payment exactly and all 17
  deviations are riichi winners whose recorded payment
  exceeds the labeler's by an ura-dora-plausible amount.
- zero `ron_not_predicted_legal`, zero tile-conservation or
  replay anomalies: the labeler's legality is a superset of
  the sim's, and its replay machinery (windows, furiten,
  hands) agrees with the engine that produced the log.

## Findings (for follow-up, NOT fixed in phase 2)

`engine/score.cpp` — the bot's own scoring — is missing
ikkitsuukan, shousangen and sanshoku doukou, and its
`countDora` does not count nukied Norths under indicators
pointing at North. The same gaps therefore exist in the bot's
hand evaluation and in every sim measurement to date (the
affected shapes are infrequent, but ittsu completions are
systematically undervalued by 2 han). Fixing score.cpp
changes gameplay: it belongs in its own step with the full
identity gates and a re-measurement, under the standing
debugging/correctness allowance — recommended as the next
correctness item before phase 3 fits against these labels.

## Outputs

- `~/workspace/defense-labels-out/labels.jsonl` (173,129 rows,
  ~174 MB) and `manifest.csv` — the phase-3 input set.
- Raw final audit report: `tools/defense-labels-audit.md`.

## Gates

Phase 2 touched no gameplay code (only the new tool, its
Makefile target, and docs), and the full identity gates pass:

- `make test`: shanten 76, score 96, ev 107, defense 36,
  bot_tracker 15, sim 105 — all passed, 0 failed.
- `scripts/bot_test.py`: 47 passed, 0 failed.
- `evcorpus check`: PASS, bitwise identical (380 positions,
  0 mismatches).
- `sim_fuzz --kyoku 1000`: 130 hanchan, 1,004 kyokus,
  violations=0, fallbacks=0.

