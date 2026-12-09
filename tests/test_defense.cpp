// Unit tests for the defense D1 phase-1 module (engine/defense.h):
// exact-safety determination and the PublicTracker window
// discipline (Codex audit B1/B2/B3/D for phase 1).
//
//   * exact safety = own-river genbutsu, or a tile the opponent
//     passed after their riichi acceptance; a nukied North is not
//     a discard and creates no safety.
//   * passes are recorded per eligible seat at window close: only
//     seats whose riichi was already accepted when the discard
//     opened, never the discarder, including tiles that could
//     never have been ronned.
//   * reach pairs with the seat's next dahai (declaration tile +
//     ordinal, the declaration discard included); acceptance is a
//     separate event; reach_accepted / dora never close a window;
//     a pass is never published between the two hora records of a
//     double ron.
//   * kan windows are deferred in phase 1: a kakan tile an
//     eligible riichi seat lets go by is NOT a recorded pass
//     (the conservative subset must never over-claim safety).

#include <cstdio>
#include <string>

#include "defense.h"

using namespace sanma;

static int g_pass = 0, g_fail = 0;
static void check(const char* name, bool ok) {
    if (ok) {
        ++g_pass;
        std::printf("PASS %s\n", name);
    } else {
        ++g_fail;
        std::printf("FAIL %s\n", name);
    }
}

// Tile indices used below: 0=1m, 9=1p, 13=5p, 18=1s, 27=E, 30=N.
static void testExactSafety() {
    SeatPublicInfo opp;
    check("safety: empty info is unsafe", !exactlySafeAgainst(opp, 9));
    opp.discardCounts[9] = 1;
    check("safety: own-river genbutsu", exactlySafeAgainst(opp, 9));
    check("safety: other tile still unsafe", !exactlySafeAgainst(opp, 18));

    SeatPublicInfo riichiOpp;
    riichiOpp.passedAfterRiichi[18] = true;
    check("safety: passed tile needs riichi",
          !exactlySafeAgainst(riichiOpp, 18));
    riichiOpp.riichi = true;
    check("safety: passed tile under riichi",
          exactlySafeAgainst(riichiOpp, 18));

    // A nukied North is exposed but is NOT a discard (developer
    // ruling 2026-12-08): it must not make North "safe".
    SeatPublicInfo nuker;
    nuker.nukiCount = 2;
    nuker.riichi = true;
    check("safety: nukied North is not genbutsu",
          !exactlySafeAgainst(nuker, kNorth));

    PublicInfo info;
    info.seats[1].discardCounts[13] = 2;
    info.seats[2].riichi = true;
    info.seats[2].passedAfterRiichi[13] = true;
    check("safety: against all opponents",
          exactlySafeAgainstAll(info, 0, 13));
    check("safety: against all fails on unsafe tile",
          !exactlySafeAgainstAll(info, 0, 0));
    check("safety: invalid tile", !exactlySafeAgainst(opp, -1) &&
          !exactlySafeAgainst(opp, kTileTypes));
}

static void testTrackerBasics() {
    PublicTracker tr;
    // Discard history persists when the tile is called away.
    tr.onDahai(0, 9);
    tr.onCall(1, true); // seat 1 pons it: window closes as passed
    check("tracker: called-away tile stays in history",
          tr.info().seats[0].discardCounts[9] == 1 &&
              tr.info().seats[0].dahaiCount == 1);
    check("tracker: meld counted for caller",
          tr.info().seats[1].meldCount == 1);

    // Declaration pairing: two plain discards, then reach + dahai
    // makes the declaration ordinal 3 (declaration discard counts).
    PublicTracker tr2;
    tr2.onDahai(0, 0);
    tr2.onTsumo(1);
    tr2.onDahai(0, 18);
    tr2.onTsumo(1);
    tr2.onReach(0);
    tr2.onDahai(0, 27);
    const SeatPublicInfo& s0 = tr2.info().seats[0];
    check("tracker: declaration tile paired", s0.riichiDeclTile == 27);
    check("tracker: declaration ordinal includes the discard",
          s0.riichiDeclOrdinal == 3);
    check("tracker: declared is not yet accepted",
          s0.riichiDeclared && !s0.riichi);
    tr2.onReachAccepted(0);
    check("tracker: acceptance is separate",
          tr2.info().seats[0].riichi);

    // Nukidora: counted, but creates no discard and no window.
    PublicTracker tr3;
    tr3.onNukidora(1);
    check("tracker: nuki counted, no discard",
          tr3.info().seats[1].nukiCount == 1 &&
              tr3.info().seats[1].dahaiCount == 0 &&
              tr3.info().seats[1].discardCounts[kNorth] == 0 &&
              !tr3.windowOpen());
}

