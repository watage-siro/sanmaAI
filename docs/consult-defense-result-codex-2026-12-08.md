# Codex defense v1 design spec (2026-12-08)

External design consultation by Codex (read-only), answering
docs/consult-defense-design-2026-12-08.md (Q1-Q8). Reviewed by
the main agent before any implementation.

---

# Defense v1 design spec

Ship defense in two increments. **V0** prices the discard in hand and adds a fold policy. **V1** prices future discards, including the forced tsumogiri after riichi, and replaces the legacy survival discount with a fitted other-cause hazard. Both versions use the same public-information danger model in the bot and simulator. Fit that model on real-game replay and judge the policy in paired matches against frozen opponents.

The calibration supports this split. In 136 prospective first-tenpai windows, own tsumo was predicted at .207 and realized at .228, while own ron was predicted at .346 and realized at .250. Opponent wins ended .375 of the windows and draws .081. Those are window outcomes. They do not identify per-discard risk or per-round survival. The gamma/alpha grid had no holdout and produced no adopted parameters. [Calibration results](/home/hatch/workspace/sanma-ai/tools/calibration-results.md:255)

## Q1. Per-opponent discard danger

For a physical discard \(t\), let \(Y_i=1\) when opponent \(i\) could legally ron it in the ordinary discard window. The target is **legal ron**, including legal rons the player actually passed. This makes the policy assume a legal ron is taken. Measure the gap between legal and accepted ron on observed discards and report it as a sensitivity check.

Fit a two-stage ridge logistic model:

\[
\begin{aligned}
\pi_i(x) &= P(\text{shape tenpai}_i\mid x),\\
r_i(x,t) &= P(Y_i=1\mid\text{shape tenpai}_i,x,t),\\
p_i(x,t) &= \pi_i(x)\,r_i(x,t).
\end{aligned}
\]

Set \(\pi_i=1\) after a valid riichi declaration discard. Furiten and yaku availability belong in \(r_i\). Apply the following hard zeroes before evaluating the logistic models.

- **Own-river genbutsu for that opponent.** Use their complete discard history, including called-away tiles.
- **Passed tiles against a locked riichi.** A tile type that cleared an ordinary ron window after that opponent entered riichi is safe against them. A legal pass leaves them in riichi furiten. Record the window as cleared only after resolution. During lookahead, a hypothetical discard that the line survives adds this protection against opponents already locked in riichi. Never extend this rule to an unlocked hand.

Use these features, computed from the discarder’s view immediately before releasing \(t\).

| Component | Features and encoding |
|---|---|
| Tenpai \(\pi_i\) | Opponent discard count, scaled by 10 and capped at 2. Open meld count bucketed as 0, 1, 2, 3+. One turn-by-any-open-meld interaction. Nuki and closed kans do not count as open melds. |
| Ron compatibility \(r_i\) | Threat class of riichi, closed non-riichi, one open meld, or two or more open melds. Opponent discard count. Riichi declaration discard number and elapsed opponent discards since declaration, masked outside riichi. |
| Sanma tile base rates | Shared categories for 1m/9m, pin/sou terminals, 2/8, 3/7, 4/6, 5, value honors, and other honors. Determine honor value from the opponent’s seat and round wind. Pool pin and sou. |
| Suji and walls | For pin/sou, enumerate valid ryanmen channels. For example, 5p has the 34p channel with alternate 2p and the 67p channel with alternate 8p. Per channel, mark the alternate in the opponent’s river, or blocked by a four-visible component. Separately mark one-chance when a component has exactly one unseen copy and the channel is unblocked. Use counts of blocked and one-chance channels. Keep an indicator for a structurally available kanchan/penchan channel with both components still unseen. No sequence features for manzu or honors. |
| Copy availability and declaration neighborhood | Candidate type’s unseen count bucketed 0, 1, 2, 3+. One flag for a pin/sou tile one or two ranks from the declaration tile in the same suit. One houtei-window flag. |

