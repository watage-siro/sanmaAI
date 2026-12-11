// Benchmark for the EV evaluator and shantenFast.
//
// Scenarios (all with visible = empty, non-dealer, East round):
//   A. shantenFast per-call time over fresh random 13/14-tile hands
//      (sanma wall and full wall), plus a repeat pass (memo hits).
//   B. evaluateDiscardsEv timings: tenpai T=10, 1-shanten T=10,
//      2-shanten T=10, and a wide 5-shanten hand at T=12 (the class
//      of position that OOM-killed the pre-fix evaluator; the report
//      in docs/consult-ev-scaling-result.md measured ~528 s / >6 GiB
//      for one such hand). With SANMA_EV_STATS defined (the Makefile
//      target does this), the DP cache occupancy is printed for the
//      5-shanten case.
//
// Usage: bench_ev [--repeat N]

#include "ev.h"
#include "shanten.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <random>
#include <vector>

namespace {

using namespace sanma;

double msSince(std::chrono::steady_clock::time_point a,
               std::chrono::steady_clock::time_point b) {
    return std::chrono::duration<double, std::milli>(b - a).count();
}

Counts handOf(std::vector<std::string> tiles) {
    return countsFromTiles(tiles);
}

EvContext benchCtx() {
    EvContext c;
    c.seatWind = 28; // S (non-dealer)
    c.roundWind = 27;
    return c;
}

// Random 13/14-tile hands; wallKind 0 = full wall, 1 = sanma wall.
std::vector<Counts> randomHands(int n, std::uint32_t seed) {
    std::mt19937 rng(seed);
    std::vector<Counts> out;
    std::vector<int> wall;
    for (int kind = 0; kind < 2; ++kind) {
        wall.clear();
        for (int t = 0; t < kTileTypes; ++t) {
            if (kind == 1 && t >= 1 && t <= 7) continue; // sanma manzu
            for (int k = 0; k < 4; ++k) wall.push_back(t);
        }
        for (int i = 0; i < n / 2; ++i) {
            std::vector<int> deck = wall;
            std::shuffle(deck.begin(), deck.end(), rng);
            Counts c{};
            c.fill(0);
            const int m = (i % 2 == 0) ? 13 : 14;
            for (int k = 0; k < m; ++k) c[deck[k]]++;
            out.push_back(c);
        }
    }
    return out;
}

void benchShantenFast() {
    const auto hands = randomHands(20000, 20261206u);
    long sink = 0;
    auto t0 = std::chrono::steady_clock::now();
    for (const auto& h : hands) sink += shantenFast(h);
    auto t1 = std::chrono::steady_clock::now();
    const double firstMs = msSince(t0, t1);
    t0 = std::chrono::steady_clock::now();
    for (const auto& h : hands) sink += shantenFast(h);
    t1 = std::chrono::steady_clock::now();
    const double repeatMs = msSince(t0, t1);
    std::cout << "shantenFast: " << hands.size() << " hands, first pass "
              << firstMs * 1e6 / hands.size() << " ns/call, repeat pass "
              << repeatMs * 1e6 / hands.size() << " ns/call (sink " << sink
              << ")\n";
}

void benchEvCase(const char* name, const Counts& hand14, int turns) {
    const Counts zero{};
    EvParams params;
    params.commonTurnCapEnabled = false; // Preserve historical raw DP cost comparisons.
    params.commonTurnEnabled = false; // Stored reference predates common T.
    std::cout << name << ": shanten(14)=" << shanten(hand14) << " T=" << turns
              << " ... " << std::flush;
    auto t0 = std::chrono::steady_clock::now();
#ifdef SANMA_EV_STATS
    EvStats st;
    auto r = evaluateDiscardsEv(hand14, zero, benchCtx(), params, turns, &st);
#else
    auto r = evaluateDiscardsEv(hand14, zero, benchCtx(), params, turns);
#endif
    auto t1 = std::chrono::steady_clock::now();
    std::cout << msSince(t0, t1) << " ms";
    if (!r.empty())
        std::cout << " (top " << tileName(r.front().tile) << " ev "
                  << r.front().ev << ")";
#ifdef SANMA_EV_STATS
    std::cout << " [cache " << st.cacheEntriesUsed << "/" << st.cacheCapacity
              << " entries, " << st.cacheEvictions << " evictions]";
#endif
    std::cout << "\n";
}

} // namespace

int main() {
    benchShantenFast();

    // Tenpai: 234p 567p 345s 67s 99s + 1m (waits 5s/8s after 1m cut).
    benchEvCase("EV tenpai    ", handOf({"2p", "3p", "4p", "5p", "6p", "7p",
                                         "3s", "4s", "5s", "6s", "7s", "9s",
                                         "9s", "1m"}),
                10);
    // 1-shanten: 345p 678p 234s 67s 9s E + 1m.
    benchEvCase("EV 1-shanten ", handOf({"3p", "4p", "5p", "6p", "7p", "8p",
                                         "2s", "3s", "4s", "6s", "7s", "9s",
                                         "E", "1m"}),
                10);
    // 2-shanten: 345p 678p 234s, floats 6s 9s E W + 1m.
    benchEvCase("EV 2-shanten ", handOf({"3p", "4p", "5p", "6p", "7p", "8p",
                                         "2s", "3s", "4s", "6s", "9s", "E",
                                         "W", "1m"}),
                10);
    // Wide 5-shanten: maximally scattered hand (shanten 5; almost
    // every draw improves it, ukeire of the best 13-tile reduction is
    // 107 copies). The pre-fix evaluator does not finish this hand at
    // T=12 (killed after 60 s in a 3 GiB address space; the consult
    // report measured ~528 s / >6 GiB for a sibling position).
    benchEvCase("EV 5-shanten ", handOf({"1m", "9m", "1p", "4p", "7p", "1s",
                                         "4s", "6s", "7s", "8s", "S", "P",
                                         "F", "F"}),
                12);
    return 0;
}
