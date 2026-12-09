# Equivalence corpus + DP cache sweep (batch C3)

Date: 2026-12-08. Follows docs/consult-codex-perf-2026-12-08.md
step 1: before changing the DP memo cache size, pin the current
behavior in a bitwise equivalence corpus, then sweep cachePow2.
A size change is adopted only if replay CPU improves >= 5%
AND the whole corpus stays bitwise equal AND the full gates
pass.

## The corpus (tools/evcorpus.txt, tool tools/evcorpus.cpp)

380 positions, captured with the shipped default
(cachePow2 = 21):

- 18 targeted fixtures: tenpai ryanmen; dead-wait tanki (waits
  fully visible); swap-vs-stay shanpon; river-furiten tenpai;
  furiten-flag tenpai; the stage-3 chiitoi re-pairing route
  (SIM profile -- as a 14-tile LIVE position this shape is one
  of the evaluator's worst cases); kokushi at 11 and 9 yaochu
  types; honitsu + North pair; dora/red handling; riichi
  context; pressure + late junme; early wide 4-shanten (a
  5+-shanten version is the pathological class, minutes for
  one position, so the wide class is represented at 4); an
  exact pinzu/souzu mirror tie (the lowest-index tie-break
  must survive); nuki context; shanpon with live waits;
  chiitoi tenpai; kokushi tenpai.
- 362 positions replayed from the redesign-screening logs
  (measure 777002, EV seat, closed-hand draws), sampled by
  root cost class (cheapest discard's gated shanten):
  <= 2 shanten: 300 (SIM) + 16 of them re-evaluated under
  LIVE params; 3 shanten: 40; >= 4 shanten: 6. The wide
  classes are the evaluator's pathological tail, so they are
  represented by a bounded sample instead of their stride
  share; the underlying pool was 17,292 decisions (classes
  <=2: 13,273 / 3: 2,768 / >=4: 1,251).

Per position the corpus stores the complete evaluator input
(closed hand, visible counts, context incl. riichi / opponent
pressure / furiten, own-discard furiten set, turns ahead,
parameter profile) and the expected outputs as binary64 hex
bit patterns: every candidate discard in order (EV, win
probability, tsumo/ron channel split), the chosen tile, and
for every tenpai discard the dama and riichi evaluateHand
values on the reflected inputs. `evcorpus check` re-evaluates
and fails on any bitwise difference; `--pow2 N` overrides
EvParams::cachePow2 for the replay.

Capture cost (recorded for scale): 1,420 s user CPU for the
380 positions; peak RSS 437 MiB; 35.5M minor page faults.

## Prerequisite instrumentation

EvStats gained cacheProbes / cacheHits (FlatEvCache::find()
counts probes and hits; misses = probes - hits, since every
miss in the DP fill path is followed by exactly one insert --
verified on the corpus at every size: misses == inserts).
The game and bot paths do not read the new fields; no
behavior change.

## Sweep results (fixed corpus replay, this machine)

| cachePow2 | capacity | replay CPU (s) | vs 21 | probes | hits | misses = inserts | evictions | bitwise |
|---|---|---|---|---|---|---|---|---|
| 21 | 2,097,152 | 1503.1 / 1421.1 (2 passes) | -- | 165,472,207 | 127,721,804 | 37,750,403 | 1,362,667 | PASS |
| 20 | 1,048,576 | 1544.6 | +5.6% slower (vs 21 mean 1462.1) | 171,424,348 | 132,389,011 | 39,035,337 | 4,021,252 | PASS |
| 18 | 262,144 | 1659.5 | +13.5% slower | 220,650,200 | 170,800,587 | 49,849,613 | 19,340,301 | PASS |
| 16 | 65,536 | SKIPPED (developer decision) | -- | -- | -- | -- | -- | -- |

All tested sizes are bitwise identical on the whole corpus:
the direct-mapped memo is a pure cache, so its size cannot
change results, only speed -- and on this corpus smaller is
strictly slower. Evictions grow 3x (20) and 14x (18) versus
21, and the extra probes are recomputation of evicted states.
The pow2 16 pass was skipped on the developer's instruction:
with 20 already slower than 21, 16 cannot meet the >= 5%
gain rule, and the eviction trend (1.4M -> 4.0M -> 19.3M)
only steepens.

Allocation / page churn: real but not the bottleneck. Per
pass at pow2 21 the replay faults ~29M minor pages and peaks
at 417 MiB RSS (each candidate evaluator allocates a nominal
96 MiB table; the kernel commits it lazily, and fault +
zeroing costs ~100 s of sys time per pass). At pow2 18 the
churn nearly vanishes (170K minor faults, sys 2.7 s, RSS
305 MiB) -- yet the pass is the slowest of the three, because
recomputation from 19.3M evictions costs far more than the
fault overhead it saves. Shrinking the table to save memory
traffic is a net loss at every tested size; if memory churn
ever becomes the target, the lever is evaluator reuse /
allocation pooling (perf plan step 2 territory), not table
size.

## Decision

KEEP the shipped default cachePow2 = 21. No size met the
adoption rule (>= 5% CPU gain + bitwise equality + gates);
no code change to ev.h/ev.cpp defaults. The corpus and
checker stay in the repo as the regression gate for any
future perf step: `build/evcorpus check tools/evcorpus.txt`
must PASS bitwise before and after.

## Gates (2026-12-08, final tree)

- make test: shanten 76 / score 96 / ev 107 / sim 94, all pass.
- scripts/bot_test.py: 47 passed, 0 failed.
- fuzz (sim_fuzz): 130 hanchan, 1,004 kyoku, violations=0,
  fallbacks=0.
- Clean -Wall build of all targets (incl. tools): 0 warnings.

## Addendum (2026-12-09): reference re-captured after the score.cpp correctness fix

The score.cpp fix for the phase-2 audit gaps (ikkitsuukan,
shousangen, sanshoku doukou, nukied-North indicator-dora
stacking) intentionally changes evaluator outputs, so the
pre-fix reference no longer applies. Before re-capture, every
differing position was enumerated and attributed by ablation
(per-position checks against 14 evcorpus variants, each with a
subset of the four gap fixes reverted; a position restored to
bitwise PASS by reverting subset S and by no proper subset of
S is classified by that minimal sufficient revert set S):

- 126 / 380 positions bitwise identical to the pre-fix
  reference.
- 254 differ, by minimal sufficient revert set: G1 ittsu
  alone 226; G1+G3 9; G1+G2 6; G4 nuki stacking alone 4;
  G2 shousangen alone 3; G3 doukou alone 2; G1+G4 2;
  G1+G2+G3 2. No position was left without a restoring revert
  set. (Per-position classes:
  ~/workspace/sanma-ai-fixes/evcorpus-diff-classes.json and
  the ablate-*-results.txt files beside it.)
- Attribution caveat (Codex verification of cf69e11): a
  minimal sufficient revert shows that reverting S restores
  the old output for a position; it does not prove the listed
  fixes were its only influences. Scoring limits and EV
  branch selection can mask effects, and alternative revert
  sets were left unmeasured once a smaller set restored the
  position.

The reference was then re-captured from the same source logs
(redesign screening, measure 777002, chunks 0-5) with the
original sampling parameters (--sim-max 300 --live-max 16
--mid-max 40 --wide-max 6): the replay pool reproduced
exactly (17,292 decisions; classes <=2: 13,273 / 3: 2,768 /
>=4: 1,251) and the new file's input blocks (POS/HAND/VIS/
CTX/OD) are byte-identical to the old corpus for all 380
positions -- same corpus, new expected outputs. Post-fix
check against the new reference: see the batch status entry
in docs/status-2026-12-07.md. The pre-fix reference is kept
at ~/workspace/sanma-ai-fixes/evcorpus-reference-prefix.txt
for auditability.
