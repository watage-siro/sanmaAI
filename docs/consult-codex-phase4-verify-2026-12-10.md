# Codex pre-push verification: phase 4 implementation aca670f..f96bdde (2026-12-10)

Read-only, pre-push. Four rounds. Full logs:
`~/workspace/codex-phase4-verify.log` (round 1),
`~/workspace/codex-phase4-verify2.log` (round 2),
`~/workspace/codex-phase4-verify3.log` (round 3),
`~/workspace/codex-phase4-verify4.log` (round 4).
Gate record: `~/workspace/sanma-ai-fixes/PROGRESS-d1-phase4.md`.
Scope: the phase 4.1a–4.4 implementation (commits `b3990f7`, `cefe18f`,
`4365266`, `c925fe7`, `6ba84ee`, `b744c20`) plus the three must-fix
closure ranges below, checked against the integration contract
(`docs/defense-phase4-integration-contract.md`) and the rulings
addendum (`docs/defense-phase4-rulings-2026-12-10.md`, addendum wins).

## Round 1 — HOLD (range aca670f..b744c20; 140,429 tokens)

Passed: the ranking math (raw-point `A − L`, each opponent's expected
payment counted once, no deposit charge in `A`, `q` from the aligned
riichi evaluation, `D_reach` subtracted once, exact tie chain, shadow
re-qualification), the phase-3 freeze (six immutable MD5s match;
`defense.h` delta is only the prescribed draws supply; selector in new
files; no coefficient/parameter changes), and the saved gate evidence
(LIVE segments concatenate byte-for-byte to the 2,840-line baseline,
evcorpus 380/380, fuzz/oracle rerun clean). Six must-fixes:

1. OFF behavior when reading `honba`: the bot read `start_kyoku.honba`
   even with defense OFF; a null field aborted the bot (reproduced by
   Codex with defense OFF). Baseline ignores the field. Also: the
   shared validator passed negative opponent draw counts to the model
   and checked the four-copy limit only for the discard type.
2. Non-finite attack values were validated only after
   `evaluateDiscardsEv` sorted them (a NaN can violate the comparator's
   strict weak ordering first); fallback traces recorded `front.tile`
   instead of the actual legacy action.
3. The bot's wall gate (`wallLeft >= 3`) ran after the ON riichi scan,
   so it could trace/count a declaration and then return dama; the
   simulator applies the gate before scanning.
4. Failure diagnostics incomplete: riichi per-candidate failure causes
   were discarded by callers, traces emitted `eval_ok:false` with
   default zeroes, global fallbacks emitted the default
   `PUSH/UNCHANGED` label, and the loss-increase invariant was a flag +
   counter where the addendum requires a validation-mode assertion.
5. Post-riichi nuki execution removed the first matching North instead
   of the drawn individual (identical counts, so tests passed; the
   progress record's "drawn-copy preference is automatic" claim was
   wrong).
6. Verification gaps: `bot_test` compared assertion reports, not raw
   replies; no saved final-tree SIM action log; the saved ON smoke
   predated completion of the LIVE OFF gate; tie fixtures lacked the
   prescribed decisive `pAny` and safe-count cases.

Closure range `b744c20..5c2bad8` (commits `f91afaa`, `5710430`,
`c86e884`, `0b6f5e4`, `2c5e064`, `5c2bad8`), gates re-run in full.

## Round 2 — HOLD (delta b744c20..5c2bad8; 59,566 tokens)

Closed outright: must-fix 3 (wall gate moved before the scan) and 4
(failure reasons, null marking, `FALLBACK` label, validation-mode
assert). Partially closed: 1 (honba crash/fallback and negative-count
checks OK, but the new four-copy check added two signed `int`s before
comparing — overflow on malformed counts), 2 (non-finite values kept
out of the comparator and fallback trace fixed, but the root evaluator
silently erased invalid candidates instead of the §6.4 recorded
whole-decision fallback, and the change reached the OFF path
unconditionally), 6 (raw-reply capture and gate evidence OK, but the
decisive tie fixtures used `L = 300`, leaving the addendum §3 `L = 0`
cases uncovered). Plus one scope clarification: if OFF parity is meant
to cover ordered simulator callback state (`View.hand`), the
ruling-driven North-consumption change must be recorded as an explicit
exception. Codex accepted the same-platform gate method and the
platform-drift control experiment (unmodified `aca670f` diverges
identically on Actions; byte comparison is same-platform only),
independently byte-compared 1,205 bot reply lines, the 3,929-line SIM
pair, and all four LIVE segments — all matched.

Closure range `5c2bad8..5453213` (commits `b621737`, `d7889c0`,
`3cf8f40`, `5453213`); the parity-scope/nuki exception was recorded as
addendum §9. Gates re-run in full.

