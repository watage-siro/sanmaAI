// Regret measurement (consult Q6-2): how much EV the shipped
// approximations (tier caps, Top-K pruning, root shanten-back,
// gamma discount, ron model) actually lose on real positions.
//
// Method: take menzen pure-discard positions from the same Gokujan
// review corpus as the agreement harness (same reconstruction:
// visible = zero, seat wind fixed to North, T = floor(remaining/3)
// (the gameplay conversion since bug 7; this tool used to round to
// nearest -- bug 13 / Codex trial finding)
// clamped [1, 12] then capped at 5 for these shanten), restricted
// to root shanten 1 or 2 and capped at 100 positions. For each
// position compute every discard's EV under EXACT params (Top-K
// off, tier caps off, gamma = 1, ron model off, shanten-back off)
// and the pick of the shipped DEFAULT params; regret is
//   exactEV(exact best) - exactEV(default pick),
// i.e. the loss attributable purely to the approximations and the
// batch-B model terms, in points. Runs in-process: at shanten
// <= 2 and T <= 5 the exact DP is bounded (the state explosion
// lives at high shanten).

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

#include "nlohmann/json.hpp"

#include "ev.h"
#include "shanten.h"

using namespace sanma;
using json = nlohmann::json;

namespace {

// Tile string -> type index, tolerant of the dataset's red-five
// spellings ("5pr"/"5sr", also "0p"/"0s"). -1 when not a tile.
// (Mirrors tools/agreement.cpp.)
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

std::string num2(double v) {
    std::ostringstream os;
    os.setf(std::ios::fixed);
    os.precision(2);
    os << v;
    return os.str();
}

std::string pct(double num, double den) {
    if (den <= 0) return "-";
    std::ostringstream os;
    os.setf(std::ios::fixed);
    os.precision(1);
    os << (100.0 * num / den) << "%";
    return os.str();
}

} // namespace

