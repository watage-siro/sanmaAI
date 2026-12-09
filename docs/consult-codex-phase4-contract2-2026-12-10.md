# Codex delta re-verification: phase-4.0 contract corrections 9fbb3c8..43c8a67 (2026-12-10)

Read-only, pre-push. Verdict: 2 residual wording items (U9 delta<0 bound, section 6.3 pending mark, U2b conditional in 2.3), corrected in the follow-up commit. Full log: ~/workspace/codex-phase4-contract2.log

The horizon and honba corrections check out. Both `9fbb3c8..43c8a67` and `2f89ee0..43c8a67` change only documentation, and all seven phase-3 artifact MD5s match the frozen values.

1. **U9 and betaori.** The impossibility proof for `δ ≥ 0` is correct. For `δ < 0`, remove the claim that the gap is governed by attack EV at the safest tile. That tile’s attack EV supplies a lower bound on the gap, which depends on both maxima. Also mark the betaori definition as pending U9 in §6.3, where outcome classification currently reads as settled.
2. **U2b guard policy.** U2 is correctly assigned to the implementer, and its bias direction is marked as unmeasured. In §2.3, make the V-based 8-2 guard conditional on developer approval. The current wording says it “becomes V-based,” while U2b says the change takes effect only after the developer rules.
tokens used
39,113
The horizon and honba corrections check out. Both `9fbb3c8..43c8a67` and `2f89ee0..43c8a67` change only documentation, and all seven phase-3 artifact MD5s match the frozen values.

1. **U9 and betaori.** The impossibility proof for `δ ≥ 0` is correct. For `δ < 0`, remove the claim that the gap is governed by attack EV at the safest tile. That tile’s attack EV supplies a lower bound on the gap, which depends on both maxima. Also mark the betaori definition as pending U9 in §6.3, where outcome classification currently reads as settled.
