#pragma once

// Defense D1, phase 1 (docs/defense-v0-plan-2026-12-08.md, spec
// V0.1): shared public-information state and exact-safety
// determination. This module is NOT consulted by any decision yet;
// it exists so the simulator, the bot and offline tools all track
// the same public facts in the same shape (spec section 6), and so
// later phases can price discard risk on top of it.
//
// Tracked per seat, all of it public information:
//   * the full discard history by tile type, INCLUDING tiles that
//     were later called away (pon / daiminkan remove a tile from
//     the river, never from the history), and the discard count;
//   * riichi state: the declaration discard (tile type and the
//     seat's own discard ordinal of that discard, 1-based) and
//     whether the riichi has been ACCEPTED. Declaration metadata
//     and acceptance are tracked separately on purpose (Codex
//     audit D): acceptance is only decided once the declaration
//     discard's ron window resolves -- the simulator defers the
//     deposit, the riichi flag and the reach_accepted event to
//     that point (Majsoul order; GPT audit P1-01), and a stream
//     consumer likewise only learns acceptance at the
//     reach_accepted event itself. Pass eligibility keys on
//     acceptance, never on declaration alone.
//   * the set of tile types that PASSED this seat after its riichi
//     acceptance: discards by other seats that resolved with no
//     ron while this seat's riichi was already accepted (Codex
//     audit B1). Recorded for every eligible seat at every
//     resolved no-ron dahai window -- including tiles the seat
//     could never have ronned -- because the public fact "this
//     seat let the tile go by after riichi" holds regardless.
//     Kan and nukidora ron windows are NOT recorded in phase 1
//     (known approximation, plan section 4 phase 1); only dahai
//     windows feed the set.
//   * nukidora count and meld count. A nukied North is exposed
//     information but is NOT a discard: it never enters the
//     discard history and never creates safety (developer ruling
//     2026-12-08: nuking North does not cause furiten).
//
// Exact safety (the part of defense that is rules, not estimates):
// a tile type is exactly safe against an opponent when it is in
// that opponent's own discard history (their furiten covers every
// wait), or when the opponent is in accepted riichi and the type
// is in their passed-after-riichi set (they let it go by, so they
// are riichi-furiten on it for the rest of the kyoku).

#include <array>
#include <vector>

#include "defense_params.h"
#include "shanten.h"

namespace sanma {

struct SeatPublicInfo {
    Counts discardCounts{}; // full history, called-away tiles included
    int dahaiCount = 0;
    // Tsumo-event count this kyoku, rinshan draws included --
    // the phase-2 labeler's SeatSt::draws semantics (one per
    // tsumo event for this seat; kan / nuki replacement draws
    // are tsumo events in the stream, so they count). Added in
    // phase 4.1a as state recording only (contract section
    // 5.3-1): the phase-3 pi model consumes it as oppDraws.
    // dahaiCount is NOT a substitute (kans/nuki add draws
    // without discards; pon turns add discards without draws).
    int draws = 0;
    bool riichiDeclared = false; // reach seen, paired with its dahai
    bool riichi = false;         // riichi accepted
    int riichiDeclTile = -1;     // tile type of the declaration discard
    int riichiDeclOrdinal = -1;  // own discard ordinal of that discard
    std::array<bool, kTileTypes> passedAfterRiichi{};
    int nukiCount = 0;
    int meldCount = 0;
    // Melds that OPEN the hand (pon / chi / daiminkan). Ankan
    // adds to meldCount but not here; kakan converts an existing
    // pon and adds to neither. Nukidora is not a meld at all.
    // Payment state (dama vs open) is decided by this count, not
    // by meldCount (phase-3 closure, audit fix: an ankan-only
    // hand is still menzen).
    int openMeldCount = 0;

    bool operator==(const SeatPublicInfo& o) const {
        return discardCounts == o.discardCounts &&
               dahaiCount == o.dahaiCount && draws == o.draws &&
               riichiDeclared == o.riichiDeclared && riichi == o.riichi &&
               riichiDeclTile == o.riichiDeclTile &&
               riichiDeclOrdinal == o.riichiDeclOrdinal &&
               passedAfterRiichi == o.passedAfterRiichi &&
               nukiCount == o.nukiCount && meldCount == o.meldCount &&
               openMeldCount == o.openMeldCount;
    }
    bool operator!=(const SeatPublicInfo& o) const { return !(*this == o); }
};

struct PublicInfo {
    std::array<SeatPublicInfo, 3> seats{};

