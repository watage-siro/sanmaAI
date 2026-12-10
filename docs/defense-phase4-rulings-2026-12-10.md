# Defense D1 Phase 4 — Specification Rulings Addendum

Date: 2026-12-10. Status: **ADOPTED**. This addendum folds the
developer's specification rulings for Phase 4 into the verified
4.0 integration contract
(`docs/defense-phase4-integration-contract.md`). It changes no
code and no Phase 3 artifact; it amends contract text where
noted (§7 lists every amendment).

Sources, in the order they were produced:

1. GPT's rulings on the four open questions U9 / U1 / U2b / U7
   (`docs/consult-gpt-phase4-rulings-2026-12-10.md`): (c), (i),
   (i), (i) — classification-only betaori, safety-side tie
   chain, V-based riichi guard, ship A − L with a shadow
   pass-corrected formula.
2. Codex's cross-check of those rulings against the code, the
   frozen Phase 3 contracts, the repo plan and the 4.0 contract
   (`docs/consult-codex-phase4-rulings-2026-12-10.md`):
   verdict **workable, conditional on 4 must-fix contract
   amendments** — (1) resolve the horizon decision explicitly,
   (2) reconcile the selector contract, (3) freeze the trace
   and fallback rules for 4.1, (4) correct the shadow
   contract. Each must-fix is closed by a named section below:
   MF-1 → §4, MF-2 → §§2–3, MF-3 → §6, MF-4 → §5.

Where this addendum and the 4.0 contract disagree, **this
addendum governs**; the contract carries a pointer at every
amended spot (§7). Where this addendum and the repo plan /
V0 spec disagree, the disagreement is recorded as an approved
change with a decision record (§§2, 4) — never a silent edit.

---

## 1. Decision summary

| Item | Ruling | Where |
|---|---|---|
| U9 betaori | Classification-only: single V ranking; betaori/mawashi are outcome labels, not branches | §2 |
| Kokushi screen | Filter-then-rank (screen = eligibility), as recommended in contract U9 | §2 |
| U1 ties | Exact tie chain, safety-side, within-mode keys + across-mode dama rule | §3 |
| U2 q | Implementer decision (a) confirmed: q = winProb of the riichi evaluation — with its horizon pinned by §4 | §4 |
| U2b guard | V-based, all-legal-candidate scan, strict same-tile then strict global win; ON shortcut removed | §4 |
| Horizon | ON-path same-tile alignment (narrow, explicit exception); OFF unchanged; root/global unchanged | §4 |
| U7 formula | Ship V = A − L; (1 − p_any)·A − L is shadow-only, with the corrected equality/riichi rules | §5 |
| Trace/fallback | Shared diagnostic threat predicate, attack reference, tied minima, label precedence, failure boundary — frozen for 4.1 | §6 |

Not re-opened: U3 (pub construction), U4 (supply gaps as the
first 4.1 sub-step), U5 (whole-decision A0 fallback — its
boundary is sharpened in §6.4), U6 (recording), U8 (post-pon
out of scope). The Phase 3 freeze (coefficients, payment
table, ρ), the four-part OFF gate (contract §11) and the
L0 67-set screening gate are unchanged.

---

## 2. R-U9 — Classification-only selector (closes MF-2, part 1)

**Decision.** The Phase 4 selector is a **single re-ranking
of the eligible evals by V = A − L** (repo plan §1.3 shape).
There is no fold branch, no fold margin, no attack-eligibility
threshold, and no shanten-based auto-fold. The mechanism's
name in all reporting is 「即時損失による打牌再ランキング」
(immediate-loss re-ranking); it must not be described as an
independent betaori policy.

**Approved change (decision record).** The V0 spec §5
(`docs/defense-v0-spec-2026-12-08.md`) defines
V_attack(t) = A(t) − L(t) and V_fold(t) = −L(t) and calls for
comparing attack and fold candidates; the repo plan's Phase 4
deliverables (`docs/defense-v0-plan-2026-12-08.md`, フェーズ4)
likewise list 「V_attack / V_fold の比較」. Under U = T and
A ≥ 0 that comparison is degenerate (contract §9-C1: a strict
fold win is impossible; more generally a strict fold win is
possible only if the eligible set excludes *every* global
L minimizer, which the kokushi screen does not do — tenpai
discards are never blocked, ev.cpp kokushi screen). The
deliverable is therefore **superseded**: the two-list
comparison is replaced by the single-V ranking plus the
outcome classification of §6.3. This is recorded here as an
approved spec change, per GPT's instruction not to call it
「仕様変更なし」.

