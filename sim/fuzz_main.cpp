// sim_fuzz: invariant fuzz over full hanchan games with mixed
// random / heuristic lineups. Asserts tile conservation (108),
// score conservation (scores + pool == 105000), hand-size sanity,
// and that the engine never accepts an illegal action.

#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "engine.h"
#include "players.h"

using namespace sim;

int main(int argc, char** argv) {
    long targetKyoku = 1000;
    uint64_t seed = 1;
    for (int i = 1; i < argc; ++i) {
        if (!std::strcmp(argv[i], "--kyoku") && i + 1 < argc)
            targetKyoku = std::atol(argv[++i]);
        else if (!std::strcmp(argv[i], "--seed") && i + 1 < argc)
            seed = std::strtoull(argv[++i], nullptr, 10);
    }
    long kyokuDone = 0, violations = 0, fallbacks = 0;
    int games = 0;
    std::vector<std::string> firstViolations;
    while (kyokuDone < targetKyoku) {
        RandomPlayer r1(seed * 1000003ULL + games * 3 + 0);
        RandomPlayer r2(seed * 1000003ULL + games * 3 + 1);
        RandomPlayer r3(seed * 1000003ULL + games * 3 + 2);
        HeuristicPlayer h1, h2;
        std::array<Player*, 3> lineup;
        switch (games % 4) {
            case 0: lineup = {&r1, &h1, &r2}; break;
            case 1: lineup = {&h1, &r1, &h2}; break;
            case 2: lineup = {&r1, &r2, &r3}; break;
            default: lineup = {&h1, &h2, &r1}; break;
        }
        EngineOptions opt;
        opt.validate = true;
        opt.onViolation = [&](const std::string& m) {
            if (firstViolations.size() < 10) firstViolations.push_back(m);
        };
        HanchanResult res = playHanchan(lineup, seed + games * 7919ULL, opt);
        kyokuDone += static_cast<long>(res.kyoku.size());
        violations += res.violations;
        fallbacks += res.fallbacks;
        ++games;
    }
    std::printf("fuzz: %d hanchan, %ld kyoku, violations=%ld, fallbacks=%ld\n",
                games, kyokuDone, violations, fallbacks);
    for (const auto& m : firstViolations) std::printf("  VIOLATION: %s\n", m.c_str());
    if (violations > 0) {
        std::printf("FUZZ FAILED\n");
        return 1;
    }
    std::printf("FUZZ OK\n");
    return 0;
}
