# Hand-building quantification -- results (post-redesign batch B, 2026-12-08)

Tool: `tools/handbuild.cpp` (`make build/handbuild`; replay only,
no gameplay changes). Definitions and caveats are in the tool's
header comment. Two corpora: the post-redesign screening logs
(201 hanchan, SIM profile, HEAD 0ed34e4c) and the corrected
baseline logs (501 hanchan, pre-redesign AI) for comparison. The
EV seat is (hanchan index within file) % 3, matching run_main's
CRN rotation. Replay validation: the B2 guard classification
agrees with the log on every eligible decision in both corpora
(2747 + 6642 decisions, 0 mismatches).

## Reading

B1 kokushi: commitments (Codex's "observable commitment": the
chosen discard makes kokushi the sole decision-shanten leader
while an alternative improved a competing route) occur in 5.2%
of kyoku on the screening logs (4.8% baseline). The decision-
level commit rate by post-discard yaochu types is U-shaped in
an unexpected place: <=8 types 14.1%, **9 types 70.2%**, 10
types 47.3%, 11+ 64.7% (baseline: 21.2% / 67.7% / 56.2% /
61.2%). First commitments land at <=9 types in 76 of 86
commitment kyoku (88%; baseline 177/193 = 92%) -- the mass of
kokushi entry sits exactly in the region the developer ruled
out (>=10 types to pursue). The evaluator's implied kokushi
win probability at those states is far below the developer's
full-kyoku benchmarks at every type count (8: 0.0% SIM / 0.9%
no-caps vs 4.9%; 9: 0.1% / 2.8% vs 9.4%; 10: ~1% / ~8% vs
17.7%): inside its truncated frame the evaluator pursues
kokushi for the yakuman payoff size, not for its completion
probability. 72 screening kyoku (173 baseline) were already
sole-kokushi-led at the first decision (dealt that way).

B2 North: of 2747 eligible decisions (screening), 43.8% nuki;
vetoes split kokushi clause 613 / gated-shanten 932. By
multiplicity the story splits cleanly: holding ONE North, the
veto rate is 35.9% and almost all of it is the kokushi clause
(613 of 621 vetoes -- kokushi == ungated shanten is a weak
condition early, so the last North is protected in many
ordinary hands); holding TWO Norths the veto rate is 90.2%,
all gated-shanten (the pair is structural: head / chiitoi
pair / kokushi duplicate); 3+ Norths 93.7%. In honitsu-leaning
hands (off-suit <= 2) the veto rate is 69.0% vs 45.0% in
non-leaning hands, and there the shanten veto dominates (220
of 290 vetoes) -- the developer's "holding North too long
while chasing a flush" is this cell. Most kyoku nuki at the
first opportunity (789 of 907 nuki kyoku had 0 prior vetoes),
but 95 kyoku held a North through ~9 eligible decisions
without ever extracting.

