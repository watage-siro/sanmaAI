# Defense D1 Phase 4.0 — Integration Contract (investigation record)

Date: 2026-12-10. Investigation ONLY: no decision code was changed
for this document. It is the local ground truth for Phase 4
integration, written against HEAD `2f89ee0` (Phase 3 formally
closed and pushed).

Governing documents, in the priority order of the GPT plan §1:
(1) `docs/defense-v0-plan-2026-12-08.md` (repo plan) and
`docs/defense-v0-spec-2026-12-08.md` (spec), (2)
`docs/defense-phase3-model-2026-12-09.md` (approved Phase 3
contracts), (3) the GPT-authored Phase 4 implementation plan
(2026-12-09, user-supplied), (4) the 2026-12-08 defense V0 spec
(= document (1)'s spec). Where the GPT plan and the code disagree,
the disagreement is flagged in §8/§9, never silently resolved.

Terminology follows `docs/glossary.md`: the current configuration
is **A1-D0-C0**; environments are **L0** (simple heuristic),
**L1** (attack-EV only, mirror), **L2** (A+D, future).

---

## 1. Baseline freeze record (GPT plan §3.2)

| Item | Value |
|---|---|
| HEAD commit | `2f89ee06561fed8ee899a2f1c7f74f1f31836d59` ("docs: Codex final delta verification for phase 3 (closure accepted)") |
| Configuration frozen | A1-D0-C0 (attack A1, defense D0 = not consulted, calls C0) |
| SIM profile | `evSimProfile()` (sim/players.cpp:311-318): default EvParams except tierCapShanten1 = 8, tierCapShanten2 = 5, `bypassHighShanten = true` |
| LIVE profile | `evLiveProfile()` (sim/players.cpp:304-309) = bot defaults: EvParams as in engine/ev.h (tier caps 9/6, no bypass) |
| Dan-point table (aggregation only) | 豪2: 1st +175 / 2nd 0 / 3rd −205 + (final − 35000)/1000, `sim/run_main.cpp:40-44` |
| evcorpus baseline | fresh run at this commit — see §11 |
| Historical reference (NOT a fresh reproduction) | A1-D0-C0 screening, seed 20261211, SIM/CRN, 67 sets: place 1.876, E[danPt] +17.45, win .308, deal-in .184, riichi .497, avg win 9943 (docs/status-2026-12-07.md) |

Phase 3 frozen artifacts (md5, verified again at the end of this
investigation):

| File | md5 |
|---|---|
| `tools/defense-phase3-results.json` | `016e3f85ef06e98df95215c76978fde4` |
| `engine/defense_params.h` | `4f0fe7c0d379f4cdb2f21a3cdf524504` |
| `tests/defense_model_fixtures.h` | `38ff4788d9675bba7ba4a3618e56440f` |
| `tests/defense_payment_fixtures.h` | `d019f0791f34d47e85adce1f04665513` |
| `engine/defense.h` | `253d4d23f812649ae28b93c20ea2fec1` |
| `engine/defense.cpp` | `bcd657757b4de405310e4bbc2f96e228` |
| `tools/fit_defense.py` | `ee89c15d98c3b0c74483860a61ae039a` |

---

## 2. Attack-EV contract (GPT plan §3.1)

All statements are from `engine/ev.h` / `engine/ev.cpp` unless
noted.

### 2.1 What A(t) is

- **Definition.** `DiscardEv::ev` is the *expected points won
  within T draws* by the hand resulting from discarding t
  (ev.h:186-192, ev.cpp:1458-1484). It is a one-player model:
  "the player is alone" (ev.h:10-22). Wins are scored by
  `scoreHand` and paid via `paymentsFor()` totals — tsumo totals
  at ev.cpp:696, ron totals at ev.cpp:734.
- **Unit: raw points.** Not dan points (those exist only in the
  run aggregation, §1), not normalized. L (§5) is also raw
  points, so **V = A − L is unit-consistent with no
  transformation** (§4).
- **Gross winnings only.** A never subtracts anything: no
  honba (paymentsFor is called with honba = 0, ev.cpp:696/734;
  ScoreContext has no honba field), no kyotaku (winning does not
  collect the pool; declaring does not pay the deposit — §3),
  and no future payments by us (opponents ending the kyoku enter
  only through the gamma survival discount, §2.4).
- **Conditioning.** A is the value of the post-discard hand in a
  world where *the discard t itself is never ronned* — that event
  does not exist in the model. A is therefore **not**
  conditioned on t passing in any explicit way; rather, the
  current discard's ron risk is entirely outside A, which is
  exactly the term L adds (§4.1).

### 2.2 Candidate generation (U vs T)

- `evaluateDiscardsEv()` returns **every tile type present in
  the hand** (ev.cpp:1458-1461), one `DiscardEv` per type,
  sorted by ev desc, winProb desc, tile index asc
  (ev.cpp:1492-1499). At the root, **U = T at tile-type level**:
  there is no root-level pruning of discards.
- Physical-tile identity: a `DiscardEv` is per tile *type*
  (kTileTypes = 34, engine/shanten.h:16). Red fives are not
  separate types; the physical copy is chosen at action time —
  bot `pickTileString()` prefers a plain copy (bot/main.cpp:
  238-247), sim `EvPlayer` returns `discardAction(front.tile,
  false)` (players.cpp:555). Danger is per type by the Phase 3
  contract, so L needs no red distinction either (GPT plan T13
  is satisfied by construction).
- Each root candidate is evaluated with the candidate reflected:
  its own `Evaluator` built from `visAfter` (discarded type +1
  visible) and `ctxAfter.ownDiscards` (+1), so a resulting hand
  waiting on the discarded tile is river-furiten and the tile's
  drawable copies drop by one (ev.cpp:1463-1483). This mirrors
  the riichi path's per-candidate correction.
- Pruning exists only *inside* the DP: at states with
  shanten ≥ `topKFromShanten` (2), only the topK (3) discards by
  keep-score among minimum-shanten discards are expanded
  (ev.h:32-40). This does not affect the root candidate set.

### 2.3 Horizon and per-candidate budget

- Root horizon: `turns` = own draws remaining, computed
  identically on both sides as `drawable / 3` clamped to
  [1, 12] (sim `evTurnsAhead`, players.cpp:385-398; bot
  `turnsAhead`, main.cpp:132-145).
- Tier caps (ev.h:42-53): shanten 0 → uncapped (closed form);
  shanten 1 → T ≤ tierCapShanten1 (LIVE 9, SIM 8); shanten 2 →
  T ≤ tierCapShanten2 (LIVE 6, SIM 5); shanten ≥ 3 → T ≤
  shanten + tierHighSlack (2).
- Shanten-back fair horizon: when a qualifying minSh+1 discard
  exists (minSh ≤ 1), both groups are compared at `cmpTurns`
  (the deeper group's tier cap) instead of their unequal caps
  (ev.cpp:1411-1447). Mechanically this is not confined to the
  two groups: `baseTurns = anyBack ? cmpTurns : turns`
  (ev.cpp:1447) feeds the `tierTurns` call of *every* root
  candidate (ev.cpp:1472), tenpai discards included. So per-candidate horizons are *not* all
  equal, but the inequality is a documented fairness device,
  not an accident: candidates are compared at the tier cap of
  their own resulting shanten, with the 0-vs-1 and 1-vs-2 root
  comparisons explicitly aligned. GPT plan §3.1's question
  ("候補ごとの深度・計算予算が揃っているか") is answered:
  budgets are tiered by resulting shanten by design; the
  defense selector inherits exactly this contract and must not
  re-tier candidates.
- **Comparison-horizon rule (explicit; GPT review item 2).**
  The callers' riichi comparison passes the *raw* `turns`
  (players.cpp:434; the evaluateHand calls at
  players.cpp:478-484; bot main.cpp:327) to `evaluateHand` for
  both dama and ri — symmetric within that comparison, but not
  tier-capped. Inside `evaluateDiscardsEv`, a tenpai discard
  is *not* exempt from the shanten-back alignment:
  `tierTurns(0, baseTurns)` returns `baseTurns` unchanged
  (ev.cpp:492-499), so when a back candidate qualifies, the
  tenpai discard's closed form runs over `cmpTurns` rounds,
  which is strictly less than raw `turns` whenever
  `turns > tierCapShanten1` (minSh = 0; analogously
  tierCapShanten2 at minSh = 1). The same-tile horizons
  therefore coincide **only when the alignment leaves raw
  `turns` unchanged** — no qualifying back candidate, or
  `cmpTurns == turns`. Otherwise the horizon mismatch can
  occur for the very tile the riichi comparison is about, not
  only inside the audit 8-2 guard (bestReachEv at raw turns vs
  front.ev, whose horizon is tier-capped or cmpTurns-aligned
  per the above). Phase 4 rule, **as amended by the rulings
  addendum (docs/defense-phase4-rulings-2026-12-10.md §4,
  which governs where it differs)**: the selector consumes A
  exactly as returned by evaluateDiscardsEv, and horizons
  across different tiles are **not** unified. U2b is approved:
  on the ON path the guard is replaced by the addendum §4
  all-candidate V scan, and the *local same-tile* riichi/dama
  comparison is horizon-aligned — both `evaluateHand` calls
  use that tile's effective T (the `tierTurns` result,
  exposed as optional metadata; the returned vector, order
  and numeric fields of `evaluateDiscardsEv` are unchanged).
  The OFF path keeps raw turns on both sides of its riichi
  comparison, exactly as today. Re-tiering or cross-tile
  horizon unification would change A0 behavior and remains
  out of Phase 4 scope.

### 2.4 Gamma / alpha (survival and ron models)

- Survival discount gamma (ev.h:63-90): per transition to
  turns−1, γ = 0.92 (pressure 0.85), late (absolute turn ≥ 7)
  0.86 / 0.78, selected by `EvContext::opponentPressure` and
  anchored by `EvContext::junme` (ev.cpp:561-575). Wins on the
  current draw are not discounted. The tenpai closed form folds
  survival in as round factors γ_i·(1−q_i)
  (ev.cpp:608-631). `EvResult::winProb` is therefore the
  **gamma-weighted** probability of winning within the horizon,
  split into `winProbTsumo` / `winProbRon`.
- Ron model alpha (ev.h:92-110): inside the tenpai closed form
  only, per winning tile per round, α = 0.055 (dama) / 0.028
  (we riichi), tile factors, caps 0.18/tile and 0.45 total;
  composed as q = qT + (1−qT)·qR so tsumo and ron never
  double-count. This models *our* ron wins, the mirror image of
  L; it does not price our discards.
- Inside the DP, future discards are chosen to maximize the
  same one-player EV: **future deal-in risk is not priced
  anywhere in A** (spec §2 scope exclusion: 将来の打牌リスクは
  対象外). Gamma is the only place opponent agency enters A.

### 2.5 Riichi / dama candidate construction

See §3 (the riichi comparison lives in the callers, not in
ev.cpp).

---

## 3. Riichi-candidate path (GPT plan §6)

The riichi decision is implemented twice, symmetrically, in the
callers (sim `EvPlayer::onDraw`, players.cpp:454-512; bot
`Bot::actOnTsumoEv`, main.cpp:345-407):

1. For every evals entry e whose discard leaves a tenpai hand
   (gated shanten 0), compute with the candidate reflected
   (visAfter, ownDiscards+1):
   `dama = evaluateHand(after, riichi=false)` and
   `ri = evaluateHand(after, riichi=true)`, same `turns`.
2. e is a riichi candidate iff `ri.ev > dama.ev`; keep the best
   by ri.ev.
3. Audit 8-2 guard: declare only if the best riichi tile *is*
   the front pick, or its ri.ev beats `front.ev` (the screened
   best dama discard, §6). (This is the OFF-path form; on the
   ON path the guard — including the front.tile shortcut — is
   replaced by the rulings addendum §4 scan.)
4. Legality gates: score ≥ 1000 (both), and ≥ 3 drawable tiles
   remain (sim: `v.drawable >= 3`, players.cpp:459; bot:
   `wallLeft >= 3`, main.cpp:395).

Facts the integration must respect:

- **The 1000-point deposit is never subtracted.** There is no
  kyotaku/deposit term anywhere in ev.cpp (grep-verified); the
  only 1000s in the decision code are the score ≥ 1000 legality
  gates. `A_riichi` is the riichi-locked hand's expected
  winnings including riichi yaku, ippatsu expectation 0.20 and
  ura expectation 0.9 han (ev.h:29-30) — gross, deposit-free.
- **The declaration discard's ron risk is not priced** in
  either `ri.ev` or `dama.ev` (both are post-discard hand
  values, §2.1). L(declaration tile) is a clean add-on with no
  overlap.
- **`q_win_given_pass` does not exist.** Nothing in the repo
  computes a win probability conditioned on the declaration
  discard passing. `EvResult::winProb` is not consumed by any
  decision code today (grep: no `winProb` in sim/players.cpp or
  bot/main.cpp outside the evaluator's internal sort). The
  closest available quantity is the riichi hand's own
  `EvResult.winProb` from the step-1 evaluation: it is computed
  in the post-discard world (so it is *vacuously* conditioned
  on the declaration not being ronned), but it is
  horizon-truncated (T ≤ 12 draws, tier caps) and
  gamma-weighted, so it is **not** the full-kyoku
  pass-conditioned win probability the spec §5 formula names.
  Choosing the approximation is item U2 (§10); it is now
  pinned by the rulings addendum §4: q = the winProb of the
  *aligned* (effective-T) riichi evaluation.
- Existing pool (kyotaku already on the table) is likewise
  ignored by A for all wins; only the *new* deposit created by
  declaring is a differential cost, which is what the spec §5 /
  GPT plan §6 D_riichi term prices. No double count arises
  from the pool side.
- **Deposit facts pinned (GPT review item 4).** (i) If the
  declaration discard is ronned, riichi is **not established
  and no deposit is paid** — D_riichi's (1 − p_any) factor
  prices exactly this establishment probability. (ii) If
  established and we win, the deposit is recovered as part of
  the pool we collect — the (1 − q) factor. (iii) If
  established and another seat wins, the deposit is lost to
  the winner; on ryukyoku the pool carries to the next kyoku
  (and at hanchan end to the top seat) — second-order and
  excluded, consistently with A ignoring the pool entirely
  (§4.1-4). D_riichi is applied exactly once, to the riichi
  candidate only; the deposit-loss direction in the GPT plan
  §6 is endorsed, and the only open part is q's approximation
  (U2).

---

## 4. Unit verdict and double-counting analysis (GPT plan §3.1 gate)

### 4.0 Verdict

**A(t) and L(t) are both in raw points. V = A(t) − L(t) may be
formed directly; no unit transformation is needed or
permitted.** The GPT plan's most-important gate (§3.1:
点数EVと期待段位ptをそのまま引き算することは禁止) is passed
because A is *not* dan points — dan points are produced only
by the aggregation layer (run_main.cpp:40-44) from final
placements, never inside the evaluator.

### 4.1 Overlap inventory

| # | Component | In A? | In L? | Verdict |
|---|---|---|---|---|
| 1 | Current discard t being ronned | No — outside the one-player model (§2.1) | Yes — this is L's entire content | **No overlap.** Clean addition. |
| 2 | Opponent ends the kyoku on *later* turns (their tsumo / ron on each other / ron on our *future* discards) | Only as gamma survival shrinkage of win value (§2.4); future deal-in *payments* are never subtracted | No — L prices only the current discard | **Known V0 approximation** (spec §5: 既存生存補正との二重計上の可能性を既知の近似として記録). Strict accounting would be V = (1 − p_any)·A − L; the spec mandates A − L and GPT plan §5.3 forbids unauthorized change. The error term p_any·A is second-order for ordinary discards but material for very dangerous ones (p_any up to ~0.3 into a riichi). Recorded, not fixed. |
| 3 | Honba on win payments | No (paymentsFor honba = 0) | Yes (+200 × honba inside C, spec §4) | Asymmetry, spec-mandated on the L side and pre-existing on the A side. C matches the *actual* payment definition (sim `resolveRon`, engine.cpp:621: paymentsFor ron + 200 × honba per winner). The +200 × honba inside C is the same number for every candidate, but it reaches the ranking only through L(t) = Σ_i p_i(t) · C_i(t) (spec §4): weighted by each candidate's own deal-in probabilities, its contribution differs across candidates and **can** affect the root ranking — higher honba widens the L gap between dangerous and safe discards. It also leaves A slightly undervalued relative to L in honba-heavy states. |
| 4 | Kyotaku (existing pool) | No (never collected in A) | No (spec §4: 既存供託を除外) | Consistent exclusion both sides. |
| 5 | New riichi deposit (1000) | No (§3) | No — priced only by the separate D_riichi term (spec §5, GPT plan §6) | No double count **provided** D_riichi is added exactly once, in the riichi comparison only. |
| 6 | Our future discards' deal-in payments | No (DP discards are attack-optimal; §2.4) | No (current discard only) | Scope exclusion of V0 (spec §2), not an overlap. |
| 7 | Double ron on t | n/a | L sums both opponents (spec §4: ダブロンの期待支払い額は加算) | Matches `resolveRon` (both winners are paid in full). p_any is used only for tie-breaks / D_riichi, never as a substitute for the sum. |

---

## 5. Defense evaluator caller contract (GPT plan §4)

Implemented in Phase 3 and frozen: `engine/defense.h:143-181`,
`engine/defense.cpp:93-175`, parameters in
`engine/defense_params.h` (FittedLogistic adopted; π slot unit).

### 5.1 Functions the selector will call

- `dealInProb(opp, pub, ownHand, remainingDraws, oppDraws,
  tileType)` (defense.cpp:141-149): returns 0 for exactly-safe
  pairs *before* any model call (structural zero), else
  π(opp, remainingDraws, oppDraws) × r(features). π is exactly
  1 when `opp.riichi` (accepted).
- `expectedRonPayment(oppIsDealer, oppState, publicDoraBand,
  honba)` (defense.cpp:168-175): bucket base + 200 × honba.
  **ρ = 1.2664647993943983 is already baked into the riichi
  rows of the table** (defense_params.h:44-53); the caller must
  NOT apply any uplift again (GPT plan §4.1 agrees).
- `paymentStateOf(opp)` (defense.cpp:177-180): 2 riichi /
  1 open (openMeldCount > 0; ankan does not open) / 0 dama —
  the Phase 3 closure contract.
- `publicDoraCount(pub, indicators, totalNuki)`
  (defense.cpp:151-166): copies of dora types among public
  tiles + 1 per nukied North (a nukied North under a
  North-pointing indicator counts twice, matching scoring).
  The caller bands it to 0 / 1 / 2+ (`expectedRonPayment`
  clamps).

### 5.2 Input definitions (must match the fit exactly)

- `pub[t]`: every publicly known copy of type t — all seats'
  discard histories (called-away tiles included), all meld
  tiles, dora indicators, nukied Norths (defense.h:131-139;
  phase-3 model doc, Definitions). **Pre-discard snapshot.**
  Note: sim `visibleCounts()` (sim_types.h:219-231) and the
  bot's `visible` (main.cpp apply()) produce the *same per-type
  totals* by a different construction (unclaimed rivers + melds:
  a called tile is counted once, inside the meld). Both are
  equal to the labeler's pubCounts as totals, but 4.1 must pick
  one construction, use it on both sides, and pin it with the
  existing parity fixtures — summing discard histories *and*
  meld tiles naively would double-count called tiles.
- `ownHand`: the discarder's closed hand **before** the
  discard (3n+2, drawn tile included), so
  `unseen(t) = 4 − pub[t] − ownHand[t]` counts the candidate's
  own copies. This is the opposite convention from the attack
  side's per-candidate reflection (§2.2) — mixing them shifts
  unseen/suji/kabe features by the candidate copy. Hard
  contract for 4.1.
- `remainingDraws`: drawable tiles remaining at the decision,
  after our draw. Labeler definition: 55 − (all seats' tsumo
  events) (defense_labels.cpp:747). Sim `View.drawable`
  (engine.cpp:105-107: rinshan draws shrink it too) and bot
  `wallLeft` are the identical quantity.
- `oppDraws`: that opponent's tsumo-event count this kyoku,
  rinshan included (labeler: defense_labels.cpp:1101,
  `s.draws++` per tsumo event). **Supply gap — see §5.3.**
- `oppIsDealer`: opponent seat == dealer seat (sim
  `View.dealer`; bot `oya`).
- `honba`: current honba count (sim `View.honba`; the bot
  does not currently record it — supply gap §5.3-2).

### 5.3 Supply gaps found (state recording only; no decision change)

1. **Per-seat draw counts.** Sim: `PState.allDraws` exists per
   seat (sim/engine.cpp:62; incremented at 1083/1139/1165/1287
   — draw, rinshan after kan, rinshan after nuki, etc.) but
   `View` exposes only the self seat's (`ownDraws`,
   engine.cpp:258). Bot: `PublicTracker::onTsumo` receives the
   seat but counts nothing (defense.h: tracker has no draw
   counter); the bot counts only its own draws
   (`ownDrawCount`). **Exact 4.1 changes (GPT review item 1,
   verified):** (a) add a draws field to `SeatPublicInfo`
   (defense.h:52-68 — it currently holds discardCounts,
   dahaiCount, riichi flags, nukiCount, meldCount,
   openMeldCount, and no draw count); (b) sim: expose
   PState.allDraws per seat through `View` and copy it in
   `publicInfoOf` (sim_types.h:234-258); (c) bot:
   `PublicTracker::onTsumo` increments the acting seat's
   counter (the tracker is fed every event via trackEvent;
   per-kyoku reset comes with the existing start_kyoku state
   reset). Parity fixtures must pin all three sides to the
   labeler's `SeatSt::draws` semantics (defense_labels.cpp:194,
   incremented at :1101 — one per tsumo event, rinshan
   included). dahaiCount is not a substitute (see below).
