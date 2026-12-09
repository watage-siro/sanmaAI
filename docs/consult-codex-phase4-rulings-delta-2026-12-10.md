# Codex delta verification: phase-4 rulings addendum cb9808f..6eb69be (2026-12-10)

Read-only, pre-push. Full log: ~/workspace/codex-phase4-rulings-delta.log

253d4d23f812649ae28b93c20ea2fec1  engine/defense.h
bcd657757b4de405310e4bbc2f96e228  engine/defense.cpp
ee89c15d98c3b0c74483860a61ae039a  tools/fit_defense.py
6eb69be
6eb69be:docs/defense-phase4-rulings-2026-12-10.md:76:L minimizer, which the kokushi screen does not do — tenpai
6eb69be:docs/defense-phase4-rulings-2026-12-10.md:226:- The **OFF path is byte-identical**: raw `turns` everywhere,

codex
Verified all four closures in `cb9808f..6eb69be`.

1. Contract §2.3 limits effective `T` metadata to the ON-path same-tile comparison. Evaluator outputs and root/global `A` are preserved, OFF byte parity is required by the fixtures, and `q` comes from the aligned riichi evaluation’s `winProb`. The narrow `ev.cpp` exception and the repo-plan amendment text are recorded.
2. U9’s approved classification-only supersession replaces the fold-activation fixture with a `FOLD_LIKE` fixture. U2b scans all legal riichi candidates and requires a strict local win followed by a strict global win, with the ON shortcut removed. U1 specifies the full exact tie chain, including dama on cross-mode ties, and replaces blanket `L = 0` A0 parity with intended-behavior fixtures.
3. One shared logging predicate uses accepted riichi or `openMeldCount >= 2`. Ankan and nuki are excluded, and pon plus ankan fails the meld clause. The addendum defines `raw_attack_best`, minimum-loss membership, and label precedence. A local riichi evaluation failure excludes only that candidate, while invalid shared input triggers the recorded whole-decision A0 fallback.
4. Shadow equality goes through the full tie chain, and the riichi shadow recomputes same-tile qualification under the shadow formula.

The range changes only five Markdown files under `docs/`. All seven Phase 3 artifact MD5s match the frozen values. This was a static verification of the parity requirements and fixtures.

ADDENDUM ACCEPTED (clear to push cb9808f..6eb69be)
tokens used
28,750
Verified all four closures in `cb9808f..6eb69be`.

1. Contract §2.3 limits effective `T` metadata to the ON-path same-tile comparison. Evaluator outputs and root/global `A` are preserved, OFF byte parity is required by the fixtures, and `q` comes from the aligned riichi evaluation’s `winProb`. The narrow `ev.cpp` exception and the repo-plan amendment text are recorded.
2. U9’s approved classification-only supersession replaces the fold-activation fixture with a `FOLD_LIKE` fixture. U2b scans all legal riichi candidates and requires a strict local win followed by a strict global win, with the ON shortcut removed. U1 specifies the full exact tie chain, including dama on cross-mode ties, and replaces blanket `L = 0` A0 parity with intended-behavior fixtures.
3. One shared logging predicate uses accepted riichi or `openMeldCount >= 2`. Ankan and nuki are excluded, and pon plus ankan fails the meld clause. The addendum defines `raw_attack_best`, minimum-loss membership, and label precedence. A local riichi evaluation failure excludes only that candidate, while invalid shared input triggers the recorded whole-decision A0 fallback.
4. Shadow equality goes through the full tie chain, and the riichi shadow recomputes same-tile qualification under the shadow formula.

