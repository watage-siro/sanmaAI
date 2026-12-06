# Agreement with Gokujan Baseline (contested positions only)

Dataset: 12 reviews, 404 differing decisions in total.

IMPORTANT: the dataset contains ONLY positions where the human disagreed with Baseline, so the human's agreement-with-top here is 0% by construction. The bots are scored on the same subset.

## Coverage

- Evaluated (menzen pure-discard decisions): 283
- Skipped, open hand (fuuros non-empty): 55
- Skipped, reach-involved decisions: 24
- Skipped, call/through/nuki decisions: 21
- Skipped, no hand data in file: 21
- Skipped, other: 0
- EV evaluation needed a reduced-lookahead retry on 4 moves
- EV lookahead was capped (see Approximations) on 262 moves

## Headline (all evaluated positions)

| bot | agree with Baseline top | mean pi of pick |
|---|---|---|
| v0 (shanten/ukeire) | 31.4% (89/283) | 26.26 |
| v1 (EV) | 32.9% (93/283) | 27.04 |
| human (reference) | 0.0% (by construction) | 22.81 |

## Blunder positions only (悪手 + 大悪手, n=42)

| bot | avoids the human's pick | matches Baseline top |
|---|---|---|
| v0 | 66.7% | 19.0% |
| v1 | 66.7% | 23.8% |

## By severity

| severity | n | v0 top | v1 top | v0 mean pi | v1 mean pi | human mean pi |
|---|---|---|---|---|---|---|
| 微差 | 153 | 32.0% | 32.7% | 26.40 | 27.12 | 30.17 |
| 緩手 | 88 | 36.4% | 37.5% | 27.77 | 28.52 | 18.41 |
| 悪手 | 35 | 20.0% | 22.9% | 21.63 | 22.53 | 6.17 |
| 大悪手 | 7 | 14.3% | 28.6% | 27.32 | 29.17 | 0.64 |

## Sanity check (recorded shanten vs engine)

Engine shanten of the 13-tile hand before the draw (tehai minus the tsumo tile) matched the dataset's recorded shanten on 283/283 evaluated moves (100.0%). (The recorded value is a pre-draw shanten; comparing against the min-over-discards of the 14-tile hand instead matches only ~2/3, as that value is <= the pre-draw one by construction.)

## Where v1 still repeats the human blunder (悪手/大悪手)

- review 146e54b0338315b2 move 11 (南1局, turn 1, 大悪手): human & v1 pick W, Baseline top 9m
- review 146e54b0338315b2 move 18 (南2局, turn 2, 悪手): human & v1 pick W, Baseline top 9m
- review 22b403acfb96a3be move 1 (東1局, turn 4, 悪手): human & v1 pick 1s, Baseline top P
- review 43617a737402d18d move 3 (東1局, turn 8, 悪手): human & v1 pick 4p, Baseline top 8p
- review 51edce21829cfbb2 move 12 (東2局1本場, turn 8, 悪手): human & v1 pick 8s, Baseline top 4p
- review 51edce21829cfbb2 move 24 (東3局, turn 11, 悪手): human & v1 pick 8p, Baseline top 2s
- review 51edce21829cfbb2 move 33 (南1局2本場, turn 16, 悪手): human & v1 pick 3p, Baseline top 4s
- review 51edce21829cfbb2 move 36 (南2局3本場, turn 17, 悪手): human & v1 pick 5p, Baseline top P
- review 81ced4b28eb6de9c move 5 (東2局, turn 6, 大悪手): human & v1 pick 8s, Baseline top 7s
- review 81ced4b28eb6de9c move 7 (東3局, turn 7, 大悪手): human & v1 pick 4p, Baseline top S

## Approximations

- visible = hand only (no rivers/indicators in the dataset)
- T = round(remaining/3), clamped to [1, 12], then capped for EV-DP cost: at most 6 at 3-shanten, at most 5 otherwise (a 5-shanten hand at T=12 does not finish; a hand at shanten s needs >= s+1 draws to win, so the kept horizon covers the dominant win paths). Each evaluation runs in a forked child (2 GiB / 30 s limits, retrying at T-1) because the DP memo can explode on wide positions
- seat wind fixed to North (never a seat in sanma); round wind from the kyoku label
- no dora indicators, nukidora = 0; red fives counted from hand
- pi of a tile type sums red-five and normal-five mass
