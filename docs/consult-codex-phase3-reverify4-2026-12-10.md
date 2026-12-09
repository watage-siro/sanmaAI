# Codex final delta verification: phase-3 closure-3 31f06e0..f94d236 (2026-12-10)

Read-only, pre-push. Full log: ~/workspace/codex-phase3-reverify4.log

codex
I’ll review the local delta and closure notes, then run the selftests and check the artifact hashes.
exec
/bin/bash -lc "git status --short
git diff --stat 31f06e0..f94d236
git diff 31f06e0..f94d236 -- tools/fit_defense.py
rg -in -A65 'closure.3' ~/workspace/sanma-ai-fixes/PROGRESS-d1-phase3.md
md5sum engine/defense_params.h tests/defense_model_fixtures.h tools/defense-phase3-results.json" in /home/hatch/workspace/sanma-ai
 succeeded in 200ms:
 docs/consult-codex-phase3-reverify3-2026-12-09.md |  14 +++
 docs/consult-gpt-phase3-reaudit2-2026-12-09.md    | 128 ++++++++++++++++++++++
 docs/defense-phase3-model-2026-12-09.md           |  25 +++++
 docs/status-2026-12-07.md                         |   1 +
 tools/fit_defense.py                              |  46 +++++---
 5 files changed, 199 insertions(+), 15 deletions(-)
diff --git a/tools/fit_defense.py b/tools/fit_defense.py
index fb98dd5..637376e 100644
--- a/tools/fit_defense.py
+++ b/tools/fit_defense.py
@@ -826,8 +826,9 @@ def payment_validation(valid_pairs, table, rho, logs_dir):
     actual_rons = summarize(cells, overall)
     actual_rons["n_unmatched"] = n_unmatched
 
-    return {"scope": "ranked validation split (7 games); frozen "
-                     "table and rho, no refitting or tuning",
+    n_games = len({p["review"] for p in valid_pairs})
+    return {"scope": f"ranked validation split ({n_games} games); "
+                     "frozen table and rho, no refitting or tuning",
             "pairs_base": pairs_base,
             "actual_rons": actual_rons}
 
@@ -868,6 +869,21 @@ PI_MASK = lambda p: not p["opp_riichi"]
 R_MASK = lambda p: p["tenpai"] and not p["safe"]
 
 
+def select_bb_emit(adopted, fitted_pi_unit, bb_pairs, bb_slots):
+    """The single production rule for which baseline-B form is
+    emitted (closure-2 emitter fix; closure-3: shared verbatim
+    by compute_results and the fallback-emitter selftests, so
+    the tests exercise THIS selection and not a copy of it).
+    A winning B form is emitted as-is; only when the fitted
+    model wins does the diagnostic B follow the fitted model's
+    pi unit."""
+    if adopted == "baseline_b_pairs":
+        return bb_pairs
+    if adopted == "baseline_b_slots":
+        return bb_slots
+    return bb_slots if fitted_pi_unit == "slots" else bb_pairs
+
+
 def compute_results(pairs, logs_dir):
     """The whole fit, pure over the loaded pairs (plus the logs
     for the ura scan). Returns (results, emit_stash)."""
@@ -1282,12 +1298,7 @@ def compute_results(pairs, logs_dir):
     # diagnostic B follow the fitted model's pi unit. The fitted
     # diagnostic weights are the recorded fitted variant's
     # (fitted_name), whose pi unit also fixes the emitted lambda.
-    if adopted == "baseline_b_pairs":
-        bb_emit = bb_pairs
-    elif adopted == "baseline_b_slots":
-        bb_emit = bb_slots
-    else:
-        bb_emit = bb_slots if pi_unit == "slots" else bb_pairs
+    bb_emit = select_bb_emit(adopted, pi_unit, bb_pairs, bb_slots)
     fitted_unit = variants[fitted_name]["pi_unit"]
     emit = {
         "adopted": adopted, "fitted_name": fitted_name,
@@ -1349,6 +1360,11 @@ def extend_results():
     pval = payment_validation(valid, table, rho, LOGS_DIR)
     out = {}
     for k, v in results.items():
+        if k == "payment_validation":
+            # Skip a stale block from a previous extend run:
+            # the fresh evaluation is inserted after "payment"
+            # below and must not be overwritten by the copy.
+            continue
         out[k] = v
         if k == "payment":
             out["payment_validation"] = pval
@@ -2074,13 +2090,13 @@ def selftest():
                            else "slots",
                 "validation_p": {"brier": 0.01, "logloss": 0.05}},
         }
