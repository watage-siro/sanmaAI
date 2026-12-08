# Codex trial review — bug 0-8 fix completeness (2026-12-08)

First Codex CLI task (trial). Prompt: verify the nine audit-bug fixes are
completely applied and hunt for misses in four areas (phantom tiles,
furiten legality, candidate-discard reflection, post-riichi ankan).
Read-only sandbox; full session log: ~/workspace/codex-trial1.log.
Findings below are Codex's; each needs in-house verification before
being treated as a bug (same protocol as GPT/Gemini audits).

---

All nine patches are present in the current source, with bug 4’s bot code carried forward into bug 6’s shared ron evaluator. The fixes cover their primary paths. The review found remaining gaps in EV lookahead, furiten handling, and post-riichi ankan.

## Findings

### 1. Counting 2m–8m

- **No live phantom-copy count found on valid sanma input.** The simulator wall omits 2m–8m, and both engine ukeire paths, the simulator’s fast ukeire mirror, and EV’s draw pool exclude them. Several shape-wait helpers still try all 34 indices. On a valid sanma hand, one added middle manzu cannot complete a group with only 1m and 9m available. [sim/engine.cpp:1155](/home/hatch/workspace/sanma-ai/sim/engine.cpp:1155), [engine/shanten.cpp:225](/home/hatch/workspace/sanma-ai/engine/shanten.cpp:225), [engine/shanten.cpp:319](/home/hatch/workspace/sanma-ai/engine/shanten.cpp:319), [sim/players.cpp:112](/home/hatch/workspace/sanma-ai/sim/players.cpp:112), [engine/ev.cpp:360](/home/hatch/workspace/sanma-ai/engine/ev.cpp:360)
- **The bot accepts phantom tiles from malformed mjai input.** I replayed a hand containing `1m 3m` with an otherwise valid yakuhai completion and offered `2m`. The default bot returned `hora` on `2m`. The tile parser accepts the full suit, and the bot feeds those tile types into hand and ron evaluation. The calibration wait-copy dump also lacks a sanma filter if such tiles enter its replay data. [engine/shanten.cpp:22](/home/hatch/workspace/sanma-ai/engine/shanten.cpp:22), [bot/main.cpp:419](/home/hatch/workspace/sanma-ai/bot/main.cpp:419), [tools/calibrate.cpp:85](/home/hatch/workspace/sanma-ai/tools/calibrate.cpp:85), [tools/calibrate.cpp:600](/home/hatch/workspace/sanma-ai/tools/calibrate.cpp:600)

### 2. Furiten and ron legality

- **`--heuristic` can declare an illegal ron while river-furiten.** Its riichi response checks shape and emits `hora` without consulting furiten. I replayed the repository’s furiten regression stream in that mode and got `hora` on the final `1s`, which was already in the bot’s river. The default EV bot passes the same regression. [bot/main.cpp:524](/home/hatch/workspace/sanma-ai/bot/main.cpp:524), [scripts/bot_test.py:156](/home/hatch/workspace/sanma-ai/scripts/bot_test.py:156)
- **The simulator still omits pass furiten on kan and North-extraction windows.** Ordinary discards use `legalRon`, including houtei. The kan collector skips players who decline ron before testing legality, and the North collector only checks players who declare ron. A simulator player can decline a legal robbery in either window and retain ron eligibility. The default mjai bot takes every legal ron it recognizes, so it has no voluntary-pass path there. On ordinary discards, it still sets the pass flag from `wasRonnable` even when existing furiten already made the ron illegal. [sim/engine.cpp:741](/home/hatch/workspace/sanma-ai/sim/engine.cpp:741), [sim/engine.cpp:763](/home/hatch/workspace/sanma-ai/sim/engine.cpp:763), [sim/engine.cpp:806](/home/hatch/workspace/sanma-ai/sim/engine.cpp:806), [bot/main.cpp:419](/home/hatch/workspace/sanma-ai/bot/main.cpp:419), [bot/main.cpp:457](/home/hatch/workspace/sanma-ai/bot/main.cpp:457)
- **The simulator’s stock players miss situational ron opportunities.** Their discard policies use `ronWin`, which only checks yaku from `scoreHand`, so they pass houtei-only wins that the engine would accept. `RandomPlayer` uses the same helper for kakan and misses chankan-only wins. The calibration replay likewise checks hand yaku or riichi, without checking existing furiten or handling situational ron consistently. [sim/players.cpp:48](/home/hatch/workspace/sanma-ai/sim/players.cpp:48), [sim/players.cpp:268](/home/hatch/workspace/sanma-ai/sim/players.cpp:268), [sim/players.cpp:427](/home/hatch/workspace/sanma-ai/sim/players.cpp:427), [sim/players.cpp:564](/home/hatch/workspace/sanma-ai/sim/players.cpp:564), [tools/calibrate.cpp:138](/home/hatch/workspace/sanma-ai/tools/calibrate.cpp:138)
- **I found no remaining per-tile ron suppression in EV.** Any completion tile in the river suppresses ron across all waits, and the evaluator separately scores each possible ron for yaku. The shape test for **river** furiten matches the repository’s rule. The legality test for **pass** furiten is where the remaining gaps are. The bot’s comment still describes the old per-tile behavior. [engine/ev.cpp:670](/home/hatch/workspace/sanma-ai/engine/ev.cpp:670), [engine/ev.h:118](/home/hatch/workspace/sanma-ai/engine/ev.h:118), [bot/main.cpp:142](/home/hatch/workspace/sanma-ai/bot/main.cpp:142)

