# Approximation regret vs exact EV (consult Q6-2)

Positions: 100 menzen pure-discard positions with root shanten 1 or 2 from the Gokujan review corpus (same reconstruction and horizon as the agreement harness: visible = zero, seat wind North, T = round(remaining/3) clamped [1, 12] then capped at 5). Skipped for shanten outside {1, 2}: 54 contested moves.

Exact params: Top-K off, tier caps off, gamma = 1, ron model off, root shanten-back off. Default pick: shipped EvParams defaults (all approximations and batch-B model terms on).

| metric | value |
|---|---|
| mean regret | 1.05 points |
| median regret | 0.00 points |
| max regret | 39.40 points |
| mean exact best EV (scale) | 49.52 points |
| regret < 10 | 97.0% (97/100) |
| 10 <= regret < 50 | 3.0% (3/100) |
| regret >= 50 | 0.0% (0/100) |

Reading: regret is the EV the shipped configuration leaves on the table per decision on these close-to-tenpai positions, measured against the unapproximated DP under the pre-batch-B model (gamma = 1, no ron). Small medians with a thin >= 50 tail mean the approximations mostly shuffle near-ties rather than cause real mistakes.