For copy counts, subtract public tiles and **all** tiles in the discarder’s current hand, including the proposed discard. Count each physical tile once. Suji, kabe and one-chance change the odds. They leave tanki, shanpon and special-hand waits possible. Keep the red bit for scoring and payment, with the same danger probability as its ordinary five.

Hand-set the feature definitions, hard rules and coefficient signs for fewer viable sequence channels and fewer unseen copies. Fit intercepts and remaining coefficients. Use a separate intercept for each threat class in \(r_i\) and shrink all slopes. Start with no per-rank-by-threat interactions and no learned tree model. Use sim labels for replay tests, stress coverage and an optional prior fitted entirely inside the training split. Real logs determine calibration and promotion.

For two opponents, start with conditional independence for the union:

\[
p_{\rm any}=1-(1-p_1)(1-p_2).
\]

Check the union and observed joint rate on held-out candidate rows. The simulator pays both ron winners, so the expected cost is additive even if the independence approximation is imperfect. The union is needed separately for continuation survival. [Ron settlement](/home/hatch/workspace/sanma-ai/sim/engine.cpp:594)

## Q2. Conditional deal-in payment

For each opponent use

\[
C_i(x,t)=\widehat E[\text{base ron payment}_i\mid Y_i=1,x,t]+200\,\text{honba},
\qquad
L(x,t)=p_1C_1+p_2C_2.
\]

Base payment is the discarder’s payment to that winner. Exclude the table’s existing riichi sticks. Keep dealer status in the model and use sanma ron scoring. The simulator adds 200 per honba for each ron winner. [Ron settlement](/home/hatch/workspace/sanma-ai/sim/engine.cpp:594)

Fit conditional means from legal counterfactual rons in training games. Score the actual replayed opponent hand with its melds, visible dora, nuki, reds, situational yaku and the candidate’s red bit. For hypothetical riichi wins, use observed ura when recoverable from the actual dead wall. Otherwise integrate a smoothed ura-han distribution fitted from real riichi wins and check its effect against actual payments. Audit on observed `hora` records with base payment reconstructed from scoring fields or per-winner deltas, after removing honba and identifying stick awards. Use sim outcomes to verify accounting and test expensive tails.

Use this shrinkage hierarchy, with a weighted count of 30 parent observations at each split:

1. Winner dealer status × riichi, open, or closed dama.
2. Public bonus count of 0, 1, or 2+. Count opponent nuki, exposed dora and reds in their melds, and bonuses on the discarded tile.
3. For open hands, one open meld versus two or more. For closed and riichi hands, opponent discard number 1–6 versus 7+.

Use the parent when a child cell is empty. Keep full payments in the mean, including yakuman, and report the influence of unusually large outcomes. Check calibration both conditional on ron and as unconditional expected points lost per discard.

## Q3. Decision rule and integration

Use a shared root selector with inputs from `EvPlayer::onDraw()` and `actOnTsumoEv()`. In the EV API, retain own-win gain and tsumo/ron probabilities as diagnostics. Add decision value and deal-in loss diagnostics so callers never interpret net points as expected winning points. Compute danger on the pre-discard view. Apply the candidate to the public counts and our river exactly once before evaluating its continuation, as `evaluateDiscardsEv()` already does. Preserve the attack-only API and a frozen legacy policy for comparisons. [EV API](/home/hatch/workspace/sanma-ai/engine/ev.h:115) [Root discard evaluation](/home/hatch/workspace/sanma-ai/engine/ev.cpp:1382) [Simulator selector](/home/hatch/workspace/sanma-ai/sim/players.cpp:400) [Live selector](/home/hatch/workspace/sanma-ai/bot/main.cpp:295)

### V0

Score each unlocked attack candidate as \(A(t)-L(t)\), with \(A\) the existing attack EV. Use the same horizon for candidates that the defensive comparison brings into contention. Score each legal riichi candidate and its dama continuation on that same horizon. Charge \(1000(1-P_{\rm own\,win\mid survive})\) for the new stick, multiplied by root survival because the deposit is taken only after the declaration discard clears. This convention credits recovery on our win within the evaluated line and leaves carryover to match measurement. Keep the legacy gamma/alpha settings for the V0 screening build and label its results accordingly. Its survival discount can still contain some historical deal-in effect.