int main(int argc, char** argv) {
    std::string dataDir = argc > 1 ? argv[1] : "../gokujan";
    std::string outPath = argc > 2 ? argv[2] : "tools/regret-results.md";
    const long kMaxPositions = 100;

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

    EvParams exact;
    exact.topK = 0; // <= 0 disables Top-K pruning
    exact.tierCapsEnabled = false;
    exact.gamma = 1.0;
    exact.gammaPressure = 1.0;
    exact.ronModel = false;
    exact.enableShantenBack = false;
    const EvParams shipped; // defaults

    std::vector<double> regrets;
    double sumBestEv = 0.0;
    long skippedShanten = 0;

    for (const auto& path : files) {
        if ((long)regrets.size() >= kMaxPositions) break;
        std::ifstream in(path);
        json root;
        in >> root;
        for (const auto& m : root["moves"]) {
            if ((long)regrets.size() >= kMaxPositions) break;
            // Same position filter as the agreement harness.
            if (!m.contains("tehai")) continue;
            const json& player = m["player"];
            std::string playerAction = player.value("action", "");
            std::string coachAction = m["coach_top"].value("action", "");
            if (contains(playerAction, "\xE7\xAB\x8B\xE7\x9B\xB4") ||
                contains(coachAction, "\xE7\xAB\x8B\xE7\x9B\xB4"))
                continue; // reach-involved
            int playerType = -1;
            if (player.contains("tile") && player["tile"].is_string())
                playerType = parseTile(player["tile"].get<std::string>());
            int coachType = parseTile(stripDaPrefix(coachAction));
            if (playerType < 0 || coachType < 0) continue; // calls etc.
            if (!m["fuuros"].empty()) continue;            // open hand
            std::vector<std::string> tehai =
                m["tehai"].get<std::vector<std::string>>();
            if ((int)tehai.size() != 14) continue;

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

            int bestShanten = 99;
            for (int t = 0; t < kTileTypes; t++) {
                if (hand[t] == 0) continue;
                Counts after = hand;
                after[t]--;
                bestShanten = std::min(bestShanten, shanten(after));
            }
            if (bestShanten != 1 && bestShanten != 2) {
                skippedShanten++;
                continue;
            }
            // Same horizon cap as the agreement harness (5 here).
            turns = std::min(turns, 5);

            EvContext ctx;
            ctx.seatWind = 30; // North: never a seat in sanma (guest)
            ctx.roundWind = roundWindFromKyoku(m.value("kyoku", ""));
            ctx.doraIndicators = {};
            ctx.nukidora = 0;
            ctx.redFives = redFives;
            ctx.riichi = false;

            auto exactEvals =
                evaluateDiscardsEv(hand, visible, ctx, exact, turns);
            if (exactEvals.empty()) continue;
            std::map<int, double> exactEvByTile;
            for (const auto& e : exactEvals) exactEvByTile[e.tile] = e.ev;
            const double bestEv = exactEvals.front().ev;

            auto defEvals =
                evaluateDiscardsEv(hand, visible, ctx, shipped, turns);
            if (defEvals.empty()) continue;
            const int pick = defEvals.front().tile;
            auto it = exactEvByTile.find(pick);
            if (it == exactEvByTile.end()) continue;
            regrets.push_back(bestEv - it->second);
            sumBestEv += bestEv;
        }
    }

    if (regrets.empty()) {
        std::cerr << "no positions evaluated\n";
        return 1;
    }
    std::vector<double> sorted = regrets;
    std::sort(sorted.begin(), sorted.end());
    const long n = sorted.size();
    double sum = 0.0;
    long lt10 = 0, lt50 = 0, ge50 = 0;
    for (double r : sorted) {
        sum += r;
        if (r < 10.0)
            lt10++;
        else if (r < 50.0)
            lt50++;
        else
            ge50++;
    }
    const double mean = sum / n;
    const double median =
        (n % 2 == 1) ? sorted[n / 2] : 0.5 * (sorted[n / 2 - 1] + sorted[n / 2]);
    const double maxR = sorted.back();

    std::ostringstream os;
    os << "# Approximation regret vs exact EV (consult Q6-2)\n\n";
    os << "Positions: " << n << " menzen pure-discard positions with root "
          "shanten 1 or 2 from the Gokujan review corpus (same "
          "reconstruction and horizon as the agreement harness: visible "
          "= zero, seat wind North, T = floor(remaining/3) clamped "
          "[1, 12] then capped at 5). Skipped for shanten outside "
          "{1, 2}: "
       << skippedShanten << " contested moves.\n\n";
    os << "Exact params: Top-K off, tier caps off, gamma = 1, ron model "
          "off, root shanten-back off. Default pick: shipped EvParams "
          "defaults (all approximations and batch-B model terms on).\n\n";
    os << "| metric | value |\n|---|---|\n";
    os << "| mean regret | " << num2(mean) << " points |\n";
    os << "| median regret | " << num2(median) << " points |\n";
    os << "| max regret | " << num2(maxR) << " points |\n";
    os << "| mean exact best EV (scale) | " << num2(sumBestEv / n)
       << " points |\n";
    os << "| regret < 10 | " << pct(lt10, n) << " (" << lt10 << "/" << n
       << ") |\n";
    os << "| 10 <= regret < 50 | " << pct(lt50, n) << " (" << lt50 << "/" << n
       << ") |\n";
    os << "| regret >= 50 | " << pct(ge50, n) << " (" << ge50 << "/" << n
       << ") |\n";
    os << "\nReading: regret is the EV the shipped configuration leaves "
          "on the table per decision on these close-to-tenpai "
          "positions, measured against the unapproximated DP under "
          "the pre-batch-B model (gamma = 1, no ron). Small medians "
          "with a thin >= 50 tail mean the approximations mostly "
          "shuffle near-ties rather than cause real mistakes.\n";

    std::string report = os.str();
    std::cout << report;
    std::ofstream out(outPath);
    out << report;
    return 0;
}