static void testPassRecording() {
    // Seat 0 in accepted riichi; seat 1 discards 1p; the next draw
    // confirms the pass.
    PublicTracker tr;
    tr.onReach(0);
    tr.onDahai(0, 27);
    tr.onReachAccepted(0);
    tr.onDahai(1, 9);
    check("pass: not published while window open",
          !tr.info().seats[0].passedAfterRiichi[9]);
    tr.onTsumo(2);
    check("pass: published at window close",
          tr.info().seats[0].passedAfterRiichi[9]);
    check("pass: non-riichi seat not credited",
          !tr.info().seats[2].passedAfterRiichi[9]);

    // A discard made BEFORE the acceptance is not a pass, even
    // though it resolved while the seat was already heading to
    // riichi (eligibility freezes when the discard opens).
    PublicTracker pre;
    pre.onDahai(1, 9); // seat 1 discards before seat 0's riichi
    pre.onTsumo(0);
    pre.onReach(0);
    pre.onDahai(0, 27);
    pre.onReachAccepted(0);
    pre.onDahai(1, 18);
    pre.onTsumo(2);
    check("pass: pre-riichi discard not credited",
          !pre.info().seats[0].passedAfterRiichi[9]);
    check("pass: post-riichi discard credited",
          pre.info().seats[0].passedAfterRiichi[18]);

    // The declaration discard itself: seat 1 declares with 5p.
    // Seat 0's riichi predates it, so 5p is a pass for seat 0 once
    // the window resolves -- and reach_accepted (seat 1's) arriving
    // before the resolution must not publish it early.
    PublicTracker decl;
    decl.onReach(0);
    decl.onDahai(0, 27);
    decl.onReachAccepted(0);
    decl.onReach(1);
    decl.onDahai(1, 13);
    decl.onReachAccepted(1); // transparent event
    check("pass: reach_accepted does not close the window",
          decl.windowOpen() &&
              !decl.info().seats[0].passedAfterRiichi[13]);
    decl.onTsumo(2);
    check("pass: declaration discard credited after close",
          decl.info().seats[0].passedAfterRiichi[13]);

    // Same stream, but seat 0 rons the declaration discard: the
    // reach_accepted in between must not have published a pass.
    PublicTracker declRon;
    declRon.onReach(0);
    declRon.onDahai(0, 27);
    declRon.onReachAccepted(0);
    declRon.onReach(1);
    declRon.onDahai(1, 13);
    declRon.onReachAccepted(1);
    declRon.onHora(0, 1);
    check("pass: ron after reach_accepted publishes nothing",
          !declRon.info().seats[0].passedAfterRiichi[13] &&
              !declRon.windowOpen());

    // Double ron: the pass must never appear between the two hora
    // records, nor after them.
    PublicTracker dr;
    dr.onReach(0);
    dr.onDahai(0, 27);
    dr.onReachAccepted(0);
    dr.onDahai(1, 9);
    dr.onHora(2, 1);
    check("pass: nothing published at first hora of a double ron",
          !dr.info().seats[0].passedAfterRiichi[9]);
    dr.onHora(0, 1);
    check("pass: double ron publishes nothing",
          !dr.info().seats[0].passedAfterRiichi[9]);

    // The discarder's own post-riichi discard goes to their
    // history (genbutsu), never to their own passed set; another
    // riichi seat does gain it as a pass.
    PublicTracker own;
    own.onReach(0);
    own.onDahai(0, 27);
    own.onReachAccepted(0);
    own.onReach(1);
    own.onDahai(1, 18);
    own.onReachAccepted(1);
    own.onTsumo(2); // closes seat 1's declaration window
    own.onDahai(0, 9); // seat 0 discards after riichi
    own.onTsumo(1);
    check("pass: discarder excluded from own pass set",
          !own.info().seats[0].passedAfterRiichi[9] &&
              own.info().seats[0].discardCounts[9] == 1);
    check("pass: other riichi seat credited",
          own.info().seats[1].passedAfterRiichi[9]);

    // Kan / nuki windows are deferred in phase 1: a nukied North
    // never enters any passed set.
    PublicTracker nuki;
    nuki.onReach(0);
    nuki.onDahai(0, 27);
    nuki.onReachAccepted(0);
    nuki.onTsumo(1);
    nuki.onNukidora(1);
    check("pass: nuki window not recorded (phase 1)",
          !nuki.info().seats[0].passedAfterRiichi[kNorth]);

    // The final discard of a kyoku: the pass lands at kyoku end.
    PublicTracker last;
    last.onReach(0);
    last.onDahai(0, 27);
    last.onReachAccepted(0);
    last.onDahai(1, 9);
    last.onKyokuEnd();
    check("pass: final discard credited at kyoku end",
          last.info().seats[0].passedAfterRiichi[9]);

    // Reset clears everything, including an open window.
    PublicTracker rs;
    rs.onReach(0);
    rs.onDahai(0, 27);
    rs.resetKyoku();
    check("tracker: reset clears state",
          rs.info() == PublicInfo{} && !rs.windowOpen());
}