**Fixture consequence.** Any inherited "fold-activation"
fixture (a position where a fold branch must fire) is
**replaced by a FOLD_LIKE classification fixture**: a
synthetic candidate table where the V-argmax differs from
the attack reference, has strictly lower L, is a global
min-loss tile under threat, and sacrificed A — the trace
must classify it FOLD_LIKE (§6.3) while the *selection*
follows V alone.

**Kokushi screen composition (contract U9, ruled).**
Filter-then-rank: when a non-blocked candidate exists,
blocked candidates are ineligible and the V ranking runs
over the survivors; when every candidate is blocked,
eligibility = all candidates (mirroring the screen's
return-0 fallback). At L = 0 the eligible set and the
A-order argmax over it reproduce the A0 screen pick exactly;
L can never silently repeal the C1 screen.

**Semantics guardrails.** Classification labels never feed
back into selection. FOLD_LIKE does **not** require the
selected tile to be exactly-safe: a relatively-safest tile
exists in positions with no exactly-safe tile, and
exactly-safety / shanten worsening are separate flags (§6.2),
not part of the label's definition.

---

## 3. R-U1 — Exact tie order (closes MF-2, part 2)

**Decision.** Selection among candidates uses exact
comparisons (no epsilon anywhere in any comparator; NaN /
inf inputs are rejected before sorting, §6.4). The order is:

*Within one mode* (dama candidates among themselves; riichi
candidates among themselves), by:
1. V, descending (exact equality only);
2. L, ascending;
3. p_any, ascending;
4. **remaining common-safe physical count**, descending —
   defined as: fix both opponents' exactly-safe type sets
   from the **pre-discard** safety snapshot; remove the
   candidate's own physical tile from the closed hand; count
   the physical tiles remaining in the closed hand whose
   type is exactly-safe against **both** opponents. The
   discarded tile is *not* newly registered as genbutsu for
   this count (the safety sets are the pre-discard snapshot,
   per GPT §3.1);
5. winProb, descending (mode-specific: the dama candidate's
   root `EvResult::winProb`; the riichi candidate's aligned
   riichi `winProb`, §4);
6. tile type, ascending (the existing fixed order);
7. action ID, ascending (final determinism).

*Across modes*: each mode's representative is chosen by the
within-mode chain first; an exact V tie between the best
dama and the best riichi goes to **dama**. (For riichi this
is already implied by §4's strict global win; it is recorded
here as the general across-mode rule.)

**Dropped expectation (explicit).** ON is **not** required
to reproduce A0 when L ≡ 0: keys 2–5 above and the deposit
term (§4) act at L = 0, so ON may legitimately differ from
A0 there (GPT §3.3, Codex U1 row). Any inherited fixture or
gate phrasing that assumes L = 0 ⇒ A0's pick is replaced by
fixtures pinning the *intended* behavior:
(i) L = 0 with an exact V tie decided by p_any, then by the
safe count, then by winProb;
(ii) L = 0 with a riichi candidate failing local
qualification purely through D (§4);
(iii) L = 0, no exact V tie at the top, no riichi candidate:
ON pick == A0 pick (this narrower statement *is* pinned).

**Diagnostics (4.5, GPT §3.4).** Count exact-V ties at the
top, which chain key decided each, tie-only divergences from
A0, and the top-2 V-gap distribution. Near-tie frequencies
may be *recorded* but never enter the selection rule. The
rule is not revised from 4.5 results on the spot.

---

## 4. R-U2b + horizon amendment — riichi in V, aligned locally (closes MF-1 and MF-2, part 3)

**Decision (U2b).** On the ON path, riichi declaration is
decided entirely in V, over **all** legal riichi candidate
tile types (every evals entry whose discard leaves a tenpai
hand, subject to the existing legality gates: score ≥ 1000,
drawable ≥ 3 / wallLeft ≥ 3):

```
V_dama(t)  = A(t) − L(t)
V_reach(t) = A_reach(t) − L(t) − D_reach(t)
D_reach(t) = (1 − p_any(t)) · 1000 · (1 − q(t))
```