Compare the attack candidates with a fold candidate worth \(-L(t_{\rm fold})\). Pick \(t_{\rm fold}\) by minimum expected loss, then minimum union risk, then most remaining zero-risk tiles across current threats. Use a stable tile tie-break. The fold value in V0 covers the discard in hand. Recompute every turn.

### V1

Use a survival-consistent discard transition. With \(F\) denoting the value after the discard clears the ron window,

\[
D(x,t)=-L(x,t)+(1-p_{\rm any}(x,t))F(x\mathbin{\xrightarrow{t}}).
\]

The same rule applies to the root discard and to every modeled future discard. On a future draw, resolve our legal tsumo first. On a missed draw, select a discard, charge its loss, and pass only its surviving mass into the interval with opponents. Credit own ron during that interval, then apply other-cause survival before the next own draw. Use the actual wall and seat order for the initial opponent interval and any remaining interval after the final own draw. A state with zero own draws left can still have an immediate discard at risk and subsequent opponents’ discards available for ron.

- **`evaluateDiscardsEv()` and `evaluateHand()`.** Drive dama and riichi from the same candidate state, red handling and horizon. A riichi candidate must beat the best dama or fold line overall. Carry its own-win probability after future deal-in survival into the stick calculation. Retain the existing legality checks for menzen, score and drawable count.
- **`Evaluator::compute()`.** Price both the explicitly expanded discards and the tsumogiri branches currently aggregated in `selfMass`. A missed draw can be merged only after accounting for its own risk and resulting state. For dama under threat, retain the current offensive candidates and add the two lowest-loss legal discards, even if they step back in shanten. Break safety ties by resulting shanten, then ukeire. Run explicit branch expansion on the first two future own draws. Thereafter use the existing pruned attack candidates and forced discard on non-expanding draws, with risk still applied. Update hand, visibility and path river together for retained swaps. Preserve the attack-only fast path.
- **`tenpaiExpand()` and `closedFormDepleted()`.** Allow the safety candidates through the first two explicit dama draw layers even when the current `swapOptions()` filter sees no offensive improvement. For the locked riichi tail, iterate the existing depleted-pool round calculation. Conditional on a missed tsumo, compute \(E[L(t)]\) and \(E[p_{\rm any}(t)]\) over nonwinning draw copies. Subtract the former and multiply downstream ron and continuation mass by \(1-E[p_{\rm any}(t)]\). Use the same locked calculation through the remaining modeled wall. The locked tail uses a mean-field pool and fixed public opponent rivers. It does not grant safety credit for unseen future opponent discards or for a specific prior simulated tsumogiri whose identity has been integrated out.
- **Fold continuation.** Evaluate the defensive policy alongside attack. For the first two future own draws, expand draw types, take any legal tsumo, then choose a minimum-loss discard with the V0 safety-reserve tie-break. For the tail, use the same greedy policy on a deterministic estimate of safe inventory. Spend a held common-safe tile only on draws estimated to lack an equally safe discard. Once exhausted, charge the draw-weighted cheapest available discard, including the drawn tile. Compute survival and losses over the same number of rounds as attack. Take legal wins in the live policy, and permit a return to attack whenever a later observed state favors it. The fold estimate omits speculative recovery to tenpai and future own ron. Validate the tail against exact enumeration in short-wall positions.
- **Opponent projection and cache.** Freeze observed rivers, melds, nuki and existing riichi status at the root. Advance the turn and wall covariates, account for our simulated visible discards, and apply passed-tile safety only on explicit survived branches. For an opponent currently unlocked, later risk is the marginal unlocked-state model at the projected turn. Rebuild after each real event sequence so a new riichi enters immediately. Memoization must distinguish any state affecting risk. The current evaluator fixes context and public counts per instance. If two paths reach identical hand/river counts with different risk-relevant histories, extend the key or avoid memoizing those paths together. [DP branches](/home/hatch/workspace/sanma-ai/engine/ev.cpp:989) [Tenpai expansion](/home/hatch/workspace/sanma-ai/engine/ev.cpp:905) [Depleted tenpai loop](/home/hatch/workspace/sanma-ai/engine/ev.cpp:601)

