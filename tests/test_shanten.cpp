// Engine tests: shanten / ukeire / discard evaluation.
// Prints PASS/FAIL per case and a summary; exit code != 0 on any failure.

#include "shanten.h"

#include <iostream>
#include <string>
#include <vector>

namespace {

int g_pass = 0, g_fail = 0;

void check(const std::string& name, bool ok, const std::string& detail = "") {
    if (ok) {
        g_pass++;
        std::cout << "PASS " << name << "\n";
    } else {
        g_fail++;
        std::cout << "FAIL " << name << (detail.empty() ? "" : " : " + detail) << "\n";
    }
}

int shantenOf(std::vector<std::string> tiles) {
    return sanma::shanten(sanma::countsFromTiles(tiles));
}

void expectShanten(const std::string& name, std::vector<std::string> tiles, int want) {
    int got = shantenOf(tiles);
    check(name, got == want,
          "want " + std::to_string(want) + ", got " + std::to_string(got));
}

} // namespace

int main() {
    using namespace sanma;

    // --- shanten: winning / tenpai -------------------------------------
    // 345m 345p 345s 678s + EE (14 tiles)
    expectShanten("complete hand -> -1",
                  {"3m","4m","5m","3p","4p","5p","3s","4s","5s","6s","7s","8s","E","E"}, -1);
    // Same shape, 13 tiles, tanki wait on E.
    expectShanten("tenpai (tanki) -> 0",
                  {"3m","4m","5m","3p","4p","5p","3s","4s","5s","6s","7s","8s","E"}, 0);
    // Chiitoi tenpai: six pairs + single 7s.
    expectShanten("chiitoi tenpai -> 0",
                  {"1m","1m","2m","2m","3m","3m","4p","4p","5p","5p","6p","6p","7s"}, 0);
    check("chiitoi tenpai via shantenChiitoi",
          shantenChiitoi(countsFromTiles(
              {"1m","1m","2m","2m","3m","3m","4p","4p","5p","5p","6p","6p","7s"})) == 0);
    // Kokushi tenpai: 12 terminal/honor kinds + a pair of 1m.
    expectShanten("kokushi tenpai -> 0",
                  {"1m","9m","1p","9p","1s","9s","E","S","W","N","P","F","1m"}, 0);
    check("kokushi tenpai via shantenKokushi",
          shantenKokushi(countsFromTiles(
              {"1m","9m","1p","9p","1s","9s","E","S","W","N","P","F","1m"})) == 0);
    // Famous one-suit shape: 1112345678999m waits on 9m.
    expectShanten("1112345678999m -> 0",
                  {"1m","1m","1m","2m","3m","4m","5m","6m","7m","8m","9m","9m","9m"}, 0);

    // --- shanten: 1 and 2 (hand-verified) -------------------------------
    // 234m 345p | 34s 67s taatsu | EE pair | S float
    // standard: 8 - (2*2 mentsu + 2 taatsu + 1 pair) = 1
    expectShanten("1-shanten standard -> 1",
                  {"2m","3m","4m","3p","4p","5p","3s","4s","6s","7s","E","E","S"}, 1);
    // 234m 345p | 34s taatsu | EE pair | 6s S W floats
    // standard: 8 - (2*2 + 1 + 1) = 2
    expectShanten("2-shanten standard -> 2",
                  {"2m","3m","4m","3p","4p","5p","3s","4s","6s","E","E","S","W"}, 2);

    // --- ukeire ----------------------------------------------------------
    {
        auto c = countsFromTiles(
            {"3m","4m","5m","3p","4p","5p","3s","4s","5s","6s","7s","8s","E"});
        auto u = ukeire(c);
        check("tenpai ukeire is exactly {E x3}",
              u.size() == 1 && u[0].tile == tileIndex("E") && u[0].remaining == 3,
              "size=" + std::to_string(u.size()));
        check("tenpai ukeireTotal == 3", ukeireTotal(c) == 3);
    }
    {
        // 1-shanten hand above: 2s/5s/8s complete a sequence, E makes a triplet.
        auto c = countsFromTiles(
            {"2m","3m","4m","3p","4p","5p","3s","4s","6s","7s","E","E","S"});
        auto u = ukeire(c);
        bool has5s = false, has2s = false, has8s = false, hasE = false;
        for (auto& e : u) {
            if (e.tile == tileIndex("5s")) has5s = true;
            if (e.tile == tileIndex("2s")) has2s = true;
            if (e.tile == tileIndex("8s")) has8s = true;
            if (e.tile == tileIndex("E")) hasE = true;
        }
        check("1-shanten ukeire contains 5s", has5s);
        check("1-shanten ukeire contains 2s/8s", has2s && has8s);
        // Drawing E gives EEE + two taatsu but no pair: with 3 mentsu the
        // taatsu cap is 1, so the hand stays 1-shanten. E is NOT ukeire.
        check("1-shanten ukeire excludes E", !hasE);
    }
    {
        // Phantom manzu middles (audit 2026-12-08, P1-5): sanma has
        // no 2m..8m tiles, so they must never appear as ukeire, no
        // matter how much they would improve the shape on paper.
        // Tenpai whose ONLY completing tile is 2m (the fake 123m
        // sequence over a held 1m/3m kanchan): ukeire must be empty.
        auto fake = countsFromTiles(
            {"1m","3m","3p","4p","5p","3s","4s","5s","6s","7s","8s","E","E"});
        check("phantom fixture is tenpai (gated 0)",
              shantenGated(fake) == 0);
        check("phantom: fake-sequence tenpai has no ukeire",
              ukeire(fake).empty() && ukeireTotal(fake) == 0,
              "total=" + std::to_string(ukeireTotal(fake)));
        // 1-shanten hand (111p 222p 333s 44s + 1m + 9p floats):
        // the real improvements are 1m x3, 7p x4, 8p x4, 9p x3,
        // 4s x2 = 16; the fake 12m/13m taatsu draws (2m/3m, 4
        // copies each) must contribute nothing.
        auto h = countsFromTiles(
            {"1p","1p","1p","2p","2p","2p","3s","3s","3s","4s","4s","1m","9p"});
        check("phantom fixture is 1-shanten (gated 1)",
              shantenGated(h) == 1);
        bool anyPhantom = false;
        for (const auto& e : ukeire(h))
            if (e.tile >= 1 && e.tile <= 7) anyPhantom = true;
        check("phantom: no 2m..8m entries in ukeire", !anyPhantom);
        check("phantom: ukeireTotal counts real tiles only (16)",
              ukeireTotal(h) == 16,
              "total=" + std::to_string(ukeireTotal(h)));
    }

    // --- discard evaluation ----------------------------------------------
    {
        // Tenpai hand + drawn 2m. Discarding 2m keeps tanki-E (ukeire
        // 3). Discarding E would leave a hand whose only winning
        // tiles are 2m (pair) and 5m (234m + 55m pair) -- but 2m..8m
        // do not exist in sanma, so that hand's ukeire is 0 and the
        // best discard is the drawn 2m itself. (Pre-P1-5 the phantom
        // middles counted 4 - in-hand each and this fixture expected
        // ukeire 6 for the E discard; audit 2026-12-08.)
        auto c = countsFromTiles(
            {"3m","4m","5m","3p","4p","5p","3s","4s","5s","6s","7s","8s","E","2m"});
        int best = bestDiscard(c);
        check("bestDiscard keeps tenpai (2m, ukeire 3)", best == tileIndex("2m"),
              "got " + (best >= 0 ? tileName(best) : std::string("none")));
        bool found2m = false, foundE = false;
        for (auto& e : evaluateDiscards(c)) {
            if (e.tile == tileIndex("2m")) {
                found2m = true;
                check("discard 2m eval is (0, 3)", e.shanten == 0 && e.ukeire == 3,
                      "got (" + std::to_string(e.shanten) + ", " +
                          std::to_string(e.ukeire) + ")");
            }
            if (e.tile == tileIndex("E")) {
                foundE = true;
                check("discard E eval is (0, 0): waits are phantom",
                      e.shanten == 0 && e.ukeire == 0,
                      "got (" + std::to_string(e.shanten) + ", " +
                          std::to_string(e.ukeire) + ")");
            }
        }
        check("evaluateDiscards lists 2m and E", found2m && foundE);
    }

    // --- red fives ---------------------------------------------------------
    {
        auto withRed = countsFromTiles(
            {"2m","3m","4m","3p","4p","5pr","3s","4s","6s","7s","E","E","S"});
        auto plain = countsFromTiles(
            {"2m","3m","4m","3p","4p","5p","3s","4s","6s","7s","E","E","S"});
        check("5pr counts as 5p", withRed == plain);
        check("red five: same shanten",
              shanten(withRed) == shanten(plain) && shanten(withRed) == 1);
        check("tileIndex parses red fives",
              tileIndex("5mr") == tileIndex("5m") &&
                  tileIndex("5pr") == tileIndex("5p") &&
                  tileIndex("5sr") == tileIndex("5s") && isRedFive("5sr") &&
                  !isRedFive("5s"));
    }

    // --- reference cross-checks (see docs/references.md) -------------------
    // Chiitoi with a four-of-a-kind: the quad counts as ONE pair and ONE
    // kind (same formula as nyanten and mahjong-cpp: 6 - pairs + (7-kinds)).
    // 14 tiles: pairs=6 (incl. the 1m quad), kinds=6 -> 6-6+(7-6) = 1.
    check("chiitoi with quad (14 tiles) == 1",
          shantenChiitoi(countsFromTiles(
              {"1m","1m","1m","1m","2p","2p","3p","3p","4s","4s","5s","5s","6s","6s"})) == 1);
    // Overall this hand is actually standard-form tenpai:
    // 111m + 456s + 456s + 22p pair + 33p taatsu (+ floating 1m)
    // scores 2*3 + 1 + 1 = 8 -> shanten 0. (An earlier draft of this
    // test wrongly expected 1; the double sequence in 44s55s66s is easy
    // to miss by hand.)
    expectShanten("chiitoi with quad: overall -> 0 (standard tenpai)",
                  {"1m","1m","1m","1m","2p","2p","3p","3p","4s","4s","5s","5s","6s","6s"}, 0);
    // 13 tiles: pairs=5, kinds=6 -> 6-5+(7-6) = 2.
    check("chiitoi with quad (13 tiles) == 2",
          shantenChiitoi(countsFromTiles(
              {"1m","1m","1m","1m","2p","2p","3p","3p","4s","4s","5s","5s","6s"})) == 2);
    // Kokushi 13-wait: all 13 kinds, no pair -> 0.
    expectShanten("kokushi 13-wait -> 0",
                  {"1m","9m","1p","9p","1s","9s","E","S","W","N","P","F","C"}, 0);
    check("kokushi 13-wait via shantenKokushi",
          shantenKokushi(countsFromTiles(
              {"1m","9m","1p","9p","1s","9s","E","S","W","N","P","F","C"})) == 0);
    // Kokushi complete: 13 kinds + a pair -> -1 (standard form cannot be -1
    // here, so this also proves the min() picks kokushi).
    expectShanten("kokushi complete -> -1",
                  {"1m","9m","1p","9p","1s","9s","E","S","W","N","P","F","C","C"}, -1);
    // Kokushi 1-shanten: 12 kinds, no pair, one off-suit tile (5p).
    check("kokushi no-pair 12 kinds == 1",
          shantenKokushi(countsFromTiles(
              {"1m","9m","1p","9p","1s","9s","E","S","W","N","P","F","5p"})) == 1);
    // Triplet-heavy one-suit hand: 333/444/555/666 + floating 6m.
    // 4 mentsu + 1 float, no pair -> standard shanten 0.
    expectShanten("3334445556666m -> 0",
                  {"3m","3m","3m","4m","4m","4m","5m","5m","5m","6m","6m","6m","6m"}, 0);
    // Four-of-a-kind in standard form: 555p triplet + floating 5p,
    // plus 234m, 678s, EEE -> 4 mentsu + float -> 0.
    expectShanten("quad as triplet+float -> 0",
                  {"5p","5p","5p","5p","2m","3m","4m","6s","7s","8s","E","E","E"}, 0);
    // Sanma-shaped hand (manzu only 1m/9m): 111m, 99m pair, 345p, 345s,
    // 67s taatsu -> tenpai.
    expectShanten("sanma-shaped tenpai -> 0",
                  {"1m","1m","1m","9m","9m","3p","4p","5p","3s","4s","5s","6s","7s"}, 0);
    // Double sequences: standard (123m x2, 456p x2, tanki 7s) and
    // chiitoi (6 pairs + single) agree on 0.
    expectShanten("112233m445566p7s -> 0",
                  {"1m","1m","2m","2m","3m","3m","4p","4p","5p","5p","6p","6p","7s"}, 0);

    // --- value-aware discard tie-break -----------------------------------
    {
        // Chiitoi-shaped hands: 4 pairs (2p 5p 3s 7s) + 6 singletons.
        // Every singleton discard ties at (2 shanten, 15 ukeire) and
        // every pair discard is worse (3 shanten), so the pick is
        // decided purely by the cut order. (Verified against
        // evaluateDiscards when these tests were written.)
        auto chiitoiBase = [](std::vector<std::string> singles) {
            std::vector<std::string> t = {"2p", "2p", "5p", "5p",
                                          "3s", "3s", "7s", "7s"};
            t.insert(t.end(), singles.begin(), singles.end());
            return countsFromTiles(t);
        };
        auto expectPick = [&](const std::string& name, const Counts& c,
                              int got, const std::string& wantTile) {
            check(name, got == tileIndex(wantTile),
                  "want " + wantTile + ", got " +
                      (got >= 0 ? tileName(got) : std::string("none")));
        };
        const int E = tileIndex("E"), S = tileIndex("S"), W = tileIndex("W");
        const int M1 = tileIndex("1m");

        // Non-dora 1m is cut before guest winds and number tiles.
        auto handA = chiitoiBase({"1m", "E", "W", "9s", "4p", "6s"});
        expectPick("tie-break: 1m before guest winds (ranked)",
                   handA, bestDiscardRanked(handA, S, S, {}, {}), "1m");
        expectPick("tie-break: 1m before guest winds (context-free)",
                   handA, bestDiscard(handA), "1m");
        // Context-free, winds (all guests) now beat number tiles; the
        // old scan-order tie-break would have cut 4p here.
        auto handC2 = chiitoiBase({"E", "W", "9s", "4p", "6s", "2s"});
        expectPick("tie-break: guest wind before numbers (context-free)",
                   handC2, bestDiscard(handC2), "E");
        // Manzu dora sits in the seat-wind zone: after a round wind...
        auto handB1 = chiitoiBase({"1m", "E", "9s", "4p", "6s", "2s"});
        expectPick("tie-break: round wind before manzu dora", handB1,
                   bestDiscardRanked(handB1, S, E, {M1}, {}), "E");
        // ...but before a pinzu/souzu terminal.
        auto handB2 = chiitoiBase({"1m", "9s", "4p", "6s", "2s", "8p"});
        expectPick("tie-break: manzu dora before 9s", handB2,
                   bestDiscardRanked(handB2, E, E, {M1}, {}), "1m");
        // Guest wind before seat wind; double wind is round-wind class.
        auto handC = chiitoiBase({"W", "S", "9s", "4p", "6s", "2s"});
        expectPick("tie-break: guest wind before seat wind", handC,
                   bestDiscardRanked(handC, S, E, {}, {}), "W");
        expectPick("tie-break: guest wind before double wind", handC2,
                   bestDiscardRanked(handC2, E, E, {}, {}), "W");
        auto handC3 = chiitoiBase({"E", "9s", "4p", "6s", "2s", "8p"});
        expectPick("tie-break: double wind before numbers", handC3,
                   bestDiscardRanked(handC3, E, E, {}, {}), "E");
        // North is protected (nukidora): guests E/W tie in zone 1 and
        // resolve by ascending type; N is never the pick here.
        auto handF = chiitoiBase({"N", "E", "W", "9s", "4p", "6s"});
        expectPick("tie-break: North protected, guest E first", handF,
                   bestDiscardRanked(handF, S, S, {}, {}), "E");

        // Synthetic evals: number subranks and protection, isolated
        // from hand-shape interactions.
        auto ev = [](const char* t, int s, int u) {
            return DiscardEval{tileIndex(t), s, u};
        };
        check("tie-break: terminal before 2/8 before 5",
              pickDiscardFromEvals({ev("9s", 2, 15), ev("2s", 2, 15),
                                    ev("5s", 2, 15)},
                                   -1, -1, {}, {}) == tileIndex("9s"));
        check("tie-break: equal subrank resolves by ascending type",
              pickDiscardFromEvals({ev("2s", 2, 15), ev("8p", 2, 15),
                                    ev("3p", 2, 15)},
                                   -1, -1, {}, {}) == tileIndex("8p"));
        check("tie-break: non-manzu dora is protected",
              pickDiscardFromEvals({ev("9s", 2, 15), ev("2s", 2, 15)}, -1,
                                   -1, {tileIndex("9s")}, {}) ==
                  tileIndex("2s"));
        check("tie-break: caller-protected type (red five) is protected",
              pickDiscardFromEvals({ev("5p", 2, 15), ev("9s", 2, 15)}, -1,
                                   -1, {}, {tileIndex("5p")}) ==
                  tileIndex("9s"));
        check("tie-break: North protected without dora context",
              pickDiscardFromEvals({ev("N", 2, 15), ev("9s", 2, 15)}, -1,
                                   -1, {}, {}) == tileIndex("9s"));

        // Cut-key zone sanity: guest < round < seat == dragon ==
        // manzu dora < numbers (outside-in) < protected.
        check("cut key: zone ordering",
              discardCutKey(W, S, E, false, false) <
                      discardCutKey(E, S, E, false, false) &&
                  discardCutKey(E, S, E, false, false) <
                      discardCutKey(S, S, E, false, false) &&
                  discardCutKey(S, S, E, false, false) ==
                      discardCutKey(tileIndex("P"), S, E, false, false) &&
                  discardCutKey(S, S, E, false, false) ==
                      discardCutKey(M1, S, E, true, false) &&
                  discardCutKey(M1, S, E, true, false) <
                      discardCutKey(tileIndex("9s"), S, E, false, false) &&
                  discardCutKey(tileIndex("9s"), S, E, false, false) <
                      discardCutKey(tileIndex("5s"), S, E, false, false) &&
                  discardCutKey(tileIndex("5s"), S, E, false, false) <
                      discardCutKey(tileIndex("N"), S, E, false, false));
        check("cut key: double wind == round wind class",
              discardCutKey(E, E, E, false, false) ==
                  discardCutKey(E, S, E, false, false));
    }

    // --- chiitoi gate (decision shanten) -------------------------------
    {
        // (a) 4 pairs + standard 3: gate OPEN, chiitoi counts.
        // 1m1m 9m9m 1p1p 9p9p + 2s3s taatsu + floats: standard best is
        // pair + 4 taatsu = 5 -> 3; chiitoi = 6 - 4 = 2.
        auto a = countsFromTiles(
            {"1m","1m","9m","9m","1p","1p","9p","9p","2s","3s","6s","8s","E"});
        check("gate (a): fixture has 4 pairs / standard 3 / chiitoi 2",
              pairCount(a) == 4 && shantenStandard(a) == 3 &&
                  shantenChiitoi(a) == 2);
        check("gate (a): open -> gated == chiitoi value",
              shantenGated(a) == 2);

        // (b) 4 pairs + standard 2: gate CLOSED, decision shanten is
        // the standard value even though chiitoi ties it, and the
        // gated ukeire no longer counts pair-completing draws (4s/9p
        // would take chiitoi to 1) -- only standard improvements
        // (triplet completions 2p/3s/7s/E) count.
        auto b = countsFromTiles(
            {"3m","4m","5m","2p","2p","3s","3s","7s","7s","E","E","9p","4s"});
        check("gate (b): fixture has 4 pairs / standard 2 / chiitoi 2",
              pairCount(b) == 4 && shantenStandard(b) == 2 &&
                  shantenChiitoi(b) == 2);
        check("gate (b): closed -> gated == standard",
              shantenGated(b) == shantenStandard(b));
        {
            bool hasE = false, has2p = false, has4s = false, has9p = false;
            for (const auto& e : ukeire(b)) {
                if (e.tile == tileIndex("E")) hasE = true;
                if (e.tile == tileIndex("2p")) has2p = true;
                if (e.tile == tileIndex("4s")) has4s = true;
                if (e.tile == tileIndex("9p")) has9p = true;
            }
            check("gate (b): ukeire keeps standard improvements (E/2p)",
                  hasE && has2p);
            check("gate (b): ukeire drops chiitoi-only draws (4s/9p)",
                  !has4s && !has9p);
        }

        // (c) 3 pairs + standard 4: gate CLOSED (too few pairs);
        // ungated shanten follows chiitoi (3), gated stays standard.
        auto c = countsFromTiles(
            {"2m","2m","8p","8p","4s","4s","1m","9m","1p","E","S","2s","3s"});
        check("gate (c): fixture has 3 pairs / standard 4 / chiitoi 3",
              pairCount(c) == 3 && shantenStandard(c) == 4 &&
                  shantenChiitoi(c) == 3 && shanten(c) == 3);
        check("gate (c): closed -> gated == standard (4)",
              shantenGated(c) == 4);

        // (d) 5 pairs + standard 3: gate OPEN.
        auto d = countsFromTiles(
            {"1m","1m","9m","9m","1p","1p","9p","9p","5s","5s","2s","6s","E"});
        check("gate (d): fixture has 5 pairs / standard 3 / chiitoi 1",
              pairCount(d) == 5 && shantenStandard(d) == 3 &&
                  shantenChiitoi(d) == 1);
        check("gate (d): open -> gated == chiitoi value",
              shantenGated(d) == 1);

        // Gate-open hands are bit-identical to the ungated value,
        // and a completed chiitoi (7 pairs, standard 3) still reads
        // -1 through the gated oracle (win detection stays exact).
        auto chiiWin = countsFromTiles(
            {"1m","1m","9m","9m","1p","1p","9p","9p","5s","5s","2s","2s","E","E"});
        check("gate: completed chiitoi reads -1 gated and ungated",
              shantenGated(chiiWin) == -1 && shanten(chiiWin) == -1);

        // (f) Scenario: 6p 7p7p 8p / 3s3s 4s 5s / SS WW PP.
        // Cutting 8p chases chiitoi: the result has 5 pairs and
        // chiitoi 1, but its standard form is still 2 (only the
        // 345s sequence is complete) -- the chiitoi line's 9-wide
        // pair-up ukeire beats the standard line under the UNGATED
        // numbers (both read 1-shanten). Cutting 7p completes
        // 678p + 345s for a genuine standard 1-shanten (ukeire 6:
        // the S/W/P triplet draws). The gate closes on the bait
        // (standard 2 < 3), so the gated pick must be 7p.
        auto h14 = countsFromTiles(
            {"6p","7p","7p","8p","3s","3s","4s","5s","S","S","W","W","P","P"});
        Counts bait = h14;
        bait[tileIndex("8p")]--;
        check("gate (f): bait is 5 pairs / chiitoi 1 / standard 2",
              pairCount(bait) == 5 && shantenChiitoi(bait) == 1 &&
                  shantenStandard(bait) == 2 && shanten(bait) == 1 &&
                  shantenGated(bait) == 2);
        {
            // Rebuild the pre-gate pick from ungated numbers.
            std::vector<DiscardEval> ev;
            Counts w = h14;
            for (int i = 0; i < kTileTypes; ++i) {
                if (w[i] == 0) continue;
                w[i]--;
                int base = shanten(w), tot = 0;
                Counts u = w;
                for (int t = 0; t < kTileTypes; ++t) {
                    if (u[t] >= 4) continue;
                    u[t]++;
                    if (shanten(u) < base) tot += 4 - w[t];
                    u[t]--;
                }
                ev.push_back({i, base, tot});
                w[i]++;
            }
            check("gate (f): ungated pick is the chiitoi bait (8p)",
                  pickDiscardFromEvals(ev, -1, -1, {}, {}) ==
                      tileIndex("8p"));
        }
        check("gate (f): gated bestDiscard takes the standard route (7p)",
              bestDiscard(h14) == tileIndex("7p"));

        // (g) Exception: chiitoi TENPAI whose pairs also form
        // sequences. 11p 22p 55p 66p 77p 99s + E: the 567p sequence
        // twice leaves the standard form at 1 (2 sets + pair-blocks),
        // so the bare gate (standard < 3) would read this tenpai as
        // 1-shanten. The chiitoi <= 0 exception keeps it at 0.
        auto g = countsFromTiles(
            {"1p","1p","2p","2p","5p","5p","6p","6p","7p","7p","9s","9s","E"});
        check("gate (g): fixture has 6 pairs / standard 1 / chiitoi 0",
              pairCount(g) == 6 && shantenStandard(g) == 1 &&
                  shantenChiitoi(g) == 0 && shanten(g) == 0);
        check("gate (g): exception -> gated == 0 (chiitoi tenpai)",
              shantenGated(g) == 0);

        // (h) Exception at completion: (g) + E is a completed
        // chiitoi whose standard form is still 1. The bare gate read
        // it as 1 (unfinished), breaking gated == -1 on complete
        // hands; with the exception it reads -1 again.
        auto h = countsFromTiles(
            {"1p","1p","2p","2p","5p","5p","6p","6p","7p","7p","9s","9s","E","E"});
        check("gate (h): fixture has 7 pairs / standard 1 / chiitoi -1",
              pairCount(h) == 7 && shantenStandard(h) == 1 &&
                  shantenChiitoi(h) == -1 && shanten(h) == -1);
        check("gate (h): exception -> gated == -1 (chiitoi win)",
              shantenGated(h) == -1);
    }

    // --- shantenStandardFor: closed part with melds fixed ----------
    {
        // Pon-split trap (sim seed 205): closed part 123456p + 23456s
        // with a 1s pon. Merged-count shanten splits the pon (pair +
        // 123s) and claims a win; with the pon fixed the closed part
        // is only tenpai.
        check("meld-aware: pon-split trap is tenpai, not complete",
              shantenStandardFor(countsFromTiles(
                                     {"1p","2p","3p","4p","5p","6p",
                                      "2s","3s","4s","5s","6s"}),
                                 3) == 0);
        // Kan-split trap (sim seed 154): closed part 567p 234s 78s SS
        // + White with a 9s kan: tenpai-shaped at best, never -1.
        check("meld-aware: kan-split trap is not complete",
              shantenStandardFor(countsFromTiles(
                                     {"5p","6p","7p","2s","3s","4s",
                                      "7s","8s","S","S","P"}),
                                 3) == 0);
        // A genuinely complete share: 123p 456p + pair 5s, two melds.
        check("meld-aware: complete closed share -> -1",
              shantenStandardFor(countsFromTiles(
                                     {"1p","2p","3p","4p","5p","6p",
                                      "5s","5s"}),
                                 2) == -1);
        // Four melds: only the pair remains in the closed part.
        check("meld-aware: pair-only closed part, target 0 -> -1",
              shantenStandardFor(countsFromTiles({"5s","5s"}), 0) == -1);
        // Target 4 must agree with shantenStandard.
        const Counts full = countsFromTiles(
            {"3m","4m","5m","3p","4p","5p","3s","4s","5s","6s","7s","8s","E"});
        check("meld-aware: target 4 == shantenStandard",
              shantenStandardFor(full, 4) == shantenStandard(full));
    }

    std::cout << "\n"
              << g_pass << " passed, " << g_fail << " failed\n";
    return g_fail == 0 ? 0 : 1;
}
