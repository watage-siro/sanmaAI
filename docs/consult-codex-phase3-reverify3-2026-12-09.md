# Codex re-verification: D1 phase 3 closure-2 (9534376..31f06e0)

Date: 2026-12-09. Read-only, pre-push delta re-verification
of the phase-3 closure-2. Full log:
~/workspace/codex-phase3-reverify3.log

1. **EMITTER — BUG.** Production selects the adopted B form, uses the recorded fitted weights, and labels B with its own `pi_unit`. Both selftest cases manually select `bb_emit` and put it in the stash. They would still pass if production reverted to selecting B by the fitted model’s unit. [Production selection](/home/hatch/workspace/sanma-ai/tools/fit_defense.py:1285) · [Selftest](/home/hatch/workspace/sanma-ai/tools/fit_defense.py:2058)
2. **NO SHIPPED CHANGE — OK.** Both shipped headers are byte-identical across the requested range, and removing the inserted `payment_validation` block restores the old JSON byte for byte. The records coherently describe the matching original and fixed refit outputs in this environment. Keeping the closure-1 bytes and scoring the frozen table preserves the shipped model. [Regeneration record](/home/hatch/workspace/sanma-ai/docs/defense-phase3-model-2026-12-09.md:550)
3. **MELD AUDIT — OK.** Each snapshot checks both opponent counts against the tracker. Kakan counts as open, ankan as closed, and nuki is outside both counts. Mismatches fail the run, and the fit rejects unknown kinds. The record reports 21,400 model-pool and 28,048 corpus-wide comparisons, each with zero mismatches. The local labels file matches the recorded MD5 `980e57f10c1aa0621daa987c3ab05e6a`. [Snapshot audit](/home/hatch/workspace/sanma-ai/tools/defense_labels.cpp:763) · [Audit record](/home/hatch/workspace/sanma-ai-fixes/PROGRESS-d1-phase3.md:309)
4. **PAYMENT VALIDATION — OK.** The seven-game evaluation uses the frozen table and rho. Base pairs report 758 observations, means of 8,917 predicted and 8,837 realized, and MAE 2,890. Actual rons report 37 matched and one unmatched, means of 9,852 predicted and 7,586 realized, and MAE 3,620. The record qualifies the latter as small and selected. All 72 grid values match the frozen table plus honba, and the C++ test exercises `expectedRonPayment` on each. [Validation](/home/hatch/workspace/sanma-ai/docs/defense-phase3-model-2026-12-09.md:290) · [C++ test](/home/hatch/workspace/sanma-ai/tests/test_defense.cpp:480)

### Must fix before pushing

1. Drive both opposite-unit sentinel cases through the production B-selection logic. Verify that reverting the selector to the fitted unit makes both cases fail.
