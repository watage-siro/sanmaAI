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

    // --- discard evaluation ----------------------------------------------
    {
        // Tenpai hand + drawn 2m. Discarding 2m keeps tanki-E (ukeire 3),
        // but discarding E leaves 234m/345m flexibility: the 13-tile hand
        // wins on 2m (pair) and 5m (234m + 55m pair), ukeire 6. So the
        // best discard is E.
        auto c = countsFromTiles(
            {"3m","4m","5m","3p","4p","5p","3s","4s","5s","6s","7s","8s","E","2m"});
        int best = bestDiscard(c);
        check("bestDiscard keeps tenpai (E, ukeire 6)", best == tileIndex("E"),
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
                check("discard E eval is (0, 6)", e.shanten == 0 && e.ukeire == 6,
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

    std::cout << "\n"
              << g_pass << " passed, " << g_fail << " failed\n";
    return g_fail == 0 ? 0 : 1;
}
