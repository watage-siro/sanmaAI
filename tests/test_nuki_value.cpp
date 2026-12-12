#include "nuki_value.h"

#include <cmath>
#include <iostream>
#include <sstream>

using namespace sanma;

Counts hand(const char* tiles) {
    Counts c{};
    std::istringstream in(tiles);
    for (std::string t; in >> t;) ++c.at(tileIndex(t));
    return c;
}

int main() {
    int failed = 0;
    auto check = [&](bool ok, const char* name) {
        failed += !ok;
        std::cout << (ok ? "PASS " : "FAIL ") << name << '\n';
    };
    static_assert(kNukiFeatureCount == 48);
    using G = NukiGuardClass;
    const auto single = hand("1p 2p 3p 4p 5p 6p 1s 2s 3s 6s 7s P P N");
    const auto kok = hand("1m 9m 1p 9p 1s 9s E S W N P F C 5p");
    const auto ex6 = hand("2p 2p 8p 2s 3s 5s 8s 8s S N N N P C");
    const auto ex8 = hand("1p 1p 4p 4p 6p 7p 5s 6s W N N F F C");
    check(classifyNukiGuard({}) == G::NoNorth, "no North");
    check(nukiGuardOkShared(single), "floating North");
    check(classifyNukiGuard(kok) == G::KokushiReject, "kokushi priority");
    NukiContext ctx;
    for (auto& c : {ex6, ex8}) {
        check(classifyNukiGuard(c) == G::StructuralReject, "structural");
        const auto f = computeNukiFeatures(c, ctx);
        const auto& x = f.x;
        bool finite = true;
        for (double v : x) finite &= std::isfinite(v);
        check(finite && x[0] == 1 && x[1] == c[kNorth], "finite features and counts");
        check(std::abs(x[22]+x[23]+x[24]-1) < 1e-9, "probability mass");
        check(std::abs(x[19]-1) < 1e-9, "one extra nuki without indicators");
        check(x[37] == (c == ex6 ? 3 : 4) && x[39] == 4, "pairs and honor types");
        check(x[42] == (x[5] <= 2) && x[43] == (x[3] <= 1) && x[45] == (x[16] >= 4),
              "hold thresholds");
        check(x[44] == x[42]*x[9] && x[46] == x[23]*x[19] && x[47] == x[2]*x[17],
              "feature interactions");
        check(std::isfinite(estimateNukiDelta(f)), "finite estimate");
    }
    // Regression anchors (default context): example6 reference delta
    // +79 must clear the threshold; example8 (-108, chiitoi) must not.
    check(estimateNukiDelta(computeNukiFeatures(ex6, ctx)) >
          kNukiValueModel.threshold, "example6 selects nuki");
    check(estimateNukiDelta(computeNukiFeatures(ex8, ctx)) <
          kNukiValueModel.threshold, "example8 holds");
    const auto sixPairs = hand("1m 1m 9m 9m 1p 1p 9p 9p 1s 1s P P E C");
    const auto noNorth = computeNukiFeatures(sixPairs, ctx);
    check(noNorth.x[37] == 6 && noNorth.x[38] == 1 && noNorth.x[39] == 3,
          "chiitoi tenpai without North");
    check(nukiValuePolicyApplies(ex6, ctx, false), "early");
    check(!nukiValuePolicyApplies(ex6, ctx, true), "pressure");
    check(!nukiValuePolicyApplies(single, ctx, false), "single");
    const auto four = hand("2p 2p 8p 2s 3s 5s 8s 8s S N N N N C");
    const auto pass = hand("1m 9m 1p 9p 1s 9s E E S W N N P F");
    check(nukiValuePolicyApplies(ex8, ctx, false), "two North");
    check(nukiValuePolicyApplies(ex6, ctx, false), "three North");
    check(!nukiValuePolicyApplies(four, ctx, false), "four North");
    check(!nukiValuePolicyApplies(kok, ctx, false), "kokushi excluded");
    check(classifyNukiGuard(pass) == G::Pass &&
          !nukiValuePolicyApplies(pass, ctx, false), "pass excluded with two North");
    check(!nukiValueSelects(15.0), "hold at 15 points");
    check(nukiValueSelects(std::nextafter(15.0, 16.0)), "select immediately above 15");
    ctx.junme = 6;
    check(nukiValuePolicyApplies(ex8, ctx, false), "last eligible draw");
    ctx.junme = 7;
    check(!nukiValuePolicyApplies(ex6, ctx, false), "late");
    ctx.visible.fill(4);
    auto empty = computeNukiFeatures(ex6, ctx);
    check(empty.x[0] == 1 && empty.x[23] == 0 && empty.x[19] == 0, "empty pool");
    check(empty.x[37] == 3 && empty.x[38] == 0 && empty.x[39] == 4 &&
          empty.x[40] == 5.0/14 && empty.x[41] == 0, "empty pool hand features");
    // A single possible replacement completes the white dragon pair.
    auto ready = hand("1p 2p 3p 4p 5p 6p 1s 2s 3s N N N P P");
    ctx.visible[tileIndex("P")] = 1;
    auto win = computeNukiFeatures(ready, ctx);
    check(win.x[25] == 10 && win.x[26] > 0, "certain replacement win");
    return failed != 0;
}
