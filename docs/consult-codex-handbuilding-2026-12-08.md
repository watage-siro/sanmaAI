# Codex consultation — hand-building: kokushi entry, North holding, flexibility (2026-12-08)

Fourth Codex CLI task. Prompt: investigate three developer
observations from the screening sample review (kokushi entry from
8 types, North holding in honitsu-leaning hands, tegawari /
both-routes flexibility) — mechanism verdicts, quantification
methods, recommended changes. Read-only; full session log:
~/workspace/codex-handbuilding.log.

---

## 1. Kokushi entry at eight types

**Mechanism verdict — Supported.** Eight distinct terminals and honors give kokushi 4-shanten with a duplicate and 5-shanten without one. Both the normal decision shanten and the EV evaluator’s fast version include kokushi in the minimum unconditionally. Chiitoi has the four-pair and standard-shanten gate, with an exception for chiitoi tenpai or completion. Kokushi has no entry gate. [Kokushi formula and decision shanten](/home/hatch/workspace/sanma-ai/engine/shanten.cpp:162) · [EV fast decision shanten](/home/hatch/workspace/sanma-ai/engine/ev.cpp:1321)

Kokushi influences which draws branch, which recursive discards survive, and how many turns each root candidate gets. Actual wins go through the scoring path, so a surviving kokushi line can win the EV comparison on yakuman payout even with a low win probability. The DP carries a hand and river, with no explicit route commitment. Kokushi appearing in the shanten minimum is evidence that it can steer the search. A discard that sacrifices standard or chiitoi progress to preserve kokushi is stronger evidence that it did. [DP draw and scoring path](/home/hatch/workspace/sanma-ai/engine/ev.cpp:998) · [Recursive discard filter](/home/hatch/workspace/sanma-ai/engine/ev.cpp:1077) · [Root horizon and ranking](/home/hatch/workspace/sanma-ai/engine/ev.cpp:1427)

**Quantification.** Replay closed-hand decisions from the acting seat’s information. For each legal discard, record post-discard distinct terminal/honor types, duplicate status, all three raw shanten values, and copies still unseen for each required kokushi type. Count the first **observable commitment** per seat per hand when the chosen discard makes kokushi the sole decision-shanten leader and an alternative improves the best competing route while worsening kokushi shanten or its live ukeire. Report tied-route cases and hands already kokushi-favored at the first decision separately. Bucket by post-discard type count, especially 8, 9, and 10, and report both entries and opportunities. Track turn, competing shanten, kokushi tenpai and wins, and net points. Replay policy variants on the same positions to identify which choices flip, then use matched-seed simulations to measure outcomes after those choices diverge. The simulator logs starting hands, draws, discards, and nuki events for reconstruction. [Starting hands](/home/hatch/workspace/sanma-ai/sim/engine.cpp:1218) · [Action events](/home/hatch/workspace/sanma-ai/sim/engine.cpp:1119)

**Recommendation.** Test the current policy against 9 types, 10 types, and a threshold conditioned on standard shanten. Start with a root-level screen for clear commitment decisions. That tests the developer’s hypothesis while still letting the DP value a hand that naturally picks up its ninth or tenth type. Include cases where eight types is plausibly right, such as an early hand with a duplicate, live missing types, and very poor standard and chiitoi prospects.

A hard gate inside the DP is a larger change. Below the threshold it can fold kokushi progress draws into tsumogiri, prune the discards that preserve those gains, and alter the horizon through shanten tiering. The effect on runtime is ambiguous because raising decision shanten can also increase the high-shanten horizon cap. A gate crossing can drop decision shanten by more than one even though each raw route advances by at most one, so the DP’s `turns <= s0` cutoff needs a valid lower bound under the new policy. Keep raw shape and win detection available, and avoid a standard-shanten condition that masks a real kokushi tenpai. [Horizon tiers](/home/hatch/workspace/sanma-ai/engine/ev.cpp:474) · [DP cutoff](/home/hatch/workspace/sanma-ai/engine/ev.cpp:961)

