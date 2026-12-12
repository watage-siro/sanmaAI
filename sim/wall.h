#pragma once

#include <cassert>
#include "sim_types.h"

namespace sim {

// B4: [0,39) deal, [front,dead) live, [dead,dead+15) dead wall.
// Sliding the dead wall one place left both consumes its rightmost tile
// and brings the live tail into its left end, without copying tiles.
struct WallModel {
    struct Pair { int omote, ura; };
    std::vector<PhysTile> tiles;
    int front = 39;
    int dead = 93;
    int leftmost = 4; // relative to dead, includes unrevealed assignments

    PhysTile dealt(int seat, int i) const { return tiles.at(13 * seat + i); }
    int drawable() const { return dead - front; }
    PhysTile drawLive() {
        assert(drawable() > 0);
        return tiles.at(front++);
    }
    PhysTile replace() {
        assert(drawable() > 0 && dead > 85); // four kans plus four Norths
        ++leftmost;
        --dead;
        return tiles.at(dead + 15);
    }
    Pair currentPair() const {
        assert(leftmost >= 0 && leftmost + 1 < 15);
        return {tiles.at(dead + leftmost).type, tiles.at(dead + leftmost + 1).type};
    }
    Pair assignKan() {
        leftmost -= 2;
        return currentPair();
    }
};

} // namespace sim