**Push, mawashi and betaori.** Choose the highest net policy value, breaking near-exact ties toward lower root risk. Label the choice push when it takes the unrestricted attack choice, mawashi when it takes a safer attack continuation and sacrifices attack value, and betaori when the fold policy wins. Tenpai buys the value of its current wait. One-shanten buys the chance of reaching tenpai and winning. A deeper noten hand can still push when its attack value beats the safer alternatives. These are outcomes of the same comparison, with no automatic fold based on shanten. Keep the kokushi entry screen on attack-route selection. The fold candidate set includes every legal discard.

**Live and sim plumbing.** Track per-seat complete type histories, declaration discard and discard number, cleared post-riichi windows, exposed bonus tiles, and honba in the shared defense inputs. `sim::View` already exposes complete discard counts, but its ordered rivers contain only unclaimed discards. The bot’s event handler currently keeps aggregate visibility, our discard counts, and opponent riichi/meld summaries. Extend simulator state and the bot event adapter to supply matching features. Preserve `pickTileString()`/`dahaiJson()` and simulator red-discard conventions, passing the physical tile actually selected to payment estimation. On `evHeuristicDiscard()` or the bot’s heuristic fallback, use the minimum-loss candidate under riichi or two-plus open melds. Prefer the best heuristic-ranked candidate among loss ties. Prevent the SIM high-shanten bypass and EV exceptions from skipping defense. [Simulator view](/home/hatch/workspace/sanma-ai/sim/sim_types.h:158) [Simulator fallback](/home/hatch/workspace/sanma-ai/sim/players.cpp:354) [Bot context](/home/hatch/workspace/sanma-ai/bot/main.cpp:90) [Bot event handling](/home/hatch/workspace/sanma-ai/bot/main.cpp:603)

Take legal wins first, and leave already-locked play legal. Nuki has its own ron window and currently precedes discard selection in both EV paths. Under riichi or two-plus open melds, allow automatic nuki only if North is hard-safe against every such opponent and its modeled ordinary-ron expected loss across both opponents is at most 50 points. Use that estimate as a conservative screen pending separate nuki-window calibration. Preserve existing nuki legality and hand guards. Log suppressed nuki and measure its opportunity cost. [Bot draw path](/home/hatch/workspace/sanma-ai/bot/main.cpp:295) [Nuki ron resolution](/home/hatch/workspace/sanma-ai/sim/engine.cpp:739)

## Q4. Gamma after the split

Re-estimate gamma from events. Define an interval from a surviving own discard to the next own draw or kyoku end. For the ordinary case where the next draw exists,

\[
\gamma_j(x)=P(\text{reaches next own draw}\mid
       \text{root discard cleared, no own ron in interval},x,j).
\]

Other-cause events are opponent tsumo, ron between the opponents, and hand-ending draw events. Our own deal-in belongs to the discard transition. Own ron belongs to the win channel. V1 values other-cause events at zero in the linear hand comparison. Record their actual payments for match evaluation. Exhaustive-draw tenpai payments, opponent tsumo payments and placement utility remain outside the V1 value function.

Build interval rows on **all** replayed seats, across all shanten values. For each interval record one outcome of own ron, other-cause termination, or next own draw. Mark an immediate deal-in before opening the interval. At the wall boundary stop own draws at the actual count, process remaining opponent positions, then terminate. Do not learn the deterministic wall cutoff as a smooth hazard. Separate exhaustive draw from aborts and nagashi in reports. Mark truncated or ambiguous replay as censored.