### 3. Candidate discards

- **The top-level EV fix is complete.** `evaluateDiscardsEv` adds the immediate discard to both visibility and the own river before constructing the candidate’s evaluator. **The lookahead still loses future discards.** The recursive search and tenpai swaps remove the candidate from the hand while retaining the original visibility and river. A simulated discard can reappear in the draw pool and fail to cause furiten if a later hand waits on it. The README documents the draw-pool approximation. [engine/ev.cpp:1194](/home/hatch/workspace/sanma-ai/engine/ev.cpp:1194), [engine/ev.cpp:750](/home/hatch/workspace/sanma-ai/engine/ev.cpp:750), [engine/ev.cpp:833](/home/hatch/workspace/sanma-ai/engine/ev.cpp:833), [engine/ev.cpp:980](/home/hatch/workspace/sanma-ai/engine/ev.cpp:980), [README.md:137](/home/hatch/workspace/sanma-ai/README.md:137)
- **The bot and simulator riichi comparisons put river furiten into the global flag.** Both update visibility, then encode the candidate hand’s river furiten as `hctx.furiten` in place of adding the discard to `hctx.ownDiscards`. This gives the right immediate ron result, but the dama lookahead stays furiten even if a swap changes its waits away from every river tile. The simulator’s heuristic riichi copy count also reads the original visibility after decrementing the candidate from the hand. [bot/main.cpp:314](/home/hatch/workspace/sanma-ai/bot/main.cpp:314), [sim/players.cpp:385](/home/hatch/workspace/sanma-ai/sim/players.cpp:385), [sim/players.cpp:226](/home/hatch/workspace/sanma-ai/sim/players.cpp:226)

### 4. Post-riichi ankan

- **The engine’s blanket ban is gone. `RandomPlayer` still has one.** The engine checks that the drawn tile is the fourth copy and compares the before and after waits. The focused test accepted a qualifying ankan, observed the replacement draw and delayed kan dora, and rejected changed waits and okurikikan. `RandomPlayer` can propose ankan before riichi, but returns tsumogiri before reaching that code after riichi. The simulator’s EV and heuristic players and the mjai bot have no ankan declaration policy in either state. [sim/engine.cpp:391](/home/hatch/workspace/sanma-ai/sim/engine.cpp:391), [tests/test_sim_engine.cpp:3878](/home/hatch/workspace/sanma-ai/tests/test_sim_engine.cpp:3878), [sim/players.cpp:489](/home/hatch/workspace/sanma-ai/sim/players.cpp:489), [sim/players.cpp:203](/home/hatch/workspace/sanma-ai/sim/players.cpp:203), [sim/players.cpp:344](/home/hatch/workspace/sanma-ai/sim/players.cpp:344), [bot/main.cpp:287](/home/hatch/workspace/sanma-ai/bot/main.cpp:287)
- **The wait comparison can include a fifth copy of a tile committed to a kan.** With `11123p 456789s EE`, the pre-draw waits are `1p/4p`. After drawing the fourth `1p` and moving all four into an ankan, the helper still returns `1p/4p` because its copy limit only checks concealed counts. The engine therefore sees equal sets even though the kan consumes all four `1p`. The same helper can count a fifth-copy-only wait as tenpai at exhaustive draw. [sim/sim_types.h:110](/home/hatch/workspace/sanma-ai/sim/sim_types.h:110), [sim/engine.cpp:421](/home/hatch/workspace/sanma-ai/sim/engine.cpp:421), [sim/engine.cpp:637](/home/hatch/workspace/sanma-ai/sim/engine.cpp:637)

