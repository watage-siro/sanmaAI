#pragma once

// Phase 3 simulator: shared types between the kyoku engine and the
// in-process players. Rules follow docs/rules-notes.md (Majsoul
// ranked sanma hanchan).

#include <array>
#include <string>
#include <vector>

#include "defense.h"
#include "ev.h" // shantenFast: verified identical to shanten()
#include "legal.h"
#include "score.h"
#include "shanten.h"

namespace sim {

using sanma::Counts;
using sanma::Meld;
using sanma::MeldKind;

// One physical tile. `type` is the shanten.h tile index (0..33);
// `red` marks the red 5p / 5s.
struct PhysTile {
    int type = -1;
    bool red = false;
};

inline bool operator==(const PhysTile& a, const PhysTile& b) {
    return a.type == b.type && a.red == b.red;
}

// mjai-style tile string ("5pr" for a red five, "N" for North).
inline std::string mjaiName(const PhysTile& t) {
    std::string s = sanma::tileName(t.type);
    if (t.red) s += "r";
    return s;
}

struct MeldState {
    MeldKind kind = MeldKind::Pon;
    std::vector<PhysTile> tiles; // 3 (pon) or 4 (kan types)
    int from = -1;               // seat that discarded the called tile
    int calledType = -1;         // tile type that was called
};

inline std::vector<sanma::Meld> toScoreMelds(
    const std::vector<MeldState>& melds) {
    std::vector<sanma::Meld> out;
    for (const auto& m : melds) {
        sanma::Meld sm;
        sm.kind = m.kind;
        for (const auto& t : m.tiles) sm.tiles.push_back(t.type);
        out.push_back(sm);
    }
    return out;
}

inline Counts countsOf(const std::vector<PhysTile>& tiles) {
    Counts c{};
    c.fill(0);
    for (const auto& t : tiles) c[t.type]++;
    return c;
}

inline int redsOf(const std::vector<PhysTile>& tiles) {
    int n = 0;
    for (const auto& t : tiles) if (t.red) n++;
    return n;
}

inline int redsOfMelds(const std::vector<MeldState>& melds) {
    int n = 0;
    for (const auto& m : melds) n += redsOf(m.tiles);
    return n;
}

// Dora tile for an indicator tile (mirrors the mapping in
// engine/score.cpp, including the sanma manzu 1m <-> 9m cycle).
inline int doraFromIndicator(int ind) {
    if (ind < 27) {
        const int suit = ind / 9, num = ind % 9;
        if (suit == 0 && num == 0) return 8; // 1m -> 9m
        return suit * 9 + (num + 1) % 9;
    }
    if (ind < 31) return 27 + (ind - 27 + 1) % 4; // E->S->W->N->E
    return 31 + (ind - 31 + 1) % 3;               // P->F->C->P
}

inline int seatWindOf(int player, int dealer) {
    return 27 + ((player - dealer + 3) % 3);
}

// Counts of every tile in a player's possession (closed + melds).
inline Counts fullCounts(const std::vector<PhysTile>& hand,
                         const std::vector<MeldState>& melds) {
    Counts c = countsOf(hand);
    for (const auto& m : melds)
        for (const auto& t : m.tiles) c[t.type]++;
    return c;
}

// Tile types that complete the hand's shape (regardless of yaku).
// `closed` holds only the closed tiles (3n+1) and meldSets the number
// of melds; the melds stay FIXED. Merging meld tiles into the shanten
// input would let the search split a pon/kan meld (pair + sequence
// piece, triplet + sequence) and report phantom waits for hands that
// are not actually complete. With melds only the standard form is
// used (chiitoi / kokushi are impossible with melds; an ankan is a
// fixed set like any other meld here).
inline std::vector<int> shapeWaits(const Counts& closed, int meldSets) {
    std::vector<int> waits;
    for (int t = 0; t < sanma::kTileTypes; ++t) {
        if (closed[t] >= 4) continue;
        Counts c = closed;
        c[t]++;
        const int s = meldSets == 0
                          ? sanma::shantenFast(c)
                          : sanma::shantenStandardFor(c, 4 - meldSets);
        if (s == -1) waits.push_back(t);
    }
    return waits;
}

// Tenpai test for exhaustive draws (shape only, yaku irrelevant).
inline bool isTenpaiShape(const Counts& closed, const std::vector<MeldState>& melds, int nuki) {
    return sanma::waitCopies(closed, toScoreMelds(melds), nuki) != Counts{};
}

// ------------------------------------------------------------------
// Player interface
// ------------------------------------------------------------------

enum class ActType {
    None,
    Discard,    // discard tileType (with discardRed preference)
    Riichi,     // declare riichi and discard tileType
    Tsumo,      // declare tsumo win (onDraw only)
    Ron,        // declare ron (response decisions only)
    Pon,
    Daiminkan,
    Ankan,      // tileType = the quad type
    Kakan,      // tileType = the added tile type
    Nuki,       // nukidora (North)
    Kyushu,     // kyushu kyuhai abort (onDraw only, first draw)
    Pass
};

struct Action {
    ActType type = ActType::Pass;
    int tileType = -1;
    bool discardRed = false; // when discarding a 5: throw the red copy
};

enum class KanWindow { Kakan, Ankan };

// Everything a player may use for one decision. The engine builds a
// fresh snapshot per decision point; players keep no state.
struct View {
    int self = 0;
    int dealer = 0;
    int roundWind = 27; // tile index (27=E, 28=S, 29=W)
    int honba = 0;
    int pool = 0; // riichi sticks on the table (count, 1000 each)
    std::array<int, 3> scores{};