Fit a smoothed conditional binomial hazard on the no-own-ron rows. Start with a pooled constant and compare a ridge logistic with turn band 1–6, 7–12, 13+, any opponent riichi and any opponent with two-plus open melds. Pool rare classes using shrinkage. Promote the richer version only if it improves both held-out interval log-loss and Brier, and keeps other-cause cumulative incidence within three percentage points at 1, 3 and 6 own-draw intervals with adequate sample coverage. Otherwise use the fitted pooled hazard. Implement the selected schedule in `gammaAt()`/`gammaForTurns()` and maintain its meaning in `closedFormDepleted()` and the new initial interval. [Existing gamma parameters](/home/hatch/workspace/sanma-ai/engine/ev.h:60) [Existing gamma lookup](/home/hatch/workspace/sanma-ai/engine/ev.cpp:554)

Fit own ron release separately on real opponent-discard intervals with known own waits, actual furiten and competing endpoints. Test one common scale on `ronAlpha` and `ronAlphaRiichi`, retaining the current relative factors and caps initially. Require a separate held-out improvement in own-ron Brier and log-loss and at most a two-point deterioration in absolute tsumo calibration before adopting it. Keep alpha fixed for the primary defense ablation so an attack recalibration cannot account for the measured defense gain. [Own-ron aggregate](/home/hatch/workspace/sanma-ai/engine/ev.cpp:757)

## Q5. Fitting and validation

I checked the local corpus structure. The 37 files contain 359 hand starts with three revealed starting hands and 12,156 draw events with no masked `pai`. This establishes input coverage for replay. It leaves replay legality and score reconstruction to verify.

1. **Replay and label.** Extend the replay around `onStartKyoku()` and `onEvent()`. The current calibration captures the reviewed seat *after* its discard, with menzen-oriented scoring and furiten. Capture each discarder’s state *before* `dahai`, including their legal alternatives after pon. Enumerate distinct legal physical alternatives, splitting red and ordinary copies. At each row reconstruct each opponent’s waiting hand, real melds, shape tenpai, own-river furiten across all shape waits, temporary and riichi furiten, and legal ron using scoring and situational yaku. Propagate pass-furiten on actual events only, including kan and nuki windows. Resolve simultaneous `hora` records together. A hypothetical alternative occupies the same ordinary discard window and changes neither the opponents’ hands nor their earlier pass history. Verify the observed action against every recorded ron before accepting a game. [Calibration replay state](/home/hatch/workspace/sanma-ai/tools/calibrate.cpp:150) [Calibration event handling](/home/hatch/workspace/sanma-ai/tools/calibrate.cpp:345) [Simulator furiten and window legality](/home/hatch/workspace/sanma-ai/sim/engine.cpp:256)
2. **Weight the estimand.** Give each decision unit weight, divided evenly over its legal physical alternatives. Report metrics on all alternatives, on actual discards alone, and separately on unlocked decisions under pressure. Full-hand replay solves the missing label for an unchosen tile at a recorded state. State visitation is still selected by human play. Report results for tiles newly selected by the defense policy on replayed states, and use matches to measure the states it reaches later. Analyze forced riichi discards separately so they cannot dominate the unlocked decision metric.
3. **Split by game.** Deduplicate game IDs and check rules before splitting. Keep any off-rule or non-Majsoul games out of the primary fit and gate. Use the current eligible games for development, with five grouped folds and game-level bootstrap intervals. Freeze feature definitions, penalty selection, buckets and thresholds before opening the next approximately 15 reviews as a prospective holdout. Group repeat reviews of the same game together. Extend the holdout if it contains fewer than 100 distinct decisions with a positive legal-ron candidate or fewer than 30 actual ron events. Count game clusters in all uncertainty reporting.
4. **Freeze baselines.** Compare against a training-only baseline with exact safety masks and smoothed rates by threat class and tile family, plus a genbutsu/suji baseline with an additional suji bucket. Score per-opponent and any-opponent Brier and log-loss. Include reliability bins, calibration-in-the-large, a two-threat slice, honors and terminals, suji/kabe slices, open hands and closed dama. Report occurrence and payment separately.
5. **Probability gate.** Require at least 1% relative improvement in both candidate-weighted any-ron Brier and log-loss against the better baseline on each metric, with a paired game-bootstrap 95% lower bound above zero for log-loss improvement. Require neither metric to worsen on observed discards or unlocked under-pressure alternatives. In bins with at least 30 positive decisions, require the predicted/observed ratio within 0.8–1.25. Require zero hard-safe violations and zero unexplained legal-ron mismatches on retained logged `hora` events. For cost, require mean predicted total payment on actual legal-ron rows within 15% of reconstructed payment and no worse mean absolute error than the dealer × threat-class parent means. Inspect sparse groups with counts and intervals, and gather more games where they matter to decisions.