// Kakan exclusion (Codex verify must-fix 1): with an eligible
// riichi seat present, a kakan window must NOT record a pass for
// the exposed tile. Kan ron windows are deferred in phase 1, so
// the tile a riichi seat lets go by on a kakan never enters its
// passed set -- while ordinary dahai passes keep recording.
static void testKakanExclusion() {
    PublicTracker tr;
    // Seat 1 pons seat 2's 5p, so it holds a pon it can convert.
    tr.onDahai(2, 13);
    tr.onCall(1, true);
    // Seat 0 declares and is accepted.
    tr.onReach(0);
    tr.onDahai(0, 27);
    tr.onReachAccepted(0);
    // Seat 1 draws and declares kakan on 5p (the tracker's kakan
    // path is onCall(actor, false), as the bot forwards it). Seat
    // 0, in accepted riichi, does not ron the exposed tile.
    tr.onTsumo(1);
    tr.onCall(1, false);
    check("kakan: exposed tile not recorded as a pass",
          !tr.info().seats[0].passedAfterRiichi[13]);
    check("kakan: exposed tile not exactly safe vs riichi seat",
          !exactlySafeAgainst(tr.info().seats[0], 13));
    check("kakan: meld count unchanged (pon converted, none added)",
          tr.info().seats[1].meldCount == 1);
    // Control: an ordinary dahai pass still records afterwards.
    tr.onTsumo(2);
    tr.onDahai(2, 18);
    tr.onTsumo(0);
    check("kakan: later dahai pass still recorded",
          tr.info().seats[0].passedAfterRiichi[18]);
    check("kakan: control tile exactly safe via pass set",
          exactlySafeAgainst(tr.info().seats[0], 18));
}

int main() {
    testExactSafety();
    testTrackerBasics();
    testPassRecording();
    testKakanExclusion();
    std::printf("test_defense: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
