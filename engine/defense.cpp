#include "defense.h"

namespace sanma {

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