## Q6. Fixed L2 measuring opponent

Use a frozen **heuristic attack with selective genbutsu defense**, in both opponent seats. Reuse `HeuristicPlayer::onDraw()`’s deterministic discard and riichi logic, including its value-or-good-wait riichi criterion, scores and wall guards, and its guarded nuki. This is cheaper and more independent of the challenger than another SIM-tier EV seat. Make the L2 choice deterministic:

- Take every legal win. Reuse the existing scoring and furiten logic for ordinary and final discards, and implement the legal kan/nuki response windows using the same simulator rules. Keep L1 unchanged.
- At an unlocked draw with no opposing riichi, run the frozen heuristic.
- Against riichi, allow the heuristic to continue when its intended discard leaves tenpai and is genbutsu to all riichi players. Otherwise select from the whole hand by minimizing, in order, the number of riichi players to whom the tile is unsafe, the number of unblocked pin/sou ryanmen channels summed over those players, and the number of unseen copies of the candidate type. Break ties by better resulting shanten, then more ukeire and type index. If folding logic supplied the discard, leave the hand dama this turn. Use only own-river genbutsu and cleared post-riichi passes for the exact mask.
- Keep automatic nuki under riichi only when North is exact-safe against all riichi players. No pon or self-kan actions in the fixed style. This makes L2 a repeatable test of riichi punishment. Use real-log open-hand slices and a separate open-threat stress fixture to cover the open danger model.

Freeze its source version and seed deck before tuning the challenger. Verify it takes the full suite of legal ron fixtures, clears legality and determinism checks, and produces a nonempty pressure slice. In a matched-seed pressure test, a deliberately loose discard policy must concede more ron payments than a common-genbutsu policy, with the paired 95% interval excluding zero. [Heuristic attack and riichi rule](/home/hatch/workspace/sanma-ai/sim/players.cpp:221) [Player ron helpers](/home/hatch/workspace/sanma-ai/sim/players.cpp:49)

## Q7. Stages and ship gates

| Stage | Deliverable | Gate |
|---|---|---|
| 1. Replay, fit and validate | Shared features, danger and payment inference, replay output, and other-cause hazard estimates. | Q5 replay and model gates, Q4 gate for any richer hazard, plus bot/sim feature parity on matching event fixtures. |
| 2. Freeze L2 and baselines | Fixed L2, untouched L1, and frozen legacy SIM and LIVE attack policies. | Q6 acceptance checks. Reproduce the current SIM/L1 reference within independent sampling uncertainty before comparing changes. |
| 3. Defense V0 | Shared root reranking, root fold, existing lookahead, immediate riichi-discard pricing, guarded nuki and a defensive fallback. | Zero illegal actions in replay and stress tests. Root risk matches replay and the estimator. Win and deal-in checks below pass in L1 and L2 screening before V1 tuning. V0 leaves out future discard losses, lock exposure, split gamma, calls and placement EV. |
| 4. Defense V1 | Survival-aware discard transitions, fold continuation, full locked exposure and re-estimated gamma. | Toy-tree oracle tests for probability mass, zero-risk equivalence with the same hazard and horizon, immediate-safe/late-unsafe positions, all-lock outcomes, furiten, final intervals, double ron and forced branches. On the fixed performance corpus, p95 latency at most 1.5× the corresponding legacy profile and zero deadline misses in the live harness. |
| 5. Release measurement | Frozen legacy, v0 and v1, plus split-gamma-only and future-risk-off ablations. | Run at least 5,000 paired hanchan per opponent environment and policy comparison, using identical seed schedules and rotating seats. Bootstrap by seed with seat rotations together. Freeze gates before inspecting results. |

