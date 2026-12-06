# EV model calibration vs real game logs (consult Q6-1)

Tool: `tools/calibrate.cpp` (`make calibrate`). Data: mjai logs fetched from the 12 Gokujan reviews (`~/workspace/gokujan/logs/`). Every state where the reviewed player is menzen tenpai right after their own discard is sampled; the model's `evaluateHand` prediction at the actual remaining own-draw count T (capped at 12) is compared with the realized outcome of that kyoku (win within those T draws; realized points exclude honba and kyotaku gains).

## Samples

- Reviews replayed: 12, kyoku: 116
- Total samples (menzen-tenpai discard states): 243
- Realized wins: 103 (42.4%)

| review | player | samples |
|---|---|---|
| 146e54b0338315b2 | わたげのしろ | 13 |
| 22b403acfb96a3be | わたげのしろ | 17 |
| 3bfe1a2692b70fdc | わたげのしろ | 7 |
| 4081fedf5e5a6e14 | わたげのしろ | 38 |
| 43617a737402d18d | わたげのしろ | 23 |
| 489b45f3cd586040 | わたげのしろ | 22 |
| 51edce21829cfbb2 | わたげのしろ | 23 |
| 683af4f95e793878 | わたげのしろ | 1 |
| 6c7c2bfab0f08b45 | クロわたげ | 17 |
| 81ced4b28eb6de9c | わたげのしろ | 25 |
| e2c58f65615fb52d | わたげのしろ | 13 |
| f4d7344917929741 | わたげのしろ | 44 |

## Headline at shipped defaults (gamma 0.92 / pressure 0.85, alpha scale 1.0)

| metric | value |
|---|---|
| Brier score | 0.315 |
| mean predicted winProb | 0.337 |
| empirical win rate | 0.424 |
| mean predicted EV | 3660.5 |
| mean realized points | 3308.6 |
| EV bias (pred - realized) | 351.9 |

### By remaining draws T (at defaults)

| bucket | n | Brier | mean pred winProb | win rate | EV bias |
|---|---|---|---|---|---|
| T=0 | 38 | 0.421 | 0.000 | 0.421 | -3092.1 |
| T=1-3 | 102 | 0.312 | 0.243 | 0.500 | -1281.5 |
| T=4-6 | 49 | 0.231 | 0.471 | 0.449 | 1621.9 |
| T=7+ | 54 | 0.324 | 0.632 | 0.259 | 4708.4 |

## Grid fit: Brier score (rows: gamma, cols: alpha scale)

| gamma \ alpha | 0.5 | 0.75 | 1 | 1.25 | 1.5 |
|---|---|---|---|---|---|
| 0.850 | 0.312 | 0.305 | 0.301 | 0.300 | 0.300 |
| 0.880 | 0.314 | 0.308 | 0.306 | 0.306 | 0.307 |
| 0.900 | 0.315 | 0.311 | 0.310 | 0.311 | 0.313 |
| 0.920 | 0.317 | 0.315 | 0.315 | 0.318 | 0.320 |
| 0.940 | 0.321 | 0.320 | 0.322 | 0.325 | 0.328 |
| 0.960 | 0.325 | 0.326 | 0.329 | 0.334 | 0.337 |
| 0.980 | 0.330 | 0.333 | 0.339 | 0.344 | 0.348 |
| 1.000 | 0.337 | 0.343 | 0.350 | 0.356 | 0.361 |

## Grid fit: EV bias in points (same layout)

| gamma \ alpha | 0.5 | 0.75 | 1 | 1.25 | 1.5 |
|---|---|---|---|---|---|
| 0.850 | -1043.8 | -506.6 | -35.8 | 350.9 | 670.5 |
| 0.880 | -915.7 | -361.3 | 120.2 | 512.6 | 834.9 |
| 0.900 | -822.5 | -256.2 | 232.4 | 628.5 | 952.2 |
| 0.920 | -722.5 | -143.9 | 351.9 | 751.5 | 1076.3 |
| 0.940 | -614.8 | -23.6 | 479.3 | 882.2 | 1207.7 |
| 0.960 | -498.9 | 105.5 | 615.4 | 1021.2 | 1347.0 |
| 0.980 | -373.9 | 244.0 | 761.0 | 1169.4 | 1494.8 |
| 1.000 | -238.8 | 393.0 | 917.0 | 1327.4 | 1652.1 |

