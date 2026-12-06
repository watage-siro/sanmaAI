# EV model calibration vs real game logs -- v2 (turn-dependent gamma)

Tool: `tools/calibrate.cpp` (`make calibrate`). Data: mjai logs fetched from the 12 Gokujan reviews (`~/workspace/gokujan/logs/`). Every state where the reviewed player is menzen tenpai right after their own discard is sampled; the model's `evaluateHand` prediction at the actual remaining own-draw count T (capped at 12) is compared with the realized outcome of that kyoku (win within those T draws; realized points exclude honba and kyotaku gains).

Method changes vs v1: (1) predictions carry the real absolute turn (`ctx.junme` = own draws already taken at the sampled state), so the turn-dependent survival discount (gammaLate from absolute turn gammaLateFromTurn) is exercised as the bot exercises it; (2) headline metrics are computed on the first-tenpai-per-kyoku subset (one sample per kyoku), removing the within-kyoku correlation that inflated the v1 sample count; (3) T=0 samples are excluded from the headline (they sit outside the model's contract) and reported separately; all-sample T>=1 metrics are secondary.

## Samples

- Reviews replayed: 12, kyoku: 116
- Total samples (menzen-tenpai discard states): 243
- Realized wins: 103 (42.4%)
- Headline set (first tenpai per kyoku, T>=1): 43 samples (7 kyoku dropped: their first tenpai sample was T=0)
- Secondary set (all samples, T>=1): 205; T=0 samples: 38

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

## Headline results (first-tenpai set, n = 43)

| config | Brier | EV bias | mean pred winProb | win rate | mean pred EV | mean realized |
|---|---|---|---|---|---|---|
| pre-v2 shipped defaults (constant gamma 0.92, alpha 1.0) | 0.284 | -43.6 | 0.394 | 0.512 | 3814.5 | 3858.1 |
| best constant-gamma (gamma 0.880, alpha scale 1.25) | 0.272 | 80.9 | 0.405 | 0.512 | 3939.0 | 3858.1 |
| best turn-dependent (gamma 0.880, gammaLate 0.780, alpha scale 1.25) | 0.269 | -277.1 | 0.368 | 0.512 | 3581.0 | 3858.1 |

## Grid fit on the headline set: Brier score

gammaPressure = gamma - 0.07, gammaPressureLate = gammaLate - 0.08 throughout.

| gamma | gammaLate | alpha 0.75 | alpha 1.0 | alpha 1.25 |
|---|---|---|---|---|
| 0.880 | 0.780 | 0.296 | 0.279 | 0.269 |
| 0.880 | 0.820 | 0.294 | 0.278 | 0.269 |
| 0.880 | 0.860 | 0.293 | 0.279 | 0.271 |
| 0.880 | 0.880 | 0.292 | 0.279 | 0.272 |
| 0.880 | 0.900 | 0.293 | 0.280 | 0.274 |
| 0.900 | 0.780 | 0.296 | 0.279 | 0.270 |
| 0.900 | 0.820 | 0.294 | 0.279 | 0.270 |
| 0.900 | 0.860 | 0.293 | 0.279 | 0.272 |
| 0.900 | 0.900 | 0.293 | 0.281 | 0.275 |
| 0.920 | 0.780 | 0.296 | 0.280 | 0.270 |
| 0.920 | 0.820 | 0.294 | 0.279 | 0.271 |
| 0.920 | 0.860 | 0.293 | 0.280 | 0.273 |
| 0.920 | 0.900 | 0.294 | 0.282 | 0.277 |
| 0.920 | 0.920 | 0.295 | 0.284 | 0.279 |
| 0.940 | 0.780 | 0.296 | 0.280 | 0.271 |
| 0.940 | 0.820 | 0.294 | 0.280 | 0.272 |
| 0.940 | 0.860 | 0.294 | 0.281 | 0.274 |
| 0.940 | 0.900 | 0.295 | 0.284 | 0.278 |
| 0.940 | 0.940 | 0.298 | 0.289 | 0.285 |
| 0.960 | 0.780 | 0.296 | 0.281 | 0.273 |
| 0.960 | 0.820 | 0.295 | 0.281 | 0.274 |
| 0.960 | 0.860 | 0.295 | 0.282 | 0.276 |
| 0.960 | 0.900 | 0.296 | 0.285 | 0.280 |
| 0.960 | 0.960 | 0.302 | 0.295 | 0.291 |

## Grid fit on the headline set: EV bias (points)

| gamma | gammaLate | alpha 0.75 | alpha 1.0 | alpha 1.25 |
|---|---|---|---|---|
| 0.880 | 0.780 | -1127.0 | -655.4 | -277.1 |
| 0.880 | 0.820 | -1004.8 | -526.1 | -144.6 |
| 0.880 | 0.860 | -867.8 | -382.2 | 1.9 |
| 0.880 | 0.880 | -793.0 | -304.2 | 80.9 |
| 0.880 | 0.900 | -713.4 | -221.6 | 164.3 |
| 0.900 | 0.780 | -1093.6 | -618.2 | -237.7 |
| 0.900 | 0.820 | -969.8 | -487.2 | -103.6 |
| 0.900 | 0.860 | -831.0 | -341.5 | 44.6 |
| 0.900 | 0.900 | -674.4 | -178.8 | 209.0 |
| 0.920 | 0.780 | -1059.2 | -579.9 | -197.2 |
| 0.920 | 0.820 | -933.8 | -447.3 | -61.5 |
| 0.920 | 0.860 | -793.0 | -299.6 | 88.6 |
| 0.920 | 0.900 | -634.2 | -134.6 | 255.1 |
| 0.920 | 0.920 | -547.1 | -44.7 | 345.5 |
| 0.940 | 0.780 | -1023.8 | -540.5 | -155.6 |
| 0.940 | 0.820 | -896.6 | -406.1 | -18.2 |
| 0.940 | 0.860 | -753.9 | -256.5 | 133.8 |
| 0.940 | 0.900 | -592.7 | -89.2 | 302.5 |
| 0.940 | 0.940 | -410.2 | 98.7 | 490.9 |
| 0.960 | 0.780 | -987.4 | -500.0 | -112.8 |
| 0.960 | 0.820 | -858.4 | -363.8 | 26.4 |
| 0.960 | 0.860 | -713.5 | -212.1 | 180.3 |
| 0.960 | 0.900 | -550.0 | -42.4 | 351.3 |
| 0.960 | 0.960 | -262.6 | 252.5 | 646.1 |

## Secondary: all T>=1 samples (n = 205)

| config | Brier | EV bias | mean pred winProb | win rate |
|---|---|---|---|---|
| pre-v2 shipped defaults (constant gamma 0.92) | 0.296 | 990.3 | 0.400 | 0.424 |
| best constant-gamma | 0.284 | 1172.5 | 0.414 | 0.424 |
| best turn-dependent | 0.268 | 666.6 | 0.369 | 0.424 |

### By remaining draws T (baseline, all samples)

| bucket | n | Brier | mean pred winProb | win rate | EV bias |
|---|---|---|---|---|---|
| T=0 | 38 | 0.421 | 0.000 | 0.421 | -3092.1 |
| T=1-3 | 102 | 0.312 | 0.243 | 0.500 | -1281.5 |
| T=4-6 | 49 | 0.231 | 0.471 | 0.449 | 1621.9 |
| T=7+ | 54 | 0.324 | 0.632 | 0.259 | 4708.4 |

## T=0 artifact note

38 samples have T=0 (the sampled discard was the player's last draw of the kyoku). The model is queried with zero own draws and predicts winProb = 0 by construction, but the rest of the round still contains both opponents' discards: 16 of them are realized wins, 16 by ron. They are outside the model's contract, carry no information about (gamma, gammaLate, alpha), and are excluded from every v2 metric except this note.

## Decision

Rule fixed in advance: adopt the best turn-dependent combo as the new shipped defaults only if it improves the headline Brier by >= 0.01 over the best constant-gamma combo AND does not worsen |EV bias| on the headline set.

- Best constant-gamma: gamma 0.880 (pressure 0.810), alpha scale 1.25 -> Brier 0.272, EV bias 80.9
- Best turn-dependent: gamma 0.880, gammaLate 0.780 (pressure 0.810 / pressure-late 0.700), alpha scale 1.25 -> Brier 0.269, EV bias -277.1
- Brier gain from turn-dependence: 0.003 (threshold 0.01); |EV bias| 80.9 (constant) vs 277.1 (turn-dependent)

**Not adopted -- shipped defaults kept.** The Brier gain 0.003 is below the 0.01 threshold. The turn-dependent best also worsens |EV bias| (-277.1 vs 80.9). With 43 first-tenpai samples the turn-dependent step is not identifiable beyond noise at the pre-set threshold; the shipped defaults stay as they are (gamma 0.92 / gammaPressure 0.85, gammaLate 0.86 / gammaPressureLate 0.78 from turn 7, alpha scale 1.0).

## Caveats

- The headline set is one sample per kyoku by construction, but all games still come from essentially one player's logs (plus one Tenhou AI-dispatch game); treat the fit as indicative, not definitive.
- The v1 structural caveats still apply: unseen copies are not all drawable (opponents' hands and the dead wall hold some), which a per-turn hazard can only partially absorb; visible excludes opponents' meld tiles and nukied Norths; own ankan is folded into the evaluated hand.
- Realized points rely on hora deltas minus mechanical honba/kyotaku parts; double-ron kyotaku attribution follows the nearest-winner rule.
