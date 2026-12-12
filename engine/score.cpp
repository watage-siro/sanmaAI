#include "score.h"

#include <algorithm>

namespace sanma {
// Dora for an indicator tile. Standard cycle, except manzu where the
// sanma wall only has 1m/9m: indicator 1m -> 9m, 9m -> 1m.
int scoreDoraTile(int ind) {
    if (ind < 27) {
        const int suit = ind / 9, num = ind % 9;
        if (suit == 0 && num == 0) return 8; // 1m -> 9m
        return suit * 9 + (num + 1) % 9;
    }
    if (ind < 31) return 27 + (ind - 27 + 1) % 4; // E->S->W->N->E
    return 31 + (ind - 31 + 1) % 3;               // P->F->C->P
}


namespace {

bool isHonor(int t) { return t >= 27; }
bool isTerminal(int t) { return t < 27 && (t % 9 == 0 || t % 9 == 8); }
bool isTerminalOrHonor(int t) { return isHonor(t) || isTerminal(t); }
bool isSimple(int t) { return t < 27 && t % 9 >= 1 && t % 9 <= 7; }
bool isDragon(int t) { return t >= 31; }
bool isWind(int t) { return t >= 27 && t <= 30; }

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
    if (ctx.riichi == 2 && menzen) add("double riichi", 2);
    else if (ctx.riichi == 1 && menzen) add("riichi", 1);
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

    // Ikkitsuukan: the 123/456/789 sequences of one suit among the
    // sets of THIS decomposition (a hand whose counts merely cover
    // 1-9 without a straight decomposition does not score it --
    // phase-2 audit, gap G1). Only pinzu/souzu bases are checked:
    // sanma manzu has no 2m-8m, so no manzu sequence can exist.
    for (int base : {9, 18}) {
        bool ok = true;
        for (int off : {0, 3, 6}) {
            bool found = false;
            for (const auto& g : sets)
                if (g.sequence && g.tile == base + off) found = true;
            if (!found) ok = false;
        }
        if (ok) add("ikkitsuukan", menzen ? 2 : 1);
    }

    // Shousangen: exactly two dragon triplets/quads plus the dragon
    // pair (the two triplets also score yakuhai above). Three
    // dragon triplets are daisangen, a yakuman pattern handled by
    // checkPatterns before this evaluation is ever consulted.
    {
        int dragonTrips = 0;
        for (const auto& g : sets)
            if (!g.sequence && isDragon(g.tile)) dragonTrips++;
        if (dragonTrips == 2 && isDragon(pair)) add("shousangen", 2);
    }

    // Sanshoku doukou: triplets/quads of one rank in all three
    // suits. Sanma manzu exists only at ranks 1 and 9, so those
    // are the only ranks that can complete the pattern.
    for (int r : {0, 8}) {
        bool ok = true;
        for (int t : {r, 9 + r, 18 + r}) {
            bool found = false;
            for (const auto& g : sets)
                if (!g.sequence && g.tile == t) found = true;
            if (!found) ok = false;
        }
        if (ok) add("sanshoku doukou", 2);
    }

    if (allTrip) add("toitoi", 2);
    // Closed triplets: the caller marks the ron winning triplet open,
    // so sanankou/suuankou counting and triplet fu both follow the
    // "ron triplet is open, tsumo triplet is closed" rule.
    int closedTrips = 0, kans = 0;
    for (const auto& g : sets) {
        if (!g.sequence && !g.open) closedTrips++;
        if (g.quad) kans++;
    }
    if (closedTrips >= 3) add("sanankou", 2);
    if (kans >= 3) add("sankantsu", 2);

    // Terminal/honor and suit yaku. Honchan/junchan need a sequence;
    // the all-triplet form is honroutou (stacks with toitoi).
    if (allTOH && allTrip) add("honroutou", 2);
    if (allTOH && anySeq) {
        if (anyHonor) add("honchantai", menzen ? 2 : 1);
        else add("junchantai", menzen ? 3 : 2);
    }
    if (oneSuit) {
        if (anyHonor) add("honitsu", menzen ? 3 : 2);
        else add("chinitsu", menzen ? 6 : 5);
    }

    // Fu. Computed even when the hand has no yaku (fuForCompleteHand
    // reuses it for situational-only wins, where the caller adds the
    // situational han on top of this fu).
    if (pinfuShape && menzen && ctx.tsumo) {
        ev.fu = 20; // pinfu tsumo
    } else {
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
    }