## Best fit

- Best by Brier: gamma = 0.850 (pressure 0.780), alpha scale = 1.25 (ronAlpha 0.069 / ronAlphaRiichi 0.035)
- At best fit: Brier 0.300 (defaults 0.315), EV bias 350.9 (defaults 351.9), mean pred winProb 0.335 vs win rate 0.424
- Gamma slice at alpha scale 1.0 (Brier): 0.850->0.301 0.880->0.306 0.900->0.310 0.920->0.315 0.940->0.322 0.960->0.329 0.980->0.339 1.000->0.350
- Alpha slice at gamma 0.92 (Brier): 0.5->0.317 0.75->0.315 1->0.315 1.25->0.318 1.5->0.320
- Reference: predicting the constant base rate (0.424) for every sample gives Brier 0.244.

## Sensitivity analyses

Two structural effects are visible in the buckets and are quantified here so the fit above is not read naively.

**(a) T=0 phase artifact.** At T=0 the model is queried with zero remaining draws and predicts winProb = 0 by construction, but the realized window still contains the rest of the current round (both opponents' discards after the sampled discard), so ron wins do occur: 16 of 38 T=0 samples are wins, 16 of them by ron. These samples add the same constant to every grid cell and cannot inform (gamma, alpha), so the grid was re-run without them:

- T>=1 subset: n = 205, defaults Brier 0.296 / EV bias 990.3; best fit gamma = 0.850, alpha scale = 1.25 with Brier 0.278 / EV bias 989.1.

**(b) Within-kyoku correlation.** A tenpai hand is re-sampled on consecutive turns (a riichi that never wins contributes a whole block of losing samples; the T>=7 bucket's 54 samples come from only 12 kyoku). Restricting to the first tenpai sample of each kyoku (n = 50): defaults Brier 0.345 / EV bias -855.5 / mean pred winProb 0.339 vs win rate 0.540; at the all-sample best fit: Brier 0.332 / EV bias -900.8.

**(c) Unseen is not drawable.** The DP draws from every unseen copy (visible = discards + indicators), but copies sitting in opponents' hands or the dead wall can never be drawn or discarded. For early-tenpai states (T>=7 bucket) this makes the model's winProb systematically optimistic (defaults: mean pred 0.632 vs win rate 0.259); gamma can only partially absorb this, which is why the Brier surface keeps decreasing toward the low-gamma / high-alpha corner of the grid instead of showing an interior minimum.

## Recommendation

**Keep the shipped defaults (gamma 0.92 / pressure 0.85, ronAlpha 0.055 / ronAlphaRiichi 0.028).** Reasoning:

1. The pooled best fit (gamma 0.85, alpha scale 1.25-1.5) improves Brier only from 0.315 to 0.300, and gamma's minimum sits on the grid boundary (0.85 is the lowest value offered) -- extrapolating a boundary minimum from 243 samples that come from only 116 kyoku (the T>=7 bucket alone is 12 kyoku) is overfitting, not calibration.
2. The subsets disagree in sign: on T>=1 samples the model overpredicts EV (bias 990.3), on first-tenpai-per-kyoku samples it underpredicts (bias -855.5). No single (gamma, alpha) can fix both directions; the dominant errors are structural (the T=0 phase artifact, unseen-but-undrawable copies, repeated sampling of the same dying waits), not parametric.
3. EV bias is nearly invariant across the whole grid (e.g. on T>=1 it stays at 989.1 even at the Brier-best point), so the secondary criterion gives the fit no support either.
4. What would actually move the needle: more logs (more kyoku, more players), a draw model that discounts copies likely sitting in opponents' hands / the dead wall, and deduplicated (first-tenpai) sampling as the primary calibration set. Until then the defaults -- chosen from the consult's reasoning, not from data -- remain as good as anything this sample size can justify.

## Caveats

- Samples from the same kyoku are correlated (a tenpai hand is re-sampled on consecutive turns), and all games come from essentially one player's logs (plus one Tenhou AI-dispatch game); treat the fit as indicative, not definitive.
- visible excludes opponents' meld tiles and nukied Norths; own ankan is folded into the evaluated hand.
- Realized points rely on hora deltas minus mechanical honba/kyotaku parts; double-ron kyotaku attribution follows the nearest-winner rule.