2. **Bot honba.** The bot's `Bot` state (main.cpp:98-127) has
   no honba field, and there is no `honba` token anywhere in
   bot/main.cpp (grep-verified). **Exact 4.1 change (GPT
   review item 5):** read `honba` from the start_kyoku event
   in `Bot::apply` (main.cpp:617-645 — the handler currently
   reads oya / bakaze / scores / dora_marker / tehai only).
   Every kyoku begins with a start_kyoku carrying the current
   honba, so the per-kyoku reset is automatic and no
   derivation from hora / ryukyoku outcomes is needed. The
   caller passes honba to `expectedRonPayment`, which adds
   +200 × honba itself (defense.cpp:173) — never add it at
   the call site (double-add). Sim side is fine (`View.honba`,
   sim_types.h:163).

Neither gap blocks 4.0; both are prerequisites for 4.1 and are
recorded here so the selector is never fed a substitute
quantity (e.g. dahaiCount is **not** oppDraws: kans/nuki add
rinshan draws without discards, and pon turns add discards
without draws).

---

## 6. Call-order inventory (GPT plan §3.1, §7.1)

### 6.1 Sim — `EvPlayer::onDraw` (sim/players.cpp:400-512)

| # | Step | Condition / note |
|---|---|---|
| 1 | post-pon discard | `!v.hasDrawn` → `postPonDiscard()`; unreachable today (EvPlayer never pons: onDiscard always passes) |
| 2 | Tsumo win | `tsumoWin(v)` → Tsumo |
| 3 | Kyushu kyuhai | first live draw, callsMade == 0, `kyushuKyuhaiPolicy` |
| 4 | Riichi tsumogiri | `v.riichi[self]` → drawn tile |
| 5 | Nuki | holds North, drawable > 0, `nukiGuardOk` |
| 6 | **High-shanten bypass** | SIM profile only: gated shanten ≥ 3 → `evHeuristicDiscard()` (kokushi-screened heuristic) |
| 7 | EV evaluation | `evaluateDiscardsEv` in try/catch; exception or empty → `evHeuristicDiscard()` |
| 8 | Kokushi screen | `front = evals[kokushiScreenPick(c, evals)]` |
| 9 | Riichi comparison | §3; gates score ≥ 1000, drawable ≥ 3 |
| 10 | Discard | `discardAction(front.tile, false)` |

