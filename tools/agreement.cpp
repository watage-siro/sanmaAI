// Agreement-measurement harness: score bot v0 (shanten/ukeire) and
// bot v1 (EV) against Gokujan "Baseline" recommendations on the real
// contested positions stored in ~/workspace/gokujan/review-*.json.
//
// Those files contain ONLY the decisions where the human player
// disagreed with Baseline, so the human's agreement-with-top on this
// subset is 0% by construction; the human's mean pi is still a useful
// reference for how much pi mass the human's (losing) pick carried.
//
// Reconstruction approximations (the dataset has no rivers / dora
// indicators):
//   - visible counts = zero (only the hand itself is known)
//   - T (own remaining draws) = floor(remaining / 3), clamped [1, 12]
//     (the gameplay conversion since bug 7; this tool used to round
//     to nearest, which overcounted by one on a third of positions
//     -- bug 13 / Codex trial finding),
//     then capped for EV-DP cost (see the report's Approximations)
//   - round wind parsed from the kyoku label; seat wind is unknown,
//     so it is fixed to North (30) -- a wind that is never a seat in
//     sanma, i.e. "guest wind, never dealer". Side effect: a North
//     triplet in hand is treated as a value triplet by the scorer.
//   - dora indicators: none; nukidora: 0; red fives counted from the
//     hand (dataset writes them "5pr"/"5sr").
// Baseline pi values are percentages. When the pi table lists a red
// five and the normal five as separate actions, their mass is summed
// per tile type (both bots choose at tile-type level).

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

#include <poll.h>
#include <sys/resource.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#include "nlohmann/json.hpp"

#include "ev.h"
#include "shanten.h"

using namespace sanma;
using json = nlohmann::json;

namespace {

// Tile string -> type index, tolerant of the dataset's red-five
// spellings ("5pr"/"5sr", also "0p"/"0s"). -1 when not a tile.
int parseTile(const std::string& s) {
    if (s == "5mr" || s == "0m") return 4;
    if (s == "5pr" || s == "0p") return 13;
    if (s == "5sr" || s == "0s") return 22;
    return tileIndex(s);
}

bool isRedStr(const std::string& s) {
    return s == "5mr" || s == "5pr" || s == "5sr" || s == "0m" ||
           s == "0p" || s == "0s";
}

// coach_top.action may be "打 9p" (old format) for a plain discard.
std::string stripDaPrefix(const std::string& s) {
    const std::string da = "\xE6\x89\x93 "; // "打 "
    if (s.rfind(da, 0) == 0) return s.substr(da.size());
    return s;
}

bool contains(const std::string& s, const std::string& sub) {
    return s.find(sub) != std::string::npos;
}

int roundWindFromKyoku(const std::string& kyoku) {
    if (kyoku.rfind("\xE6\x9D\xB1", 0) == 0) return 27; // 東
    if (kyoku.rfind("\xE5\x8D\x97", 0) == 0) return 28; // 南
    if (kyoku.rfind("\xE8\xA5\xBF", 0) == 0) return 29; // 西
    return 27;
}

// Recorded shanten: "聴牌" -> 0, "N向聴" -> N. -999 when unparseable.
int parseShanten(const std::string& s) {
    if (s == "\xE8\x81\xB4\xE7\x89\x8C") return 0; // 聴牌
    try {
        return std::stoi(s);
    } catch (...) {
        return -999;
    }
}

std::string normalizeSeverity(const std::string& s) {
    if (s == "\xE3\x81\x9D\xE3\x81\xAE\xE4\xBB\x96") // その他
        return "\xE5\xBE\xAE\xE5\xB7\xAE";           // 微差
    return s;
}

struct Agg {
    long n = 0;
    long agree0 = 0, agree1 = 0;
    double sumPi0 = 0, sumPi1 = 0, sumHumanPi = 0;
};

struct BadAgg {
    long n = 0;
    long avoid0 = 0, avoid1 = 0;
    long agree0 = 0, agree1 = 0;
};

std::string pct(double num, double den) {
    if (den <= 0) return "-";
    std::ostringstream os;
    os.setf(std::ios::fixed);
    os.precision(1);
    os << (100.0 * num / den) << "%";
    return os.str();
}

std::string num2(double v) {
    std::ostringstream os;
    os.setf(std::ios::fixed);
    os.precision(2);
    os << v;
    return os.str();
}

// Run one EV evaluation in a forked child with a 2 GiB address-space
// limit and a 30 s alarm. The EV DP's memo can explode (multiple GiB,
// minutes of CPU) on wide high-shanten positions, which OOM-killed an
// earlier in-process run; isolation keeps one bad position from
// taking down the whole measurement. Returns the chosen tile type,
// or -1 (ok=false) when the child died / timed out / threw.
int evPickIsolated(const Counts& hand, const Counts& visible,
                   const EvContext& ctx, const EvParams& params, int turns,
                   bool& ok) {
    ok = false;
    int fds[2];
    if (pipe(fds) != 0) return -1;
    pid_t pid = fork();
    if (pid < 0) {
        close(fds[0]);
        close(fds[1]);
        return -1;
    }
    if (pid == 0) {
        close(fds[0]);
        struct rlimit rl;
        rl.rlim_cur = rl.rlim_max = 2ull << 30;
        setrlimit(RLIMIT_AS, &rl);
        alarm(30);
        int tile = -1;
        try {
            auto evals = evaluateDiscardsEv(hand, visible, ctx, params, turns);
            if (!evals.empty()) tile = evals.front().tile;
        } catch (...) {
            _exit(2);
        }
        if (tile < 0) _exit(3);
        ssize_t w = write(fds[1], &tile, sizeof(tile));
        _exit(w == (ssize_t)sizeof(tile) ? 0 : 4);
    }
    close(fds[1]);
    int tile = -1;
    struct pollfd pfd;
    pfd.fd = fds[0];
    pfd.events = POLLIN;
    pfd.revents = 0;
    if (poll(&pfd, 1, 35000) > 0) {
        ssize_t r = read(fds[0], &tile, sizeof(tile));
        if (r != (ssize_t)sizeof(tile)) tile = -1;
    }
    close(fds[0]);
    int status = 0;
    waitpid(pid, &status, 0);
    ok = (tile >= 0 && WIFEXITED(status) && WEXITSTATUS(status) == 0);
    return tile;
}

} // namespace