    if (ev.yakuHan == 0) return ev; // no yaku: not a win
    ev.valid = true;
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
    if (ctx.riichi == 2) add("double riichi", 2);
    else if (ctx.riichi == 1) add("riichi", 1);
    if (ctx.ippatsu && ctx.riichi > 0) add("ippatsu", 1);
    if (ctx.tsumo) add("menzen tsumo", 1);
    add("chiitoi", 2);
    if (allSimple) add("tanyao", 1);
    if (allTOH) { // chiitoi never scores honchantai
        if (anyHonor) add("honroutou", 2);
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

// Formula in score.h. All money in the engine flows through here.
Payments paymentsFor(int han, int fu, bool dealer, bool tsumo,
                     int yakumanCount) {
    long base;
    if (yakumanCount >= 1 || han >= 13)
        base = 8000L * std::max(yakumanCount, 1); // kazoe = 1 yakuman
    else if (han >= 11) base = 6000;
    else if (han >= 8) base = 4000;
    else if (han >= 6) base = 3000;
    else {
        const long raw = static_cast<long>(fu) << (han + 2);
        base = (han == 5 || raw >= 2000) ? 2000 : raw;
    }
    Payments p;
    if (!tsumo) {
        p.ron = ceil100(static_cast<int>(dealer ? 6 * base : 4 * base));
        p.total = p.ron;
    } else if (dealer) {
        const int share = ceil100(static_cast<int>(2 * base));
        p.tsumoFromDealer = share;
        p.tsumoFromNonDealer = share;
        p.total = 2 * share;
    } else {
        p.tsumoFromNonDealer = ceil100(static_cast<int>(base));
        p.tsumoFromDealer = ceil100(static_cast<int>(2 * base));
        p.total = p.tsumoFromNonDealer + p.tsumoFromDealer;
    }
    return p;
}

namespace {

int countDora(const Counts& full, const std::vector<Meld>& melds,
              const ScoreContext& ctx) {
    auto countFor = [&](const std::vector<int>& indicators) {
        int n = 0;
        for (int ind : indicators) {
            const int d = scoreDoraTile(ind);
            n += full[d];
            for (const auto& m : melds)
                for (int t : m.tiles) if (t == d) ++n;
            // Nukied Norths are not part of the hand, but Majsoul
            // also scans them for indicator dora: when an indicator
            // points at North (a West indicator), each nukied North
            // is one more dora, ON TOP of the flat +1 nukidora per
            // North in ScoreContext::nukidora (phase-2 audit, gap
            // G4; applies to ura indicators under the same riichi
            // gate as ordinary ura dora below).
            if (d == kNorth) n += ctx.nukidora;
        }
        return n;
    };
    int n = countFor(ctx.doraIndicators);
    if (ctx.riichi > 0) n += countFor(ctx.uraIndicators);
    return n;
}

bool isGreenTile(int t) { // 2/3/4/6/8s and hatsu
    return t == 19 || t == 20 || t == 21 || t == 23 || t == 25 || t == 32;
}

// Pattern (yakuman) check. On return, `count` is the yakuman count
// (0 = no yakuman) and `yaku` the pattern list (han = 13 per count).
// Doubles follow Majsoul: kokushi 13-wait, suuankou tanki, daisuushi,
// pure chuuren. Tsuuiisou stacks on daisuushi.
void checkPatterns(const Counts& full, const Counts& closed,
                   const std::vector<Meld>& melds,
                   const std::vector<Group>& meldGroups, int winTile,
                   const ScoreContext& ctx, bool menzen, int& count,
                   std::vector<YakuHan>& yaku) {
    count = 0;
    auto addP = [&](const char* name, int n) {
        yaku.push_back({name, 13 * n});
        count += n;
    };
    auto heavenly = [&]() {
        if ((ctx.tenhou || ctx.chiihou) && ctx.tsumo && menzen)
            addP(ctx.tenhou ? "tenhou" : "chiihou", 1);
    };

    // Kokushi musou (closed only): all tiles TOH, 13 distinct types.
    if (melds.empty()) {
        static const int kTOH[13] = {0, 8, 9, 17, 18, 26,
                                     27, 28, 29, 30, 31, 32, 33};
        bool allTOH = true;
        int distinct = 0;
        for (int t = 0; t < kTileTypes; ++t)
            if (full[t] > 0 && !isTerminalOrHonor(t)) allTOH = false;
        for (int t : kTOH) if (full[t] > 0) distinct++;
        if (allTOH && distinct == 13) {
            bool thirteen = true; // pre-win hand held all 13 types
            for (int t : kTOH) if (closed[t] == 0) thirteen = false;
            addP("kokushi musou", thirteen ? 2 : 1);
            heavenly();
            return;
        }
    }

    const auto decomps = enumerateDecomps(full);
    bool chiitoiShape = false;
    if (melds.empty()) {
        int pairs = 0;
        bool ok = true;
        for (int t = 0; t < kTileTypes; ++t) {
            if (full[t] == 2) pairs++;
            else if (full[t] != 0) ok = false;
        }
        chiitoiShape = ok && pairs == 7;
    }
    const bool shapeValid = !decomps.empty() || chiitoiShape;

    bool suuankou = false, tanki = false, daisuushi = false,
         shousuushi = false, daisangen = false;
    for (const auto& d : decomps) {
        std::vector<Group> sets = d.sets;
        sets.insert(sets.end(), meldGroups.begin(), meldGroups.end());
        if (sets.size() != 4) continue;
        bool allClosedTrip = true;
        int windSets = 0, dragonSets = 0;
        for (const auto& g : sets) {
            if (g.sequence || g.open) allClosedTrip = false;
            if (!g.sequence && isWind(g.tile)) windSets++;
            if (!g.sequence && isDragon(g.tile)) dragonSets++;
        }
        if (dragonSets == 3) daisangen = true;
        // Ron: the winning triplet counts as open, so a ron suuankou
        // needs the tanki interpretation (winTile == pair).
        if (allClosedTrip && (ctx.tsumo || winTile == d.pair)) {
            suuankou = true;
            if (winTile == d.pair) tanki = true;
        }
        if (windSets == 4) daisuushi = true;
        if (windSets == 3 && isWind(d.pair)) shousuushi = true;
    }
    if (suuankou) addP("suuankou", tanki ? 2 : 1);
    if (daisangen) addP("daisangen", 1);
    if (daisuushi) addP("daisuushi", 2);
    else if (shousuushi) addP("shousuushi", 1);

    if (shapeValid) {
        bool allHonor = true, allTerm = true, allGreen = true;
        auto scan = [&](int t) {
            if (!isHonor(t)) allHonor = false;
            if (!isTerminal(t)) allTerm = false;
            if (!isGreenTile(t)) allGreen = false;
        };
        for (int t = 0; t < kTileTypes; ++t) if (full[t] > 0) scan(t);
        for (const auto& m : melds) for (int t : m.tiles) scan(t);
        if (allHonor) addP("tsuuiisou", 1);
        if (allTerm) addP("chinroutou", 1);
        if (allGreen) addP("ryuuiisou", 1);
    }

    // Chuuren poutou (closed, single suit): 1112345678999 shape.
    if (melds.empty()) {
        for (int s = 0; s < 3; ++s) {
            bool pureSuit = true;
            for (int t = 0; t < kTileTypes; ++t)
                if (full[t] > 0 && t / 9 != s) pureSuit = false;
            if (!pureSuit) continue;
            const int b = s * 9;
            bool shape = full[b] >= 3 && full[b + 8] >= 3;
            for (int i = 0; i < 9; ++i) if (full[b + i] == 0) shape = false;
            if (!shape) continue;
            bool pure = closed[b] == 3 && closed[b + 8] == 3;
            for (int i = 1; i < 8; ++i) if (closed[b + i] != 1) pure = false;
            addP("chuuren poutou", pure ? 2 : 1);
        }
    }

    int kans = 0;
    for (const auto& m : melds)
        if (m.kind != MeldKind::Pon && m.kind != MeldKind::Chi) kans++;
    if (kans == 4 && shapeValid) addP("suukantsu", 1);

    if (shapeValid) heavenly();
}

// Invoke fn(Eval) for every interpretation of a complete hand:
// each standard decomposition x each winning-group choice, plus the
// chiitoi form. Shared by scoreHand (which keeps only interpretations
// with a yaku) and fuForCompleteHand (which needs the fu of the best
// interpretation even when no yaku is present).
template <typename F>
void forEachInterpretation(const Counts& closed,
                           const std::vector<Meld>& melds, int winTile,
                           const ScoreContext& ctx, F&& fn) {
    Counts full = closed;
    full[winTile]++;

    bool menzen = true;
    std::vector<Group> meldGroups;
    for (const auto& m : melds) {
        Group g = meldGroup(m);
        if (g.open) menzen = false;
        meldGroups.push_back(g);
    }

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
            fn(evaluate(s, d.pair, wait, ctx, menzen));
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
        if (chiitoi && pairs == 7) fn(evaluateChiitoi(full, ctx));
    }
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
    const bool dealer = ctx.seatWind == 27;

    // Yakuman patterns short-circuit the regular evaluation.
    int ycount = 0;
    std::vector<YakuHan> yyaku;
    checkPatterns(full, closed, melds, meldGroups, winTile, ctx, menzen,
                  ycount, yyaku);
    // v3.0 §5.1: only tenhou can reinterpret the opening hand.
    // Evaluating the actual draw first preserves it on ties.
    if (ctx.tenhou && ctx.tsumo && menzen) {
        for (int t = 0; t < kTileTypes; ++t) {
            if (t == winTile || !full[t]) continue;
            Counts before = full;
            --before[t];
            int count = 0;
            std::vector<YakuHan> patterns;
            checkPatterns(full, before, melds, meldGroups, t, ctx, menzen,
                          count, patterns);
            if (count > ycount) {
                ycount = count;
                yyaku.swap(patterns);
            }
        }
    }
    if (ycount > 0) {
        const Payments pay = paymentsFor(13 * ycount, 0, dealer,
                                         ctx.tsumo, ycount);
        result.win = true;
        result.han = 13 * ycount; // convention: 13 per yakuman count
        result.fu = 0;
        result.yakuman = ycount;
        result.yaku = yyaku;
        result.dora = dora;
        result.akadora = ctx.redFives;
        result.nukidora = ctx.nukidora;
        result.totalPoints = pay.total;
        result.ronPoints = pay.ron;
        result.tsumoFromDealer = pay.tsumoFromDealer;
        result.tsumoFromNonDealer = pay.tsumoFromNonDealer;
        return result;
    }

    Eval best;
    Payments bestPay;
    int bestTotal = -1;
    auto consider = [&](const Eval& ev) {
        if (!ev.valid) return;
        const Payments pay = paymentsFor(ev.yakuHan + bonusHan, ev.fu,
                                         dealer, ctx.tsumo, 0);
        const bool better =
            pay.total > bestTotal ||
            (pay.total == bestTotal &&
             (ev.yakuHan > best.yakuHan ||
              (ev.yakuHan == best.yakuHan && ev.fu > best.fu)));
        if (better) {
            best = ev;
            bestTotal = pay.total;
            bestPay = pay;
        }
    };

    // Standard form + chiitoi form, every interpretation.
    forEachInterpretation(closed, melds, winTile, ctx, consider);

    if (!best.valid) return ScoreResult{};
    result.win = true;
    result.han = best.yakuHan + bonusHan;
    result.fu = best.fu;
    result.yaku = best.yaku;
    result.yakuman = result.han >= 13 ? 1 : 0; // kazoe
    result.totalPoints = bestPay.total;
    result.ronPoints = bestPay.ron;
    result.tsumoFromDealer = bestPay.tsumoFromDealer;
    result.tsumoFromNonDealer = bestPay.tsumoFromNonDealer;
    result.dora = dora;
    result.akadora = ctx.redFives;
    result.nukidora = ctx.nukidora;
    return result;
}

int fuForCompleteHand(const Counts& closed, const std::vector<Meld>& melds,
                      int winTile, const ScoreContext& ctx) {
    // The situational-only caller fixes the han itself (situational
    // yaku + dora), so among the no-yaku interpretations the highest
    // fu is also the highest payment. Chiitoi contributes its fixed
    // 25 fu through evaluateChiitoi.
    int best = 0;
    forEachInterpretation(closed, melds, winTile, ctx,
                          [&](const Eval& ev) {
                              if (ev.fu > best) best = ev.fu;
                          });
    return best;
}

} // namespace sanma