### 6.2 Bot — `Bot::actOnTsumoEv` (bot/main.cpp:301-407)

| # | Step | Difference vs sim |
|---|---|---|
| 1 | Tsumo win (`checkTsumoHora`) | same |
| 2 | Kyushu | `ownDrawCount == 1 && firstTurnClean` |
| 3 | Riichi tsumogiri | `riichiDeclared \|\| riichi` (declaration-pending included) |
| 4 | Nuki | `wallLeft > 0` + same guard |
| 5 | EV evaluation | **default EvParams (= LIVE profile); NO high-shanten bypass**; empty → `heuristicDiscardPick()` |
| 6 | Kokushi screen | same `kokushiScreenPick` |
| 7 | Riichi comparison | same structure; declaration gate `wallLeft >= 3` applied at the end |
| 8 | Discard | `dahaiJson(front.tile)` → `pickTileString` (plain copy preferred) |

Response windows (both sides, unchanged by Phase 4): ron on
discards (situational-aware), chankan on kakan, kokushi-only
ron on ankan, plain ron on a nukied North, houtei on the final
discard. Neither player ever pons/chis; kan decisions are
never taken by EvPlayer/bot EV mode (onKan returns Pass).

### 6.3 Where the selector goes

Per the repo plan §1.3, the integration points are exactly
these two functions, and the shared selector sits **between
the kokushi-screen front selection (step 8/6) and the riichi
comparison (step 9/7)**: it re-ranks the evals by V = A − L
and classifies the outcome with the labels frozen in the
rulings addendum §6.3 (U9 ruled classification-only,
addendum §2 — the betaori question is settled there, not
pending). The screen defines the eligible set
(filter-then-rank, addendum §2) and the selector ranks
within it. On the ON path the riichi stage is the addendum
§4 scan: every legal riichi candidate is qualified against
its own tile's dama V and then against the best eligible
dama V (the selector's pick); the 8-2 guard and its
front.tile shortcut exist only on the OFF path. Both sides
already build the same inputs:

- sim: `View` → `publicInfoOf(v)` (sim_types.h:234-258) gives
  the shared `PublicInfo`; `visibleCounts(v)` gives pub
  totals; `countsOf(v.hand)` gives ownHand.
- bot: `PublicTracker pub` (main.cpp:105) is fed every event
  via `trackEvent()` and holds the identical `PublicInfo`
  shape; `visible` gives pub totals; `counts()` gives ownHand.
  Phase 1 built this parity and the oracle fixtures pin it;
  decisions simply do not consult it yet.

**Same decision context: yes**, modulo the two supply gaps of
§5.3 (per-seat draws; bot honba) and the profile difference
(SIM tier caps 8/5 + bypass vs LIVE 9/6, no bypass), which is
pre-existing and intentional.

### 6.4 Paths that bypass the normal selector (Phase 5 scope)

- High-shanten bypass (sim step 6) and the evals-empty /
  exception fallbacks (sim `evHeuristicDiscard`, bot
  `heuristicDiscardPick`): spec §6 wants threat-conditioned
  L-min selection there; repo plan assigns it to Phase 5.
  Phase 4 keeps current behavior and *counts* these decisions
  (GPT plan §7.1 agrees).
- Nuki (step 5/4): the Phase 5 defense gate (spec §6: exactly
  safe vs all threat seats AND total L ≤ 50) is added *outside*
  `nukiGuardOk` in Phase 5; Phase 4 does not touch it.
- Post-pon discard: unreachable for both EV policies (neither
  ever pons). It exists only as an engine-contract path
  (repo plan §5(b)-2 leaves its §5 applicability open).

---

---

## 7. Cost estimate: L over all legal discards (GPT plan §3.1, §14)

From the evaluator's actual code (defense.cpp):

- Per decision, π is computed **once per opponent** (4-term dot
  product + sigmoid, defense.cpp:93-112) and C **once per
  opponent** (table lookup + one multiply-add,
  defense.cpp:168-175; the dora band is computed once per
  decision, defense.cpp:151-166, O(34 + indicators)).
- Per (candidate × opponent): `dangerFeatures` is O(1) — a
  handful of array lookups, ≤ 2 suji partners, ≤ 2 kabe shapes
  (defense.cpp:32-84) — plus a 9-term dot product for r.
- Total per decision: ≤ 14 candidate types × 2 opponents = 28
  feature+r evaluations, i.e. on the order of **10³ flops —
  microseconds**. No DP, no search; the only allocation risk
  is careless vector use in the new selector, avoidable with
  fixed-size arrays.
- Reference point: `evaluateDiscardsEv` costs 236–342 ms per
  decision at T = 10 (repo plan §3.1, redesign Stage 1
  measurement). **Defense overhead < 0.1%** of the decision
  cost; the repo plan's prediction (sim slowdown ≤ 1–2%)
  stands with wide margin. Phase 4.5 must still *measure* the
  ON/OFF wall-clock ratio (spec §8 reporting), but no
  performance-driven design constraint (caching beyond the
  per-decision π/C reuse above) is needed.

---

## 8. Mapping table: GPT plan §§3–10 vs the actual code

Status key: **OK** = exists as assumed · **DIFF** = exists but
differs from the plan's assumption · **MISSING** = does not
exist yet (new work, expected) · **CONFLICT** = plan statement
contradicts the code or a higher-priority document (see §9).

### §3 (Phase 4.0 investigation and freeze)

| Plan item | Status | Code / evidence |
|---|---|---|
| Attack candidate generation, ranking, pruning | OK | §2.2: all types at root; sort ev/winProb/tile (ev.cpp:1492-1499); pruning is DP-internal only |
| Riichi/dama candidate construction | OK | Caller-side comparison, §3 (players.cpp:454-512; main.cpp:345-407) |
| A's unit | OK (resolved) | Raw points, §2.1/§4.0 |
| A conditioned on discard passing? | OK (resolved) | Not conditioned; the discard's risk is outside A, §2.1 |
| Lookahead depth, remaining draws, gamma/alpha, survival, hand value, kyotaku | OK (resolved) | §2.3, §2.4; kyotaku: absent from A entirely, §4.1-4/5 |
| Per-candidate depth/budget uniformity | DIFF | Tiered by resulting shanten by design + shanten-back fair horizon, §2.3. Not a defect; the selector must not re-tier |
| Call order (normal / bypass / post-riichi / nuki / ron / exceptions) | OK | §6.1/§6.2 inventories |
| Same decision context in bot and sim? | DIFF | Same `PublicInfo` shape and parity fixtures, but two supply gaps (§5.3) and the pre-existing SIM/LIVE profile difference |
| Freeze: commit, profiles, seeds, Phase 3 hashes | OK | §1 |
| evcorpus as comparison basis | OK | Fresh run at this commit, §11 |
| A0 vs D1-P4 naming | DIFF | Repo configuration naming is A1-D0-C0 → A1-D1-C0 (glossary); "A0"/"D1-P4" are the plan's local labels — usable if defined once (§9-C5) |

### §4 (Common loss evaluator)

| Plan item | Status | Code / evidence |
|---|---|---|
| p_i = dealInProb(pre-discard snapshot, own hand, progression, t) | OK | defense.cpp:141-149; input definitions §5.2 |
| C_i = expectedRonPayment(dealer?, paymentStateOf, same dora band, honba) | OK | defense.cpp:168-175, 177-180; band via publicDoraCount (defense.cpp:151-166) |
| ρ already applied to C; never re-apply | OK | Baked into riichi rows, defense_params.h:44-53 |
| Honba added by the C++ evaluator; kyotaku never in C | OK | defense.cpp:173 (+200 × honba); no kyotaku term exists |
| Dealer = dealer-seat match | OK | Caller supplies (§5.2) |
| L = L_1 + L_2 (double ron additive, no independence assumption) | OK | Matches resolveRon (engine.cpp:621); the Phase 3/4 code sums the two `dealInProb × C` terms at the selector (new, MISSING but trivial) |
| p_any = 1 − (1−p_1)(1−p_2), auxiliary only | OK | Spec §4 provisional formula; used for tie-break / D_riichi only |
| Features from one pre-discard snapshot; no double count of called discards | OK with care | §5.2: totals agree across constructions, but the construction must be fixed and pinned — a naive histories+melds sum double-counts |
| unseen definition identical to labeler/fit | OK | §5.2; phase-3 fixture agreement pins the C++ side |
| Red tiles: same danger type, identity kept for legality/attack | OK | §2.2 (per-type evals; physical copy chosen at action time) |
| No hidden information | OK | All inputs are public (§5.2); sim View / bot tracker expose nothing else to the selector |
| exactly-safe → p = 0; one-sided genbutsu leaves the other side | OK | defense.cpp:143 (per-opponent structural zero) |
| No forced zero without riichi / 2+ melds | OK | π is model-based for all non-safe pairs (defense.cpp:93-112); there is no threat gate in the evaluator (the *threat predicate* exists only as gamma's opponentPressure) |
| API `evaluateDiscardRisk(context, action)` | MISSING (shape differs) | No such struct/function exists; the frozen primitives are free functions (§5.1). 4.1 adds a thin selector-side aggregator; the plan's struct is a reasonable shape for it |
| Pure function, no state mutation; public info updated once after selection | OK | Primitives are pure; callers update state after acting (existing discipline) |
| NaN/inf/out-of-range: never silently zeroed; fallback recorded | MISSING | No validation wrapper exists yet; 4.1/4.4 work. Note the existing EV path's own discipline: exceptions → heuristic fallback (players.cpp:447-451 try/catch) |

### §5 (Push/fold selector)

| Plan item | Status | Code / evidence |
|---|---|---|
| T = all legal discards; U = attack-evaluated subset | DIFF | At the root U = T (type level), §2.2. The plan's U ⊊ T case arises only on non-EV paths (post-pon, bypass), which are Phase 5 scope |
| L computed for all of T | OK | Cheap (§7); evals already enumerate T |
| A obtained for U under one horizon contract | OK | §2.3 |
| Never fabricate A = 0 for non-attack candidates | OK | With U = T the case is vacuous on the normal path; on fallback paths Phase 4 does not integrate at all (§6.4) |
| V_attack = A − L, V_fold = −L, compare bestAttack vs bestFold | **CONFLICT** | Repo plan §1.3 fixes a different shape: a single re-ranking of evals by V = A − L plus classification (push/mawashi/betaori). With U = T and A ≥ 0 the two shapes are outcome-equivalent (plan §5.3's own observation), but the fold tie-break chain's *place* differs — §9-C1, unresolved U1. **Resolved 2026-12-10** (rulings addendum §§2–3): classification-only adopted as an approved change superseding the spec §5 two-list wording; U1 ruled as the addendum §3 exact tie chain |
| Loss coefficient 1, no tuning knobs | OK | Spec §5 form; no parameter exists or will be added |
| Fold tie-break: L → p_any → most remaining common safe tiles → fixed order | OK as spec | Spec §5 identical. Its interaction with the V re-ranking needs a ruling (U1) |
| Attack tie-break: existing policy order | OK | evaluateDiscardsEv sort (ev/winProb/tile) is the existing order the re-ranking must remain stable against |
| Record A0's best separately; mawashi = attack pick changed by L | OK as spec | Repo plan §1.3/§1.6: selection-reason recording is new (MISSING mechanism, §6.4 of this doc / plan §1.6 of repo plan) |
| Re-evaluate every turn; no sticky fold mode; no shanten-threshold auto-fold | OK | Selector is stateless per decision; note the SIM high-shanten *bypass* is an attack-side heuristic fallback, not a fold mode, and stays Phase 5 |
| §5.3 structural limit (fold can never strictly win when U = T, A ≥ 0) | OK (confirmed in code); definition RULED 2026-12-10 | A = expected points *won* ≥ 0 always (EvPair accumulates non-negative score × probability mass), so no bestFold upset is possible on the normal path. What "betaori" *means* under this structure was ruled on 2026-12-10 (U9): it is a **classification label only** (FOLD_LIKE, rulings addendum §§2/6.3) — the V-argmax landing on a safe tile is an observable outcome that the trace classifies, and there is no fold branch for any section to invoke. The measurement items in plan §5.3 remain valid and should be reported in 4.5 using the addendum's frozen labels |

### §6 (Riichi declaration)

| Plan item | Status | Code / evidence |
|---|---|---|
| Reuse existing legality / post-riichi constraints / riichi comparison | OK | §3, §6 |
| Declaration discard gets the same L evaluation | MISSING (4.3 work) | Today the declaration discard's risk is priced nowhere (§3) |
| D_riichi = (1 − p_any) × 1000 × (1 − q_win_given_pass), only if A does not already net the deposit | DIFF → pinned 2026-12-10 | A does **not** net the deposit (confirmed, §3), so the term is needed in *some* form; but q_win_given_pass does not exist (U2). The rulings addendum §4 pins q as the winProb of the aligned (effective-T) riichi evaluation and fixes the two-stage strict comparison the term enters |
| Never substitute unconditional win rate unvalidated | OK as constraint | Recorded as U2's decision boundary |
| No double deduction if A already nets deposit | OK (vacuous) | A does not |
| Pool gains / own-deposit recovery / declaration-ron non-establishment not conflated | OK | §4.1-4/5 inventory |
| Riichi vs dama on the same tile: identical L | OK | L depends on the pre-discard snapshot + tile only (§5.2) |

### §7 (Bot/Sim wiring and trace)

| Plan item | Status | Code / evidence |
|---|---|---|
| OFF = existing behavior bit-for-bit; no RNG/order/depth side effects | MISSING (4.4 work) | No defense flag exists: `EvProfile` has only params + bypassHighShanten (players.h:25-30); bot flags are only `--heuristic` (main.cpp:773-775). Repo plan §1.4 prescribes EvProfile flag + bot `--no-defense`-style flag |
| ON = one shared selector for bot and sim | OK as design | Integration points are exactly the two symmetric functions (§6.3); shared module is engine/defense.* per repo plan §1.0 |
| Cache π / C within a decision; never share candidate-dependent features | OK | §7 cost structure already implies this decomposition |
| Nuki / bypass / exception paths: keep behavior, count occurrences | OK as spec | §6.4; counting mechanism is new (repo plan §1.6) |
| Decision trace (JSONL, debug only) with A/p/C/L/V per candidate, reasons enum | MISSING | No such trace exists. Sim side has outcome aggregation (`KyokuOutcome`, run_main RoleStats) but no per-decision record; bot has no logging channel (stdout is protocol). Repo plan §5(b)-7 leaves the bot-side medium to the implementer (stderr acceptable) |

### §8 (Tests T01–T22)

All 22 are implementable against the frozen primitives +
selector. Notes where the code already pins part of a case:
T02/T05 arithmetic is the selector's (new); T03/T04 are
`exactlySafeAgainst` (defense.h:84-99, already fixture-tested
in Phase 3); T06 is `paymentStateOf` + tracker CallKind
(Phase 3 closure, tested); T07 is the 72-point payment fixture
grid (Phase 3 closure-2, tests/test_defense.cpp); T13 is
satisfied by construction (§2.2); T19's bot/sim parity
substrate exists (Phase 1 oracle fixtures); T20 holds because
all selector inputs are public (§5.2); T21 is the OFF
regression (evcorpus + fixed-seed games, §11); T12 is §5.3's
confirmed structural property. T16 depends on U2's decision.

### §9 (Smoke experiments)

| Plan item | Status | Note |
|---|---|---|
| Four configurations A0/D1-P4 × "L1"/"L2" opponents | **CONFLICT (labels)** | The plan's "L1" = repo **L0** (heuristic), its "L2" = repo **L1** (mirror). See §9-C2. The mirror (L1) lineup itself does not exist yet — run_main's lineup supports EV-seat + heuristic seats only; the extension is repo-plan Phase 6 work (§1.5 of repo plan), not 4.5 |
| Paired seeds / seat rotation; no claim of identical continuations | OK | CRN set structure exists (measure workflow) |
| Phase 6 final seeds kept sealed | OK | No final-evaluation seed has been opened; screening seeds used so far are tuning seeds |
| Reported metrics (behavior / defense / attack / results / quality / performance) | DIFF | Partially MISSING mechanisms: fold/mawashi rates and first-riichi rate need the §1.6 (repo plan) counters; deal-in/win rates and danPt exist in run_main aggregation |
| 90-hanchan smoke scale | OK | Consistent with repo plan Phase 4 gate (67-set L0 screening) in spirit; the repo gate is the binding one (§9-C3) |

### §10 (Phase 3 known risks)

All three statements check out against the Phase 3 record:
payment validation (758 pairs: pred 8,917 vs realized 8,837,
MAE 2,890; 37 actual rons: 9,852 vs 7,586, MAE 3,620 —
docs/defense-phase3-model-2026-12-09.md §5), r's weak
within-tenpai ranking, p = legal-ron probability not execution
probability. The plan's prohibitions (no post-hoc C scaling
such as ×0.77, no refitting, no defense multiplier) match the
repo plan/spec freeze. No conflict.

---

## 9. Contradictions flagged (not silently resolved)

- **C1 — Selector shape.** GPT plan §5.2 prescribes two lists
  (bestAttack over U vs bestFold over T) compared head-to-head.
  Repo plan §1.3 (higher priority) prescribes a single
  re-ranking of the evals by V = A − L at the root, with
  push/mawashi/betaori as a *classification* of the outcome,
  and the fold tie-break chain from spec §5. With U = T and
  A ≥ 0 (both confirmed, §2.2/§8-§5) the two shapes select the
  same tile except possibly under exact V ties, where they can
  diverge: the plan's shape compares −L(bestFold) against
  A−L(bestAttack), the repo shape compares V across all
  candidates with the existing sort order. **The repo shape
  governs**; how the spec §5 fold tie-break chain enters it is
  U1. The GPT full-repo review
  (docs/consult-gpt-phase4-plan-review-2026-12-10.md §2.3)
  states the underlying structural fact as a pointwise
  inequality, verified against the code: with U = T and
  A(t) ≥ 0 for all t (A accumulates non-negative score ×
  probability mass only), V_attack(t) = A(t) − L(t) ≥ −L(t) =
  V_fold(t) for every t, hence max_U V_attack ≥ max_T V_fold —
  a strict fold win is impossible under the two-list shape,
  and under the repo shape "betaori" can only ever be a
  *classification* of the V-argmax, never a separate winning
  branch. The structural options this forces are U9.
  **Resolution (2026-12-10):** the developer rulings adopt
  exactly this reading — classification-only, recorded as an
  approved change to the spec §5 / repo-plan deliverable
  wording, with the FOLD_LIKE classification fixture
  replacing any fold-activation fixture (rulings addendum
  §2). The repo shape governs, as stated above.
- **C2 — Environment labels.** GPT plan §9's "L1/L2" are the
  repo glossary's **L0/L1** (glossary.md:27-29; repo plan §0
  mapping table). All Phase 4 reporting must use glossary
  labels to avoid corrupting comparisons with earlier
  screenings (the "L1 1.776" historical figure in GPT plan §9
  is an L0-environment number, and is moreover superseded by
  the seed-20261211 reproduction, §1).
- **C3 — Phase 4 exit gate.** GPT plan §9/§11 implies a
  4.5 smoke of ~90 hanchan in two environments including the
  mirror. Repo plan Phase 4 gate (binding): existing tests +
  fuzz clean, and the **L0 67-set screening** must not fall far
  outside the provisional target band. The mirror (L1) lineup
  extension is Phase 6 work (repo plan §1.5). 4.5 should run
  the L0 screening + a small ON/OFF smoke; building the L1
  lineup in Phase 4 would violate the repo plan's phase
  separation.
- **C4 — D_riichi's q.** GPT plan §6 presents
  q_win_given_pass as a quantity to source; it does not exist
  (§3). The repo plan §5(b)-1 already leaves the approximation
  to the implementer to fix in the Phase 4 detailed spec —
  so this is an *open item by design*, recorded as U2, not a
  plan error. But the plan's T16 numeric example (480 points)
  must not be treated as a specification of the approximation.
- **C5 — Naming.** "A0" / "D1-P4" (GPT plan) vs the repo's
  configuration notation A1-D0-C0 / A1-D1-C0 (glossary). Use
  the repo notation in all artifacts; the plan's labels may be
  mentioned once as aliases.

No contradiction was found between the GPT plan and the
Phase 3 frozen contracts (§4/§10 of the plan check out in
full), and none between the repo plan/spec and the code on
any point this investigation tested.

---

## 10. Unresolved-spec list (rulings needed before 4.1)

Each item: options, then the investigation's recommendation.
Items marked [implementer] fall under repo plan §5(b)
(implementer may decide and record); items marked [developer]
change policy or spec formulas and need the developer.

**Update 2026-12-10:** U1, U2b, U7 and U9 were RULED by the
developer (GPT rulings + Codex cross-check, folded in by
`docs/defense-phase4-rulings-2026-12-10.md`, which governs
where it differs); U2's q is pinned there too (to the aligned
riichi evaluation). Each ruled item carries its resolution
below; the options/recommendation text is kept as the record
of what was decided between.

