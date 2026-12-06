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
int shantenChiitoi(const Counts& c);
int shantenKokushi(const Counts& c);

struct UkeireEntry {
    int tile;      // tile type that improves the hand
    int remaining; // copies not in the hand (4 - copies in hand)
};

// For a 3n+1 hand: every tile type whose addition lowers the shanten.
std::vector<UkeireEntry> ukeire(const Counts& c);
int ukeireTotal(const Counts& c); // sum of remaining over ukeire()

struct DiscardEval {
    int tile;    // tile type to discard
    int shanten; // shanten after the discard
    int ukeire;  // total ukeire count after the discard
};

// For a 3n+2 hand: evaluate every possible discard.
std::vector<DiscardEval> evaluateDiscards(const Counts& c);
// Best discard type: lowest shanten, then highest ukeire, then lowest
// tile index (deterministic). -1 when the hand has no tiles.
int bestDiscard(const Counts& c);

} // namespace sanma