1. **Same-tile qualification (strict).** Candidate t is
   riichi-eligible iff V_reach(t) > V_dama(t) with both sides
   from the aligned local comparison below. Since L(t) is
   identical on both sides, this reduces to
   A_reach(t) − A_dama(t) > D_reach(t) — immediate loss alone
   never changes the same-tile declaration outcome; danger
   acts through the global stage and through D. Attribution
   in 4.5 reporting must respect this split (GPT §4.2/§4.4).
2. **Global comparison (strict).** Declare riichi iff
   max over eligible t of V_reach(t) **strictly exceeds**
   max over eligible dama candidates of V_dama. A tie, or no
   qualified candidate, goes to dama (consistent with §3's
   across-mode rule).
3. **Shortcut removal (ON only).** The existing
   `front.tile == bestReachTile` bypass of the global
   comparison (contract §3 step 3) is **removed on the ON
   path**: the global comparison always runs. The OFF path
   keeps the existing structure byte-identically.

**q (U2, implementer decision (a), confirmed).**
q(t) := `EvResult::winProb` of t's riichi evaluation — with
the horizon pinned by the alignment below: q comes from the
**aligned** riichi evaluation, not from a raw-turns one. The
approximation status and the assumed (unmeasured) bias
direction recorded in contract U2 are unchanged.

