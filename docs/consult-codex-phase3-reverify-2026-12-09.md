# Codex re-verification: D1 phase 3 closure (00a7f35..9534376)

Date: 2026-12-09. Read-only, pre-push delta re-verification
of the phase-3 closure. Full log:
~/workspace/codex-phase3-reverify2.log

**HOLD on `00a7f35..9534376`.** The committed fitted model passes the recorded adoption gate. The fallback emitter has a regression that can make a future fit ship different parameters from those it reports.

1. **OK — Ura.** The scan checks the labeler’s `event_index` against the discard type, actor, and tile. Both sums subtract the per-log honba charge. The saved result records 42 riichi rons, `501900 / 396300 = 1.266465`, and 50 controls at exactly `1.000`.
2. **OK — Pools.** Payment and ura use the 24 Majsoul ranked-train games. Danger stays at 26 because the relative gains of 0.14% Brier and 0.19% log-loss fall below the registered 0.5% threshold on both metrics. The manifest and doc agree on the Tenhou and unknown review IDs.
3. **BUG — Consistency.** All 18 committed payment cells match across JSON, C++, and the generated doc block at their respective precision. If a baseline wins a future fit, the header emitter can pick fitted weights from a different pool than the JSON records. [Emitter](/home/hatch/workspace/sanma-ai/tools/fit_defense.py:1221)
4. **BUG — Pi unit fallback.** Slot pi wins both metrics under the registered rule, with 166,248 weighted pairs and 13,367 unique slots. The saved fitted model beats A and both B forms. If a B form wins a future fit, the header and fixtures use the fitted model’s pi unit even when the winning B form uses the other unit. The fixtures share the same selection error. [Baseline selection and emission](/home/hatch/workspace/sanma-ai/tools/fit_defense.py:1159)
5. **OK — Split hardening.** The manifest allowlist fails closed, CV uses `group_id`, and tournament rows stay out of model metrics. The self-test includes tournament scrambling.
6. **OK — Ankan.** Python uses meld kinds and C++ tracks openness separately. Tests cover ankan-only dama, pon opening, kakan preserving counts, nuki staying closed, and pi invariance to nuki.
7. **OK — Gold wording.** The doc distinguishes the original pre-fit wording from the implemented two-metric gate. Gold loses on both metrics on the final danger form.
8. **OK — Hardening.** The logistic fit raises on optimizer failure or nonfinite coefficients. C++ fixtures explicitly check that pi, r, and p are finite and in `[0,1]`.

I verified `labels.jsonl` MD5 as `980e57f10c1aa0621daa987c3ab05e6a` and found no evaluator calls on a decision path. Verification used the diff and saved records. The fit and evcorpus were not rerun.

**Must fix before pushing**

1. Drive all generated artifacts from the same model selections. When baseline B wins, emit and fixture-test the winning B form. When any baseline wins, emit the recorded final fitted variant’s diagnostic weights so the header agrees with the JSON. Add a regression check that forces a B fallback whose pi unit differs from the fitted model’s unit.
