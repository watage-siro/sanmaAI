#include "defense.h"

#include <algorithm>
#include <cmath>

namespace sanma {

namespace {

double sigmoid(double z) { return 1.0 / (1.0 + std::exp(-z)); }

// Dora tile for an indicator tile (mirrors score.cpp's doraTile,
// incl. the sanma manzu 1m <-> 9m cycle).
int doraTileFromIndicator(int ind) {
    if (ind < 27) {
        const int suit = ind / 9, num = ind % 9;
        if (suit == 0 && num == 0) return 8; // 1m -> 9m
        return suit * 9 + (num + 1) % 9;
    }
    if (ind < 31) return 27 + (ind - 27 + 1) % 4;
    return 31 + (ind - 31 + 1) % 3;
}

int rdBand(int remainingDraws) {
    return remainingDraws >= 28 ? 0 : (remainingDraws >= 14 ? 1 : 2);
}

} // namespace

TileDangerFeatures dangerFeatures(const Counts& pub,
                                  const Counts& ownHand,
                                  const SeatPublicInfo& opp,
                                  int tileType) {
    TileDangerFeatures f;
    if (tileType < 0 || tileType >= kTileTypes) return f;
    auto unseenOf = [&](int t) { return 4 - pub[t] - ownHand[t]; };
    f.unseen = unseenOf(tileType);

    const int suit = tileType / 9, rank = tileType % 9 + 1;
    if (tileType >= 27)
        f.tileClass = 0;
    else if (rank == 1 || rank == 9)
        f.tileClass = 1;
    else if (rank == 2 || rank == 8)
        f.tileClass = 2;
    else
        f.tileClass = 3;

    // Suji: partners t-3 / t+3 in the pinzu/souzu suits (manzu
    // has no sequences in sanma). A partner in the opponent's own
    // discard history kills that ryanmen channel by furiten.
    if (suit == 1 || suit == 2) {
        int partners = 0, covered = 0;
        if (rank >= 4) {
            ++partners;
            if (opp.discardCounts[tileType - 3] > 0) ++covered;
        }
        if (rank <= 6) {
            ++partners;
            if (opp.discardCounts[tileType + 3] > 0) ++covered;
        }
        f.sujiPartners = partners;
        f.sujiCovered = covered;
        f.sujiClass = covered == 0 ? 0 : (covered == partners ? 2 : 1);
    }

    // Kabe: the ryanmen/penchan shapes that could win on this
    // tile. A shape is blocked when a component has no unseen
    // copy, one-chance when its scarcer component has exactly
    // one, open otherwise; the class is the best shape's state.
    if (suit == 1 || suit == 2) {
        int best = 2;
        bool any = false;
        if (rank >= 3) {
            any = true;
            const int u = std::min(unseenOf(tileType - 2),
                                   unseenOf(tileType - 1));
            best = std::min(best, u == 0 ? 2 : (u == 1 ? 1 : 0));
        }
        if (rank <= 7) {
            any = true;
            const int u = std::min(unseenOf(tileType + 1),
                                   unseenOf(tileType + 2));
            best = std::min(best, u == 0 ? 2 : (u == 1 ? 1 : 0));
        }
        f.kabeClass = any ? best : 2;
    } else {
        f.kabeClass = 2;
    }
    return f;
}

double tenpaiProb(const SeatPublicInfo& opp, int remainingDraws,
                  int oppDraws) {
    if (opp.riichi) return 1.0;
    switch (kDefenseModelKind) {
    case DefenseModelKind::FittedLogistic: {
        const double x[4] = {1.0, remainingDraws / 55.0,
                             oppDraws / 19.0,
                             static_cast<double>(opp.meldCount)};
        double z = 0.0;
        for (int i = 0; i < 4; ++i) z += kDefensePiWeights[i] * x[i];
        return sigmoid(z);
    }
    case DefenseModelKind::BaselineB: {
        const int mc = std::min(opp.meldCount, 2);
        return kDefenseBaselineBPi[mc][rdBand(remainingDraws)];
    }
    case DefenseModelKind::BaselineA:
        return 1.0; // product form: r carries the flat rate
    }
    return 1.0;
}

double ronProbGivenTenpai(const TileDangerFeatures& f) {
    switch (kDefenseModelKind) {
    case DefenseModelKind::FittedLogistic: {
        const double x[9] = {
            1.0,
            f.sujiClass == 1 ? 1.0 : 0.0,
            f.sujiClass == 2 ? 1.0 : 0.0,
            f.kabeClass == 1 ? 1.0 : 0.0,
            f.kabeClass == 2 ? 1.0 : 0.0,
            static_cast<double>(f.unseen),
            f.tileClass == 1 ? 1.0 : 0.0,
            f.tileClass == 2 ? 1.0 : 0.0,
            f.tileClass == 3 ? 1.0 : 0.0,
        };
        double z = 0.0;
        for (int i = 0; i < 9; ++i) z += kDefenseRWeights[i] * x[i];
        return sigmoid(z);
    }
    case DefenseModelKind::BaselineB:
        return kDefenseBaselineBR[f.sujiClass];
    case DefenseModelKind::BaselineA:
        return kDefenseBaselineAC;
    }
    return 0.0;
}

double dealInProb(const SeatPublicInfo& opp, const Counts& pub,
                  const Counts& ownHand, int remainingDraws,
                  int oppDraws, int tileType) {
    if (exactlySafeAgainst(opp, tileType)) return 0.0;
    const TileDangerFeatures f =
        dangerFeatures(pub, ownHand, opp, tileType);
    return tenpaiProb(opp, remainingDraws, oppDraws) *
           ronProbGivenTenpai(f);
}

int publicDoraCount(const Counts& pub,
                    const std::vector<int>& indicators,
                    int totalNuki) {
    bool isDora[kTileTypes] = {};
    for (int ind : indicators)
        if (ind >= 0 && ind < kTileTypes)
            isDora[doraTileFromIndicator(ind)] = true;
    int n = totalNuki;
    for (int t = 0; t < kTileTypes; ++t)
        if (isDora[t]) n += pub[t];
    return n;
}

double expectedRonPayment(bool oppIsDealer, int oppState,
                          int publicDoraBand, int honba) {
    const int band = std::clamp(publicDoraBand, 0, 2);
    const int state = std::clamp(oppState, 0, 2);
    return kDefensePaymentBase[oppIsDealer ? 1 : 0][state][band] +
           200.0 * honba;
}

int paymentStateOf(const SeatPublicInfo& opp) {
    if (opp.riichi) return 2;
    return opp.openMeldCount > 0 ? 1 : 0;
}

void PublicTracker::onDahai(int seat, int tileType) {
    if (seat < 0 || seat >= 3 || tileType < 0 || tileType >= kTileTypes)
        return;
    // A new dahai cannot open while the previous window is still
    // unresolved in a valid stream (the next draw or a call closes
    // it first); close defensively so a malformed stream cannot
    // leak a stale window into the new one.
    closeWindow(false);

    SeatPublicInfo& s = info_.seats[seat];
    s.discardCounts[tileType]++;
    s.dahaiCount++;
    if (reachPending_[seat]) {
        // Pair the reach with this dahai: it is the declaration
        // discard. The ordinal includes the declaration discard
        // itself (dahaiCount was just incremented).
        reachPending_[seat] = false;
        s.riichiDeclared = true;
        s.riichiDeclTile = tileType;
        s.riichiDeclOrdinal = s.dahaiCount;
    }

    // Open the ron window for this discard. Eligible pass
    // observers are frozen NOW: every other seat whose riichi is
    // already accepted at this moment (Codex B1). The discarder
    // never observes their own discard (it is already in their
    // discard history), and a seat whose riichi is accepted only
    // later does not retroactively gain this pass.
    pendingSeat_ = seat;
    pendingTile_ = tileType;
    for (int q = 0; q < 3; ++q)
        pendingEligible_[q] = (q != seat) && info_.seats[q].riichi;
}

} // namespace sanma