## 2. North holding in honitsu-leaning hands

**Mechanism verdict — Supported as a mechanism for holding North.** The logs would establish whether it accounts for the reported honitsu cases. Both guards simulate removing one North. They veto removing the last North if kokushi is at most 1-shanten or ties the **ungated** shanten minimum. Otherwise, they veto any increase in **gated** shanten. When the guard passes, the wall has a replacement draw, and the player reaches this decision, both EV paths extract immediately, before discard or riichi evaluation. There is no honitsu-specific check and no nuki-versus-hold EV comparison. The scoring code gives one bonus han per North **already extracted** on ordinary wins. It does not value extraction as a choice or simulate the replacement tile in the hand being evaluated. [Sim guard](/home/hatch/workspace/sanma-ai/sim/players.cpp:101) · [Sim action order](/home/hatch/workspace/sanma-ai/sim/players.cpp:365) · [Bot guard](/home/hatch/workspace/sanma-ai/bot/main.cpp:65) · [Bot action order](/home/hatch/workspace/sanma-ai/bot/main.cpp:291) · [EV scoring context](/home/hatch/workspace/sanma-ai/engine/ev.cpp:646) · [Bonus han and yakuman scoring](/home/hatch/workspace/sanma-ai/engine/score.cpp:532)

**Quantification.** At each eligible draw with North in hand, classify the guard outcome as pass, last-North kokushi veto, gated-shanten veto, or both. Record North multiplicity, each route’s shanten and live ukeire before and after removal, and how many eligible decisions pass before extraction, discard, or hand end. For a reproducible honitsu-leaning cohort, use the number of off-suit suited tiles relative to the dominant suit, and stratify by it along with turn and shanten. Shadow-score nuki and the best non-nuki action at the same position. Report veto frequency and EV differences by cohort, then verify changes in extraction timing, win rate, deal-ins, and net points in paired simulations. An eventual honitsu win is a useful outcome label. The cohort itself should come from the hand at decision time.

**Recommendation.** Put the comparison in a shared draw-action evaluator used by the bot and simulator, after win and legality checks and before committing to extraction or discard. Compare the best discard or legal riichi line with removing North, adding it to visible counts and `nukidora`, and averaging over an **immediate** replacement draw. Score direct wins on that draw and evaluate the resulting discard decisions otherwise. The replacement uses a wall tile without an intervening opponent turn. The extracted North belongs outside the discard river, and the action has its own ron window and cancels ippatsu. Start by shadow-scoring shanten vetoes while retaining the existing last-North kokushi protection. [Simulator nuki transition](/home/hatch/workspace/sanma-ai/sim/engine.cpp:1107)

A North pair can be the standard-form head, count as one chiitoi pair, or supply kokushi’s duplicate. A triplet can be a standard meld, and an honor group can fit honitsu. Going from two Norths to one can lose the only kokushi duplicate even when the last-North clause does not fire. Going from three to two can break a standard meld while preserving a pair. A flat dora bonus or blanket flush override would miss those distinctions. In particular, ordinary dora adds no payout to an actual kokushi yakuman. [Chiitoi and kokushi shape formulas](/home/hatch/workspace/sanma-ai/engine/shanten.cpp:151) · [Honor and flush scoring](/home/hatch/workspace/sanma-ai/engine/score.cpp:180) · [Yakuman scoring](/home/hatch/workspace/sanma-ai/engine/score.cpp:538)

## 3. Standard–chiitoi flexibility after Stage 3

**Mechanism verdict — Supported.** Beyond depth 1, both routes can still benefit from draws and discards that survive the ordinary search, but the DP stops explicitly protecting the other route. There are two places where the option is lost.

