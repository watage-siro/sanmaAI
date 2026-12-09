# Codex verification: phase 4.0 integration contract 2f89ee0..9fbb3c8 (2026-12-10)

Read-only, pre-push. Verdict: HOLD — 4 documentation must-fixes (horizon rule, U9 fold-margin equivalence, U2 classification, honba guidance). Full log: ~/workspace/codex-phase4-contract.log

codex
**Hold the push.** The spot-check found a horizon error and several contract statements that could steer implementation incorrectly. I did not rerun `evcorpus`.

1. **OK — Units.** `DiscardEv::ev` is gross expected win points. The final `0` passed to `paymentsFor` is the yakuman count, and honba is excluded because the API has no honba parameter. Dan points appear only in run aggregation. A excludes current-discard deal-in and the riichi deposit, and the riichi payment rows already include ρ ≈ 1.2665.
2. **OK — Supply gaps.** `SeatPublicInfo` and `PublicTracker` lack draw counters, sim exposes only self’s draw count, and the bot does not read or store honba. `expectedRonPayment` already adds `200 × honba`.
3. **BUG — Horizons.** Both callers pass raw `turns` to `evaluateHand`. A qualifying shanten-back candidate can shorten even a tenpai discard’s horizon in `evaluateDiscardsEv`, so the mismatch can occur for the same tile.
4. **BUG — GPT reconciliation.** C1–C3 and C5 are supported. C4 is a confirmed missing quantity that the repo plan explicitly leaves open. Section 12 repeats the incorrect horizon refinement and endorses U9’s false fold-margin equivalence.
5. **BUG — Unresolved rulings.** U1 is a genuine tie-break decision, and changing U7’s formula requires a spec amendment. The repo plan delegates U2’s probability approximation to the implementer. U9 is labeled open, but §8 treats a safe-tile outcome as the definition of betaori.
6. **OK — Scope.** The range changes three documentation files only. All seven recorded Phase 3 MD5 hashes match the files on disk.

**Must fix before pushing**

1. Correct the horizon rule in §§2.3 and 12. When shanten-back qualifies, `baseTurns = cmpTurns` applies to every root candidate, including tenpai. The same-tile horizons coincide only when that alignment leaves raw `turns` unchanged.
2. Correct U9 and §12. For `δ ≥ 0`, `max(−L) > max(A−L) + δ` is impossible under `U = T` and `A ≥ 0`. A relaxed margin would test the gap between the two maxima, which is not generally `A` at the V-argmax. Keep the betaori definition explicitly pending in §8.
3. Align U2 with repo plan §5(b)-1. Mark the `q` approximation as an implementer decision, separate it from any guard-policy ruling, and qualify the claimed bias direction as an assumption.
4. Fix the honba guidance. Read honba from `start_kyoku` in U4, consistent with §§5.3 and 12. In §4.1, remove the claim that honba cannot affect the root ranking. Its contribution to L is weighted by each candidate’s deal-in probabilities.
tokens used