## Other patch checks

- **Bug 0.** The North-retention guard is wired into both simulator decision players and both bot modes. Separately, the bot lacks the simulator’s requirement that a replacement draw be available. I reproduced `nukidora` after the draw that reduced the bot’s wall counter to zero. [sim/players.cpp:83](/home/hatch/workspace/sanma-ai/sim/players.cpp:83), [sim/engine.cpp:461](/home/hatch/workspace/sanma-ai/sim/engine.cpp:461), [bot/main.cpp:295](/home/hatch/workspace/sanma-ai/bot/main.cpp:295), [bot/main.cpp:371](/home/hatch/workspace/sanma-ai/bot/main.cpp:371)
- **Bugs 6–8.** The default bot dispatches kakan, ankan, and North-extraction ron windows, handles houtei, and decrements the wall counter on replacement draws. Both gameplay horizon conversions use floor division with the documented clamp. The agreement and regret tools still round to nearest, so their offline comparisons can use a different horizon. The engine rejects all three post-pon actions named in bug 8 before testing their action-specific conditions. [bot/main.cpp:454](/home/hatch/workspace/sanma-ai/bot/main.cpp:454), [bot/main.cpp:598](/home/hatch/workspace/sanma-ai/bot/main.cpp:598), [bot/main.cpp:674](/home/hatch/workspace/sanma-ai/bot/main.cpp:674), [bot/main.cpp:131](/home/hatch/workspace/sanma-ai/bot/main.cpp:131), [sim/players.cpp:329](/home/hatch/workspace/sanma-ai/sim/players.cpp:329), [tools/agreement.cpp:268](/home/hatch/workspace/sanma-ai/tools/agreement.cpp:268), [tools/regret.cpp:154](/home/hatch/workspace/sanma-ai/tools/regret.cpp:154), [sim/engine.cpp:391](/home/hatch/workspace/sanma-ai/sim/engine.cpp:391)

**Verification.** I reviewed the source against all nine patch files and ran the existing binaries. Shanten passed 76 checks, score 96, EV 82, bot 33, and the focused simulator groups P–T passed all 35 checks. The full simulator suite was still running at the end of the review. The workspace had no Git metadata, so I could verify the files but could not verify commit ancestry. No files were modified.

---

## Verdicts (2026-12-08)

- **Finding 4 (ankan wait comparison incl. kan-consumed tile): NOT A BUG** —
  ruled by わたげ (「普通にツモればいいだけでは？」). Riichi-ankan legality
  in Majsoul is judged on shape waits; the kan-consumed tile appears on
  both sides of the comparison, and the hand simply keeps drawing and
  can tsumo its live wait. Exhaustive-draw tenpai is likewise a shape
  property (a wait with zero remaining copies still counts as tenpai).
  The EV layer accounts for remaining copies separately via its pool,
  so no overvaluation follows. Closed.

## Fix batch: bugs 9–14 (2026-12-08, post-trial verification)

Each remaining Codex finding was re-verified against the code
before fixing (protocol as for bugs 0–8: regression test first,
originals + one patch per bug under ~/workspace/sanma-ai-fixes/,
copies in docs/bugfixes/).

- **Finding A (heuristic-mode furiten ron) → bug 9: REAL, FIXED.**
  bot/main.cpp's heuristic ron response checked shape only;
  replaying the repo's own furiten stream in --heuristic mode
  returned hora on 1s (own river), while the EV bot passed.
  Fix: the same isFuriten(winningTiles(...)) gate the EV path
  uses; v0's shape-only yaku looseness otherwise untouched.
  Regression: bot_test scenario 18 (fails pre-fix, passes after;
  heuristic clean-ron control unaffected).

