// sanma-ai v0 bot: speaks the mjai protocol on stdin/stdout.
//
// Input : one JSON array of mjai events per line.
// Output: one JSON action object per input line. When no real action is
//         required the bot answers {"type":"none"}.
//
// v0 strategy (menzen only, sanma):
//   * tsumo agari whenever the hand is complete (closed tsumo always has a yaku)
//   * always nukidora (kita) when holding North on our draw
//   * riichi on tenpai when the best tenpai discard keeps >= 2 winning copies
//   * otherwise discard by (lowest shanten, highest ukeire) from the engine
//   * ron only while riichi'd; no pon/chi/kan at all
//
// TODO(v1): furiten check for ron, EV-based discards, push/fold judgement,
//           calls, placement-aware endgame.

#include "shanten.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <iostream>
#include <string>
#include <vector>

using nlohmann::json;
using namespace sanma;

namespace {

struct Bot {
    int id = -1;                       // our seat, from start_game
    std::vector<std::string> hand;     // our tiles, mjai strings (red kept)
    std::string drawn;                 // tile from the latest own tsumo
    bool riichi = false;               // riichi accepted
    bool riichiDeclared = false;       // we declared reach, awaiting acceptance
    bool pendingReach = false;         // must discard as the reach follow-up
    std::string reachDiscard;          // planned discard for the reach
    bool reachDiscardTsumogiri = false;
    int kita = 0;                      // nukidora count

    Counts counts() const { return countsFromTiles(hand); }

    void removeFromHand(const std::string& tile) {
        // Prefer removing the exact string; fall back to same type
        // (e.g. event says "5p" but we hold "5pr").
        auto it = std::find(hand.begin(), hand.end(), tile);
        if (it == hand.end()) {
            int idx = tileIndex(tile);
            it = std::find_if(hand.begin(), hand.end(), [&](const std::string& t) {
                return tileIndex(t) == idx;
            });
        }
        if (it != hand.end()) hand.erase(it);
    }

    // Pick the concrete tile string to discard for a chosen tile type.
    // Keeps a red five when a normal copy of the same type exists.
    std::string pickTileString(int type) const {
        std::string red;
        for (const auto& t : hand) {
            if (tileIndex(t) != type) continue;
            if (!isRedFive(t)) return t;
            red = t;
        }
        return red;
    }

    json actOnTsumo() {
        Counts c = counts();
        if ((int)hand.size() % 3 == 2 && shanten(c) == -1) {
            return {{"type", "hora"}, {"actor", id}, {"target", id}, {"pai", drawn}};
        }
        if (riichiDeclared || riichi) {
            // Riichi'd hand cannot change: tsumogiri (agari handled above).
            return {{"type", "dahai"}, {"actor", id}, {"pai", drawn}, {"tsumogiri", true}};
        }
        if (c[kNorth] > 0) {
            return {{"type", "nukidora"}, {"actor", id}, {"pai", "N"}};
        }
        // Riichi decision: among discards that keep tenpai, take the one
        // with the most winning copies left.
        if (!riichi && !riichiDeclared) {
            int bestType = -1, bestUkeire = -1;
            for (const auto& e : evaluateDiscards(c)) {
                if (e.shanten == 0 && e.ukeire > bestUkeire) {
                    bestType = e.tile;
                    bestUkeire = e.ukeire;
                }
            }
            if (bestType >= 0 && bestUkeire >= 2) {
                reachDiscard = pickTileString(bestType);
                reachDiscardTsumogiri = (reachDiscard == drawn);
                pendingReach = true;
                riichiDeclared = true;
                return {{"type", "reach"}, {"actor", id}};
            }
        }
        int type = bestDiscard(c);
        std::string pai = pickTileString(type);
        return {{"type", "dahai"},
                {"actor", id},
                {"pai", pai},
                {"tsumogiri", pai == drawn}};
    }

    json actOnReachFollowUp() {
        pendingReach = false;
        return {{"type", "dahai"},
                {"actor", id},
                {"pai", reachDiscard},
                {"tsumogiri", reachDiscardTsumogiri}};
    }

    json actOnOthersDahai(const json& ev) {
        if (riichi) {
            std::string pai = ev.value("pai", "");
            Counts c = counts();
            int idx = tileIndex(pai);
            if (idx >= 0 && c[idx] < 4) {
                c[idx]++;
                if (shanten(c) == -1) {
                    return {{"type", "hora"},
                            {"actor", id},
                            {"target", ev.value("actor", -1)},
                            {"pai", pai}};
                }
            }
        }
        return {{"type", "none"}};
    }

    // Apply one event to the state.
    void apply(const json& ev) {
        const std::string type = ev.value("type", "");
        const int actor = ev.value("actor", -1);
        if (type == "start_game") {
            id = ev.value("id", -1);
        } else if (type == "start_kyoku") {
            hand.clear();
            drawn.clear();
            riichi = riichiDeclared = pendingReach = false;
            kita = 0;
            const auto& tehai = ev["tehai"];
            if (tehai.is_array() && id >= 0 && id < (int)tehai.size() &&
                tehai[id].is_array()) {
                for (const auto& t : tehai[id]) hand.push_back(t.get<std::string>());
            }
        } else if (type == "tsumo") {
            if (actor == id) {
                drawn = ev.value("pai", "");
                hand.push_back(drawn);
            }
        } else if (type == "dahai") {
            if (actor == id) removeFromHand(ev.value("pai", ""));
        } else if (type == "reach") {
            if (actor == id) riichiDeclared = true;
        } else if (type == "reach_accepted") {
            if (actor == id) riichi = true;
        } else if (type == "nukidora") {
            if (actor == id) {
                removeFromHand("N");
                kita++;
            }
        }
    }

    // Decide the response for a batch, based on its last event.
    json respond(const json& events) {
        if (!events.is_array() || events.empty()) return {{"type", "none"}};
        const json& last = events.back();
        const std::string type = last.value("type", "");
        const int actor = last.value("actor", -1);
        if (type == "tsumo" && actor == id) return actOnTsumo();
        if (type == "reach" && actor == id && pendingReach) return actOnReachFollowUp();
        if (type == "dahai" && actor != id) return actOnOthersDahai(last);
        return {{"type", "none"}};
    }
};

} // namespace

int main() {
    Bot bot;
    std::string line;
    while (std::getline(std::cin, line)) {
        if (line.empty()) continue;
        json events;
        try {
            events = json::parse(line);
        } catch (const std::exception&) {
            std::cout << "{\"type\":\"none\"}" << std::endl;
            continue;
        }
        if (events.is_array()) {
            for (const auto& ev : events) bot.apply(ev);
        }
        std::cout << bot.respond(events).dump() << std::endl;
    }
    return 0;
}