    std::vector<PhysTile> hand; // own closed tiles (incl. drawn tile)
    std::array<std::vector<MeldState>, 3> melds;
    // Unclaimed discards, in order (a called discard moves to the
    // caller's meld). discardCounts keeps the full per-type history
    // (including claimed tiles) for furiten / visible accounting.
    std::array<std::vector<PhysTile>, 3> rivers;
    std::array<Counts, 3> discardCounts{};
    std::array<int, 3> nuki{}; // nukidora count per player
    std::array<bool, 3> riichi{};
    std::array<bool, 3> dblRiichi{};
    // Defense D1 phase 1 public information (engine/defense.h):
    // the riichi declaration discard per player (tile type and the
    // player's own discard ordinal of that discard, -1 when not in
    // riichi) and the tile types each player has passed since
    // their riichi acceptance. Recorded by the engine; players do
    // not consult it yet.
    std::array<int, 3> riichiDeclTile{-1, -1, -1};
    std::array<int, 3> riichiDeclOrdinal{-1, -1, -1};
    std::array<std::array<bool, sanma::kTileTypes>, 3> passedAfterRiichi{};
    std::vector<int> doraIndicators; // tile types, in reveal order

    int drawable = 0; // live-wall tiles remaining (after this draw)
    // Decision context (onDraw):
    bool hasDrawn = false; // false when discarding after a pon
    // On the discard decision right after own pon: the ponned tile
    // type, which must not be discarded (kuikae). -1 otherwise.
    int ponCalledType = -1;
    PhysTile drawn{-1, false};
    bool drawnFromRinshan = false;
    int ownDraws = 0;  // own draws this kyoku incl. rinshan (junme)
    int liveDraws = 0; // own live-wall draws this kyoku
    // Per-seat draw counts this kyoku, rinshan included (the
    // engine's PState::allDraws; phase 4.1a supply for the
    // defense model's oppDraws -- labeler SeatSt::draws
    // semantics). ownDraws == draws[self].
    std::array<int, 3> draws{};
    int callsMade = 0; // calls (pon/kan/nuki) by anyone this kyoku
    // Own furiten flags that are not derivable from the rivers:
    bool selfTempFuriten = false;
    bool selfRiichiFuriten = false;