For release, use expected dan points with placement values \(+175,0,-205\) and the score term \((\text{score}-35000)/1000\). Report average place, win, deal-in, riichi, first-riichi and fold rates alongside dan points. Use the same per-kyoku rate definitions as the reference screening.

Require V1 versus legacy to meet **all** of these on untouched seeds:

- L2 mean dan-point gain has a paired 95% lower bound above zero. L1 point estimate is nonnegative and its 95% lower bound is above −3 dan points per hanchan.
- Deal-in rate falls at least 2 percentage points in each environment and the paired intervals exclude zero reduction.
- The one-sided 95% upper bound on win-rate loss is below 1.5 percentage points in each environment. On L1, also require a win-rate point estimate of at least .320 if the frozen legacy rerun reproduces the brief’s .331 reference. If the reference changes outside uncertainty, investigate before opening the release seeds.
- V1 versus V0 has a positive L2 dan-point estimate and a 95% lower bound above −3, with no breach of the win-rate gate against legacy. Report the riichi, first-riichi and win changes in that comparison so the incremental value of the lock calculation is visible.

If a gate is inconclusive, collect a predeclared larger batch on fresh seeds. Keep calls behind release of the defense layer.

## Q8. Risks and checks

| Failure mode | Check |
|---|---|
| Overfitting a small corpus or one player’s game distribution | Group by game, freeze before prospective holdout, bootstrap whole games, expose sparse buckets, and compare against the smoothed baselines. Inspect sensitivity to removing the most influential reviewer or game. |
| Legal-ron labels disagree with replay | Check the recorded wins, called-away discards, passed ron before and after riichi, red discards, last-discard yaku and double ron. Treat incomplete replay as unavailable. Check legal-versus-accepted ron separately. |
| Sim feedback rewards weaknesses of the measuring opponent | Keep L1 and L2 frozen and independent of the fitted danger policy. Confirm probability quality on real logs, and measure a separate fixture with open yakuhai threats. Use later styles for robustness once the primary comparison is locked. |
| Betaori erodes 先制 and offense-as-defense | Gate on dan points, wins and deal-ins simultaneously. Report first-riichi rate, own shanten at threat onset, tenpai retention, and push/mawashi/fold decisions by attack EV and risk. Audit cases where safety spending loses a wide one-shanten or high-value tenpai. |
| Locked lines are mispriced because future threats and wall state are approximate | Audit riichi/dama reversals. Compare predicted locked exposure with replay and seeded rollouts, including a new opponent riichi after our declaration. Break out houtei, North suppression, two-threat spots and exhausted safe inventory. |
| Gamma, own ron release and deal-in risk compensate for one another | Score each channel on its own labels and inspect the ablations. Check that safe-root positions preserve continuation mass and root-dealt-in positions have zero downstream win mass. |
| Late folds forfeit too much draw value | Report tenpai and actual draw-settlement deltas conditional on reaching exhaustive draw, plus late-wall policy changes. If omitted tenpai payments drive a release-gate failure, hold V1 and validate a draw-settlement term before retesting. |

**Decisions made here.** Use a factorized legal-ron model, additive expected payment, root-only V0 followed by survival-aware V1, event-fitted gamma, and one no-pon heuristic L2. The probability, match and runtime thresholds above are proposed acceptance criteria and should be frozen before evaluation.

**Decisions left open.** Fitted coefficients, the hazard complexity selected on holdout, whether own ron-alpha earns a separate change, and the later call and placement-value designs. V1’s bounded lookahead, fold tail and frozen opponent projection are explicit approximations. Their acceptance depends on the oracle, replay and match checks above.
tokens used
51,389