## Round 3 — HOLD (delta 5c2bad8..5453213; 99,052 tokens)

Closed: R1 (overflow-safe four-copy validation), R3 (decisive `pAny`
and safe-count cases pinned at exactly `L = 0` in both the dama
comparator and the riichi scan), R4 (addendum §9 defines the OFF
parity scope and the `View.hand` ordering exception). R2 partially
closed — the unconditional erase is gone, OFF callers pass a null
failure pointer and keep baseline behavior, ON callers receive the
flag and record a whole-decision fallback — with two points remaining,
both about what that fallback is:

1. The mixed-case fallback can change the A0 action: callers derive
   `a0Tile` from the filtered vector, but a screened-in `+inf` can
   rank first under the legacy comparator and is erased before ON
   computes its A0 reference; the all-invalid branch records
   `a0_tile = -1` and takes the heuristic action. §6.2/§6.4 require
   the actual A0 reference, so the finite-survivor and no-usable-A0
   policies need an explicit ruling.
2. The failure fixtures do not establish the exact fallback action:
   the evaluator tests include a mixed-NaN call through the unflagged
   legacy sort (NaN violates `std::sort`'s strict weak ordering, so a
   green run is not a reliable regression test); the flagged cases do
   not assert survivor counts or pin the exact returned/traced tile;
   the bot smoke records zero fallbacks (no bot failure-path coverage).

Freeze, default-OFF, and gate evidence again confirmed (Codex
byte-compared the saved raw bot replies and all five same-platform
action logs; evcorpus 380/380 on the capture platform; fuzz/oracle
rerun matched the record).

Ruling issued by くろげ and recorded as addendum §10: when non-finite
root candidates exist, the A0 reference is **defined** as the legacy
pipeline (sort, kokushi screen, legacy riichi decision) applied to the
finite survivors only; any invalid candidate skips ON selection and
falls back, recorded, to that A0′; with zero finite survivors there is
no usable A0 and the heuristic exit with `a0_tile = -1` is correct.
Closure range `5453213..f96bdde` (commits `526daf2` ruling +
implementation alignment, `f96bdde` failure fixtures for ev/sim/bot).
Gates re-run in full (make test all green — test_ev 120, test_defense
162, test_sim_engine 120, test_bot_tracker 21; bot raw replies
byte-identical; evcorpus PASS bitwise; same-platform SIM/LIVE logs
identical; ON smoke re-taken after the OFF gates with counters
identical to the pre-delta smoke).

## Round 4 — ACCEPTED (delta 5453213..f96bdde; 59,122 tokens)

Both R2 remnants closed:

1. The §10 ruling is sound (with NaN present the legacy comparator
   cannot guarantee strict weak ordering, so the finite-survivor
   definition is the well-defined choice) and the implementation
   matches it: NaN/±Inf are excluded before sorting, bot and sim skip
   the ON selector and ON riichi scan and derive the legacy final
   action from the same survivor list; the trace's `a0_tile` is the
   post-screen reference and `selected`/`fallback_action` carry the
   actual tile and mode; the all-invalid case plays the heuristic
   discard with `a0_tile = -1`. Implementation, comments, and ruling
   agree.
2. The fixtures now establish the exact fallback action: the EV
   fixture drops the unflagged-sort NaN call and pins the surviving
   11-candidate set/values/order plus the empty-result failure flag;
   the sim fixture pins discard `1m` (tile 0) for the mixed case and
   `9s` (tile 26) for the all-invalid case in both the returned action
   and the trace; the bot mjai fixture drives the shared fallback via
   an invalid `honba` and checks the OFF-identical discard `3s`, the
   reason, and the counters (4/4 on rerun).

Regression/freeze: the round's product-code delta is comments only;
OFF still passes `nullptr` for the failure channel; non-finite input
through the unflagged legacy sort is outside the ruling's scope. The
six frozen phase-3 files are byte-identical across the range and match
the contract MD5s; `defense.h` delta remains the prescribed draws
supply only; no coefficient, parameter, or retraining contamination;
no new contract/addendum deviation. Gate evidence re-checked from the
saved logs (all six test suites green, evcorpus 380/380 bitwise, bot
OFF report and raw replies byte-identical with the same two
pre-existing baseline failures, same-platform SIM + LIVE logs
byte-identical, fuzz 201 kyoku 0/0, oracle 48 files / 441 kyoku 0
mismatches, ON smoke classification reconciles with the counters).

**Verdict: the phase-4 implementation range `aca670f..f96bdde` has
completed pre-push verification; clear to push to `main`.** The formal
L0 67-set screening remains, per plan, in phase 4.5 after the push.
