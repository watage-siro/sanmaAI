# Agreement with Gokujan Baseline (contested positions only)

Dataset: 37 reviews, 1193 differing decisions in total.

IMPORTANT: the dataset contains ONLY positions where the human disagreed with Baseline, so the human's agreement-with-top here is 0% by construction. The bots are scored on the same subset.

## Coverage

- Evaluated (menzen pure-discard decisions): 868
- Skipped, open hand (fuuros non-empty): 166
- Skipped, reach-involved decisions: 64
- Skipped, call/through/nuki decisions: 74
- Skipped, no hand data in file: 21
- Skipped, other: 0
- EV lookahead was capped (see Approximations) on 801 moves

## Headline (all evaluated positions)

| bot | agree with Baseline top | mean pi of pick |
|---|---|---|
| v0 (shanten/ukeire) | 31.7% (275/868) | 27.87 |
| v1 (EV) | 27.2% (236/868) | 23.28 |
| human (reference) | 0.0% (by construction) | 23.27 |

## Blunder positions only (悪手 + 大悪手, n=117)

| bot | avoids the human's pick | matches Baseline top |
|---|---|---|
| v0 | 78.6% | 41.0% |
| v1 | 79.5% | 33.3% |

## By severity

| severity | n | v0 top | v1 top | v0 mean pi | v1 mean pi | human mean pi |
|---|---|---|---|---|---|---|
| 微差 | 468 | 28.2% | 25.4% | 26.31 | 21.98 | 30.56 |
| 緩手 | 283 | 33.6% | 27.6% | 27.75 | 23.15 | 18.68 |
| 悪手 | 99 | 42.4% | 30.3% | 34.48 | 27.04 | 6.04 |
| 大悪手 | 18 | 33.3% | 50.0% | 33.78 | 38.66 | 0.48 |

## Sanity check (recorded shanten vs engine)

Engine shanten of the 13-tile hand before the draw (tehai minus the tsumo tile) matched the dataset's recorded shanten on 868/868 evaluated moves (100.0%). (The recorded value is a pre-draw shanten; comparing against the min-over-discards of the 14-tile hand instead matches only ~2/3, as that value is <= the pre-draw one by construction.)

## Where v1 still repeats the human blunder (悪手/大悪手)

- review 074e753825c6e453 move 21 (東3局, turn 10, 悪手): human & v1 pick 7p, Baseline top 3s
- review 22b403acfb96a3be move 1 (東1局, turn 4, 悪手): human & v1 pick 1s, Baseline top P
- review 2a290c08e49fe4ed move 11 (東3局1本場, turn 5, 悪手): human & v1 pick 9s, Baseline top 8p
- review 4f5ed57bab4a3ec9 move 7 (東3局, turn 8, 悪手): human & v1 pick 1s, Baseline top 4p
- review 4f5ed57bab4a3ec9 move 20 (南2局, turn 5, 悪手): human & v1 pick 1p, Baseline top 8s
- review 51edce21829cfbb2 move 10 (東2局, turn 8, 悪手): human & v1 pick W, Baseline top 3s
- review 51edce21829cfbb2 move 30 (南1局2本場, turn 11, 悪手): human & v1 pick 2s, Baseline top P
- review 51edce21829cfbb2 move 33 (南1局2本場, turn 16, 悪手): human & v1 pick 3p, Baseline top 4s
- review 51edce21829cfbb2 move 36 (南2局3本場, turn 17, 悪手): human & v1 pick 5p, Baseline top P
- review 6bdea3f9bff29637 move 8 (南1局, turn 5, 悪手): human & v1 pick 9p, Baseline top 8s

## Approximations

- visible = hand only (no rivers/indicators in the dataset)
- T = round(remaining/3), clamped to [1, 12], then capped for EV-DP cost: at most 6 at 3-shanten, at most 5 otherwise (a 5-shanten hand at T=12 does not finish; a hand at shanten s needs >= s+1 draws to win, so the kept horizon covers the dominant win paths). Each evaluation runs in a forked child (2 GiB / 30 s limits, retrying at T-1) because the DP memo can explode on wide positions
- seat wind fixed to North (never a seat in sanma); round wind from the kyoku label
- no dora indicators, nukidora = 0; red fives counted from hand
- pi of a tile type sums red-five and normal-five mass
