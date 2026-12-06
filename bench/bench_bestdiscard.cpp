// Benchmark + correctness gate for bestDiscard().
//
// Generates a fixed set of random 14-tile hands from a sanma wall
// (manzu only 1m/9m; pinzu/souzu full; honors full; 108 tiles) with a
// seeded RNG, then:
//   check mode (default): compares bestDiscard() against the reference
//     path -- evaluateDiscards() + manual selection with the documented
//     tie-breaking (lowest shanten, then highest ukeire, then lowest
//     tile index) -- and fails if any hand disagrees.
//   time mode (default): times bestDiscard() over the same hands.
//
// Usage: bench_bestdiscard [--hands N] [--seed S] [--check-only|--time-only]

#include "shanten.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <numeric>
#include <random>
#include <vector>

namespace {

using namespace sanma;

// Sanma wall as tile indices: 1m, 9m, 1p-9p, 1s-9s, E S W N P F C,
// four copies each (108 tiles). Red fives are indistinguishable from
// normal fives in Counts, so they need no special handling here.
std::vector<int> sanmaWall() {
    std::vector<int> wall;
    auto add4 = [&wall](int idx) {
        for (int k = 0; k < 4; ++k) wall.push_back(idx);
    };
    add4(0); // 1m
    add4(8); // 9m
    for (int i = 9; i < 34; ++i) add4(i); // pinzu, souzu, honors
    return wall;
}

std::vector<Counts> makeHands(int n, std::uint32_t seed) {
    std::mt19937 rng(seed);
    const std::vector<int> wall = sanmaWall();
    std::vector<Counts> hands;
    hands.reserve(n);
    std::vector<int> deck;
    for (int h = 0; h < n; ++h) {
        deck = wall;
        std::shuffle(deck.begin(), deck.end(), rng);
        Counts c{};
        c.fill(0);
        for (int k = 0; k < 14; ++k) c[deck[k]]++;
        hands.push_back(c);
    }
    return hands;
}

// Reference implementation: the pre-optimization bestDiscard() logic,
// expressed through the (unchanged) public evaluateDiscards().
int referenceBestDiscard(const Counts& c) {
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

bool runCheck(const std::vector<Counts>& hands) {
    long mismatches = 0;
    long totalDiscards = 0, totalMinShanten = 0;
    for (const auto& h : hands) {
        int want = referenceBestDiscard(h);
        int got = bestDiscard(h);
        if (want != got) {
            if (mismatches < 5) {
                std::cout << "MISMATCH: reference=" << want << " (" << tileName(want)
                          << ") bestDiscard=" << got << " (" << tileName(got)
                          << ")\n";
            }
            mismatches++;
        }
        // Diagnostics: how many discards compete in pass 2.
        auto evals = evaluateDiscards(h);
        int minS = 99;
        for (const auto& e : evals) minS = std::min(minS, e.shanten);
        int k = 0;
        for (const auto& e : evals)
            if (e.shanten == minS) ++k;
        totalDiscards += static_cast<long>(evals.size());
        totalMinShanten += k;
    }
    const double n = static_cast<double>(hands.size());
    std::cout << "check: " << hands.size() << " hands, " << mismatches
              << " mismatches; avg discards/hand = " << totalDiscards / n
              << ", avg min-shanten discards/hand = " << totalMinShanten / n
              << "\n";
    return mismatches == 0;
}

void runTiming(const std::vector<Counts>& hands) {
    // Warmup (also produces the checksum baseline for this run).
    long checksum = 0;
    for (const auto& h : hands) checksum += bestDiscard(h);

    const auto t0 = std::chrono::steady_clock::now();
    long sum = 0;
    for (const auto& h : hands) sum += bestDiscard(h);
    const auto t1 = std::chrono::steady_clock::now();

    const double ms =
        std::chrono::duration<double, std::milli>(t1 - t0).count();
    const double perHandUs = ms * 1000.0 / hands.size();
    std::cout << "time: " << hands.size() << " hands in " << ms << " ms ("
              << perHandUs << " us/hand, checksum " << sum
              << (sum == checksum ? ", stable" : ", UNSTABLE") << ")\n";
}

} // namespace

int main(int argc, char** argv) {
    int nHands = 2000;
    std::uint32_t seed = 20261206;
    bool doCheck = true, doTime = true;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--hands") == 0 && i + 1 < argc)
            nHands = std::atoi(argv[++i]);
        else if (std::strcmp(argv[i], "--seed") == 0 && i + 1 < argc)
            seed = static_cast<std::uint32_t>(std::strtoul(argv[++i], nullptr, 10));
        else if (std::strcmp(argv[i], "--check-only") == 0)
            doTime = false;
        else if (std::strcmp(argv[i], "--time-only") == 0)
            doCheck = false;
    }

    const auto hands = makeHands(nHands, seed);
    bool ok = true;
    if (doCheck) ok = runCheck(hands);
    if (doTime) runTiming(hands);
    return ok ? 0 : 1;
}