**Horizon amendment (MF-1 — explicit amendment, not a silent
change).** The 4.0 contract §2.3 rule ("the riichi comparison
keeps raw turns on both of its sides") is amended **for the
ON path's local same-tile comparison only**:

- `evaluateDiscardsEv` exposes each root candidate's
  effective T (the `tierTurns` result it already computes,
  ev.cpp:1472) as **optional tile-indexed metadata**. The
  returned vector, its order, and every numeric field are
  unchanged; OFF callers observe no difference.
- On the ON path, for each riichi candidate tile t, the
  local `evaluateHand` calls (riichi and dama) are made with
  **T_eff(t)**, that tile's effective T, under the same
  post-discard visible / ownDiscards contract as today. When
  the post-discard inputs match (they do, by the callers'
  existing per-candidate construction), the root A(t) —
  already computed at T_eff(t) — *is* the aligned local dama
  value and is reused rather than recomputed.
- The **root/global comparison is unchanged**: the selector
  consumes A exactly as returned by `evaluateDiscardsEv`;
  no candidate is re-tiered; horizons across different tiles
  are *not* unified.
- The **OFF path is byte-identical**: raw `turns` everywhere,
  exactly as today, and the four-part OFF gate (contract §11)
  must pass with this metadata present.

**Recorded exception.** This is a narrow, explicit exception
to the repo plan's Phase 4 restriction 「engine/ev.cpp は
変更しない」: the change is interface-only (one optional
metadata output capturing an already-computed value); the DP
computation, returned values and order are untouched, and
the evcorpus bitwise check must still pass. **Corresponding
repo-plan amendment (recorded here; the plan file itself is
amended when 4.1 lands):** append to the plan's フェーズ4
変更ファイル note — 「ただしフェーズ4裁定（2026-12-10）に
より、ON 経路の同一牌ローカル比較に限り、実効 T の任意
メタデータ出力のための ev.cpp インターフェース変更を
例外として許可する。DP・返却値・順序は不変、OFF は
従来どおり。」

**4.5 accounting note.** Declaration deal-ins are counted
over **all declaration discards** as denominator (GPT §4.4):
a declaration discard that is ronned is a declaration that
did not establish, not an exclusion from the denominator.

---

## 5. R-U7 — Ship A − L; corrected shadow contract (closes MF-4)

**Decision.** Phase 4 ships **V = A − L** (the frozen V0
baseline form). The pass-corrected form is **shadow-only**:
it is computed from the same trace, never fed back into
selection, learning, or coefficient changes. The reason is
comparability with the frozen baseline, *not* a claim that
A − L is the exact decomposition — the exact decomposition
for actual ron events is (1 − P(R))·A_pass − Σ P(R_i)·C_i,
and the production score exceeds the shadow score by the
candidate-wise term p_any·A with L and D held fixed
(Codex-verified; contract §4.1-2 already records the
approximation).

**Shadow definitions.**
```
V0(t)        = A(t) − L(t)            (production)
V1_shadow(t) = (1 − p_any(t)) · A(t) − L(t)
correction(t) = p_any(t) · A(t)
```
For riichi candidates, both forms subtract the *same* D(t)
(§4); the deposit approximation itself is not shadowed.

**Correction 1 — equality goes through the tie chain.**
The condition correction(t0) − correction(u) >
V0(t0) − V0(u) characterizes u having a **strictly higher
shadow score** than the production pick t0, nothing more.
The shadow pick t1 is the argmax of V1_shadow under the
**full §3 tie chain**: u displaces t0 iff V1(u) > V1(t0),
or V1(u) == V1(t0) and u precedes t0 in the chain. The
shadow comparison must actually recompute the argmax;
a large correction alone does not imply a changed pick.
`regret_shadow = V1_shadow(t1) − V1_shadow(t0)`.

**Correction 2 — riichi shadow re-runs qualification.**
The riichi shadow does **not** reuse the production-qualified
candidate set. It re-runs the whole §4 procedure under
shadow scores — same-tile qualification with
V1_reach vs V1_dama (same D), then the strict global
comparison — and only then compares final actions, reporting
tile differences and mode (declare / not) differences
separately. Reusing the production set can miss declaration
changes in both directions.

**Checks and diagnostics.** If p ≡ 0 over all candidates,
V1 ≡ V0 and both selections (discard and riichi procedure)
coincide — pinned as a fixture. 4.5 reports, per GPT §5.5:
shadow-changed rate, mode-only changes, correction and
regret quantiles, split by threat / no-threat, opponent
state, and shanten. No adoption threshold is set in Phase 4.
The Fréchet bounds max(p₁,p₂) ≤ P(R) ≤ min(1, p₁+p₂) may be
used as a *diagnostic* sensitivity on the union of
legal-ron opportunities only (the frozen p_i are legal-ron
probabilities, not execution probabilities — the bounds are
not a confidence interval for actual ron events). Shadow
regret is a same-position selection difference; it must not
be interpreted as an average-placement improvement.

---

## 6. Trace and fallback freeze for 4.1 (closes MF-3)

### 6.1 Shared diagnostic threat predicate

The two existing attack-context pressure predicates
**disagree**, and both stay untouched (they are inputs to
the attack EV's gamma, not to defense):

- sim (`sim/players.cpp:331-333`): `v.riichi[p] ||
  v.melds[p].size() >= 2` — the meld list includes ankan
  entries, so pon + ankan counts as 2.
- bot (`bot/main.cpp:163-166`): `oppRiichi[p] ||
  oppMelds[p] >= 2` — `oppMelds` is incremented only on
  pon / chi / daiminkan (`bot/main.cpp:696, 703`); ankan
  does not increment it, so pon + ankan counts as 1.

For **log classification only**, Phase 4 pins one shared
diagnostic predicate, identical on both sides:

```
threat(p) := p has an accepted riichi
             OR openMeldCount(p) >= 2
```

where `openMeldCount` is the Phase 3 notion (contract §5.1,
`paymentStateOf`): pon / chi / daiminkan / kakan entries
count; **ankan and nukidora do not**. The pon-plus-ankan
case is therefore explicitly **not** threat by the meld
clause (openMeldCount = 1). This follows the V0 spec's
「副露数」 wording and the Phase 3 open-meld contract; it
must not be conflated with π's `meldCount` feature (which
includes ankan) — that feature is frozen Phase 3 and is not
redefined here.

Scope limits: the predicate is used **only** for the trace
quantities threat_count, `is_safe_vs_threats`, the
FOLD_LIKE threat condition, and 4.5 stratification. It never
gates p or L (both are computed for every opponent
regardless), and it does not replace either
`EvContext::opponentPressure` construction.

### 6.2 Trace quantities (definitions frozen)

Per normal-discard decision on the ON path (schema per
contract U6; counters always on, JSONL flag-gated):

- `a0_tile`: the tile the actual A0 policy picks (the
  callers' existing path, defense not consulted).
- `raw_attack_best`: the **attack reference** — the pick of
  the existing A0 ordering (ev desc, winProb desc, tile asc,
  i.e. the `evaluateDiscardsEv` sort) over the **same
  eligible set** as the selector (post-screen, §2), with L
  treated as 0. On the normal path this coincides with
  `a0_tile` by construction (the screen pick *is* the
  A-order argmax over the eligible set); both are recorded
  because `changed_vs_a0` and `changed_vs_raw_attack`
  answer different questions if caller-side paths diverge.
- `selected_tile`: the V-argmax under §3's chain.
- Minimum-loss references, over the pre-discard snapshot:
  - `min_loss_legal` = min of L over **T** (all legal
    discards); `min_loss_eligible` = min of L over the
    eligible set.
  - The min-loss *tile set* is the set of tiles attaining
    the minimum. The recorded representative
    (`min_loss_tile` for T; analogously for the eligible
    set) is the first member of that set under §3's chain
    restricted to it (p_any asc → safe count desc →
    winProb desc → tile asc → action ID) — deterministic
    regardless of evaluation order.
  - `is_loss_min(selected)` is a **membership** test:
    L(selected) == min_loss_legal exactly. It does not
    require selected to be the recorded representative.
- Deltas, all against `raw_attack_best`, same candidate
  set, same mode, no deposit difference:
  `delta_A = A(ref) − A(sel)`, `delta_L = L(ref) − L(sel)`,
  `delta_V = delta_L − delta_A`. (Riichi/mode movement is
  recorded by the riichi trace, never folded into these.)
- Per-candidate and per-pick flags: selected / A0 shanten,
  eligibility, exactly-safe per opponent, threat_count (§6.1),
  `is_loss_min`, `is_safe_vs_threats` (threat_count ≥ 1 AND
  selected exactly-safe against every threat opponent).

### 6.3 Label precedence (exclusive display label)

Labels are computed from the flags, never the reverse.
Exactly one display label per normal-discard decision, by
this precedence:

1. selected == raw_attack_best:
   - `is_safe_vs_threats` → **SAFE_NATURAL**;
   - else → **PUSH / UNCHANGED**.
2. selected != raw_attack_best and L(selected) < L(ref)
   strictly (a loss-driven change):
   - threat_count ≥ 1 AND `is_loss_min(selected)` AND
     A(selected) < A(ref) → **FOLD_LIKE**;
   - else → **MAWASHI**.
3. selected != raw_attack_best and L(selected) == L(ref)
   (the change came from the tie chain or eligibility, not
   from loss) → **OTHER_CHANGE**.

FOLD_LIKE is a subset of the MAWASHI condition (changed,
loss lowered); in exclusive aggregation it is counted
separately and MAWASHI excludes it. A change with
L(selected) > L(ref) is impossible on the normal path
(the V-argmax cannot have both A ≤ A(ref) and L > L(ref)
against the attack reference) and is asserted in
validation mode. SAFE_NATURAL takes precedence over
PUSH/UNCHANGED when both apply: under threat, "the attack
pick was already safe and stayed" is the more informative
classification; with no threat, `is_safe_vs_threats` is
false by definition and the label is PUSH/UNCHANGED.

### 6.4 Failure boundary (sharpens contract U5)

Two failure classes, with different blast radii:

- **Per-riichi-candidate failure (local).** If evaluating
  one riichi candidate on the ON path fails (exception, or
  a non-finite A_reach / winProb from its `evaluateHand`),
  **that candidate alone is excluded** from the §4 scan; a
  counter (`riichi_candidate_eval_failures`) and a trace
  reason are recorded; the decision proceeds with the
  remaining candidates and the dama path is unaffected.
  This never triggers the whole-decision fallback.
- **Invalid shared selector input (global).** If any
  shared input to the normal-discard selection is invalid
  — NaN / inf / out-of-range among the candidates' A, p,
  C, L, or a missing supply field (§5.3 of the contract) —
  the whole decision falls back to the **recorded A0 pick**
  for that decision (contract U5), with the fallback
  counter and a FALLBACK trace reason. An invalid value is
  never silently replaced by zero, and a per-candidate L
  failure is global by this rule (L rests on shared inputs),
  unlike the per-candidate riichi evaluation above.

---

## 7. Amendments applied to the 4.0 contract

Targeted edits to `docs/defense-phase4-integration-contract.md`
accompany this addendum:

- **§2.3** — the comparison-horizon rule is amended per §4
  above: ON local same-tile alignment via optional
  effective-T metadata; root/global and OFF unchanged.
- **§3** — q's source and horizon are pinned (§4 above);
  the guard description is marked as the OFF-path form.
- **§6.3** — the selector's classification is no longer
  "pending the U9 ruling": labels are frozen in §6.3 above;
  on ON, the riichi stage is the §4 scan, not the guard.
- **§8 (§5 and §6 rows)** — the fold-comparison conflict is
  resolved by §2 (classification fixture replaces any
  fold-activation fixture); the D_riichi row points to §4.
- **§9-C1** — resolution recorded: the repo shape governs,
  with classification-only semantics (§2).
- **§10** — U1, U2b, U7, U9 marked RULED with pointers here;
  U2's q is pinned to the aligned evaluation.

The status doc carries a summary note. The repo plan file
itself receives its amendment sentence (§4) when 4.1 lands,
so the plan and the code change stay in one step.

## 8. What 4.1 now starts from

Unchanged prerequisites (contract §5.3): per-seat draw
counts (labeler `SeatSt::draws` semantics, rinshan included)
and bot honba from `start_kyoku`, as state-recording-only
first sub-step. Then: the common loss evaluator (§5 of the
contract), the §2/§3 selector, the §4 riichi scan, the §6
trace, OFF parity under the §11 gate set, and the GPT
§4.5 synthetic fixtures (same-tile deposit win/loss, global
dama upset, safer alternative riichi tile, tie-to-dama,
illegal riichi never selected, shanten-back effective-T,
OFF byte-parity) as pre-implementation tests. No Phase 3
quantity is refitted, rescaled, or re-gated anywhere in
this addendum.

## 9. Implementation-record clarification: OFF parity scope and the nuki exception (2026-12-10, delta re-verification)

Recorded during the Codex delta re-verification of the
phase-4 must-fix closure, to keep the documents and the
implementation in agreement:

- **OFF parity is defined over byte streams.** The §11
  four-part gate compares (a) the evcorpus output, (b) the
  fixed-seed simulator action logs, and (c) the bot's raw
  reply stream, byte for byte against the pre-phase-4
  baseline, plus the unit/fuzz suites. It does not extend
  to the internal ordering of state handed to simulator
  callbacks.
- **Explicit exception — nuki consumption order.** The
  2026-12-10 nuki ruling (drawn-North only after riichi;
  the drawn individual is the one consumed) and must-fix 5
  of the first Codex verification changed nuki EXECUTION
  to remove the drawn North individual instead of the
  first North in hand order. With a held North plus a drawn
  North, the hand array exposed to simulator players
  through `View.hand` therefore keeps the held North at
  its original index where the pre-ruling engine removed
  it — **including with defense OFF**. Tile counts are
  identical either way, and both OFF byte streams above
  are unchanged on the gated workloads. This ruling-driven
  change is an intended exception to any broader reading
  of OFF parity, not a parity violation.

## 10. Ruling: the A0 reference when a non-finite root candidate exists (2026-12-10, delta re-verification round 3)

§6.4 makes any non-finite root candidate a whole-decision
fallback to "the recorded A0 pick", but does not say what
the A0 pick *is* when the candidate vector itself contains
a non-finite value: the legacy comparator
(`evaluateDiscardsEv`'s sort) does not satisfy strict weak
ordering over a set containing NaN, so "the original A0"
is not well-defined for the unfiltered vector. Ruled:

- **A0' definition.** When the root evaluation reports a
  non-finite candidate on the ON path, the A0 reference
  for that decision — A0' — is the result of running the
  legacy pipeline (the `evaluateDiscardsEv` sort, the
  caller's kokushi screen pick, and the legacy riichi
  decision) over the **finite survivors only**. Both ON
  callers (bot, sim) derive the reference this way, and
  the fallback returns exactly the A0' action — tile and
  mode — recorded with the fallback counter and the
  FALLBACK trace (§6.4). The recorded `a0_tile` on this
  fallback is the A0' screen pick.
- **No usable A0.** If no finite survivor exists, there
  is no A0 to fall back to: the legacy heuristic exit is
  the action, recorded with `a0_tile = -1`. (This ratifies
  the behavior the implementation already had for the
  all-invalid case.)
- **Scope.** This ruling defines the reference for the
  §6.4 root non-finite failure class only. The OFF path
  is untouched: it never opts into the failure channel
  and keeps the evaluator's historical behavior
  unconditionally, and non-finite input to the legacy
  sort is outside the contract (the comparator's
  precondition is finite values), so no fixture may
  exercise the unflagged path on poisoned input.

Rationale: the finite-subset definition is the unique
well-defined choice — it is the A0 the legacy pipeline
itself computes once the values that break its ordering
are removed, and it keeps the fallback action identical
to what the same code produces on any finite input.