-        if adopted_b == "baseline_b_pairs":
-            bb_emit = bb_pairs
-        elif adopted_b == "baseline_b_slots":
-            bb_emit = bb_slots
-        else:
-            bb_emit = (bb_slots if fitted_unit == "slots"
-                       else bb_pairs)
+        # Closure-3 (Codex reverify3 must-fix): the selection
+        # goes through the PRODUCTION selector, not a manual
+        # re-derivation -- reverting select_bb_emit to the old
+        # fitted-unit behavior makes both cases below fail
+        # (mutation-checked, see PROGRESS-d1-phase3.md).
+        bb_emit = select_bb_emit(adopted_b, fitted_unit,
+                                 bb_pairs, bb_slots)
         stash = {
             "adopted": adopted_b, "fitted_name": fitted_name,
             "variants": variants, "ba": {"c": 0.05}, "bb": bb_emit,
362:### Closure-3 (test adequacy only): DONE
363-
364-Trigger: Codex delta re-verification of closure-2
365-(docs/consult-codex-phase3-reverify3-2026-12-09.md)
366-accepted items 2-4 and left ONE must-fix: the production
367-baseline-B selection was correct, but the two opposite-unit
368-sentinel selftests manually selected bb_emit into the stash
369--- they would still pass if production reverted to selecting
370-B by the fitted model's pi unit. GPT's closure-2 re-audit
371-(docs/consult-gpt-phase3-reaudit2-2026-12-09.md) returned
372-ACCEPTED with all 3 must-fixes CLOSED and noted the same
373-test-structure point as non-blocking.
374-
375-- Restructure: the B-form selection is now a single shared
376-  function, select_bb_emit(adopted, fitted_pi_unit,
377-  bb_pairs, bb_slots), in tools/fit_defense.py.
378-  compute_results (production) calls it; both sentinel
379-  selftest cases call it with the same arguments production
380-  would use. No manual re-selection remains in the tests.
381-- GPT micro-fixes folded in (both in tools/fit_defense.py):
382-  (a) extend_results() skips an existing payment_validation
383-  key when copying, so a second extend run cannot overwrite
384-  the fresh evaluation (inserted after "payment") with the
385-  stale one. (b) payment_validation()'s scope string takes
386-  the validation game count from its input
387-  (len({review})) instead of a hard-coded 7. The committed
388-  results JSON is NOT regenerated: its current scope text
389-  stays byte-identical (and is correct for the present
390-  7-game corpus); both fixes govern future runs only.
391-
392-- MUTATION CHECK (required evidence):
393-  Run 1 -- selector temporarily reverted to the old
394-  fitted-unit behavior (adopted ignored), sentinel cases in
395-  natural order:
396-    $ python3 tools/fit_defense.py --selftest
397-    exit=1; AssertionError at the FIRST sentinel case
398-    (baseline_b_pairs wins over a slots-unit fitted model),
399-    assert 'fitted on the {win_unit} unit' in header
400-    (fit_defense.py line 2119); zero fallback-emitter PASS
401-    lines in the log (/tmp/mutation-run1.log).
402-  Run 2 -- selector still reverted; sentinel case order
403-  temporarily swapped so the baseline_b_slots case ran
404-  first:
405-    $ python3 tools/fit_defense.py --selftest
406-    exit=1; AssertionError at the same assertion, now on
407-    the baseline_b_slots-wins-over-pairs case; zero
408-    fallback-emitter PASS lines (/tmp/mutation-run2.log).
409-  => BOTH opposite-unit cases FAIL under the reverted
410-  selector, each exercised as the first case.
411-  Restore -- mutation and case-order swap both reverted:
412-    $ python3 tools/fit_defense.py --selftest
413-    both fallback-emitter cases PASS;
414-    "selftest: 11 groups passed".
415-
416-- No shipped change: md5 before == after for
417-  engine/defense_params.h (4f0fe7c0d379f4cdb2f21a3cdf524504),
418-  tests/defense_model_fixtures.h
419-  (38ff4788d9675bba7ba4a3618e56440f),
420-  tools/defense-phase3-results.json
421-  (016e3f85ef06e98df95215c76978fde4). git diff is confined
422-  to tools/fit_defense.py plus docs.
423-- Gates: make test all suites green -- shanten 76, score
424-  122, ev 107, defense 67, bot_tracker 15, sim 107 (0
425-  failed everywhere); fit --selftest 11 groups. bot_test /
426:  defense_oracle / evcorpus not rerun: closure-3 touches no
427-  C++ and no decision-adjacent code (fit script + docs
428-  only), so the closure-2 results stand.
429-- Records saved: docs/consult-codex-phase3-reverify3-
430-  2026-12-09.md and docs/consult-gpt-phase3-reaudit2-
431-  2026-12-09.md; results doc section 10 and the status doc
432:  carry closure-3 notes. Local commit only; NO push.
4f0fe7c0d379f4cdb2f21a3cdf524504  engine/defense_params.h
38ff4788d9675bba7ba4a3618e56440f  tests/defense_model_fixtures.h
016e3f85ef06e98df95215c76978fde4  tools/defense-phase3-results.json

exec
/bin/bash -lc "git rev-parse --short HEAD
git merge-base --is-ancestor 31e3c0a f94d236
rg -n 'pi_unit =|select_bb_emit|for adopted_b|fitted on the|review.*=' tools/fit_defense.py
sed -n '2057,2145p' tools/fit_defense.py
python3 -B tools/fit_defense.py --selftest" in /home/hatch/workspace/sanma-ai
 exited 1 in 1762ms:
f94d236
180:            manifest[row["review_id"]] = row
499:    if pi_unit == "slots":
502:    elif pi_unit == "pairs":
615:    reviews = sorted({p["review"] for p in pool_pairs})
872:def select_bb_emit(adopted, fitted_pi_unit, bb_pairs, bb_slots):
884:    return bb_slots if fitted_pi_unit == "slots" else bb_pairs
1087:    pi_unit = ("slots"
1093:    fitted26_name = ("fitted_slots26" if pi_unit == "slots"
1301:    bb_emit = select_bb_emit(adopted, pi_unit, bb_pairs, bb_slots)
1447:    lines.append("// fitted on the %s unit, matching the adopted "
2074:    for adopted_b, fitted_unit, fitted_name, other_name in (
2095:        # re-derivation -- reverting select_bb_emit to the old
2098:        bb_emit = select_bb_emit(adopted_b, fitted_unit,
2121:        assert f"fitted on the {win_unit} unit" in header
             "opp_melds": 0, "remaining_draws": 50, "opp_draws": 5,
             "pub": [0] * 34, "self_counts": [0] * 34,
             "_feat": {"suji_class": 1, "kabe": 0, "unseen": 2}}
        p.update(kw)
        return p

    fake_pairs = [
        fake_pair(),  # melds0 early, suji partial
        fake_pair(tile=30, opp_riichi=True, opp_melds=1,
                  remaining_draws=20, opp_draws=9,
                  _feat={"suji_class": 0, "kabe": 2, "unseen": 1}),
        fake_pair(safe=True, opp_river=[13], remaining_draws=30,
                  opp_draws=3,
                  _feat={"suji_class": 2, "kabe": 0, "unseen": 0}),
    ]
    table = [[[1000.0 + 100 * d + 10 * s + b for b in range(3)]
              for s in range(3)] for d in range(2)]
    for adopted_b, fitted_unit, fitted_name, other_name in (
            ("baseline_b_pairs", "slots", "fitted_slots26",
             "fitted_pairs26"),
            ("baseline_b_slots", "pairs", "fitted_pairs26",
             "fitted_slots26")):
        bb_pairs = fake_bb("pairs", 0.111, 0.222)
        bb_slots = fake_bb("slots", 0.333, 0.444)
        variants = {
            fitted_name: {
                "w_pi": [9.101, 9.102, 9.103, 9.104],
                "w_r": [7.201] * 9, "pi_unit": fitted_unit,
                "validation_p": {"brier": 0.02, "logloss": 0.09}},
            other_name: {
                "w_pi": [8.101, 8.102, 8.103, 8.104],
                "w_r": [6.201] * 9,
                "pi_unit": "pairs" if fitted_unit == "slots"
                           else "slots",
                "validation_p": {"brier": 0.01, "logloss": 0.05}},
        }
        # Closure-3 (Codex reverify3 must-fix): the selection
        # goes through the PRODUCTION selector, not a manual
        # re-derivation -- reverting select_bb_emit to the old
        # fitted-unit behavior makes both cases below fail
        # (mutation-checked, see PROGRESS-d1-phase3.md).
        bb_emit = select_bb_emit(adopted_b, fitted_unit,
                                 bb_pairs, bb_slots)
        stash = {
            "adopted": adopted_b, "fitted_name": fitted_name,
            "variants": variants, "ba": {"c": 0.05}, "bb": bb_emit,
            "payment_table": table, "rho": 1.25,
            "lam_pi": 3.3, "lam_r": 4.4,
            "adopted_pool_desc": "ranked26", "pi_unit": fitted_unit,
            "pairs": fake_pairs,
            "make_prob_fns": lambda a, b: (_ for _ in ()).throw(
                AssertionError("fitted fns used for a B win")),
        }
        with tempfile.TemporaryDirectory() as td:
            hp = os.path.join(td, "params.h")
            fp = os.path.join(td, "fixtures.h")
            emit_params(stash, hp)
            emit_fixtures(stash, fp)
            header = open(hp).read()
            fixtures = open(fp).read()
        assert f"adopted model: {adopted_b}" in header
        assert "DefenseModelKind::BaselineB" in header
        win_unit = ("pairs" if adopted_b == "baseline_b_pairs"
                    else "slots")
        assert f"fitted on the {win_unit} unit" in header
        if adopted_b == "baseline_b_pairs":
            assert "0.111" in header and "0.333" not in header
            assert "0.111" in fixtures and "0.024642" in fixtures
            assert "0.333" not in fixtures
            assert "0.444" not in fixtures
            assert "0.147852" not in fixtures
        else:
            assert "0.333" in header and "0.111" not in header
            assert "0.333" in fixtures and "0.147852" in fixtures
            assert "0.111" not in fixtures
            assert "0.222" not in fixtures
            assert "0.024642" not in fixtures
        # Diagnostic fitted weights = the recorded variant's.
        assert "9.101" in header and "7.201" in header
        assert "8.101" not in header and "6.201" not in header
        ok(f"fallback emitter: {adopted_b} wins over a "
           f"{fitted_unit}-unit fitted model; header, fixtures "
           f"and recorded selections agree")

    # -- fix 5: tournament invariance -------------------------------
    pairs, recon_bad, recon_total = load_pairs(LABELS_DIR)
    assert recon_bad == 0
    res1, _ = compute_results(pairs, LOGS_DIR)
    scrambled = []
Traceback (most recent call last):
  File "/home/hatch/workspace/sanma-ai/tools/fit_defense.py", line 2174, in <module>
PASS manifest: allowed combinations pass
PASS manifest: tournament/train fails closed
PASS manifest: group spanning splits fails
PASS opp_is_open: ankan-only closed; pon/daiminkan/kakan open
PASS opp_state: riichi first, then true openness
PASS meld kinds: known kinds pass, unknown kind fails closed
    selftest()
  File "/home/hatch/workspace/sanma-ai/tools/fit_defense.py", line 1980, in selftest
    with tempfile.TemporaryDirectory() as td:
         ^^^^^^^^^^^^^^^^^^^^^^^^^^^^^
  File "/usr/lib/python3.12/tempfile.py", line 1021, in __init__
    self.name = mkdtemp(suffix, prefix, dir)
                ^^^^^^^^^^^^^^^^^^^^^^^^^^^^
  File "/usr/lib/python3.12/tempfile.py", line 512, in mkdtemp
    prefix, suffix, dir, output_type = _sanitize_params(prefix, suffix, dir)
                                       ^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^
  File "/usr/lib/python3.12/tempfile.py", line 265, in _sanitize_params
    dir = gettempdir()
          ^^^^^^^^^^^^
  File "/usr/lib/python3.12/tempfile.py", line 454, in gettempdir
    return _os.fsdecode(_gettempdir())
                        ^^^^^^^^^^^^^
  File "/usr/lib/python3.12/tempfile.py", line 447, in _gettempdir
    tempdir = _get_default_tempdir()
              ^^^^^^^^^^^^^^^^^^^^^^
  File "/usr/lib/python3.12/tempfile.py", line 362, in _get_default_tempdir
    raise FileNotFoundError(_errno.ENOENT,
FileNotFoundError: [Errno 2] No usable temporary directory found in ['/tmp', '/var/tmp', '/usr/tmp', '/home/hatch/workspace/sanma-ai']

exec
/bin/bash -lc 'python3 -B tools/fit_defense.py --selftest' in /home/hatch/workspace/sanma-ai
2026-12-09T15:00:00.076083Z ERROR codex_app_server::bespoke_event_handling: client approval request failed
2026-12-09T15:00:00.085340Z ERROR codex_core::tools::router: error=exec_command failed: CreateProcess { message: "Rejected(\"approval request failed\")" }
 exited 1:
exec
/bin/bash -lc "sed -n '1075,1108p;1291,1327p;1435,1453p;2034,2056p' tools/fit_defense.py
git diff --exit-code 31f06e0 f94d236 -- engine/defense_params.h tests/defense_model_fixtures.h tools/defense-phase3-results.json
git diff --check 31f06e0..f94d236" in /home/hatch/workspace/sanma-ai
 succeeded in 104ms:
            "mono_fixed": mono_train, "pi_unit": weighting,
            "validation_p": variant_metrics(w_pi, w_r_train),
        }
        convergence[vname] = {"pi": info_pi, "r": info_r_train}
        m = variants[vname]["validation_p"]
        print(vname, "validation p: brier", m["brier"],
              "logloss", m["logloss"])

    def both_better(a, b):
        return (a["brier"] < b["brier"]
                and a["logloss"] < b["logloss"])

    pi_unit = ("slots"
               if both_better(variants["fitted_slots26"]
                              ["validation_p"],
                              variants["fitted_pairs26"]
                              ["validation_p"])
               else "pairs")
    fitted26_name = ("fitted_slots26" if pi_unit == "slots"
                     else "fitted_pairs26")
    results["pi_unit_decision"] = {
        "adopted_unit": pi_unit,
        "pairs26": variants["fitted_pairs26"]["validation_p"],
        "slots26": variants["fitted_slots26"]["validation_p"],
        "rule": "deduped pi adopted iff it beats pair-weighted pi "
                "on BOTH combined-p validation metrics; otherwise "
                "the shipped pair weighting stays (incumbent)",
    }
    print("pi unit adopted:", pi_unit)

    # Step 2: pool sensitivity, same pi unit. Switch to the
    # Majsoul-only 24 iff it beats the 26-game fit on BOTH
    # metrics by > 0.5% relative each (pre-registered).
    fitted24_name = "fitted_majsoul24"
        }

    # Closure-2 (Codex reverify + GPT reaudit 7.2): EVERY
    # generated artifact is driven by the selections recorded
    # above, never re-derived from a related-but-different key.
    # The emitted baseline B is the form the gate adopted when a
    # B form wins; only when the fitted model wins does the
    # diagnostic B follow the fitted model's pi unit. The fitted
    # diagnostic weights are the recorded fitted variant's
    # (fitted_name), whose pi unit also fixes the emitted lambda.
    bb_emit = select_bb_emit(adopted, pi_unit, bb_pairs, bb_slots)
    fitted_unit = variants[fitted_name]["pi_unit"]
    emit = {
        "adopted": adopted, "fitted_name": fitted_name,
        "variants": variants, "ba": ba,
        "bb": bb_emit, "payment_table": table, "rho": rho,
        "lam_pi": (lam_pi_slots[0] if fitted_unit == "slots"
                   else lam_pi_pairs[0]),
        "lam_r": lam_r[0],
        "adopted_pool_desc": adopted_pool_desc,
        "pi_unit": pi_unit,
        "pairs": pairs,
        "make_prob_fns": make_prob_fns,
    }
    return results, emit


def main():
    pairs, recon_bad, recon_total = load_pairs(LABELS_DIR)
    print(f"pairs: {len(pairs)}, unseen reconstruction mismatches: "
          f"{recon_bad} / {recon_total}")
    assert recon_bad == 0, "unseen reconstruction failed"
    results, emit = compute_results(pairs, LOGS_DIR)
    results["labeler_diagnostics"] = {
        "reconstruction": {"mismatches": recon_bad,
                           "checked": recon_total},
        "scope": "corpus-wide labeler check over ALL pools "
    lines.append("// lambda = %s (grouped 5-fold CV)." % emit["lam_r"])
    lines.append("inline constexpr double kDefenseRWeights[9] = {")
    lines.append("    " + ", ".join(_fmt(x) for x in w_r) + "};")
    lines.append("")
    lines.append("// Baseline A: single smoothed rate for non-safe "
                 "pairs.")
    lines.append("inline constexpr double kDefenseBaselineAC = %s;"
                 % _fmt(ba["c"]))
    lines.append("// Baseline B: pi buckets [meldCap 0/1/2+][rd band "
                 ">=28 / 14-27 / <14],")
    lines.append("// r by suji class [none, partial, full]. Its pi "
                 "buckets are")
    lines.append("// fitted on the %s unit, matching the adopted "
                 "model." % bb["pi_unit"])
    lines.append("inline constexpr double kDefenseBaselineBPi[3][3] = {")
    for mc in range(3):
        row = ", ".join(_fmt(bb["pi_buckets"][(mc, b)])
                        for b in range(3))
        lines.append("    {%s}," % row)
                       "misaligned event_index must raise")
        ok("ura: scan anchored at the dahai (meta row skipped)")

    # -- closure-2: fallback emitter coherence ---------------------
    # Force a baseline-B win whose pi unit DIFFERS from the
    # fitted model's unit, in both directions, and assert the
    # header, the fixtures, and the recorded selections agree:
    # the emitted B is the WINNING B form (not the fitted unit's
    # form), the header's B-unit comment names that form's unit,
    # and the diagnostic fitted weights are the recorded
    # fitted variant's -- even though the OTHER fitted variant
    # has the better validation log-loss (the pre-fix re-pick
    # would have shipped it instead).
    def fake_bb(unit, pi_v, r_v):
        return {"pi_buckets": {(mc, b): pi_v
                                for mc in range(3)
                                for b in range(3)},
                "r_by_suji": {s: r_v for s in range(3)},
                "pi_unit": unit}

    def fake_pair(**kw):
        p = {"split": "validation", "safe": False, "tile": 13,
             "opp_river": [], "opp_passed": [], "opp_riichi": False,

exec
/bin/bash -lc 'python3 -B tools/fit_defense.py --selftest' in /home/hatch/workspace/sanma-ai
2026-12-09T15:00:05.645864Z ERROR codex_app_server::bespoke_event_handling: client approval request failed
 exited 1:
2026-12-09T15:00:05.658846Z ERROR codex_core::tools::router: error=exec_command failed: CreateProcess { message: "Rejected(\"approval request failed\")" }
exec
/bin/bash -lc "rg -n 'bb_pairs =|bb_slots =|fitted_name =|weighting=pi_unit|\"pi_unit\": pi_unit|\\[\"review\"\\]|emit_params\\(emit|emit_fixtures\\(emit' tools/fit_defense.py
git log --oneline 31f06e0..f94d236
git status --short" in /home/hatch/workspace/sanma-ai
 succeeded in 53ms:
389:        key = (p["review"], p["decision"], p["opp_seat"])
523:            "pi_unit": pi_unit}
615:    reviews = sorted({p["review"] for p in pool_pairs})
634:            paid = scan_actual_payment(events[p["review"]], p)
811:    for rev in sorted({p["review"] for p in cand}):
816:        paid = scan_actual_payment(events[p["review"]], p)
829:    n_games = len({p["review"] for p in valid_pairs})
905:            games.setdefault(p["review"], p["platform"])
912:            "decisions": len({(p["review"], p["decision"])
927:        "train_games": len({p["review"] for p in train}),
928:        "validation_games": len({p["review"] for p in valid}),
1139:    fitted_name = gold_name if gold_helps else fitted_pool_name
1151:    bb_pairs = fit_baseline_b(adopted_pool, "pairs")
1152:    bb_slots = fit_baseline_b(adopted_pool, "slots")
1181:        "pi_unit": pi_unit,
1243:        "pool_games": len({p["review"] for p in train_ms}),
1263:        "pi_unit": pi_unit,
1311:        "pi_unit": pi_unit,
1335:    emit_params(emit)
1336:    emit_fixtures(emit)
1389:def emit_params(emit, out_path=None):
1402:    fitted_name = emit["fitted_name"]
1491:def emit_fixtures(emit, out_path=None):
1731:    fitted_name = results["adoption"]["fitted_variant"]
2079:        bb_pairs = fake_bb("pairs", 0.111, 0.222)
2080:        bb_slots = fake_bb("slots", 0.333, 0.444)
f94d236 docs: closure-3 records (Codex reverify3 + GPT reaudit2 verdicts, model/status notes)
12b6cb9 defense phase 3 closure-3: sentinel selftests drive the production B selector (select_bb_emit) + GPT micro-fixes

codex
`compute_results` uses `select_bb_emit` to populate the baseline-B data passed to both production emitters. Both sentinel cases call that same selector with production-shaped arguments and opposite fitted units. The tests derive the expected winning unit only for assertions.

The recorded mutation results match the committed code. With fitted-unit-only selection, each case emits the opposite baseline-B unit and fails the header assertion before its PASS line. Reversing the case order exposes the second failure. I verified this by inspection. The local selftest run stopped when the sandbox denied temporary-file creation, and the escalation request failed, so the 11/11 result comes from the closure record.

The delta contains only `tools/fit_defense.py` and docs. Both payment-validation fixes are present. All three shipped artifacts are byte-identical across the delta, and their MD5 hashes match the record.

CLOSURE ACCEPTED (clear to push 31e3c0a..f94d236)
tokens used
21,802
`compute_results` uses `select_bb_emit` to populate the baseline-B data passed to both production emitters. Both sentinel cases call that same selector with production-shaped arguments and opposite fitted units. The tests derive the expected winning unit only for assertions.

The recorded mutation results match the committed code. With fitted-unit-only selection, each case emits the opposite baseline-B unit and fails the header assertion before its PASS line. Reversing the case order exposes the second failure. I verified this by inspection. The local selftest run stopped when the sandbox denied temporary-file creation, and the escalation request failed, so the 11/11 result comes from the closure record.

The delta contains only `tools/fit_defense.py` and docs. Both payment-validation fixes are present. All three shipped artifacts are byte-identical across the delta, and their MD5 hashes match the record.