- **U1 [developer] — Fold tie-break placement (from C1).
  RULED 2026-12-10:** option (b) adopted, in the full exact
  chain form of the rulings addendum §3 (within a mode:
  exact V → L asc → p_any asc → remaining common-safe
  physical count desc → winProb desc → tile asc → action ID;
  across modes an exact V tie goes to dama). The addendum
  also drops any expectation that ON reproduces A0 at
  L = 0, replaced by intended-behavior fixtures.
  When several candidates share the maximal V, which order
  decides? (a) Existing evals order only (ev, winProb, tile).
  (b) Among V-ties, prefer the fold chain (L asc → p_any asc →
  remaining common-safe count desc → tile asc) — i.e. ties
  break toward safety. (c) Prefer the attack side on ties
  (incumbent behavior). *Recommendation: (b), restricted to
  exact V ties*: it implements spec §5's fold ordering where
  the spec speaks (equal-value discards), changes nothing
  when V differs, and is fixture-pinnable. Note "remaining
  common safe tiles" must be counted on the post-discard
  snapshot (both opponents, exactly-safe types still in hand).
- **U2 [implementer] — D_riichi's q_win_given_pass
  approximation (from C4). PINNED 2026-12-10:** option (a),
  with q taken from the *aligned* riichi evaluation
  (rulings addendum §4). Repo plan §5(b)-1 delegates
  exactly this choice to the implementer ("供託期待損失の
  第3項の近似 … フェーズ4で近似式を固定しテストで固定
  する"; §5(b) preamble: no developer ruling needed) — it is
  **not** a developer ruling. (a) Use the riichi hand's
  `EvResult::winProb` from the existing step-1 evaluation as
  q (documented approximation: post-discard-world
  probability, horizon-truncated and gamma-weighted).
  *Assumed* bias direction — an assumption, not an
  established fact: truncation and gamma weighting push
  winProb below the full-kyoku win probability, which would
  bias (1−q) upward and make the deposit term conservative;
  the pass-conditioning itself pushes the other way, and the
  net direction has not been measured. (b) Derive a
  pass-conditioned estimate from the
  winProbTsumo/winProbRon decomposition. (c) Defer the
  riichi connection (4.3) and ship 4.1/4.2 first.
  *Recommendation: (a) for 4.3*, with the approximation and
  the assumed bias direction recorded in the detailed spec
  and pinned by T16-style fixtures using injected values
  (selector math tested independently of the proxy choice).
  (b) has no validated basis; (c) splits a small term across
  phases for little gain. Also recorded with this choice:
  D_riichi applies to the riichi candidate's V only.
- **U2b [developer] — 8-2 guard policy (split out of U2).
  RULED 2026-12-10:** adopted in the stronger
  all-legal-candidate scan form (rulings addendum §4):
  strict same-tile win, then strict global win over the best
  eligible dama; the `front.tile == bestReachTile` shortcut
  is removed on the ON path; the local comparison is
  horizon-aligned per the addendum's explicit amendment.
  Making the audit 8-2 guard comparison V-based on both
  sides (front's V vs the riichi candidate's V_riichi; the
  current guard compares raw ev, §2.3/§3) changes declaration
  policy, not just an approximation, so it is a separate
  developer ruling and is not bundled into the implementer's
  U2 decision. *Recommendation: adopt it with 4.3* — once the
  riichi side carries L and D_riichi, a raw-ev guard would
  compare unlike quantities — but it takes effect only when
  the developer rules it.
- **U3 [implementer] — pub construction.** Fix one
  construction for both sides (§5.2): sim `visibleCounts()`
  and bot `visible` already agree in totals; the selector
  should consume those, NOT a new histories+melds sum.
  *Recommendation: adopt exactly that*, and extend the Phase 1
  parity fixtures to assert pub-total equality on the fixture
  streams.
- **U4 [implementer] — oppDraws / honba supply (§5.3).**
  Add per-seat draws to View (from PState.allDraws) and a
  draw counter to PublicTracker; read bot honba from the
  start_kyoku event (every kyoku opens with one carrying the
  current honba, so the per-kyoku reset is automatic — no
  outcome-derived tracking; consistent with §5.3-2 and §12
  item 5). *Recommendation: do these
  as the first 4.1 sub-step*, state-recording only, gated on
  the existing parity/oracle fixtures staying green and
  decisions remaining bit-identical with defense OFF (they are
  not consulted by any current decision).
- **U5 [implementer] — Selector failure handling.** If a
  defense input is NaN/out-of-range (should not happen with
  the frozen model), the plan §4.3 wants an explicit recorded
  fallback, never a silent zero. *Recommendation: in the
  selector, validate inputs in a debug/validation mode
  (assert + trace reason FALLBACK), and in production fall
  back to the A0 pick for that decision with a counter —
  mirroring the existing try/catch → heuristic discipline one
  level up (fall back to the *attack* pick, not the heuristic,
  since A is already computed).*
- **U6 [implementer] — Recording medium.** Sim: counters via
  KyokuOutcome / player counters (repo plan §1.6) + optional
  JSONL trace behind a flag. Bot: stderr trace behind a flag
  (repo plan §5(b)-7). *Recommendation: counters always on
  (cheap), traces flag-gated on both sides with the same
  schema (GPT plan §7.2 field list).*
- **U7 [developer] — V = A − L vs (1 − p_any)·A − L.
  RULED 2026-12-10:** the spec form ships; the pass-corrected
  form is shadow-only under the corrected shadow contract
  (rulings addendum §5: equality goes through the tie chain,
  and the riichi shadow re-runs same-tile qualification
  under the shadow formula before comparing final actions). The
  spec mandates A − L (§4.1-2). *Recommendation: implement
  the spec form in Phase 4* and report the §5.3 (GPT plan)
  structural measurements in 4.5; revisit only via a spec
  amendment with measurement evidence, never by silent
  change.
- **U8 [implementer] — Post-pon path.** Unreachable for both
  EV policies. *Recommendation: explicitly out of Phase 4
  scope* (repo plan §5(b)-2 stays open for Phase 5), and the
  selector asserts it is only called from the two §6.3
  integration points.
- **U9 [developer] — Betaori structure and the kokushi screen
  (GPT review item 3, sharpened). RULED 2026-12-10:** option
  (c) classification-only, adopted as an approved change
  with a decision record (rulings addendum §2 — the spec §5 /
  repo-plan "attack vs fold comparison" deliverable is
  superseded, and the fold-activation fixture is replaced by
  a FOLD_LIKE classification fixture); screen composition
  (i) filter-then-rank adopted. Given U = T and A ≥ 0
  (§9-C1's inequality), a distinct fold branch cannot win
  strictly. Options: (a) *Attack-eligibility definition* —
  restrict U by an eligibility rule (e.g. A(t) above a
  threshold, or shanten-progressing discards only) and let
  V_fold = −L compete over the rest. A strict fold branch
  becomes real, but the threshold is a new policy parameter
  the approved spec does not sanction (spec §5 fixes the loss
  coefficient at 1 and provides no knobs), and eligibility
  must be defined against the kokushi screen as well.
  (b) *Fold-margin proxy* — fold wins iff max(−L) >
  max(A−L) + δ. **Dropped, with the reason recorded:** for
  δ ≥ 0 this condition is impossible under U = T and A ≥ 0 —
  at the L-minimizing tile t*, A(t*) − L(t*) ≥ −L(t*) =
  max(−L), so max(A−L) ≥ max(−L) always and the strict
  inequality can never hold. For δ < 0 the condition is not
  an "attack value too small" test either: it fires on the
  *gap between the two maxima*, max(A−L) − max(−L), which
  depends on both maxima. A at the safest tile (the
  L-argmin) supplies only a lower bound for that gap —
  max(A−L) ≥ A(t*) − L(t*) = max(−L) + A(t*) — not its
  governing value, and the gap is in any case not A at the
  V-argmax: the two argmaxes are generally different
  candidates, so the margin does not test the quantity its
  motivation names. A margin therefore cannot manufacture a
  fold branch under the current candidate structure.
  (c) *Classification-only* (repo plan §1.3 shape)
  — single V ranking; betaori / mawashi are outcome labels
  (e.g. betaori := the V-argmax is exactly-safe against all
  threat seats, or A(argmax) = 0), and the spec §5 fold
  tie-break chain applies within exact V ties only (U1).
  Consequence: no new parameter and no spec amendment; the
  4.5 "fold rate" is a derived statistic, and Phase 4 never
  takes a decision that a pure −L ranking would take against
  a positive-A V-argmax. *Recommendation: (c) for Phase 4* —
  the only option inside the approved spec. Raise (a) only
  as a spec amendment backed by the 4.5 structural
  measurements (GPT plan §5.3) if the fold classification
  proves never to fire; (b) is not raisable, being void as
  shown above.
  **Kokushi screen composition (same ruling).**
  `kokushiScreenPick` (ev.cpp:1538-1549) returns the first
  evals entry, in A order, whose discard does not trip
  `kokushiRootScreenBlocks`; if every entry trips it, index 0.
  It is a *veto over the A ranking*, not a separate route
  pick: the A0 front is the best-A non-blocked candidate.
  Options: (i) filter-then-rank — when a non-blocked candidate
  exists, blocked candidates are ineligible and the V ranking
  runs over survivors; at L = 0 this reproduces A0 exactly,
  and L can never silently repeal the C1 screen.
  (ii) rank-then-filter — pick the V-argmax among non-blocked
  candidates; the survivor set and argmax coincide with (i).
  (iii) ignore the screen in the selector — a blocked
  (kokushi-killing) discard could win on V, silently
  repealing a separately validated screen. *Recommendation:
  (i) [equivalently (ii)]*: the screen defines eligibility,
  the selector ranks within it; when every candidate is
  blocked, eligibility = all candidates (mirroring the
  return-0 fallback).

---

## 11. evcorpus baseline and the OFF-regression gate set

**Fresh evcorpus run at HEAD `2f89ee0`** (this investigation;
not a reused report): `./build/evcorpus check
tools/evcorpus.txt` — **PASS, bitwise identical: 380/380
positions, 0 mismatches** (pow2 default, repeat 1; wall
1,455.5 s, user CPU 1,309.5 s). The A1-D0-C0 evaluator
baseline at the Phase 4 starting commit is confirmed frozen.

**OFF-regression gate set for 4.4 (GPT review item 7,
agreed).** evcorpus alone is insufficient for the OFF
bit-for-bit requirement: it feeds stored inputs directly to
the evaluator, so it cannot detect input-construction drift
in the bot/sim decision paths (the Phase 1 Codex consult,
docs/consult-codex-d1phase1-2026-12-09.md, made exactly this
point). The Phase 4 OFF gate set is:

1. evcorpus bitwise check (above);
2. fixed-seed full sim action-log comparison (byte-identical
   — the Phase 1 practice, recorded in
   docs/status-2026-12-07.md and verified in
   docs/consult-codex-d1verify-2026-12-09.md);
3. bot response comparison on an identical input batch
   (scripts/bot_test.py substrate);
4. all existing unit tests + fuzz.

All four must pass with the defense flag OFF before any ON
measurement is taken.

---

## 12. Reconciliation with the GPT full-repo review (2026-12-10)

Source: `docs/consult-gpt-phase4-plan-review-2026-12-10.md`
(GPT's static review of the same HEAD `2f89ee0` and the same
plan, produced independently of this investigation). Each of
its 7 items is marked AGREE / DISAGREE / ALREADY-COVERED with
the evidence from this investigation's own reading. **No item
is DISAGREE**. (Item 2 originally carried a refinement of
this investigation's own; the Codex verification showed it
was wrong, and the row now records the correction.)

| # | GPT item | Verdict | Evidence / where it lands in this contract |
|---|---|---|---|
| 1 | oppDraws plumbing gap (SeatPublicInfo tracks discards, not draws; sim View and Bot expose only own draws; all-seat counts incl. rinshan must match labeler `SeatSt::draws`) | **AGREE + ALREADY-COVERED** | §5.3-1. Verified: SeatPublicInfo (defense.h:52-68) has discardCounts / dahaiCount / nuki / meld counts and no draw count; PState.allDraws exists per seat (engine.cpp:62) but View exposes only ownDraws (engine.cpp:258); labeler SeatSt::draws (defense_labels.cpp:194, incremented per tsumo event at :1101, rinshan included). The exact 4.1 changes (SeatPublicInfo field, View + publicInfoOf, PublicTracker::onTsumo, parity fixtures) are now recorded in §5.3-1. |
| 2 | EV comparison horizon not uniform (per-candidate tier caps; riichi comparisons call evaluateHand with the original turns) | **AGREE** (an earlier refinement in this row was wrong; corrected after the Codex verification, 2026-12-10) | §2.3 already recorded tier caps + the cmpTurns fair-horizon device; the riichi raw-turns point is now stated as the explicit comparison-horizon rule in §2.3. Correction: the tenpai candidate is *not* exempt from the alignment — when a shanten-back candidate qualifies, `baseTurns = cmpTurns` feeds every root candidate's `tierTurns` call (ev.cpp:1447, 1472) and `tierTurns(0, ·)` is the identity (ev.cpp:492-499), so a tenpai discard's internal horizon can be `cmpTurns` < raw `turns`. The same-tile horizons coincide only when the alignment leaves raw `turns` unchanged, and the divergence is not confined to the audit 8-2 guard. Bot mirrors the caller side (main.cpp:327). Phase 4 does not unify horizons. |
| 3 | Betaori structure (U = T and A ≥ 0 ⇒ strict fold win impossible; kokushi screen interaction must be specified) | **AGREE + ALREADY-COVERED in substance, sharpened** | The structural fact was already recorded (§8 §5 row; §9-C1) and the pointwise inequality is now quoted in §9-C1. The ruling GPT asks for is sharpened as **U9**: options (a) attack-eligibility definition, (b) fold-margin proxy (shown void in U9: impossible for δ ≥ 0 under U = T, A ≥ 0, and for δ < 0 it tests the gap between the two maxima rather than A at the V-argmax — dropped), (c) classification-only — recommendation (c) — plus the kokushi screen composition: kokushiScreenPick (ev.cpp:1538-1549) is a veto over the A ranking, and the recommendation is filter-then-rank (screen = eligibility, selector ranks within it). No silent choice was made, and the betaori definition itself remains pending the U9 ruling (§8 §5 row). |
| 4 | Riichi (deposit-loss direction endorsed; winProb as q_win_given_pass undecided; pin deposit non-recovery / non-establishment on deal-in) | **AGREE; the open part was already open by design** | §3 + U2. Deposit facts now pinned explicitly in §3: ronned declaration ⇒ riichi not established, no deposit paid (the (1 − p_any) factor); established + we win ⇒ deposit recovered (the (1 − q) factor); the term is applied exactly once. Whether winProb may serve as q is the implementer decision U2 (repo plan §5(b)-1 delegates the approximation to the implementer; §9-C4 already recorded this) — GPT leaves it undecided, this contract recommends (a) with the bias direction recorded as an assumption, not a fact. The guard-policy change once bundled into U2 was split out as the developer item U2b. GPT's cited ranges (players.cpp:459-501, main.cpp:345-405) match the blocks recorded in §3/§6. |
| 5 | Bot honba (Bot keeps no honba state; add from start_kyoku; do not double-add — expectedRonPayment already adds honba) | **AGREE + ALREADY-COVERED** | §5.3-2. Verified: no `honba` token exists in bot/main.cpp; the start_kyoku handler (main.cpp:617-645) reads oya / bakaze / scores / dora_marker / tehai only; View.honba is at sim_types.h:163 (GPT's citation); expectedRonPayment adds +200 × honba at defense.cpp:173. Refined in §5.3-2: reading start_kyoku each kyoku makes the reset automatic — no outcome-derived tracking is needed. |
| 6 | Terminology (repo glossary L0 / L1 / L2; Phase 4's formal gate is the L0 67-set screening; an L1 experiment needs the lineup extension + budget, which is Phase 6 scope) | **AGREE + ALREADY-COVERED** | §9-C2 / §9-C3 say exactly this: the GPT plan's "L1/L2" are the glossary's L0/L1, the binding Phase 4 gate is the L0 67-set screening, and the mirror lineup extension is repo-plan Phase 6 work. GPT's independent reading of run_main.cpp (EV seat + heuristic seats only) matches §8-§9. |
| 7 | OFF regression (evcorpus alone is insufficient; add fixed-seed full action-log comparison and bot response batch comparison) | **AGREE; was partially covered, now explicit** | §8-T21 mentioned evcorpus + fixed-seed games; §11 now fixes the four-part OFF gate set (evcorpus bitwise, fixed-seed full action-log comparison, bot response batch comparison, all unit tests + fuzz). Precedent verified: the Phase 1 Codex consult (docs/consult-codex-d1phase1-2026-12-09.md) made the same recommendation — evcorpus feeds stored inputs directly and cannot detect bot/sim input-construction drift — and Phase 1 in fact recorded byte-identical fixed-seed action logs and bot replies (docs/consult-codex-d1verify-2026-12-09.md; docs/status-2026-12-07.md). |
| — | Headline: attack EV and L are both point-denominated; no fatal unit mismatch in V = A − L | **AGREE, independently established** | §4.0 derives this from the code, not from GPT's assertion: DiscardEv::ev is expected points won (ev.h:186-192) via paymentsFor totals (ev.cpp:696/734); dan points exist only in run aggregation (run_main.cpp:40-44). |
| — | §3 reusable parts (dealInProb, expectedRonPayment, paymentStateOf, publicDoraCount, exactlySafeAgainstAll, PublicTracker, visibleCounts, evaluateDiscardsEv) | **AGREE in full** | Matches §5.1 / §2.2 / §5.2 of this contract. |

---
