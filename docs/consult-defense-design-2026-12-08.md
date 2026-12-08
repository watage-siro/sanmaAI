# Defense v1 design consultation for Codex (2026-12-08)

You are the external design reviewer for sanmaAI, a three-player
mahjong AI (Majsoul Jade-room rules) in ~/workspace/sanma-ai.
Read this pack, then the code it points at, and return a CONCRETE
SPEC for the defense v1 phase. The developer (a strong sanma
player, Jade/豪 level) calls this phase "extremely important";
the spec you produce will be reviewed by the main agent and then
approved by the developer before implementation.

## Where the project stands

- Menzen attack is finished to a good internal standard:
  EV evaluator (engine/ev.cpp) — DP over own draws with
  without-replacement draws, path-river tracking, tsumo/ron win
  channels split, riichi comparison. Latest internal screening
  (SIM profile, heuristic opponents): avg place 1.776,
  E[danPt] +38.4, win .331, deal-in .185, riichi .501.
- The bot has NO defense and NO calls. It pushes its attack EV
  line regardless of opponent riichi. Deal-in is the known
  bottleneck (.222 in the corrected baseline, .185 now — the
  fall came from attack improvements, not defense).
- Objective: expected dan points (Majsoul Jade table: 1st +175,
  2nd 0, 3rd -205 on the 豪2 table, plus (score-35000)/1000).
  The evaluator is currently score-blind linear EV; the dan-EV /
  score-situation layer comes AFTER defense and calls.

## What is already decided (do not re-litigate; build on it)

From the phase-3 closeout audit (GPT + Gemini + developer):

1. **案A**: the current gamma discount conflates everything.
   Split it:
   - gamma keeps ONLY the "other-cause" hazard (opponent tsumo
     wins, exhaustive draw — causes that end the hand regardless
     of which tile we discard), and
   - a SEPARATE per-tile deal-in cost term prices the tile we
     actually discard: decision value = attack EV of the line
     minus P(this discard deals in) x E[cost | deal-in].
2. Judge the danger MODEL by probability metrics (Brier /
   log-loss on held-out real logs). Judge the whole defense
   LAYER by dan points plus simultaneous deal-in / win-rate
   checks (a deal-in drop bought by a bigger win-rate drop is
   a failure).
3. L2 measuring opponent: start with ONE fixed style, add
   variants in stages.
4. Defense ships before calls (calls without a danger model
   were judged likely to increase deal-ins).

## Calibration findings that bear directly on this design

The calibration tool was just rebuilt (prospective horizon,
competing risks) on 37 real Majsoul game logs:

- Our own-win model: tsumo channel calibrated (pred .207 vs
  realized .228); RON channel inflated (pred .346 vs realized
  .250). The model's per-round ron-release hazard is too
  generous — directly relevant to modeling OPPONENT ron hazard.
