#include "score.h"

#include <algorithm>

namespace sanma {
namespace {

bool isHonor(int t) { return t >= 27; }
bool isTerminal(int t) { return t < 27 && (t % 9 == 0 || t % 9 == 8); }
bool isTerminalOrHonor(int t) { return isHonor(t) || isTerminal(t); }
bool isSimple(int t) { return t < 27 && t % 9 >= 1 && t % 9 <= 7; }
bool isDragon(int t) { return t >= 31; }
bool isWind(int t) { return t >= 27 && t <= 30; }

// Dora for an indicator tile. Standard cycle, except manzu where the
// sanma wall only has 1m/9m: indicator 1m -> 9m, 9m -> 1m.
int doraTile(int ind) {
    if (ind < 27) {
        const int suit = ind / 9, num = ind % 9;
        if (suit == 0 && num == 0) return 8; // 1m -> 9m
        return suit * 9 + (num + 1) % 9;
    }
    if (ind < 31) return 27 + (ind - 27 + 1) % 4; // E->S->W->N->E
    return 31 + (ind - 31 + 1) % 3;               // P->F->C->P
}

// One set of a decomposition. For sequences, `tile` is the lowest tile.
struct Group {
    bool sequence = false;
    bool quad = false;
    int tile = 0;
    bool open = false;
};

Group meldGroup(const Meld& m) {
    Group g;
    g.tile = *std::min_element(m.tiles.begin(), m.tiles.end());
    switch (m.kind) {
        case MeldKind::Chi: g.sequence = true; g.open = true; break;
        case MeldKind::Pon: g.open = true; break;
        case MeldKind::Ankan: g.quad = true; break; // closed
        case MeldKind::Daiminkan: g.quad = true; g.open = true; break;
        case MeldKind::Kakan: g.quad = true; g.open = true; break;
    }
    return g;
}

// Enumerate decompositions of a full closed part (3n+2 tiles) into
// 4 sets + pair. Sets found here are all closed (open=false).
struct Decomp {
    int pair = -1;
    std::vector<Group> sets;
};

void extractSets(Counts& c, std::vector<Group>& sets,
                 std::vector<Decomp>& out, int pair) {
    int i = 0;
    while (i < kTileTypes && c[i] == 0) ++i;
    if (i == kTileTypes) {
        out.push_back({pair, sets});
        return;
    }
    if (c[i] >= 3) { // triplet
        c[i] -= 3;
        sets.push_back({false, false, i, false});
        extractSets(c, sets, out, pair);
        sets.pop_back();
        c[i] += 3;
    }
    if (i < 27 && i % 9 <= 6 && c[i + 1] > 0 && c[i + 2] > 0) { // sequence
        c[i]--; c[i + 1]--; c[i + 2]--;
        sets.push_back({true, false, i, false});
        extractSets(c, sets, out, pair);
        sets.pop_back();
        c[i]++; c[i + 1]++; c[i + 2]++;
    }
}

std::vector<Decomp> enumerateDecomps(Counts full) {
    std::vector<Decomp> out;
    std::vector<Group> sets;
    for (int t = 0; t < kTileTypes; ++t) {
        if (full[t] < 2) continue;
        full[t] -= 2;
        extractSets(full, sets, out, t);
        full[t] += 2;
    }
    return out;
}

enum class Wait { Ryanmen, Penchan, Kanchan, Tanki, Shanpon };

// Score of one interpretation, before dora are added.
struct Eval {
    bool valid = false;
    int yakuHan = 0;
    int fu = 0;
    std::vector<YakuHan> yaku;
};

int ceil100(int x) { return (x + 99) / 100 * 100; }

} // namespace

// Evaluate one decomposition. `sets` is all 4 sets (closed-part sets
// first, then meld groups). `winSet` is the index into `sets` of the
// set completed by the winning tile, or -1 when the pair was completed.
// The winning triplet of a ron hand must already be marked open.
Eval evaluate(const std::vector<Group>& sets, int pair, Wait wait,
              const ScoreContext& ctx, bool menzen) {
    Eval ev;
    auto add = [&](const char* name, int han) {
        if (han > 0) ev.yaku.push_back({name, han});
        ev.yakuHan += han;
    };

    bool allSeq = true, allTrip = true;
    for (const auto& g : sets) {
        if (g.sequence) allTrip = false; else allSeq = false;
    }
    // Tile-range predicates over groups + pair.
    auto groupTouchesTOH = [](const Group& g) {
        if (g.sequence) return g.tile % 9 == 0 || g.tile % 9 == 6;
        return isTerminalOrHonor(g.tile);
    };
    auto groupHasHonor = [](const Group& g) {
        if (g.sequence) return false;
        return isHonor(g.tile);
    };
    auto groupAllSimple = [](const Group& g) {
        if (g.sequence) return g.tile % 9 >= 1 && g.tile % 9 <= 5;
        return isSimple(g.tile);
    };
    bool allTOH = isTerminalOrHonor(pair);
    bool anyHonor = isHonor(pair), anySeq = false;
    bool allSimple = isSimple(pair);
    int suits = 0; // bitmask over m/p/s among all tiles
    auto noteSuit = [&](int t) { if (t < 27) suits |= 1 << (t / 9); };
    noteSuit(pair);
    for (const auto& g : sets) {
        allTOH = allTOH && groupTouchesTOH(g);
        anyHonor = anyHonor || groupHasHonor(g);
        anySeq = anySeq || g.sequence;
        allSimple = allSimple && groupAllSimple(g);
        noteSuit(g.tile);
        if (g.sequence) { noteSuit(g.tile + 1); noteSuit(g.tile + 2); }
    }
    const bool oneSuit = suits == 1 || suits == 2 || suits == 4;

    // Shape-independent yaku.
    if (ctx.riichi > 0 && menzen) add("riichi", ctx.riichi);
    if (ctx.ippatsu && ctx.riichi > 0 && menzen) add("ippatsu", 1);
    if (ctx.tsumo && menzen) add("menzen tsumo", 1);
    if (allSimple) add("tanyao", 1);

    // Pinfu: all sequences, valueless pair, ryanmen wait.
    const bool pairYakuhai = isDragon(pair) || pair == ctx.seatWind ||
                             pair == ctx.roundWind;
    const bool pinfuShape = allSeq && !pairYakuhai && wait == Wait::Ryanmen;
    if (pinfuShape && menzen) add("pinfu", 1);

    // Iipeikou / ryanpeikou (menzen only).
    if (menzen) {
        std::vector<int> seqs;
        for (const auto& g : sets) if (g.sequence) seqs.push_back(g.tile);
        std::sort(seqs.begin(), seqs.end());
        int pairs = 0;
        for (size_t i = 0; i < seqs.size();) {
            size_t j = i;
            while (j < seqs.size() && seqs[j] == seqs[i]) ++j;
            pairs += static_cast<int>((j - i) / 2);
            i = j;
        }
        if (pairs >= 2) add("ryanpeikou", 3);
        else if (pairs == 1) add("iipeikou", 1);
    }

    // Yakuhai triplets/quads.
    int yakuhai = 0;
    for (const auto& g : sets) {
        if (g.sequence) continue;
        if (isDragon(g.tile)) yakuhai += 1;
        if (isWind(g.tile)) {
            if (g.tile == ctx.seatWind) yakuhai += 1;
            if (g.tile == ctx.roundWind) yakuhai += 1;
        }
    }
    add("yakuhai", yakuhai);

    if (allTrip) add("toitoi", 2);
    int closedTrips = 0;
    for (const auto& g : sets) if (!g.sequence && !g.open) closedTrips++;
    if (closedTrips >= 3) add("sanankou", 2);

    // Terminal/honor and suit yaku. Honchan/junchan need a sequence;
    // the all-triplet no-sequence forms are honroutou (next step).
    if (allTOH && anySeq) {
        if (anyHonor) add("honchantai", menzen ? 2 : 1);
        else add("junchantai", menzen ? 3 : 2);
    }
    if (oneSuit) {
        if (anyHonor) add("honitsu", menzen ? 3 : 2);
        else add("chinitsu", menzen ? 6 : 5);
    }

    if (ev.yakuHan == 0) return ev; // no yaku: not a win
    ev.valid = true;

    // Fu.
    if (pinfuShape && menzen && ctx.tsumo) {
        ev.fu = 20; // pinfu tsumo
        return ev;
    }
    int fu = 20;
    for (const auto& g : sets) {
        if (g.sequence) continue;
        int f = isTerminalOrHonor(g.tile) ? 8 : 4;
        if (g.open) f /= 2;
        if (g.quad) f *= 4;
        fu += f;
    }
    if (isDragon(pair)) fu += 2;
    if (pair == ctx.seatWind) fu += 2;
    if (pair == ctx.roundWind) fu += 2;
    if (wait == Wait::Tanki || wait == Wait::Kanchan ||
        wait == Wait::Penchan)
        fu += 2;
    if (ctx.tsumo) fu += 2;
    else if (menzen) fu += 10; // menzen ron
    if (fu == 20) fu = 30;     // open pinfu-shape ron counts 30
    ev.fu = (fu + 9) / 10 * 10;
    return ev;
}

// Chiitoi interpretation: 2 han, fixed 25 fu. Only shape-independent
// yaku can combine; ryanpeikou is not awarded on top of chiitoi.
Eval evaluateChiitoi(const Counts& full, const ScoreContext& ctx) {
    Eval ev;
    auto add = [&](const char* name, int han) {
        if (han > 0) ev.yaku.push_back({name, han});
        ev.yakuHan += han;
    };
    bool allSimple = true, allTOH = true, anyHonor = false;
    int suits = 0;
    for (int t = 0; t < kTileTypes; ++t) {
        if (full[t] == 0) continue;
        if (!isSimple(t)) allSimple = false;
        if (!isTerminalOrHonor(t)) allTOH = false;
        if (isHonor(t)) anyHonor = true;
        if (t < 27) suits |= 1 << (t / 9);
    }
    if (ctx.riichi > 0) add("riichi", ctx.riichi);
    if (ctx.ippatsu && ctx.riichi > 0) add("ippatsu", 1);
    if (ctx.tsumo) add("menzen tsumo", 1);
    add("chiitoi", 2);
    if (allSimple) add("tanyao", 1);
    if (allTOH) {
        if (anyHonor) add("honchantai", 2);
        else add("junchantai", 3);
    }
    if (suits == 1 || suits == 2 || suits == 4) {
        if (anyHonor) add("honitsu", 3);
        else add("chinitsu", 6);
    }
    ev.valid = ev.yakuHan > 0;
    ev.fu = 25;
    return ev;
}

namespace {

// Fill payments for a winning (han, fu). Sanma tsumo (Majsoul /
// Tenhou ranked rules) keeps the standard split with tsumo-son: for a
// non-dealer winner the non-dealer opponent pays ceil100(B) and the
// dealer opponent pays ceil100(2B), where B is the ron base points;
// the missing 4th player's share simply vanishes (e.g. mangan tsumo
// is 2000 from the non-dealer + 4000 from the dealer = 6000 total).
// A dealer winner collects ceil100(2B) from each opponent.
void fillPayments(int han, int fu, bool dealer, const ScoreContext& ctx,
                  ScoreResult& r) {
    int ronChild, ronDealer, shareChild, shareDealer;
    if (han >= 13) { // kazoe yakuman (single; multiples are a later step)
        ronChild = 32000; ronDealer = 48000; shareChild = 8000; shareDealer = 16000;
    } else if (han >= 11) {
        ronChild = 24000; ronDealer = 36000; shareChild = 6000; shareDealer = 12000;
    } else if (han >= 8) {
        ronChild = 16000; ronDealer = 24000; shareChild = 4000; shareDealer = 8000;
    } else if (han >= 6) {
        ronChild = 12000; ronDealer = 18000; shareChild = 3000; shareDealer = 6000;
    } else if (han >= 5) {
        ronChild = 8000; ronDealer = 12000; shareChild = 2000; shareDealer = 4000;
    } else {
        const int base = fu << (han + 2);
        if (base >= 2000) { // mangan by fu
            ronChild = 8000; ronDealer = 12000; shareChild = 2000; shareDealer = 4000;
        } else {
            ronChild = ceil100(4 * base);
            ronDealer = ceil100(6 * base);
            shareChild = ceil100(base);
            shareDealer = ceil100(2 * base);
        }
    }
    if (ctx.tsumo) {
        if (dealer) {
            r.tsumoFromDealer = shareDealer;
            r.tsumoFromNonDealer = shareDealer;
            r.totalPoints = 2 * shareDealer;
        } else {
            r.tsumoFromNonDealer = shareChild;
            r.tsumoFromDealer = shareDealer;
            r.totalPoints = shareChild + shareDealer;
        }
    } else {
        r.ronPoints = dealer ? ronDealer : ronChild;
        r.totalPoints = r.ronPoints;
    }
}

int countDora(const Counts& full, const std::vector<Meld>& melds,
              const ScoreContext& ctx) {
    auto countFor = [&](const std::vector<int>& indicators) {
        int n = 0;
        for (int ind : indicators) {
            const int d = doraTile(ind);
            n += full[d];
            for (const auto& m : melds)
                for (int t : m.tiles) if (t == d) ++n;
        }
        return n;
    };
    int n = countFor(ctx.doraIndicators);
    if (ctx.riichi > 0) n += countFor(ctx.uraIndicators);
    return n;
}

} // namespace

ScoreResult scoreHand(const Counts& closed, const std::vector<Meld>& melds,
                      int winTile, const ScoreContext& ctx) {
    ScoreResult result;
    Counts full = closed;
    full[winTile]++;

    bool menzen = true;
    std::vector<Group> meldGroups;
    for (const auto& m : melds) {
        Group g = meldGroup(m);
        if (g.open) menzen = false;
        meldGroups.push_back(g);
    }

    // Dora counts do not depend on the decomposition.
    const int dora = countDora(full, melds, ctx);
    const int bonusHan = dora + ctx.redFives + ctx.nukidora;

    Eval best;
    int bestTotal = -1;
    auto consider = [&](const Eval& ev) {
        if (!ev.valid) return;
        ScoreResult probe;
        fillPayments(ev.yakuHan + bonusHan, ev.fu,
                     ctx.seatWind == 27, ctx, probe);
        const bool better =
            probe.totalPoints > bestTotal ||
            (probe.totalPoints == bestTotal &&
             (ev.yakuHan > best.yakuHan ||
              (ev.yakuHan == best.yakuHan && ev.fu > best.fu)));
        if (better) {
            best = ev;
            bestTotal = probe.totalPoints;
            result = probe;
        }
    };

    // Standard form: every decomposition x every winning-group choice.
    for (const auto& d : enumerateDecomps(full)) {
        std::vector<Group> sets = d.sets;
        sets.insert(sets.end(), meldGroups.begin(), meldGroups.end());
        const int closedSets = static_cast<int>(d.sets.size());
        for (int w = -1; w < closedSets; ++w) {
            Wait wait;
            std::vector<Group> s = sets;
            if (w < 0) {
                if (d.pair != winTile) continue;
                wait = Wait::Tanki;
            } else {
                const Group& g = d.sets[w];
                if (g.sequence) {
                    if (winTile < g.tile || winTile > g.tile + 2) continue;
                    const int pos = winTile - g.tile;
                    if (pos == 1) wait = Wait::Kanchan;
                    else if (pos == 0)
                        wait = g.tile % 9 == 6 ? Wait::Penchan : Wait::Ryanmen;
                    else
                        wait = g.tile % 9 == 0 ? Wait::Penchan : Wait::Ryanmen;
                } else {
                    if (g.tile != winTile) continue;
                    wait = Wait::Shanpon;
                    if (!ctx.tsumo) s[w].open = true; // ron triplet is open
                }
            }
            consider(evaluate(s, d.pair, wait, ctx, menzen));
        }
    }

    // Chiitoi form (closed hands only, 7 distinct pairs).
    if (melds.empty()) {
        int pairs = 0;
        bool chiitoi = true;
        for (int t = 0; t < kTileTypes; ++t) {
            if (full[t] == 2) pairs++;
            else if (full[t] != 0) chiitoi = false;
        }
        if (chiitoi && pairs == 7) consider(evaluateChiitoi(full, ctx));
    }

    if (!best.valid) return ScoreResult{};
    result.win = true;
    result.han = best.yakuHan + bonusHan;
    result.fu = best.fu;
    result.yaku = best.yaku;
    result.dora = dora;
    result.akadora = ctx.redFives;
    result.nukidora = ctx.nukidora;
    return result;
}

} // namespace sanma