- **Finding B (no pass furiten in kan/nuki windows) → bug 10:
  REAL, FIXED.** collectNukiRon / collectChankan in sim/engine.cpp
  never marked furiten for decliners; only the dahai window did.
  Fix: both collectors now mirror the dahai window (decliners who
  could legally have ronned get riichiFuriten / tempFuriten);
  kan-window legality factored into kanRonLegal (kakan: evalWin
  with Sit::Chankan + ippatsu window; ankan: kokushi-only).
  Regression: test_sim group U — U(a) nuki window, U(b) kan
  window scenario tests (seed-searched: probe declines a legal
  window ron, attempts a later wait ron, must be refused). Both
  pass on the fixed engine; on the original engine group U
  produces no pass (the later ron is wrongly accepted, so the
  scenario never validates).

- **Finding C (stock players miss situational ron) → bug 11:
  REAL, FIXED.** ronWin (sim/players.cpp) checked scoreHand yaku
  only; the engine's evalWin accepts houtei/chankan-only wins via
  its fuForCompleteHand fallback. Fix: ronWinSituational mirrors
  the fallback; used by Heuristic/Ev/Random onDiscard when
  drawable == 0 (houtei) and by RandomPlayer::onKan for kakan
  (chankan). onNuki unchanged (engine uses Sit::None there).
  Regression: test_sim group V (View-level yaku-less complete
  hand) — V(a)–(e) pass post-fix; V(a), (c), (d), (e) fail on
  the original players.cpp, mid-wall control V(b) passes both
  ways.

- **Finding D (bot nukidora at wall end) → bug 12: REAL, FIXED.**
  Both bot nuki branches fired with wallLeft == 0, where no
  rinshan tile exists and the sim engine rejects the action.
  Reproduced with a scripted 55-draw stream (both modes replied
  nukidora on the haitei draw). Fix: both branches require
  wallLeft > 0. Regression: bot_test scenario 19 (fails pre-fix
  in both modes, passes after).

- **Finding E (tools use lround for the horizon) → bug 13: REAL,
  FIXED.** tools/agreement.cpp and tools/regret.cpp used
  (int)std::lround(remaining / 3.0); gameplay has used floor
  since bug 7. Both now use remaining / 3 with the [1, 12] clamp
  retained, and the doc/report strings say floor. Both tools
  rebuild clean under -Wall.

- **Finding F (stale furiten comment, bot/main.cpp) → bug 14:
  REAL, FIXED (comment only).** The makeEvCtx comment still
  described the pre-bug-1 per-tile ron suppression; rewritten to
  the whole-hand river-furiten semantics. engine/ev.h's copy was
  already correct. No behavior change (bot_test unchanged).

### Report-only items (verified, NOT fixed — need the developer's call)

- **Riichi-comparison furiten-flag encoding (bot/main.cpp ~331,
  sim/players.cpp ~405): REAL, as Codex described.** Both riichi
  comparisons encode the candidate hand's river furiten as the
  global EvContext.furiten bool instead of adding the candidate
  discard to hctx.ownDiscards. The immediate result is correct,
  but the EV lookahead (engine/ev.cpp:674-686, 1197) recomputes
  river furiten per lookahead state from ownDiscards: the frozen
  bool overstates furiten for a dama hand that later swaps to
  waits disjoint from the river, and understates it if the hand
  re-forms a wait on the candidate tile (absent from
  ownDiscards). Fixing changes evaluation behavior, so it is
  left to the developer / redesign stage.

- **Malformed-input phantom tiles (engine/shanten.cpp tileIndex,
  tools/calibrate.cpp wait-copy dump): REAL, robustness only.**
  tileIndex is a generic parser and accepts 2m-8m; the bot
  feeds mjai strings straight through it, so a malformed stream
  can put phantom tiles into the hand and reach hora on them
  (Codex reproduced hora on 2m). The EV pool / ukeire phantom
  guards do not cover hand state. Valid Majsoul streams never
  contain 2m-8m, so this is input validation, not a live
  correctness bug; calibrate's wait-copy dump likewise lacks a
  phantom filter but is unaffected on valid data. Not fixed.

- **Additional observation (found during bug-12 testing, not a
  Codex finding): bot riichi at the wall end.** With the bug-12
  guard, the haitei-draw scenario now ends in a `reach` reply in
  both bot modes; the sim engine requires drawable >= 3 for a
  riichi declaration, and the bot's riichi paths have no
  wallLeft guard at all (it could declare riichi at wallLeft
  1-2, which the sim forbids). Scenario 19's assertion was
  scoped to the bug-12 property (reply is not nukidora).
  Reported for the developer's call; not fixed.