    void resetKyoku() { *this = PublicInfo{}; }
    bool operator==(const PublicInfo& o) const { return seats == o.seats; }
    bool operator!=(const PublicInfo& o) const { return !(*this == o); }
};

// Exact safety of discarding `tileType` against one opponent.
inline bool exactlySafeAgainst(const SeatPublicInfo& opp, int tileType) {
    if (tileType < 0 || tileType >= kTileTypes) return false;
    if (opp.discardCounts[tileType] > 0) return true; // own-river genbutsu
    return opp.riichi && opp.passedAfterRiichi[tileType];
}

// Exact safety against every opponent of `self`.
inline bool exactlySafeAgainstAll(const PublicInfo& info, int self,
                                  int tileType) {
    for (int p = 0; p < 3; ++p) {
        if (p == self) continue;
        if (!exactlySafeAgainst(info.seats[p], tileType)) return false;
    }
    return true;
}

// ----------------------------------------------------------------
// Defense D1, phase 3 (plan section 4 phase 3; spec sections 3-4):
// the fitted danger / payment model. NOT wired into any decision
// yet (phase 4 does V = A - L); this is the shared evaluation
// implementation the bot, the simulator and the tools all call.
//
//   p_i(t) = pi_i * r_i(t)          (deal-in probability)
//   L(t)   = sum_i p_i(t) * C_i     (expected loss; phase 4 sums)
//
// pi is the opponent's tenpai probability (exactly 1 once their
// riichi is accepted -- structural). r is the legal-ron
// probability given tenpai. Pairs that are exactly safe (above)
// are structural zeros: dealInProb returns 0 before any model
// call, and the fitted r never sees them. Feature definitions
// mirror tools/fit_defense.py exactly; the generated fixtures in
// tests/defense_model_fixtures.h pin the agreement.
//
// Inputs the caller supplies (all public information):
//   pub      -- count of every publicly known tile by type:
//               all seats' discard histories (called-away tiles
//               included), all meld tiles, dora indicators, and
//               nukied Norths. Same definition as the phase-2
//               labeler's pubCounts.
//   ownHand  -- the discarder's closed-hand counts by type.
//   unseen(t) = 4 - pub[t] - ownHand[t] under this definition.
// ----------------------------------------------------------------

struct TileDangerFeatures {
    int tileClass = 0;   // 0 honor, 1 terminal, 2 near, 3 middle
    int sujiCovered = 0; // suji partners of t in the opp's river
    int sujiPartners = 0;
    int sujiClass = 0;   // 0 none, 1 partial, 2 full
    int kabeClass = 0;   // 0 open, 1 one-chance, 2 no-chance/none
    int unseen = 0;      // unseen copies of the candidate type
};

// Suji / kabe / unseen features of discarding `tileType` against
// one opponent, from public information.
TileDangerFeatures dangerFeatures(const Counts& pub,
                                  const Counts& ownHand,
                                  const SeatPublicInfo& opp,
                                  int tileType);

// Opponent tenpai probability. opp.riichi (accepted) -> exactly
// 1. Under DefenseModelKind::BaselineA this returns 1 and
// ronProbGivenTenpai returns the baseline constant, so the
// product form still yields the baseline's flat rate.
double tenpaiProb(const SeatPublicInfo& opp, int remainingDraws,
                  int oppDraws);

// Legal-ron probability given the opponent is tenpai, for a tile
// with the given features. The caller must not use this for
// exactly-safe tiles (dealInProb handles the structural zero).
double ronProbGivenTenpai(const TileDangerFeatures& f);

// Full deal-in probability of discarding `tileType` against one
// opponent: 0 when exactly safe, else tenpaiProb * r.
double dealInProb(const SeatPublicInfo& opp, const Counts& pub,
                  const Counts& ownHand, int remainingDraws,
                  int oppDraws, int tileType);

// Public dora count for the payment buckets: copies of dora
// types among public tiles (indicators define the dora types),
// plus one per nukied North across all seats (a nukied North
// under a North-pointing indicator therefore counts twice,
// matching the scoring rule). Band at use: 0 / 1 / 2+.
int publicDoraCount(const Counts& pub,
                    const std::vector<int>& indicators,
                    int totalNuki);

// Expected payment when the opponent legally rons: bucket mean
// (dealer/child x riichi/open/dama x dora band) plus the honba
// charge of 200 per honba (spec section 4: kyotaku excluded,
// honba included). oppState: 0 dama (closed, no riichi),
// 1 open (melds, no riichi), 2 riichi. Use paymentStateOf()
// to derive oppState from a SeatPublicInfo.
double expectedRonPayment(bool oppIsDealer, int oppState,
                          int publicDoraBand, int honba);

// The payment state of an opponent, from public information:
// 2 if riichi is accepted; else 1 if the hand is open (any pon /
// chi / daiminkan -- ankan does NOT open, kakan keeps the pon's
// openness, nukidora never opens); else 0 (dama / menzen).
// Mirrors opp_state() in tools/fit_defense.py.
int paymentStateOf(const SeatPublicInfo& opp);

// Event-driven tracker over a public mjai-style event stream.
// Both the bot (live batches) and offline tools feed the same
// event sequence through this class, so the tracked state cannot
// drift between implementations. The simulator keeps its own
// authoritative state instead (it knows outcomes directly); the
// parity fixtures cross-check the two.
//
// Window discipline (Codex audit B1/B2): a dahai opens a ron
// window. The pass is published only when the window RESOLVES:
//   * a hora whose target is the discarder closes it as ronned
//     (nothing is published -- in particular, never between the
//     two hora records of a double ron);
//   * reach_accepted and dora events are transparent: they can
//     precede the ron in the stream and must not close the window;
//   * any other following event (next tsumo, a call, the next
//     dahai, a kyoku-end event via onKyokuEnd) closes it as
//     passed, crediting the tile type to every seat whose riichi
//     was already accepted when the discard opened.
// A batch boundary is not an event: feeding the same stream in
// any number of chunks yields the same state.

// The kind of a call, for meld/open bookkeeping in onCall().
enum class CallKind { Open, Ankan, Kakan };

class PublicTracker {
public:
    void resetKyoku() {
        info_.resetKyoku();
        pendingSeat_ = -1;
        pendingTile_ = -1;
        pendingEligible_.fill(false);
        reachPending_.fill(false);
    }