B3 flexibility: the strong failure mode does NOT occur. Over
9449 both-routes-in-play decisions (screening; 21739 baseline)
the chosen discard leaves an in-play route with zero live
improving copies exactly once, and the avoidable-route-loss
subset (an alternative kept both routes live without worsening
either route's shanten) is 0 in both corpora. What does occur
is the softer route setback (chosen discard trades one route
against the other): 13.4% of early both-in-play decisions,
rising to 31.1% late (baseline 17.6% -> 34.1%; the redesign
lowered the early rate). Per the consult's ranking, the
flexibility options (root flexibility term, widening) are NOT
supported by this measurement in their strong form; setback is
largely what committing to a route looks like.

Full tool outputs follow.

---

# Hand-building quantification (batch B)

Corpus: 6 log files, 201 hanchan, 1657 kyoku. EV-seat closed-hand discard decisions captured: 16090 over 1657 kyoku.

## B1 kokushi commitments

Kyoku with an opportunity: 162 / 1657 (9.8%); kyoku with a commitment: 86 (5.2% of kyoku, 53.1% of opportunities).
Decision level: chosen sole-kokushi-led discards 878 / 16090 (5.5%); commitments 507.
First decision of the kyoku already sole-kokushi-led: 72 kyoku; kokushi co-led (tied) at the chosen discard in 84 kyoku.

| post-discard yaochu types | opportunity decisions | commitment decisions | commit rate | kyoku with an opportunity | kyoku committed (first) |
|---|---|---|---|---|---|
| <=8 | 262 | 37 | 14.1% | 128 | 24 |
| 9 | 372 | 261 | 70.2% | 75 | 52 |
| 10 | 279 | 132 | 47.3% | 62 | 9 |
| 11+ | 119 | 77 | 64.7% | 31 | 1 |

Evaluator-implied win probability at kokushi-led states (first opportunity / first commitment of the kyoku; kokushi lead >= 2 over the competing route). The SIM column is the evaluator that played the logs (tier caps on: a far hand's horizon is capped at shanten + 2 turns); the no-cap column removes the tier caps at T = 12, closer to the full-kyoku terms of the developer's benchmarks (which also ignore opponent wins, i.e. carry no gamma discount):

| yaochu types | opp n | implied wp (SIM) | implied wp (no caps) | developer benchmark | commit n | implied wp (SIM) | implied wp (no caps) |
|---|---|---|---|---|---|---|---|
| 8 | 34 | 0.0% | 0.9% | 4.9% | 22 | 0.0% | 0.8% |
| 9 | 27 | 0.1% | 2.8% | 9.4% | 50 | 0.1% | 2.7% |
| 10 | 7 | 0.9% | 8.6% | 17.7% | 9 | 1.1% | 7.4% |
| 11 | 0 | - | - | 32.3% | 1 | 18.0% | 23.8% |

## B2 North holding

Eligible decisions (EV seat draws holding North, wall left, no riichi): 2747. Nukis taken: 1202 (43.8%); vetoes: kokushi clause 613, gated-shanten 932. Guard-vs-log mismatches: 0.

Vetoes before the first nuki of a kyoku (kyoku with a nuki):

| vetoes before | kyoku |
|---|---|
| 0 | 789 |
| 1 | 32 |
| 2 | 16 |
| 3 | 12 |
| 4 | 9 |
| 5 | 17 |
| 6 | 9 |
| 7 | 7 |
| 8 | 7 |
| 9 | 1 |
| 12 | 2 |
| 13 | 1 |
| 15 | 2 |
| 16 | 2 |

Kyoku where North was held (eligible decision) but never extracted: 95, mean eligible decisions in them: 9.27 (all vetoed by construction).

By North multiplicity at the decision:

| Norths held | decisions | nuki | kokushi veto | shanten veto | veto rate |
|---|---|---|---|---|---|
| 1 | 1728 | 1107 | 613 | 8 | 35.9% |
| 2 | 877 | 86 | 0 | 791 | 90.2% |
| 3+ | 142 | 9 | 0 | 133 | 93.7% |

By honitsu lean (off-suit tiles vs dominant suit, honors excluded):

| off-suit tiles | decisions | nuki | kokushi veto | shanten veto | veto rate |
|---|---|---|---|---|---|
| <=2 (leaning) | 420 | 130 | 70 | 220 | 69.0% |
| 3-4 | 1289 | 501 | 368 | 420 | 61.1% |
| >=5 | 1038 | 571 | 175 | 292 | 45.0% |

## B3 flexibility (standard vs chiitoi routes)

| own draws | decisions | both routes in play | chosen leaves a route dead | avoidable route loss | route setback | both routes worsened |
|---|---|---|---|---|---|---|
| <=6 (early) | 8758 | 5596 (63.9%) | 0 (0.0%) | 0 (0.0%) | 749 (13.4%) | 106 |
| 7-9 | 3617 | 1981 (54.8%) | 0 (0.0%) | 0 (0.0%) | 438 (22.1%) | 27 |
| >=10 | 3715 | 1872 (50.4%) | 1 (0.1%) | 0 (0.0%) | 582 (31.1%) | 41 |

Rates in the last four columns are over the both-routes-in-play decisions of the row. "Chosen leaves a route dead" counts the chosen discard leaving an in-play route with zero live improving copies (regardless of alternatives); "avoidable route loss" is the subset where an alternative kept both routes live without worsening either route's shanten.

---

# Hand-building quantification (batch B)

Corpus: 6 log files, 501 hanchan, 4057 kyoku. EV-seat closed-hand discard decisions captured: 39546 over 4057 kyoku.

## B1 kokushi commitments

Kyoku with an opportunity: 346 / 4057 (8.5%); kyoku with a commitment: 193 (4.8% of kyoku, 55.8% of opportunities).
Decision level: chosen sole-kokushi-led discards 1779 / 39546 (4.5%); commitments 1073.
First decision of the kyoku already sole-kokushi-led: 173 kyoku; kokushi co-led (tied) at the chosen discard in 173 kyoku.

| post-discard yaochu types | opportunity decisions | commitment decisions | commit rate | kyoku with an opportunity | kyoku committed (first) |
|---|---|---|---|---|---|
| <=8 | 632 | 134 | 21.2% | 272 | 70 |
| 9 | 725 | 491 | 67.7% | 161 | 107 |
| 10 | 448 | 252 | 56.2% | 111 | 9 |
| 11+ | 320 | 196 | 61.2% | 66 | 7 |

Evaluator-implied win probability at kokushi-led states (first opportunity / first commitment of the kyoku; kokushi lead >= 2 over the competing route). The SIM column is the evaluator that played the logs (tier caps on: a far hand's horizon is capped at shanten + 2 turns); the no-cap column removes the tier caps at T = 12, closer to the full-kyoku terms of the developer's benchmarks (which also ignore opponent wins, i.e. carry no gamma discount):

| yaochu types | opp n | implied wp (SIM) | implied wp (no caps) | developer benchmark | commit n | implied wp (SIM) | implied wp (no caps) |
|---|---|---|---|---|---|---|---|
| 8 | 97 | 0.0% | 0.9% | 4.9% | 68 | 0.0% | 0.9% |
| 9 | 63 | 0.1% | 2.9% | 9.4% | 100 | 0.1% | 2.9% |
| 10 | 8 | 1.1% | 8.3% | 17.7% | 9 | 1.2% | 8.2% |
| 11 | 1 | 6.4% | 22.9% | 32.3% | 6 | 17.7% | 23.4% |
| 12 | 0 | - | - | - | 1 | 71.7% | 71.7% |

## B2 North holding

Eligible decisions (EV seat draws holding North, wall left, no riichi): 6642. Nukis taken: 3026 (45.6%); vetoes: kokushi clause 1313, gated-shanten 2303. Guard-vs-log mismatches: 0.

Vetoes before the first nuki of a kyoku (kyoku with a nuki):

| vetoes before | kyoku |
|---|---|
| 0 | 2022 |
| 1 | 62 |
| 2 | 34 |
| 3 | 32 |
| 4 | 29 |
| 5 | 29 |
| 6 | 16 |
| 7 | 15 |
| 8 | 18 |
| 9 | 11 |
| 10 | 7 |
| 11 | 4 |
| 12 | 3 |
| 13 | 4 |
| 14 | 5 |
| 15 | 1 |
| 16 | 1 |

Kyoku where North was held (eligible decision) but never extracted: 208, mean eligible decisions in them: 9.25 (all vetoed by construction).

By North multiplicity at the decision:

| Norths held | decisions | nuki | kokushi veto | shanten veto | veto rate |
|---|---|---|---|---|---|
| 1 | 4130 | 2792 | 1313 | 25 | 32.4% |
| 2 | 2219 | 201 | 0 | 2018 | 90.9% |
| 3+ | 293 | 33 | 0 | 260 | 88.7% |

By honitsu lean (off-suit tiles vs dominant suit, honors excluded):

| off-suit tiles | decisions | nuki | kokushi veto | shanten veto | veto rate |
|---|---|---|---|---|---|
| <=2 (leaning) | 867 | 313 | 78 | 476 | 63.9% |
| 3-4 | 3309 | 1313 | 907 | 1089 | 60.3% |
| >=5 | 2466 | 1400 | 328 | 738 | 43.2% |

## B3 flexibility (standard vs chiitoi routes)

| own draws | decisions | both routes in play | chosen leaves a route dead | avoidable route loss | route setback | both routes worsened |
|---|---|---|---|---|---|---|
| <=6 (early) | 21450 | 13207 (61.6%) | 0 (0.0%) | 0 (0.0%) | 2324 (17.6%) | 289 |
| 7-9 | 8806 | 4363 (49.5%) | 0 (0.0%) | 0 (0.0%) | 1172 (26.9%) | 93 |
| >=10 | 9290 | 4169 (44.9%) | 1 (0.0%) | 0 (0.0%) | 1421 (34.1%) | 84 |

Rates in the last four columns are over the both-routes-in-play decisions of the row. "Chosen leaves a route dead" counts the chosen discard leaving an in-play route with zero live improving copies (regardless of alternatives); "avoidable route loss" is the subset where an alternative kept both routes live without worsening either route's shanten.
