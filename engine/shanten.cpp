#include "shanten.h"

#include <algorithm>
#include <climits>
#include <utility>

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
// Maximizes 2*mentsu + min(taatsu, target-mentsu) + pair against the
// set target (4 for a full hand, less for a closed part with melds);
// shanten = 2*target - max.
// ---------------------------------------------------------------------------
namespace {

struct StandardSearch {
    Counts c;
    int best = -1;
    int target = 4; // sets the closed part must form (4 - meld count)

    void dfs(int mentsu, int taatsu, int pair) {
        int i = 0;
        while (i < kTileTypes && c[i] == 0) ++i;
        if (i == kTileTypes) {
            int t = std::min(taatsu, target - mentsu);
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

int shantenStandardFor(const Counts& counts, int targetSets) {
    StandardSearch s;
    s.c = counts;
    s.target = targetSets;
    s.dfs(0, 0, 0);
    return 2 * targetSets - s.best;
}

int shantenStandard(const Counts& counts) {
    return shantenStandardFor(counts, 4);
}

int pairCount(const Counts& c) {
    int pairs = 0;
    for (int i = 0; i < kTileTypes; ++i)
        if (c[i] >= 2) pairs++;
    return pairs;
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

namespace {

// Gated shanten and standard shanten from one pass over the forms
// (the standard DFS dominates the cost; the closed forms are cheap).
void gatedAndStandard(const Counts& c, int& gated, int& standard) {
    standard = shantenStandard(c);
    const int kokushi = shantenKokushi(c);
    const int chiitoi = shantenChiitoi(c);
    // Exception (audit follow-up 2026-12-07): a hand already AT
    // chiitoi tenpai or better (chiitoi <= 0) always counts it,
    // even when the standard form is closer than 3 shanten. Such
    // hands exist -- pairs that also form sequences can leave the
    // standard form at 1-2 shanten while chiitoi is already tenpai
    // or complete -- and without the exception the gated value
    // misreads a chiitoi tenpai as 1-shanten and a completed
    // chiitoi as unfinished, breaking win detection through the
    // gated oracle. With it, gated == -1 exactly on complete hands
    // again, and the drift suppression for chiitoi >= 1 is intact.
    gated = (chiitoi <= 0 || (pairCount(c) >= 4 && standard >= 3))
                ? std::min({standard, chiitoi, kokushi})
                : std::min(standard, kokushi);
}

} // namespace

int shantenGated(const Counts& c) {
    // Chiitoi gate (see shanten.h): chiitoi is a decision route only
    // for pair-heavy hands whose standard form is still far away.
    // Everything the gate reads (pair count, standard shanten) is a
    // function of the counts alone, so the gate is too -- callers may
    // memoize gated values keyed by counts.
    int gated, standard;
    gatedAndStandard(c, gated, standard);
    return gated;
}

bool isSanmaPhantom(int tile) { return tile >= 1 && tile <= 7; }

std::vector<UkeireEntry> ukeire(const Counts& c) {
    // Decision ukeire: improvements are measured against the gated
    // shanten, so with the chiitoi gate closed a pair-completing tile
    // does not count as an improvement (and with it open it does).
    // Phantom manzu middles are skipped entirely: they are not in
    // the sanma wall, so their "remaining" copies are zero no
    // matter what the shape math says (audit 2026-12-08, P1-5).
    std::vector<UkeireEntry> out;
    const int base = shantenGated(c);
    Counts w = c;
    for (int i = 0; i < kTileTypes; ++i) {
        if (w[i] >= 4 || isSanmaPhantom(i)) continue;
        w[i]++;
        if (shantenGated(w) < base) out.push_back({i, 4 - c[i]});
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
        out.push_back({i, shantenGated(w), ukeireTotal(w)});
        w[i]++;
    }
    return out;
}

// Distance from the nearest suit edge: 1/9 -> 0, 2/8 -> 1, 3/7 -> 2,
// 4/6 -> 3, 5 -> 4. Number tiles are cut from the outside in.
static int edgeDistance(int tile) {
    const int num = tile % 9; // 0-based within the suit
    return std::min(num, 8 - num);
}

int discardCutKey(int tile, int seatWind, int roundWind, bool isDora,
                  bool extraProtected) {
    // Key = zone * 8 + subrank; smaller is cut earlier. Zones (see
    // shanten.h): 0 manzu, 1 guest wind, 2 round wind, 3 seat wind /
    // dragons / manzu dora, 4 pinzu/souzu outside-in, 5 protected.
    if (tile == kNorth) return 5 * 8; // nukidora: never a normal cut
    if (isDora) return (tile < 9 ? 3 : 5) * 8; // manzu dora ~ seat zone
    if (extraProtected) return 5 * 8;          // red five (only copy)
    if (tile < 9) return edgeDistance(tile);   // manzu: cut first
    if (tile < 27) return 4 * 8 + edgeDistance(tile); // pinzu/souzu
    if (tile <= 29) {                                 // winds E/S/W
        if (tile == roundWind) return 2 * 8; // double wind lands here
        if (tile == seatWind) return 3 * 8;
        return 1 * 8; // guest wind
    }
    return 3 * 8; // dragons: yakuhai, seat-wind zone
}

int pickDiscardFromEvals(const std::vector<DiscardEval>& evals,
                         int seatWind, int roundWind,
                         const std::vector<int>& doraTypes,
                         const std::vector<int>& protectedTypes) {
    int best = -1, bestShanten = INT_MAX, bestUkeire = -1, bestKey = INT_MAX;
    for (const auto& e : evals) {
        const bool isDora = std::find(doraTypes.begin(), doraTypes.end(),
                                      e.tile) != doraTypes.end();
        const bool prot = std::find(protectedTypes.begin(),
                                    protectedTypes.end(),
                                    e.tile) != protectedTypes.end();
        const int key = discardCutKey(e.tile, seatWind, roundWind, isDora,
                                      prot);
        if (e.shanten < bestShanten ||
            (e.shanten == bestShanten && e.ukeire > bestUkeire) ||
            (e.shanten == bestShanten && e.ukeire == bestUkeire &&
             key < bestKey) ||
            (e.shanten == bestShanten && e.ukeire == bestUkeire &&
             key == bestKey && e.tile < best)) {
            bestShanten = e.shanten;
            bestUkeire = e.ukeire;
            bestKey = key;
            best = e.tile;
        }
    }
    return best;
}

int bestDiscardRanked(const Counts& c, int seatWind, int roundWind,
                      const std::vector<int>& doraTypes,
                      const std::vector<int>& protectedTypes) {
    return pickDiscardFromEvals(evaluateDiscards(c), seatWind, roundWind,
                                doraTypes, protectedTypes);
}

namespace {

// Ukeire total of a 3n+1 hand whose gated shanten is already known
// (`base` == shantenGated(c), `standardBase` == shantenStandard(c)).
// Exactly equivalent to ukeireTotal(c), but avoids recomputing the
// shanten values and skips the standard-form search for tiles that
// cannot possibly improve the standard form.
int ukeireTotalKnownBase(const Counts& c, int base, int standardBase) {
    int total = 0;
    Counts w = c;
    for (int t = 0; t < kTileTypes; ++t) {
        if (w[t] >= 4 || isSanmaPhantom(t)) continue;
        // A tile absent from the hand with no same-suit tile within
        // two ranks (or an absent honor) can only float: adding it
        // leaves shantenStandard unchanged. Such a tile improves the
        // hand only through the gated closed forms, evaluated here
        // directly: the added tile forms no pair, so the gate state
        // of the enlarged hand is decided by c's pair count and by
        // standardBase.
        bool isolated = false;
        if (w[t] == 0) {
            if (t >= 27) {
                isolated = true;
            } else {
                const int num = t % 9;
                isolated = true;
                for (int d = -2; d <= 2 && isolated; ++d) {
                    if (d == 0) continue;
                    const int n = num + d;
                    if (n >= 0 && n <= 8 && w[t + d] > 0) isolated = false;
                }
            }
        }
        w[t]++;
        bool improves;
        if (isolated) {
            int best = standardBase;
            if (pairCount(c) >= 4 && standardBase >= 3)
                best = std::min(best, shantenChiitoi(w));
            best = std::min(best, shantenKokushi(w));
            improves = best < base;
        } else {
            improves = shantenGated(w) < base;
        }
        if (improves) total += 4 - c[t];
        w[t]--;
    }
    return total;
}

// Canonical form under honor permutation: all three shanten forms
// and the ukeire total are invariant to permuting the seven honors,
// so after-hands whose counts differ only in the honor segment
// (sorted descending here) share the same ukeire total.
Counts canonicalHonors(Counts c) {
    std::sort(c.begin() + 27, c.end(),
              [](int a, int b) { return a > b; });
    return c;
}

} // namespace

int bestDiscard(const Counts& c) {
    // Two passes. Pass 1 computes only the post-discard shanten of
    // every candidate (one gated/standard pair each) and finds the
    // minimum. Pass 2 computes the ukeire total only for discards
    // achieving that minimum; the old implementation paid a full
    // ukeire computation (~34 shanten calls) for every discard.
    std::array<int, kTileTypes> afterShanten, afterStandard;
    afterShanten.fill(-1);
    afterStandard.fill(-1);
    int minShanten = 99;
    Counts w = c;
    for (int i = 0; i < kTileTypes; ++i) {
        if (w[i] == 0) continue;
        w[i]--;
        gatedAndStandard(w, afterShanten[i], afterStandard[i]);
        minShanten = std::min(minShanten, afterShanten[i]);
        w[i]++;
    }
    if (minShanten == 99) return -1; // no tiles

    int best = -1, bestUkeire = -1, bestKey = INT_MAX;
    std::vector<std::pair<Counts, int>> ukeireCache; // canonical -> total
    for (int i = 0; i < kTileTypes; ++i) {
        if (afterShanten[i] != minShanten) continue;
        w[i]--;
        const Counts key = canonicalHonors(w);
        int u = -1;
        for (const auto& kv : ukeireCache) {
            if (kv.first == key) {
                u = kv.second;
                break;
            }
        }
        if (u < 0) {
            u = ukeireTotalKnownBase(w, minShanten, afterStandard[i]);
            ukeireCache.push_back({key, u});
        }
        w[i]++;
        // (shanten, ukeire) ties fall to the context-free cut order;
        // equal keys keep the lower tile index (iteration is ascending).
        const int cutKey = discardCutKey(i, -1, -1, false, false);
        if (u > bestUkeire || (u == bestUkeire && cutKey < bestKey)) {
            bestUkeire = u;
            bestKey = cutKey;
            best = i;
        }
    }
    return best;
}

} // namespace sanma
