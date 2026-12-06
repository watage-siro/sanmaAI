#include "shanten.h"

#include <algorithm>

namespace sanma {

int tileIndex(const std::string& tile) {
    if (tile.size() == 1) {
        switch (tile[0]) {
            case 'E': return 27;
            case 'S': return 28;
            case 'W': return 29;
            case 'N': return 30;
            case 'P': return 31;
            case 'F': return 32;
            case 'C': return 33;
            default: return -1;
        }
    }
    if (tile.size() < 2 || tile.size() > 3) return -1;
    if (tile[0] < '1' || tile[0] > '9') return -1;
    int num = tile[0] - '1'; // 0-based
    int base;
    switch (tile[1]) {
        case 'm': base = 0; break;
        case 'p': base = 9; break;
        case 's': base = 18; break;
        default: return -1;
    }
    if (tile.size() == 3 && tile[2] != 'r') return -1;
    return base + num;
}

bool isRedFive(const std::string& tile) {
    return tile.size() == 3 && tile[0] == '5' && tile[2] == 'r' &&
           (tile[1] == 'm' || tile[1] == 'p' || tile[1] == 's');
}

std::string tileName(int index) {
    if (index >= 27) {
        static const char* kNames[7] = {"E", "S", "W", "N", "P", "F", "C"};
        return kNames[index - 27];
    }
    std::string s;
    s += static_cast<char>('1' + (index % 9));
    s += "mps"[index / 9];
    return s;
}

Counts countsFromTiles(const std::vector<std::string>& tiles) {
    Counts c{};
    c.fill(0);
    for (const auto& t : tiles) {
        int idx = tileIndex(t);
        if (idx >= 0) c[idx]++;
    }
    return c;
}

// ---------------------------------------------------------------------------
// Standard form: exhaustive DFS extracting mentsu (triplet/sequence),
// taatsu (pair-like two-tile shapes) and at most one pair.
// Maximizes 2*mentsu + min(taatsu, 4-mentsu) + pair; shanten = 8 - max.
// ---------------------------------------------------------------------------
namespace {

struct StandardSearch {
    Counts c;
    int best = -1;

    void dfs(int mentsu, int taatsu, int pair) {
        int i = 0;
        while (i < kTileTypes && c[i] == 0) ++i;
        if (i == kTileTypes) {
            int t = std::min(taatsu, 4 - mentsu);
            best = std::max(best, 2 * mentsu + t + pair);
            return;
        }
        const bool suit = i < 27;
        const int num = i % 9; // 0-based within the suit

        if (c[i] >= 3) { // triplet
            c[i] -= 3;
            dfs(mentsu + 1, taatsu, pair);
            c[i] += 3;
        }
        if (suit && num <= 6 && c[i + 1] > 0 && c[i + 2] > 0) { // sequence
            c[i]--; c[i + 1]--; c[i + 2]--;
            dfs(mentsu + 1, taatsu, pair);
            c[i]++; c[i + 1]++; c[i + 2]++;
        }
        if (c[i] >= 2 && !pair) { // the pair
            c[i] -= 2;
            dfs(mentsu, taatsu, 1);
            c[i] += 2;
        }
        if (c[i] >= 2 && pair) { // a second pair counts as a taatsu
            c[i] -= 2;
            dfs(mentsu, taatsu + 1, pair);
            c[i] += 2;
        }
        if (suit && num <= 7 && c[i + 1] > 0) { // ryanmen / penchan
            c[i]--; c[i + 1]--;
            dfs(mentsu, taatsu + 1, pair);
            c[i]++; c[i + 1]++;
        }
        if (suit && num <= 6 && c[i + 2] > 0) { // kanchan
            c[i]--; c[i + 2]--;
            dfs(mentsu, taatsu + 1, pair);
            c[i]++; c[i + 2]++;
        }
        // Leave one tile unused (floating tile).
        c[i]--;
        dfs(mentsu, taatsu, pair);
        c[i]++;
    }
};

bool isTerminalOrHonor(int i) {
    if (i >= 27) return true;
    int num = i % 9;
    return num == 0 || num == 8;
}

} // namespace

int shantenStandard(const Counts& counts) {
    StandardSearch s;
    s.c = counts;
    s.dfs(0, 0, 0);
    return 8 - s.best;
}

int shantenChiitoi(const Counts& c) {
    int pairs = 0, kinds = 0;
    for (int i = 0; i < kTileTypes; ++i) {
        if (c[i] >= 1) kinds++;
        if (c[i] >= 2) pairs++;
    }
    int s = 6 - pairs;
    if (kinds < 7) s += 7 - kinds; // four identical tiles still count once
    return s;
}

int shantenKokushi(const Counts& c) {
    int kinds = 0;
    bool pair = false;
    for (int i = 0; i < kTileTypes; ++i) {
        if (!isTerminalOrHonor(i)) continue;
        if (c[i] >= 1) kinds++;
        if (c[i] >= 2) pair = true;
    }
    return 13 - kinds - (pair ? 1 : 0);
}

int shanten(const Counts& c) {
    return std::min({shantenStandard(c), shantenChiitoi(c), shantenKokushi(c)});
}

std::vector<UkeireEntry> ukeire(const Counts& c) {
    std::vector<UkeireEntry> out;
    const int base = shanten(c);
    Counts w = c;
    for (int i = 0; i < kTileTypes; ++i) {
        if (w[i] >= 4) continue;
        w[i]++;
        if (shanten(w) < base) out.push_back({i, 4 - c[i]});
        w[i]--;
    }
    return out;
}

int ukeireTotal(const Counts& c) {
    int total = 0;
    for (const auto& e : ukeire(c)) total += e.remaining;
    return total;
}

std::vector<DiscardEval> evaluateDiscards(const Counts& c) {
    std::vector<DiscardEval> out;
    Counts w = c;
    for (int i = 0; i < kTileTypes; ++i) {
        if (w[i] == 0) continue;
        w[i]--;
        out.push_back({i, shanten(w), ukeireTotal(w)});
        w[i]++;
    }
    return out;
}

int bestDiscard(const Counts& c) {
    int best = -1, bestShanten = 99, bestUkeire = -1;
    for (const auto& e : evaluateDiscards(c)) {
        if (e.shanten < bestShanten ||
            (e.shanten == bestShanten && e.ukeire > bestUkeire)) {
            best = e.tile;
            bestShanten = e.shanten;
            bestUkeire = e.ukeire;
        }
    }
    return best;
}

} // namespace sanma