- Opponent wins end 37.5% of first-tenpai windows; draws 8.1%.
- A gamma/alpha grid on the new labels was flat; no parameters
  were adopted on n=136. More real logs are coming (the
  developer's next 15 reviews).

## Available information at decision time

Sim and bot both track: all rivers (with riichi declaration
tiles marked), melds, extracted Norths, riichi flags and the
turn each riichi was declared, scores, dora indicators, own
hand, visible counts, remaining wall count. Full mjai logs of
37 real games (with rivers) are in ~/workspace/gokujan/logs/.

Sanma specifics that shape danger: only 2 opponents; manzu is
1m/9m only (suji structure exists only in pin/sou; terminals
and honors are a larger share of tiles); tsumo-loss scoring;
nukidora is public information; a riichi player's discards
after declaration are mostly tsumogiri (their river tells you
less per tile, but the declaration tile and pre-riichi river
carry the wait information).

## Questions to answer in the spec

Q1. Danger model form. Specify a concrete, fittable model for
    P(discard tile t deals in to opponent i) at a decision
    point: features (tile safety classes — genbutsu, suji,
    kabe, no-chance/one-chance, riichi declaration turn,
    opponent tenpai probability by turn and melds, tile type
    base rates in sanma), functional form (e.g. logistic on
    features, or per-opponent tenpai prob x wait-compatibility
    prob), and how the two opponents combine. Keep it fittable
    on ~50 real logs plus sim logs; say what is hand-set vs fit.
Q2. Deal-in cost model. E[cost | deal-in to i with t]: how to
    estimate the expected payment (opponent hand value given
    riichi/calls/dora/turn)? A small set of conditional means
    is fine; specify the buckets and the data source.
Q3. Integration. Exactly where the deal-in term enters:
    root discard choice only, or also inside the DP lookahead
    (future discards also carry risk)? How does it interact
    with the riichi decision (riichi locks us into tsumogiri —
    price the expected future deal-in exposure of the riichi
    line vs dama)? What changes when we are riichi'd against
    while tenpai / noten / one-shanten? Specify the decision
    rule for full fold (betaori) vs mawashi vs push in terms of
    the computed quantities.
Q4. Gamma after the split. What remains in gamma (other-cause
    hazard): should it be re-estimated as an explicit per-turn
    hazard from the competing-risk calibration instead of a
    constant? Give the estimation recipe.
Q5. Fitting and validation protocol. Offline fitting on the
    real logs: label definition (a discard that WOULD have
    dealt in — counterfactual labels from full logs: at each
    real decision point, for each candidate tile, did it ron
    any opponent's actual hand?), train/holdout split by game,
    probability-metric gates for shipping the model, and the
    known bias that real logs only contain the tiles actually
    discarded (selection) — how to handle it.
Q6. L2 opponent spec. One fixed style, concrete: attack
    (reuse the EV evaluator at SIM tier? heuristic + riichi?),
    defense (the same danger model? a simpler genbutsu/suji
    fold rule?), calls (pon yakuhai/value only? none in v0?).
    It must punish loose discards credibly without being a
    second full AI project. Say what to reuse.
Q7. Staging. Propose the stage breakdown (model fit -> L2 ->
    defense v0 scope -> v1 scope -> measurement), each stage's
    ship gate, and what v0 deliberately leaves out.
Q8. Risks and failure modes. Where can this design go wrong
    (overfitting 37 logs, self-play feedback loops, defense
    making the bot too passive — the developer's attack-first
    style prizes先制 and a win rate of .33 vs current
    opponents; sanma's offense-is-defense property)? Name the
    checks that would catch each.

## Output format

A spec document: model equations and feature lists, the
integration points in ev.cpp/players.cpp terms (name the
actual functions you find), fitting protocol, L2 spec, stage
plan with gates, and a short list of decisions you are making
vs leaving open. Be concrete enough to implement from. Where
the existing code constrains the design, say how you know
(read the code; cite files).

## Developer note appended during the consultation (2026-12-08)

The developer asked whether the defense basics — genbutsu, suji,
kabe — are explicitly specified. They are, and as STRUCTURE, not
as features a fitted model may weight away on ~50 logs:

- Genbutsu (tiles in a riichi opponent's own river) are safe
  against that opponent BY RULE (their furiten): danger exactly
  0, hard-coded per opponent, never fitted. Same for tiles an
  opponent is furiten on by the pass-furiten rules where known.
- Suji (18筋 in pin/sou; manzu has no suji structure beyond
  1m/9m terminals), kabe (all four copies visible => the
  inside wait is impossible: no-chance; three visible =>
  one-chance) are first-class structured features with the
  standard monotonicity expectations (a full suji tile is never
  more dangerous than its unsuji counterpart at equal other
  features). Fitting may set their weights and the tenpai
  priors; it may not delete the structure.
- The fitted parts are the residual: tenpai probability by
  turn/calls, wait-compatibility beyond suji/kabe structure,
  tile base rates, and the cost model.

Reviewers: if your spec treats these as optional learned
features, revise it to the above before returning it.