- **Draw pruning.** A draw that fails to lower gated shanten normally becomes a tsumogiri self-loop. Stage 3 rescues chiitoi progress at four or more pairs, and standard progress when chiitoi drives the gated value, only at `rootTurns_ - turns <= 1` with at least three turns left. A same-shanten structural improvement that advances neither raw route still falls through. [Draw filter](/home/hatch/workspace/sanma-ai/engine/ev.cpp:1022) · [Self-loop](/home/hatch/workspace/sanma-ai/engine/ev.cpp:1235)
- **Discard pruning.** After a draw, recursive candidates must achieve minimum gated shanten and can be further reduced by Top-K. At qualifying divergence states within depth 1, Stage 3 adds up to two best-standard candidates after Top-K and values them at their own tier-capped horizons. Deeper in the DP, those candidates can disappear before EV is compared. The actual root discard loop evaluates every tile type, so a root choice can lose flexibility because its **future continuations** are pruned even though the root alternative itself was evaluated. [Recursive candidate filter](/home/hatch/workspace/sanma-ai/engine/ev.cpp:1077) · [Standard-route additions](/home/hatch/workspace/sanma-ai/engine/ev.cpp:1145) · [Root discard loop](/home/hatch/workspace/sanma-ai/engine/ev.cpp:1411)

**Quantification.** For early, unlocked, closed-hand discards, compute the two raw shanten values and two live improvement sets for every legal alternative. Count an **avoidable route loss** when the chosen discard leaves one route with zero live improving copies, and another discard leaves both routes with live improving copies while matching or improving the chosen discard’s shanten on both routes. Report a separate **route setback** rate for cases where the chosen discard worsens one route’s shanten or closes chiitoi eligibility while an alternative preserves both. This distinguishes a gate closure from a shape that cannot improve on the next draw. Use unseen copy counts after exposing each candidate discard. Report counts over decisions with a both-route alternative, split by turn, pair count, route lost, and EV gap. Also report tradeoffs where preserving both costs a step on the leading route. Those are the cases where a flexibility preference can change a deliberate commitment.

**Recommendation.** Measure those rates first, then test a small root-level flexibility preference on close EV decisions. Compare it with a budgeted deeper search on the positions where it changes the choice.

| Option | Cost and decision risk |
|---|---|
| **Widen one more layer at divergence** | Tests whether the extra route leads to better continuations. Set a node budget and test draw widening and discard widening separately so the benefit of each is visible. The source records an unrestricted widening case going from about 0.2 seconds to over 600 seconds. Track tail latency and cache evictions. [Stage 3 runtime note](/home/hatch/workspace/sanma-ai/engine/ev.cpp:1042) |
| **Add a root flexibility term** | Use the weaker route’s live improvement mass when both routes are within a tested shanten gap. Restrict it to close EV choices at first. It is cheaper than recursion, but its weight can reward a distant backup or double-count options already priced by Stage 3. |
| **Rank by union ukeire** | Count each unseen physical copy once if it advances either route. Use it as a candidate-ranking feature or diagnostic. A large union can come entirely from one route, and a copy advancing a distant backup receives the same credit as one advancing the leading route. Track both per-route totals alongside the union. |

The code supports all three proposed mechanisms. Their frequency and effect on results still need the replay measurements above. No files were modified.

---

## Developer ruling appended after this consultation (2026-12-08)

On Observation 1 (kokushi entry), the developer ruled:

- This is an expected-value question, not romance: the goal is not to
  build a "kokushi-man" that chases the yakuman.
- Kokushi from 8-9 types is justified only when the score situation
  is dire (kokushi is required, or winning it would massively close
  a point gap). Apart from that and apart from folding from the dealt
  hand, there are essentially no positions where pursuing kokushi at
  <=9 types is right in three-player mahjong: "unless it is very
  close, there is no need to aim for kokushi", and building the
  standard form instead is not fatal even when kokushi is somewhat
  close.
- Therefore an entry threshold of >=10 types is acceptable as a flat
  rule for the current score-blind (linear EV) evaluator. The
  score-situation exception belongs to the future dan-EV layer.
- Implementation follows this consultation's staged approach:
  count entries by type count in logs -> root-level screen ->
  paired simulation verification.
