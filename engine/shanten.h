#pragma once

#include <array>
#include <string>
#include <vector>

namespace sanma {

// Tile indices:
//   0-8   : 1m-9m
//   9-17  : 1p-9p
//   18-26 : 1s-9s
//   27-33 : E, S, W, N, P (haku), F (hatsu), C (chun)
// Red fives ("5mr"/"5pr"/"5sr" in mjai notation) map to the same index as
// the normal 5 of the suit; red is irrelevant for shanten/ukeire.
constexpr int kTileTypes = 34;
constexpr int kNorth = 30;

// Sanma wall composition: manzu exists only as 1m / 9m, so tile
// types 1..7 (2m..8m) are NOT in the wall and can never be drawn.
// Every "remaining copies" computation must treat them as
// exhausted: the ukeire helpers here (audit 2026-12-08, P1-5) and
// the EV draw pool in ev.cpp (which keeps its own copy of this
// predicate) both do. Counting them inflates ukeire / draw pools
// with tiles that do not exist and lets lookahead build sequences
// (123m, 789m) out of nothing.
bool isSanmaPhantom(int tile);

using Counts = std::array<int, kTileTypes>;

// mjai tile string -> 0..33, or -1 when invalid (e.g. "?", "x").
int tileIndex(const std::string& tile);
bool isRedFive(const std::string& tile);
// Canonical mjai name of a tile type (never a red five).
std::string tileName(int index);

Counts countsFromTiles(const std::vector<std::string>& tiles);

// Shanten of a hand given as tile counts. -1 = complete winning hand.
// Works for any tile count; meaningful for 3n+1 (waiting) and 3n+2 hands.
int shanten(const Counts& c);
int shantenStandard(const Counts& c);
// Number of pairs (tile types held in >= 2 copies) -- the chiitoi
// pair count.
int pairCount(const Counts& c);
// Decision shanten with the chiitoi gate (2026-12-07, user spec):
// chiitoi counts toward the shanten used for DECISIONS only when
// the hand holds >= 4 pairs AND its standard-form shanten is >= 3
// -- with one exception: a hand already at chiitoi tenpai or better
// (chiitoi shanten <= 0) always counts it, whatever the standard
// form says. Without the exception, a chiitoi tenpai whose pairs
// also form sequences (standard form 1-2 shanten) would read as
// 1-shanten, and a completed chiitoi could read as unfinished.
// Otherwise the decision shanten is min(standard, kokushi). Without
// the gate, pair-heavy hands look artificially close via chiitoi
// (a 4-pair hand reads 2-shanten when its standard form may be far
// from any real shape), and the discard logic drifts into chiitoi
// lines that wreck strong standard shapes. Kokushi is never gated,
// and scoreHand is never gated (a completed chiitoi is a chiitoi).
// The gate is a pure function of the tile counts (pairs and the
// standard shanten both are), so memoized decision values keyed by
// counts stay sound. With the exception, gated == -1 holds exactly
// on complete hands: standard and kokushi completions are never
// gated, and a chiitoi completion has chiitoi == -1 <= 0.
int shantenGated(const Counts& c);
// Standard-form shanten of a CLOSED part whose remaining sets are
// partly supplied by melds: the closed part must still form
// `targetSets` sets + a pair (targetSets = 4 - meld count). Unlike
// merging meld tiles into the counts -- which lets the shanten search
// split a pon/kan meld (pair + sequence piece, triplet + sequence)
// and report non-complete hands as complete -- the melds stay fixed
// and only the closed tiles are searched. shantenStandard(c) is
// shantenStandardFor(c, 4).
int shantenStandardFor(const Counts& c, int targetSets);
int shantenChiitoi(const Counts& c);
int shantenKokushi(const Counts& c);

struct UkeireEntry {
    int tile;      // tile type that improves the hand
    int remaining; // copies not in the hand (4 - copies in hand)
};

// For a 3n+1 hand: every tile type whose addition lowers the
// shanten. Phantom manzu middles (2m..8m) are never listed: they
// are not in the sanma wall (see isSanmaPhantom). NOTE: ukeire(),
// ukeireTotal(), evaluateDiscards() and
// bestDiscard() are DECISION helpers and use the gated shanten
// (shantenGated); shanten() itself stays the ungated rule value.
std::vector<UkeireEntry> ukeire(const Counts& c);
int ukeireTotal(const Counts& c); // sum of remaining over ukeire()

struct DiscardEval {
    int tile;    // tile type to discard
    int shanten; // shanten after the discard
    int ukeire;  // total ukeire count after the discard
};

// For a 3n+2 hand: evaluate every possible discard.
std::vector<DiscardEval> evaluateDiscards(const Counts& c);
// Best discard type: lowest shanten, then highest ukeire, then the
// value-aware cut order of discardCutKey() without context (no seat /
// round wind known, no dora known). -1 when the hand has no tiles.
int bestDiscard(const Counts& c);

// ---- Value-aware tie-breaking among equally good discards ----------
// bestDiscard() / bestDiscardRanked() first optimize (shanten, ukeire)
// exactly as before; among discards tied on both, the choice falls to
// a value-aware cut order (earliest cut first):
//   1. manzu (in sanma only 1m/9m exist: no sequences, lowest value)
//   2. guest winds (neither seat nor round wind)
//   3. round wind (a double wind counts as round wind)
//   4. seat wind, dragons, and a manzu dora (same zone)
//   5. pinzu/souzu from the outside in: 1/9, 2/8, 3/7, 4/6, 5
//   6. protected tiles: non-manzu dora, red fives, North (nukidora)
// Remaining ties resolve by ascending tile type (leftmost in sorted
// hand order); for equal tile types the choice does not matter.
// seatWind / roundWind are tile indices (27..29) or -1 when unknown
// (every wind then counts as a guest wind). `isDora` marks a tile type
// that is dora via the current indicators; `extraProtected` marks a
// type the caller protects for other reasons (a red five whose only
// copy in hand is the red one). Returns a total-order key: smaller is
// cut earlier.
int discardCutKey(int tile, int seatWind, int roundWind, bool isDora,
                  bool extraProtected);
// Picks the discard from precomputed evals under the order above.
// doraTypes / protectedTypes list tile types (may be empty); a manzu
// type in doraTypes lands in zone 4, any other dora type is protected.
int pickDiscardFromEvals(const std::vector<DiscardEval>& evals,
                         int seatWind, int roundWind,
                         const std::vector<int>& doraTypes,
                         const std::vector<int>& protectedTypes);
// bestDiscard() with full context (winds + dora) for the tie-break.
int bestDiscardRanked(const Counts& c, int seatWind, int roundWind,
                      const std::vector<int>& doraTypes,
                      const std::vector<int>& protectedTypes);

} // namespace sanma
