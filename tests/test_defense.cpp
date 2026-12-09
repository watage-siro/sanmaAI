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

#include <cmath>
#include <cstdio>
#include <string>

#include "defense.h"
#include "defense_model_fixtures.h"
#include "defense_payment_fixtures.h"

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
    tr.onCall(1, CallKind::Open); // seat 1 pons it: window closes
    check("tracker: called-away tile stays in history",
          tr.info().seats[0].discardCounts[9] == 1 &&
              tr.info().seats[0].dahaiCount == 1);
    check("tracker: meld counted for caller",
          tr.info().seats[1].meldCount == 1 &&
              tr.info().seats[1].openMeldCount == 1);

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

// Phase 4.1a supply: per-seat draw counts with the labeler's
// SeatSt::draws semantics -- one per tsumo event for the seat,
// rinshan draws (after kan / nukidora) included, since they are
// tsumo events in the stream. Draws are NOT discards: a kan or
// nuki adds a draw without a dahai, and a pon turn adds a dahai
// without a draw.
static void testTrackerDraws() {
    PublicTracker tr;
    tr.onTsumo(0);
    tr.onDahai(0, 9);
    tr.onTsumo(1);
    tr.onDahai(1, 18);
    tr.onTsumo(2);
    tr.onDahai(2, 27);
    tr.onTsumo(0);
    tr.onDahai(0, 10);
    check("draws: one per tsumo event",
          tr.info().seats[0].draws == 2 &&
              tr.info().seats[1].draws == 1 &&
              tr.info().seats[2].draws == 1);
    // Rinshan after an ankan: the kan itself is not a draw, the
    // replacement tsumo is.
    tr.onCall(1, CallKind::Ankan);
    check("draws: kan itself is not a draw",
          tr.info().seats[1].draws == 1);
    tr.onTsumo(1);
    check("draws: rinshan after kan counts",
          tr.info().seats[1].draws == 2);
    // Rinshan after nukidora: same.
    tr.onNukidora(2);
    tr.onTsumo(2);
    check("draws: rinshan after nuki counts",
          tr.info().seats[2].draws == 2);
    // Out-of-range seats never count (and never crash).
    tr.onTsumo(-1);
    tr.onTsumo(3);
    check("draws: invalid seat ignored",
          tr.info().seats[0].draws == 2 &&
              tr.info().seats[1].draws == 2 &&
              tr.info().seats[2].draws == 2);
    // Draws and discards are independent counters.
    check("draws: distinct from dahaiCount",
          tr.info().seats[0].dahaiCount == 2 &&
              tr.info().seats[1].dahaiCount == 1);
    tr.resetKyoku();
    check("draws: reset clears counts",
          tr.info().seats[0].draws == 0 &&
              tr.info().seats[1].draws == 0 &&
              tr.info().seats[2].draws == 0);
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
    tr.onCall(1, CallKind::Open);
    // Seat 0 declares and is accepted.
    tr.onReach(0);
    tr.onDahai(0, 27);
    tr.onReachAccepted(0);
    // Seat 1 draws and declares kakan on 5p (the tracker's kakan
    // path is onCall(actor, CallKind::Kakan), as the bot forwards
    // it). Seat 0, in accepted riichi, does not ron the exposed
    // tile.
    tr.onTsumo(1);
    tr.onCall(1, CallKind::Kakan);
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

// ---- phase 3: fitted danger / payment model --------------------

static void testModelStructural() {
    SeatPublicInfo opp;
    Counts pub{}, own{};
    // Riichi accepted -> tenpai probability exactly 1.
    opp.riichi = true;
    check("model: riichi tenpaiProb == 1", tenpaiProb(opp, 30, 9) == 1.0);
    opp.riichi = false;
    // Genbutsu -> deal-in probability exactly 0.
    opp.discardCounts[13] = 2;
    check("model: genbutsu dealInProb == 0",
          dealInProb(opp, pub, own, 30, 9, 13) == 0.0);
    // Passed after riichi -> exactly 0 as well.
    SeatPublicInfo opp2;
    opp2.riichi = true;
    opp2.passedAfterRiichi[18] = true;
    check("model: passed tile dealInProb == 0",
          dealInProb(opp2, pub, own, 30, 9, 18) == 0.0);
    // A non-safe tile has a strictly positive probability.
    check("model: non-safe tile dealInProb > 0",
          dealInProb(opp2, pub, own, 30, 9, 13) > 0.0);
    // More melds / fewer remaining draws raise the tenpai prior.
    SeatPublicInfo a, b;
    b.meldCount = 2;
    check("model: melds raise tenpaiProb",
          tenpaiProb(b, 30, 9) > tenpaiProb(a, 30, 9));
    check("model: fewer draws left raises tenpaiProb",
          tenpaiProb(a, 10, 9) > tenpaiProb(a, 45, 9));
}

static void testModelMonotonicity() {
    // r must be non-decreasing in the unseen copy count when
    // every other feature is held fixed (structure requirement).
    TileDangerFeatures f;
    f.tileClass = 3; // middle
    f.sujiClass = 0;
    f.kabeClass = 0;
    double prev = -1.0;
    bool mono = true;
    for (int u = 0; u <= 4; ++u) {
        f.unseen = u;
        const double r = ronProbGivenTenpai(f);
        if (r < prev - 1e-12) mono = false;
        prev = r;
    }
    check("model: r non-decreasing in unseen (middle/open)", mono);
    // Same through the full feature path: hold pub/own fixed and
    // move copies of the candidate between the wall and public.
    SeatPublicInfo opp;
    Counts pub{}, own{};
    own[13] = 1; // we hold one 5p; unseen = 3 - pub[13]
    prev = -1.0;
    mono = true;
    for (int pubCopies = 3; pubCopies >= 0; --pubCopies) {
        pub[13] = pubCopies; // unseen rises 0 -> 3
        const TileDangerFeatures g = dangerFeatures(pub, own, opp, 13);
        const double r = ronProbGivenTenpai(g);
        if (r < prev - 1e-12) mono = false;
        prev = r;
    }
    check("model: r non-decreasing in unseen (end-to-end)", mono);
    // Suji full is never more dangerous than suji none, and a
    // blocked shape never more dangerous than an open one.
    TileDangerFeatures s0, s2 = s0, k0, k2;
    s0.tileClass = 3; s2 = s0; k0 = s0; k2 = s0;
    s2.sujiClass = 2;
    k2.kabeClass = 2;
    check("model: suji full <= suji none",
          ronProbGivenTenpai(s2) <= ronProbGivenTenpai(s0) + 1e-12);
    check("model: kabe blocked <= kabe open",
          ronProbGivenTenpai(k2) <= ronProbGivenTenpai(k0) + 1e-12);
}

static void testPayment() {
    // Table + honba charge (200 per honba), kyotaku excluded.
    const double base = kDefensePaymentBase[1][2][2];
    check("payment: honba adds 200 each",
          std::fabs(expectedRonPayment(true, 2, 2, 3)
                    - (base + 600.0)) < 1e-9);
    check("payment: band clamps to 2+",
          expectedRonPayment(false, 0, 9, 0)
              == expectedRonPayment(false, 0, 2, 0));
    check("payment: dealer riichi exceeds child dama",
          expectedRonPayment(true, 2, 2, 0)
              > expectedRonPayment(false, 0, 2, 0));
    // Public dora: indicator W (29) makes North (30) dora; two
    // nukied Norths are public AND each is also a flat nukidora:
    // 2 (dora copies) + 2 (flat) = 4.
    Counts pub{};
    pub[30] = 2;
    check("payment: nukied North stacks under W indicator",
          publicDoraCount(pub, {29}, 2) == 4);
    check("payment: no indicator, nukidora flat only",
          publicDoraCount(pub, {}, 2) == 2);
    pub[13] = 3; // 5p is not dora under a W indicator
    check("payment: non-dora public tiles ignored",
          publicDoraCount(pub, {29}, 2) == 4);
}

// Payment-state classification (phase-3 closure, audit fix 6):
// the state comes from riichi first, then TRUE openness -- an
// ankan-only hand is menzen (dama bucket), a pon opens, kakan
// changes nothing, nukidora never opens.
static void testPaymentState() {
    PublicTracker tr;
    // Ankan only: meld for progression, hand still closed.
    tr.onCall(1, CallKind::Ankan);
    check("state: ankan counts as a meld",
          tr.info().seats[1].meldCount == 1);
    check("state: ankan does not open",
          tr.info().seats[1].openMeldCount == 0);
    check("state: ankan-only hand is dama",
          paymentStateOf(tr.info().seats[1]) == 0);
    // A second ankan changes nothing either.
    tr.onCall(1, CallKind::Ankan);
    check("state: two ankans still dama",
          tr.info().seats[1].meldCount == 2 &&
              paymentStateOf(tr.info().seats[1]) == 0);
    // Pon opens.
    tr.onCall(2, CallKind::Open);
    check("state: pon opens the hand",
          tr.info().seats[2].openMeldCount == 1 &&
              paymentStateOf(tr.info().seats[2]) == 1);
    // Kakan converts the pon: counts and openness unchanged.
    tr.onCall(2, CallKind::Kakan);
    check("state: kakan changes no counts",
          tr.info().seats[2].meldCount == 1 &&
              tr.info().seats[2].openMeldCount == 1);
    check("state: kakan keeps the hand open",
          paymentStateOf(tr.info().seats[2]) == 1);
    // Nukidora never opens and is not a meld.
    PublicTracker nk;
    nk.onNukidora(0);
    check("state: nuki is neither meld nor open",
          nk.info().seats[0].meldCount == 0 &&
              nk.info().seats[0].openMeldCount == 0 &&
              paymentStateOf(nk.info().seats[0]) == 0);
    // Riichi dominates: state 2 even for a closed hand, and even
    // for an open one (riichi is checked first).
    SeatPublicInfo closed;
    closed.riichi = true;
    check("state: riichi closed hand is state 2",
          paymentStateOf(closed) == 2);
    SeatPublicInfo openRiichi;
    openRiichi.riichi = true;
    openRiichi.openMeldCount = 1;
    openRiichi.meldCount = 1;
    check("state: riichi beats open", paymentStateOf(openRiichi) == 2);
}

// Nukidora must not leak into the tenpai model (audit fix 6 /
// GPT 2.2): pi reads meldCount, never nukiCount, so two public
// states differing only in nukidora give identical pi and p.
static void testNukiNotInPi() {
    SeatPublicInfo a, b;
    b.nukiCount = 3;
    Counts pub{}, own{};
    check("model: nuki does not change tenpaiProb",
          tenpaiProb(a, 30, 9) == tenpaiProb(b, 30, 9));
    check("model: nuki does not change dealInProb",
          dealInProb(a, pub, own, 30, 9, 13)
              == dealInProb(b, pub, own, 30, 9, 13));
}

static void testModelFixtures() {
    int bad = 0, badFinite = 0;
    for (const auto& fx : kDefenseFixtures) {
        SeatPublicInfo opp;
        opp.discardCounts = fx.oppRiver;
        opp.riichi = fx.oppRiichi;
        opp.meldCount = fx.oppMelds;
        for (int t = 0; t < kTileTypes; ++t)
            if (fx.oppPassed[t]) opp.passedAfterRiichi[t] = true;
        Counts pub = fx.pub, own = fx.own;
        const double pi = tenpaiProb(opp, fx.remainingDraws,
                                     fx.oppDraws);
        const TileDangerFeatures f =
            dangerFeatures(pub, own, opp, fx.tile);
        const double r = ronProbGivenTenpai(f);
        const double p = dealInProb(opp, pub, own, fx.remainingDraws,
                                    fx.oppDraws, fx.tile);
        // Finiteness / range are asserted explicitly: a NaN would
        // silently PASS the tolerance comparison below (every
        // comparison with NaN is false), so it must fail here
        // (audit fix 8).
        for (double v : {pi, r, p})
            if (!std::isfinite(v) || v < 0.0 || v > 1.0) ++badFinite;
        if (std::fabs(pi - fx.pi) > 1e-6
            || std::fabs(r - fx.r) > 1e-6
            || std::fabs(p - fx.p) > 1e-6)
            ++bad;
    }
    check("model: fixture outputs finite and within [0,1]",
          badFinite == 0);
    check("model: C++ matches Python on generated fixtures", bad == 0);
}

// Closure-2 (GPT reaudit 7.3): the C++ inference path over
// the payment table -- state/band indexing plus the honba
// addition -- against Python-predicted values emitted from
// the fit's table object (NOT read back from the generated
// C++ header, so this is not the header checking itself).
static void testPaymentFixtures() {
    int bad = 0;
    for (const auto& fx : kDefensePaymentFixtures) {
        const double got = expectedRonPayment(fx.dealer, fx.state,
                                              fx.band, fx.honba);
        if (!std::isfinite(got)
            || std::fabs(got - fx.expected) > 1e-9)
            ++bad;
    }
    check("payment: C++ matches Python on the fixture grid",
          bad == 0);
}

int main() {
    testExactSafety();
    testTrackerBasics();
    testTrackerDraws();
    testPassRecording();
    testKakanExclusion();
    testModelStructural();
    testModelMonotonicity();
    testPayment();
    testPaymentState();
    testNukiNotInPi();
    testModelFixtures();
    testPaymentFixtures();
    std::printf("test_defense: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