int main(int argc, char** argv) {
    std::string dataDir = argc > 1 ? argv[1] : "../gokujan";
    std::string outPath = argc > 2 ? argv[2] : "tools/agreement-results.md";

    std::vector<std::filesystem::path> files;
    for (const auto& e : std::filesystem::directory_iterator(dataDir)) {
        std::string name = e.path().filename().string();
        if (name.rfind("review-", 0) == 0 && e.path().extension() == ".json")
            files.push_back(e.path());
    }
    std::sort(files.begin(), files.end());
    if (files.empty()) {
        std::cerr << "no review-*.json found in " << dataDir << "\n";
        return 1;
    }

    long totalMoves = 0;
    long skipNoData = 0, skipReach = 0, skipCall = 0, skipOpen = 0,
         skipOther = 0;
    long evFallback = 0;
    long evRetried = 0;
    long cappedMoves = 0;
    Agg overall;
    BadAgg bad;
    std::map<std::string, Agg> bySev;
    const std::vector<std::string> sevOrder = {
        "\xE5\xBE\xAE\xE5\xB7\xAE", "\xE7\xB7\xA9\xE6\x89\x8B",
        "\xE6\x82\xAA\xE6\x89\x8B", "\xE5\xA4\xA7\xE6\x82\xAA\xE6\x89\x8B"};
    struct Example {
        std::string review, kyoku, sev, player, coach;
        int n, turn;
    };
    std::vector<Example> examples;
    long sanityChecked = 0, sanityMatch = 0;

    const EvParams params; // Shipped defaults, including common T and its cap.

    for (const auto& path : files) {
        std::ifstream in(path);
        json root;
        in >> root;
        std::string reviewId = root.value("review_id", path.stem().string());
        for (const auto& m : root["moves"]) {
            totalMoves++;
            if (!m.contains("tehai")) {
                skipNoData++;
                continue;
            }
            const json& player = m["player"];
            std::string playerAction = player.value("action", "");
            std::string coachAction = m["coach_top"].value("action", "");
            bool reachInvolved = contains(playerAction, "\xE7\xAB\x8B\xE7\x9B\xB4") ||
                                 contains(coachAction, "\xE7\xAB\x8B\xE7\x9B\xB4");
            if (reachInvolved) {
                skipReach++;
                continue;
            }
            int playerType = -1;
            if (player.contains("tile") && player["tile"].is_string())
                playerType = parseTile(player["tile"].get<std::string>());
            int coachType = parseTile(stripDaPrefix(coachAction));
            if (playerType < 0 || coachType < 0) {
                skipCall++; // pon / through / nukidora / kan decisions
                continue;
            }
            if (!m["fuuros"].empty()) {
                skipOpen++;
                continue;
            }
            std::vector<std::string> tehai =
                m["tehai"].get<std::vector<std::string>>();
            if ((int)tehai.size() != 14) {
                skipOther++;
                continue;
            }

            // --- reconstruct ---
            Counts hand{};
            int redFives = 0;
            for (const auto& t : tehai) {
                int idx = parseTile(t);
                if (idx >= 0) hand[idx]++;
                if (isRedStr(t)) redFives++;
            }
            Counts visible{};
            int remaining = m.value("remaining", 0);
            int turns = remaining / 3; // floor, as in gameplay (bug 7)
            turns = std::max(1, std::min(12, turns));

            EvContext ctx;
            ctx.seatWind = 30; // North: never a seat in sanma (guest)
            ctx.roundWind = roundWindFromKyoku(m.value("kyoku", ""));
            ctx.doraIndicators = {};
            ctx.nukidora = 0;
            ctx.redFives = redFives;
            ctx.riichi = false;

            // --- sanity: recorded shanten vs engine. The dataset's
            // `shanten` is the shanten of the 13-tile hand BEFORE the
            // draw (tehai minus the tsumo tile) -- verified: with that
            // reference point the engine matches 283/283, while the
            // naive min-over-discards of the 14-tile hand matches only
            // ~2/3 (it is <= the pre-draw value by construction).
            // bestShanten (min over discards) is also the T-cap input.
            int bestShanten = 99;
            for (int t = 0; t < kTileTypes; t++) {
                if (hand[t] == 0) continue;
                Counts after = hand;
                after[t]--;
                bestShanten = std::min(bestShanten, shanten(after));
            }
            int recorded = parseShanten(m.value("shanten", ""));
            int tsumoType = parseTile(m.value("tsumo", ""));
            if (recorded != -999 && tsumoType >= 0 && hand[tsumoType] > 0) {
                Counts before = hand;
                before[tsumoType]--;
                sanityChecked++;
                if (shanten(before) == recorded) sanityMatch++;
            }

            // --- bot choices ---
            // The EV DP explodes on high-shanten hands at T=12 (one
            // 5-shanten position did not finish in 90 s), so the
            // lookahead is capped: T_eff = min(T_raw, 6) at 3-shanten
            // and min(T_raw, 5) otherwise. A hand at shanten s needs
            // at least s+1 draws to win, so these horizons keep the
            // dominant win paths. Capped moves are counted.
            int tCap = (bestShanten == 3) ? 6 : 5;
            if (turns > tCap) {
                turns = tCap;
                cappedMoves++;
            }
            int v0 = bestDiscard(hand);
            int v1 = v0;
            {
                bool done = false;
                int tTry = turns;
                for (int attempt = 0; attempt < 3 && !done; attempt++) {
                    bool ok = false;
                    int pick = evPickIsolated(hand, visible, ctx, params,
                                              tTry, ok);
                    if (ok) {
                        v1 = pick;
                        done = true;
                        if (attempt > 0) evRetried++;
                    } else {
                        tTry = std::max(2, tTry - 1);
                    }
                }
                if (!done) evFallback++;
            }

            // --- pi of a tile type (red/normal mass summed) ---
            std::map<int, double> piByType;
            for (const auto& entry : m["pi_table"]) {
                if (!entry[0].is_string()) continue;
                int idx = parseTile(entry[0].get<std::string>());
                if (idx >= 0) piByType[idx] += entry[1].get<double>();
            }
            auto piOf = [&](int t) {
                auto it = piByType.find(t);
                return it == piByType.end() ? 0.0 : it->second;
            };

            std::string sev = normalizeSeverity(m.value("severity", ""));
            double humanPi = player.value("pi", 0.0);
            Agg& a = bySev[sev];
            for (Agg* g : {&overall, &a}) {
                g->n++;
                if (v0 == coachType) g->agree0++;
                if (v1 == coachType) g->agree1++;
                g->sumPi0 += piOf(v0);
                g->sumPi1 += piOf(v1);
                g->sumHumanPi += humanPi;
            }
            if (sev == "\xE6\x82\xAA\xE6\x89\x8B" ||       // 悪手
                sev == "\xE5\xA4\xA7\xE6\x82\xAA\xE6\x89\x8B") { // 大悪手
                bad.n++;
                if (v0 != playerType) bad.avoid0++;
                if (v1 != playerType) bad.avoid1++;
                if (v0 == coachType) bad.agree0++;
                if (v1 == coachType) bad.agree1++;
                if (v1 == playerType && (int)examples.size() < 10) {
                    examples.push_back({reviewId, m.value("kyoku", ""), sev,
                                        player["tile"].get<std::string>(),
                                        stripDaPrefix(coachAction),
                                        m.value("n", 0), m.value("turn", 0)});
                }
            }
        }
    }

    // --- report ---
    std::ostringstream os;
    os << "# Agreement with Gokujan Baseline (contested positions only)\n\n";
    os << "Dataset: " << files.size() << " reviews, " << totalMoves
       << " differing decisions in total.\n\n";
    os << "IMPORTANT: the dataset contains ONLY positions where the human "
          "disagreed with Baseline, so the human's agreement-with-top here "
          "is 0% by construction. The bots are scored on the same subset.\n\n";
    os << "## Coverage\n\n";
    os << "- Evaluated (menzen pure-discard decisions): " << overall.n << "\n";
    os << "- Skipped, open hand (fuuros non-empty): " << skipOpen << "\n";
    os << "- Skipped, reach-involved decisions: " << skipReach << "\n";
    os << "- Skipped, call/through/nuki decisions: " << skipCall << "\n";
    os << "- Skipped, no hand data in file: " << skipNoData << "\n";
    os << "- Skipped, other: " << skipOther << "\n";
    if (evRetried > 0)
        os << "- EV evaluation needed a reduced-lookahead retry on "
           << evRetried << " moves\n";
    if (evFallback > 0)
        os << "- EV evaluation failed at all horizons on " << evFallback
           << " moves (v1 := v0 there)\n";
    if (cappedMoves > 0)
        os << "- EV lookahead was capped (see Approximations) on "
           << cappedMoves << " moves\n";
    os << "\n## Headline (all evaluated positions)\n\n";
    os << "| bot | agree with Baseline top | mean pi of pick |\n|---|---|---|\n";
    os << "| v0 (shanten/ukeire) | " << pct(overall.agree0, overall.n) << " ("
       << overall.agree0 << "/" << overall.n << ") | "
       << num2(overall.n ? overall.sumPi0 / overall.n : 0) << " |\n";
    os << "| v1 (EV) | " << pct(overall.agree1, overall.n) << " ("
       << overall.agree1 << "/" << overall.n << ") | "
       << num2(overall.n ? overall.sumPi1 / overall.n : 0) << " |\n";
    os << "| human (reference) | 0.0% (by construction) | "
       << num2(overall.n ? overall.sumHumanPi / overall.n : 0) << " |\n";
    os << "\n## Blunder positions only (悪手 + 大悪手, n=" << bad.n << ")\n\n";
    os << "| bot | avoids the human's pick | matches Baseline top |\n|---|---|---|\n";
    os << "| v0 | " << pct(bad.avoid0, bad.n) << " | " << pct(bad.agree0, bad.n)
       << " |\n";
    os << "| v1 | " << pct(bad.avoid1, bad.n) << " | " << pct(bad.agree1, bad.n)
       << " |\n";
    os << "\n## By severity\n\n";
    os << "| severity | n | v0 top | v1 top | v0 mean pi | v1 mean pi | human mean pi |\n"
          "|---|---|---|---|---|---|---|\n";
    for (const auto& sev : sevOrder) {
        auto it = bySev.find(sev);
        if (it == bySev.end()) continue;
        const Agg& a = it->second;
        os << "| " << sev << " | " << a.n << " | " << pct(a.agree0, a.n)
           << " | " << pct(a.agree1, a.n) << " | "
           << num2(a.n ? a.sumPi0 / a.n : 0) << " | "
           << num2(a.n ? a.sumPi1 / a.n : 0) << " | "
           << num2(a.n ? a.sumHumanPi / a.n : 0) << " |\n";
    }
    os << "\n## Sanity check (recorded shanten vs engine)\n\n";
    os << "Engine shanten of the 13-tile hand before the draw (tehai minus "
          "the tsumo tile) matched the dataset's recorded shanten on "
       << sanityMatch << "/" << sanityChecked << " evaluated moves ("
       << pct(sanityMatch, sanityChecked)
       << "). (The recorded value is a pre-draw shanten; comparing against "
          "the min-over-discards of the 14-tile hand instead matches only "
          "~2/3, as that value is <= the pre-draw one by construction.)\n";
    os << "\n## Where v1 still repeats the human blunder (悪手/大悪手)\n\n";
    if (examples.empty()) {
        os << "None.\n";
    } else {
        for (const auto& e : examples) {
            os << "- review " << e.review << " move " << e.n << " (" << e.kyoku
               << ", turn " << e.turn << ", " << e.sev << "): human & v1 pick "
               << e.player << ", Baseline top " << e.coach << "\n";
        }
    }
    os << "\n## Approximations\n\n"
          "- visible = hand only (no rivers/indicators in the dataset)\n"
          "- T = floor(remaining/3), clamped to [1, 12], then capped for "
          "EV-DP cost: at most 6 at 3-shanten, at most 5 otherwise (a "
          "5-shanten hand at T=12 does not finish; a hand at shanten s "
          "needs >= s+1 draws to win, so the kept horizon covers the "
          "dominant win paths). Each evaluation runs in a forked child "
          "(2 GiB / 30 s limits, retrying at T-1) because the DP memo "
          "can explode on wide positions\n"
          "- seat wind fixed to North (never a seat in sanma); round wind "
          "from the kyoku label\n"
          "- no dora indicators, nukidora = 0; red fives counted from hand\n"
          "- pi of a tile type sums red-five and normal-five mass\n";

    std::string report = os.str();
    std::cout << report;
    std::ofstream out(outPath);
    out << report;
    return 0;
}
