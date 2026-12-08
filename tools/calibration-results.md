# EV model calibration vs real game logs -- v2 (turn-dependent gamma)

Tool: `tools/calibrate.cpp` (`make calibrate`). Data: mjai logs fetched from the 12 Gokujan reviews (`~/workspace/gokujan/logs/`). Every state where the reviewed player is menzen tenpai right after their own discard is sampled; the model's `evaluateHand` prediction at the actual remaining own-draw count T (capped at 12) is compared with the realized outcome of that kyoku (win within those T draws; realized points exclude honba and kyotaku gains).

Method changes vs v1: (1) predictions carry the real absolute turn (`ctx.junme` = own draws already taken at the sampled state), so the turn-dependent survival discount (gammaLate from absolute turn gammaLateFromTurn) is exercised as the bot exercises it; (2) headline metrics are computed on the first-tenpai-per-kyoku subset (one sample per kyoku), removing the within-kyoku correlation that inflated the v1 sample count; (3) T=0 samples are excluded from the headline (they sit outside the model's contract) and reported separately; all-sample T>=1 metrics are secondary.

## Samples

- Reviews replayed: 37, kyoku: 359
- Total samples (menzen-tenpai discard states): 587
- Realized wins: 256 (43.6%)
- Headline set (first tenpai per kyoku, T>=1): 117 samples (20 kyoku dropped: their first tenpai sample was T=0)
- Secondary set (all samples, T>=1): 491; T=0 samples: 96

| review | player | samples |
|---|---|---|
| 004ccbfb66217e17 | わたげのしろ | 21 |
| 041766a25a2c41e1 | わたげのしろ | 12 |
| 074e753825c6e453 | わたげのしろ | 21 |
| 100bb68995669c99 | わたげのしろ | 11 |
| 135cbcfc899bd39d | わたげのしろ | 9 |
| 146e54b0338315b2 | わたげのしろ | 13 |
| 22b403acfb96a3be | わたげのしろ | 17 |
| 2a290c08e49fe4ed | わたげのしろ | 30 |
| 3a3039b6fa82654f | クロわたげ | 9 |
| 3bb4a0f28db95bfc | わたげのしろ | 7 |
| 3bfe1a2692b70fdc | わたげのしろ | 7 |
| 4081fedf5e5a6e14 | わたげのしろ | 38 |
| 43617a737402d18d | わたげのしろ | 23 |
| 489b45f3cd586040 | わたげのしろ | 22 |
| 4f5ed57bab4a3ec9 | わたげのしろ | 10 |
| 51edce21829cfbb2 | わたげのしろ | 23 |
| 654d4644c9e02f5d | わたげのしろ | 12 |
| 683af4f95e793878 | わたげのしろ | 1 |
| 6bdea3f9bff29637 | よこーいん | 7 |
| 6c7c2bfab0f08b45 | クロわたげ | 17 |
| 81ced4b28eb6de9c | わたげのしろ | 25 |
| 849c589b6fc772f9 | わたげのしろ | 20 |
| 8564a9a7f4da2aa2 | わたげのしろ | 7 |
| 8c2f66c60f870cbf | わたげのしろ | 17 |
| af4aed12bbe10e3b | わたげのしろ | 10 |
| c1e8059346ae98e8 | わたげのしろ | 17 |
| c3019082641262b0 | わたげのしろ | 3 |
| c501e31f70344d83 | わたげのしろ | 25 |
| c765f76fdb3bf7e9 | わたげのしろ | 5 |
| e2c58f65615fb52d | わたげのしろ | 13 |
| e59866ad3d55c352 | わたげのしろ | 23 |
| e7d1e12f139d7b48 | わたげのしろ | 17 |
| e84f13e547945e2a | わたげのしろ | 15 |
| e904d9238e37ecc5 | わたげのしろ | 7 |
| f4d7344917929741 | わたげのしろ | 44 |
| f6143c985a36e4ee | わたげのしろ | 6 |
| fa5769c9bc75a267 | わたげのしろ | 23 |

## Headline results (first-tenpai set, n = 117)

| config | Brier | EV bias | mean pred winProb | win rate | mean pred EV | mean realized |
|---|---|---|---|---|---|---|
| pre-v2 shipped defaults (constant gamma 0.92, alpha 1.0) | 0.317 | -736.1 | 0.442 | 0.513 | 4049.4 | 4785.5 |
| best constant-gamma (gamma 0.880, alpha scale 1.25) | 0.303 | -601.7 | 0.453 | 0.513 | 4183.8 | 4785.5 |
| best turn-dependent (gamma 0.880, gammaLate 0.780, alpha scale 1.25) | 0.292 | -1004.1 | 0.409 | 0.513 | 3781.4 | 4785.5 |

## Grid fit on the headline set: Brier score

gammaPressure = gamma - 0.07, gammaPressureLate = gammaLate - 0.08 throughout.

| gamma | gammaLate | alpha 0.75 | alpha 1.0 | alpha 1.25 |
|---|---|---|---|---|
| 0.880 | 0.780 | 0.312 | 0.300 | 0.292 |
| 0.880 | 0.820 | 0.312 | 0.302 | 0.295 |
| 0.880 | 0.860 | 0.314 | 0.305 | 0.300 |
| 0.880 | 0.880 | 0.316 | 0.308 | 0.303 |
| 0.880 | 0.900 | 0.318 | 0.311 | 0.307 |
| 0.900 | 0.780 | 0.312 | 0.300 | 0.293 |
| 0.900 | 0.820 | 0.312 | 0.302 | 0.296 |
| 0.900 | 0.860 | 0.314 | 0.306 | 0.301 |
| 0.900 | 0.900 | 0.318 | 0.311 | 0.308 |
| 0.920 | 0.780 | 0.312 | 0.301 | 0.293 |
| 0.920 | 0.820 | 0.313 | 0.303 | 0.297 |
| 0.920 | 0.860 | 0.315 | 0.307 | 0.302 |
| 0.920 | 0.900 | 0.319 | 0.312 | 0.309 |
| 0.920 | 0.920 | 0.322 | 0.316 | 0.313 |
| 0.940 | 0.780 | 0.313 | 0.302 | 0.294 |
| 0.940 | 0.820 | 0.313 | 0.304 | 0.298 |
| 0.940 | 0.860 | 0.316 | 0.308 | 0.303 |
| 0.940 | 0.900 | 0.320 | 0.314 | 0.310 |
| 0.940 | 0.940 | 0.327 | 0.322 | 0.320 |
| 0.960 | 0.780 | 0.313 | 0.302 | 0.295 |
| 0.960 | 0.820 | 0.314 | 0.305 | 0.299 |
| 0.960 | 0.860 | 0.317 | 0.309 | 0.304 |
| 0.960 | 0.900 | 0.321 | 0.315 | 0.311 |
| 0.960 | 0.960 | 0.333 | 0.330 | 0.329 |

## Grid fit on the headline set: EV bias (points)

| gamma | gammaLate | alpha 0.75 | alpha 1.0 | alpha 1.25 |
|---|---|---|---|---|
| 0.880 | 0.780 | -1805.9 | -1365.5 | -1004.1 |
| 0.880 | 0.820 | -1667.2 | -1219.4 | -853.8 |
| 0.880 | 0.860 | -1513.9 | -1058.9 | -689.6 |
| 0.880 | 0.880 | -1431.2 | -972.7 | -601.7 |
| 0.880 | 0.900 | -1344.1 | -882.2 | -509.6 |
| 0.900 | 0.780 | -1789.5 | -1347.6 | -985.3 |
| 0.900 | 0.820 | -1650.0 | -1200.7 | -834.3 |
| 0.900 | 0.860 | -1495.9 | -1039.5 | -669.3 |
| 0.900 | 0.900 | -1325.1 | -861.8 | -488.4 |
| 0.920 | 0.780 | -1772.6 | -1329.2 | -966.0 |
| 0.920 | 0.820 | -1632.4 | -1181.6 | -814.3 |
| 0.920 | 0.860 | -1477.4 | -1019.4 | -648.5 |
| 0.920 | 0.900 | -1305.6 | -840.8 | -466.7 |
| 0.920 | 0.920 | -1212.7 | -744.6 | -369.1 |
| 0.940 | 0.780 | -1755.2 | -1310.3 | -946.3 |
| 0.940 | 0.820 | -1614.2 | -1161.9 | -793.8 |
| 0.940 | 0.860 | -1458.3 | -998.9 | -627.2 |
| 0.940 | 0.900 | -1285.5 | -819.2 | -444.4 |
| 0.940 | 0.940 | -1093.3 | -620.7 | -243.4 |
| 0.960 | 0.780 | -1737.4 | -1290.9 | -926.0 |
| 0.960 | 0.820 | -1595.6 | -1141.7 | -772.8 |
| 0.960 | 0.860 | -1438.7 | -977.8 | -605.3 |
| 0.960 | 0.900 | -1264.8 | -797.1 | -421.5 |
| 0.960 | 0.960 | -966.5 | -489.4 | -110.8 |

## Secondary: all T>=1 samples (n = 491)

| config | Brier | EV bias | mean pred winProb | win rate |
|---|---|---|---|---|
| pre-v2 shipped defaults (constant gamma 0.92) | 0.301 | 135.2 | 0.434 | 0.450 |
| best constant-gamma | 0.290 | 312.6 | 0.448 | 0.450 |
| best turn-dependent | 0.275 | -117.5 | 0.404 | 0.450 |

### By remaining draws T (baseline, all samples)

| bucket | n | Brier | mean pred winProb | win rate | EV bias |
|---|---|---|---|---|---|
| T=0 | 96 | 0.365 | 0.000 | 0.365 | -3909.4 |
| T=1-3 | 263 | 0.310 | 0.300 | 0.521 | -1806.6 |
| T=4-6 | 123 | 0.250 | 0.529 | 0.447 | 1158.7 |
| T=7+ | 105 | 0.337 | 0.658 | 0.276 | 3800.0 |

## T=0 artifact note

96 samples have T=0 (the sampled discard was the player's last draw of the kyoku). The model is queried with zero own draws and predicts winProb = 0 by construction, but the rest of the round still contains both opponents' discards: 35 of them are realized wins, 35 by ron. They are outside the model's contract, carry no information about (gamma, gammaLate, alpha), and are excluded from every v2 metric except this note.

## Decision

Rule fixed in advance: adopt the best turn-dependent combo as the new shipped defaults only if it improves the headline Brier by >= 0.01 over the best constant-gamma combo AND does not worsen |EV bias| on the headline set.

- Best constant-gamma: gamma 0.880 (pressure 0.810), alpha scale 1.25 -> Brier 0.303, EV bias -601.7
- Best turn-dependent: gamma 0.880, gammaLate 0.780 (pressure 0.810 / pressure-late 0.700), alpha scale 1.25 -> Brier 0.292, EV bias -1004.1
- Brier gain from turn-dependence: 0.011 (threshold 0.01); |EV bias| 601.7 (constant) vs 1004.1 (turn-dependent)

**Not adopted -- shipped defaults kept.** The turn-dependent best also worsens |EV bias| (-1004.1 vs -601.7). With 117 first-tenpai samples the turn-dependent step is not identifiable beyond noise at the pre-set threshold; the shipped defaults stay as they are (gamma 0.92 / gammaPressure 0.85, gammaLate 0.86 / gammaPressureLate 0.78 from turn 7, alpha scale 1.0).

## Caveats

- The headline set is one sample per kyoku by construction, but all games still come from essentially one player's logs (plus one Tenhou AI-dispatch game); treat the fit as indicative, not definitive.
- The v1 structural caveats still apply: unseen copies are not all drawable (opponents' hands and the dead wall hold some), which a per-turn hazard can only partially absorb; visible excludes opponents' meld tiles and nukied Norths; own ankan is folded into the evaluated hand.
- Realized points rely on hora deltas minus mechanical honba/kyotaku parts; double-ron kyotaku attribution follows the nearest-winner rule.

---

# v3 addendum -- redesign stage 1 (2026-12-08): wall model + gamma re-identification

The wall model was fixed first, per the adopted identification order
(audit Q2): (a) the tenpai closed form now draws without replacement
(per-turn qT_k = U / (N - k); at gamma=1 with the ron model off the
win probability is exactly 1 - C(N-U, T) / C(N, T)); (b) discards
chosen inside the DP lookahead leave the draw pool and join a path
river (furiten inside the lookahead reads the real river plus the
path river). The folded tsumogiri self-loop does not add its tile
to the path river (documented residual approximation in README).
Only then was gamma re-identified, on the same corpus (37 reviews,
headline = first-tenpai T>=1, n = 117), alpha scale held at 1.0.

## Before / after (same binary protocol, pre- vs post-redesign engine)

| metric (shipped config gamma 0.92 / gammaLate 0.86, alpha 1.0) | before | after |
|---|---|---|
| Headline Brier | 0.301 | 0.301 |
| Headline EV bias | -1063.5 | -1054.5 |
| T=7+ bucket (all samples, constant-gamma baseline): mean pred winProb | 0.647 | 0.651 |
| T=7+ bucket: win rate (realized) | 0.276 | 0.276 |
| T=7+ bucket: Brier | 0.327 | 0.329 |
| T=7+ bucket: EV bias | +3763.5 | +3787.3 |
| Secondary (all T>=1, n=491), constant-gamma Brier | 0.298 | 0.298 |

Reading: the wall-model mechanics barely move calibration, and the
early-tenpai bucket is, if anything, a touch MORE optimistic after
the fix (+0.004 pred) -- the hypergeometric correction raises win
probabilities slightly, as theory says it should. The T=7+ gap
(pred ~0.65 vs realized 0.276) is therefore NOT explained by the
replacement mechanics; it remains attributed to placement bias
(unseen copies sleeping in opponents' hands and the dead wall are
never drawable), which a per-turn hazard can only partially absorb.
The value of (a)+(b) is mechanical correctness (closed-form
verifiable, no redrawn discards, in-lookahead furiten), not an
immediate calibration gain.

## Gamma re-identification (headline grid, alpha scale 1.0 only)

Best Brier on the new model: (gamma 0.88, gammaLate 0.78) -> 0.296,
EV bias -1397.8; (0.90, 0.78) -> 0.296. Shipped config (0.92, 0.86)
-> 0.301, EV bias -1054.5. The Brier surface is flat (0.296-0.302
over the whole plausible region).

Adoption rule (same shape as the v2 round): adopt the grid best
only if headline Brier improves by >= 0.01 over the shipped config
AND |EV bias| does not worsen. Brier gain is 0.005 and |bias|
worsens (-1397.8 vs -1054.5), so **the shipped defaults stay**:
gamma 0.92 / gammaPressure 0.85, gammaLate 0.86 /
gammaPressureLate 0.78 from turn 7, alpha scale 1.0. Gamma is not
identifiable beyond this plateau at n = 117; the identification
step was performed on the corrected wall model, as ordered, and
its outcome is "no change warranted".
