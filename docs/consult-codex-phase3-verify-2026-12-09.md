# Codex verification: D1 phase 3 (31e3c0a..00a7f35)

Date: 2026-12-09. Read-only, pre-push; Codex ran the code
(reproduced the validation metrics from the saved weights,
ran test_defense). Full log: ~/workspace/codex-phase3-verify.log

**Push verdict: hold.** The validation scores reproduce, and phase 4 wiring is absent. The payment write-up disagrees with the committed implementation and generated table.

1. **OK — Split hygiene.** The original and v2 manifests are byte-identical. I counted 26 ranked train games, 7 ranked validation games, 6 ranked-gold auxiliary games, and 9 excluded tournament games, with distinct game groups. CV assigns folds by game within ranked train. Both fitted variants use the same 50,376 validation pairs. [Manifest](/home/hatch/workspace/defense-labels-out/manifest.csv:1) · [Split and CV](/home/hatch/workspace/sanma-ai/tools/fit_defense.py:543) · [Variant comparison](/home/hatch/workspace/sanma-ai/tools/fit_defense.py:624)

2. **OK — Structural zeros.** The `r` fit excludes exactly-safe pairs. C++ returns `p=0` for own-river genbutsu and post-riichi passed tiles before scoring, and accepted riichi forces `pi=1`. Python uses meld-list length, and the C++ tracker counts nukidora separately. [Fit mask](/home/hatch/workspace/sanma-ai/tools/fit_defense.py:580) · [Safety predicate](/home/hatch/workspace/sanma-ai/engine/defense.h:84) · [Evaluator](/home/hatch/workspace/sanma-ai/engine/defense.cpp:93) · [Nukidora tracking](/home/hatch/workspace/sanma-ai/engine/defense.h:224)

3. **RISK — Adoption gate provenance.** Using the saved weights, I reproduced Brier/log-loss on 50,376 pairs: fitted **0.013439 / 0.053633**, B **0.013533 / 0.055042**, A **0.014800 / 0.076553**. The code requires strict improvement on both metrics and correctly rejects gold, which loses on both. The pre-fit progress note says to adopt the better-supported pool and break ties in favor of train-only. It leaves mixed results unspecified, so it does not establish the exact gold rule as pre-registered. [Metric code](/home/hatch/workspace/sanma-ai/tools/fit_defense.py:297) · [Adoption gate](/home/hatch/workspace/sanma-ai/tools/fit_defense.py:657) · [Pre-fit note](/home/hatch/workspace/sanma-ai-fixes/PROGRESS-d1-phase3.md:70)

4. **BUG — Ura write-up and implementation disagree.** The 46 actual ranked-train riichi rons give **1.250984** with honba included and **1.254043** with honba stripped. The 56 non-riichi controls give **1.000** either way. Only riichi buckets receive the uplift. The log scan also relies on the leading metadata row to offset its event index. Explicitly aligning the indices recovered the same 102 rons in this corpus. Separately, the rounded payment table in the write-up differs from the JSON and C++ table. [Ura scan and estimator](/home/hatch/workspace/sanma-ai/tools/fit_defense.py:385) · [Label event indexing](/home/hatch/workspace/sanma-ai/tools/defense_labels.cpp:1423) · [Riichi-only uplift](/home/hatch/workspace/sanma-ai/tools/fit_defense.py:493) · [Payment write-up](/home/hatch/workspace/sanma-ai/docs/defense-phase3-model-2026-12-09.md:192) · [Generated table](/home/hatch/workspace/sanma-ai/engine/defense_params.h:50)

5. **OK — Side effects.** Both label files hash to `980e57f10c1aa0621daa987c3ab05e6a`. The sidecar serializes replay snapshots in fixed tile order and flushes with the corresponding label rows. At `00a7f35`, evaluator calls are confined to the evaluator and tests. I checked determinism from the code and did not regenerate the sidecar. [Snapshot](/home/hatch/workspace/sanma-ai/tools/defense_labels.cpp:876) · [Flush](/home/hatch/workspace/sanma-ai/tools/defense_labels.cpp:641) · [Evaluator](/home/hatch/workspace/sanma-ai/engine/defense.cpp:141)

6. **OK — C++/Python agreement.** Python computes `pi`, `r`, and `p` for the 22 generated fixtures. C++ reconstructs the public inputs and independently compares all three outputs at `1e-6`. The existing `test_defense` binary passed 53/53. I did not rerun the full fit or evcorpus. [Python fixture emitter](/home/hatch/workspace/sanma-ai/tools/fit_defense.py:976) · [C++ comparison](/home/hatch/workspace/sanma-ai/tests/test_defense.cpp:379)

**Must fix before pushing**

1. Align the ura scan with the labeler’s event indexing. Resolve the honba convention explicitly, then make the documented estimator, JSON, generated header, and published payment table agree.
2. Qualify the claim that the strict gold rule was pre-registered, or cite a pre-fit record that explicitly requires both metrics to improve.