    // reach: pairs with this seat's NEXT dahai (its declaration
    // discard). Acceptance is a separate event (onReachAccepted).
    void onReach(int seat) {
        if (seat < 0 || seat >= 3) return;
        reachPending_[seat] = true;
    }
    void onReachAccepted(int seat) {
        if (seat < 0 || seat >= 3) return;
        info_.seats[seat].riichi = true;
    }

    void onDahai(int seat, int tileType);
    void onTsumo(int seat) {
        closeWindow(false);
        // Every tsumo event counts for its seat, rinshan draws
        // included (they are tsumo events in the stream) --
        // labeler SeatSt::draws semantics (phase 4.1a).
        if (seat >= 0 && seat < 3) info_.seats[seat].draws++;
    }
    // A call by `seat`: confirms the pending discard passed.
    //   Open  = pon / chi / daiminkan: meldCount and
    //           openMeldCount both increase.
    //   Ankan = closed kan: meldCount increases, the hand stays
    //           closed (openMeldCount unchanged).
    //   Kakan = added kan: converts an existing pon, so neither
    //           count changes (the pon already opened the hand).
    void onCall(int seat, CallKind kind) {
        closeWindow(false);
        if (seat < 0 || seat >= 3) return;
        if (kind == CallKind::Open) {
            info_.seats[seat].meldCount++;
            info_.seats[seat].openMeldCount++;
        } else if (kind == CallKind::Ankan) {
            info_.seats[seat].meldCount++;
        }
    }
    // A nukied North can be ronned, but that window is deferred in
    // phase 1: no window is opened for it. The nuki itself is a
    // continuation of the actor's turn, so it also confirms any
    // pending dahai window as passed (in practice that window was
    // already closed by the actor's tsumo).
    void onNukidora(int seat) {
        closeWindow(false);
        if (seat >= 0 && seat < 3) info_.seats[seat].nukiCount++;
    }
    void onHora(int actor, int target) {
        (void)actor;
        if (pendingSeat_ >= 0 && target == pendingSeat_)
            closeWindow(true);
    }
    // ryukyoku / end_kyoku: a still-open window means the final
    // discard passed (no ron was recorded against it).
    void onKyokuEnd() { closeWindow(false); }

    const PublicInfo& info() const { return info_; }
    bool windowOpen() const { return pendingSeat_ >= 0; }

private:
    void closeWindow(bool ronned) {
        if (pendingSeat_ < 0) return;
        if (!ronned)
            for (int q = 0; q < 3; ++q)
                if (pendingEligible_[q])
                    info_.seats[q].passedAfterRiichi[pendingTile_] = true;
        pendingSeat_ = -1;
        pendingTile_ = -1;
        pendingEligible_.fill(false);
    }

    PublicInfo info_;
    int pendingSeat_ = -1; // discarder of the open dahai window
    int pendingTile_ = -1;
    std::array<bool, 3> pendingEligible_{};
    std::array<bool, 3> reachPending_{};
};

} // namespace sanma