    int seatWind() const { return seatWindOf(self, dealer); }
    bool menzen() const {
        for (const auto& m : melds[self])
            if (m.kind == MeldKind::Pon || m.kind == MeldKind::Daiminkan ||
                m.kind == MeldKind::Kakan)
                return false;
        return true;
    }
    bool hasMelds() const { return !melds[self].empty(); }
};

inline sanma::LegalState legalStateFor(const View& v) {
    sanma::LegalState state;
    state.hand = countsOf(v.hand);
    state.melds = toScoreMelds(v.melds[v.self]);
    for (size_t p = 0; p < v.melds.size(); ++p)
        for (const auto& m : v.melds[p])
            if (m.kind == MeldKind::Ankan || m.kind == MeldKind::Kakan ||
                m.kind == MeldKind::Daiminkan)
                ++state.kansBy[p];
    state.seatWind = v.seatWind();
    state.roundWind = v.roundWind;
    state.riichi = v.riichi[v.self];
    state.dblRiichi = v.dblRiichi[v.self];
    state.score = v.scores[v.self];
    state.drawable = v.drawable;
    state.ownDiscardCounts = v.discardCounts[v.self];
    state.tempFuriten = v.selfTempFuriten;
    state.riichiFuriten = v.selfRiichiFuriten;
    state.doraIndicators = v.doraIndicators;
    state.nukidora = v.nuki[v.self];
    state.redFives = redsOf(v.hand) + redsOfMelds(v.melds[v.self]);
    state.hasDrawn = v.hasDrawn;
    state.drawnType = v.drawn.type;
    state.drawnRed = v.drawn.red;
    state.drawnFromRinshan = v.drawnFromRinshan;
    state.liveDraws = v.liveDraws;
    state.callsMade = v.callsMade;
    state.ponCalledType = v.ponCalledType;
    state.isDealer = (v.self == v.dealer);
    return state;
}

// Counts of face-up tiles (for the EV evaluator's `visible`):
// every physical tile visible to `self` exactly once -- melds of all
// players, unclaimed rivers, nukied Norths, dora indicators. The
// viewer's own hand is NOT included.
inline Counts visibleCounts(const View& v) {
    Counts c{};
    c.fill(0);
    for (int p = 0; p < 3; ++p) {
        for (const auto& m : v.melds[p])
            for (const auto& t : m.tiles) c[t.type]++;
        for (const auto& t : v.rivers[p]) c[t.type]++;
        c[sanma::kNorth] += v.nuki[p];
    }
    for (int ind : v.doraIndicators) c[ind]++;
    return c;
}

// The view's public information in the shared defense-module
// shape (engine/defense.h), for parity checks against the
// event-driven PublicTracker fed the same game's mjai stream.
inline sanma::PublicInfo publicInfoOf(const View& v) {
    sanma::PublicInfo info;
    for (int p = 0; p < 3; ++p) {
        sanma::SeatPublicInfo& s = info.seats[p];
        s.discardCounts = v.discardCounts[p];
        s.draws = v.draws[p];
        for (int t = 0; t < sanma::kTileTypes; ++t)
            s.dahaiCount += v.discardCounts[p][t];
        // Declaration and acceptance are separate facts (the
        // tracker learns them from the reach / reach_accepted
        // events): a declaration is paired once its discard is
        // on the table (riichiDeclTile set), while v.riichi is
        // the engine's accepted-riichi flag, which is raised
        // only after the declaration discard passes its ron
        // window (GPT audit P1-01). During that window the seat
        // therefore reads declared-but-not-accepted, exactly as
        // the log prefix shows.
        s.riichiDeclared = v.riichi[p] || v.riichiDeclTile[p] >= 0;
        s.riichi = v.riichi[p];
        s.riichiDeclTile = v.riichiDeclTile[p];
        s.riichiDeclOrdinal = v.riichiDeclOrdinal[p];
        s.passedAfterRiichi = v.passedAfterRiichi[p];
        s.nukiCount = v.nuki[p];
        s.meldCount = static_cast<int>(v.melds[p].size());
        // Open melds: pon / chi / daiminkan, plus kakan (it is a
        // converted pon, so it still marks the hand open). Ankan
        // does not open.
        for (const auto& m : v.melds[p])
            if (m.kind == MeldKind::Pon || m.kind == MeldKind::Chi ||
                m.kind == MeldKind::Daiminkan ||
                m.kind == MeldKind::Kakan)
                s.openMeldCount++;
    }
    return info;
}

class Player {
public:
    virtual ~Player() = default;
    virtual const char* name() const = 0;
    // After own draw (view.hasDrawn), or discarding after a pon
    // (view.hasDrawn == false).
    virtual Action onDraw(const View& v) = 0;
    // Response to another player's discard.
    virtual Action onDiscard(const View& v, int discarder, PhysTile tile,
                             bool riichiDeclaration) = 0;
    // Chankan window: `actor` declared kakan/ankan of `tileType`.
    virtual Action onKan(const View& v, int actor, KanWindow kind,
                         int tileType) = 0;
    // `actor` nukied a North; it can be ronned as a plain ron.
    virtual Action onNuki(const View& v, int actor) = 0;
};

} // namespace sim
