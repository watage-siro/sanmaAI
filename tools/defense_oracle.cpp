// Defense D1 phase 1 oracle: cross-checks the shared
// PublicTracker (engine/defense.h) against an INDEPENDENT
// recomputation of the public-information state over real mjai
// logs (the Gokujan corpus in ../gokujan/logs).
//
// The two implementations share only the PublicInfo data shape:
//   * the tracker is incremental and closes a dahai ron window
//     when the next decisive event arrives;
//   * the oracle below works per kyoku with LOOKAHEAD: when it
//     steps over a dahai it scans forward for the event that
//     resolves the window (skipping the transparent reach_accepted
//     / dora / reach events), decides ron-vs-pass there, and
//     credits passes using event-index arithmetic (a seat is
//     eligible iff its reach_accepted index precedes the dahai
//     index).
// States are compared at EVERY event prefix of every kyoku, which
// is also the batch-boundary property: a consumer that receives
// the stream in arbitrary chunks (the bot) can never observe a
// pass committed early, because at no prefix does the pass exist
// before its resolving event.
//
// Run: ./build/defense_oracle ../gokujan/logs/*.jsonl
// Exit status is nonzero on any mismatch or stream anomaly.

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "defense.h"

using nlohmann::json;
using namespace sanma;

namespace {

bool isPlayEvent(const std::string& type) {
    return type == "tsumo" || type == "dahai" || type == "reach" ||
           type == "reach_accepted" || type == "nukidora" || type == "pon" ||
           type == "chi" || type == "daiminkan" || type == "ankan" ||
           type == "kakan" || type == "hora";
}

bool hasSeat(const json& e, const char* key) {
    const auto field = e.find(key);
    return field != e.end() && field->is_number_integer() &&
           (*field == 0 || *field == 1 || *field == 2);
}

bool isTile(const json& field) {
    return field.is_string() && tileIndex(field.get_ref<const std::string&>()) >= 0;
}

bool hasTile(const json& e, const char* key, bool allowHidden = false) {
    const auto field = e.find(key);
    return field != e.end() && (isTile(*field) || (allowHidden && *field == "?"));
}

// Validate before either implementation sees the event, including lookahead.
bool validEvent(const json& e, const std::string& type) {
    if (e.contains("actor") && !hasSeat(e, "actor")) return false;
    if (type == "dora") return hasTile(e, "pai") || hasTile(e, "dora_marker");
    if (!isPlayEvent(type)) return true;
    if (!hasSeat(e, "actor")) return false;
    if (type == "tsumo") return hasTile(e, "pai", true);
    if (type == "dahai") return hasTile(e, "pai");
    if (type == "hora") return hasSeat(e, "target"); // replay hora may omit pai
    if (type == "nukidora") return !e.contains("pai") || e["pai"] == "N";
    if (type == "reach" || type == "reach_accepted") return true;

    const bool open = type == "pon" || type == "chi" || type == "daiminkan";
    if (open && !hasSeat(e, "target")) return false;
    if (type != "ankan" && !hasTile(e, "pai")) return false;
    const auto consumed = e.find("consumed");
    if (consumed == e.end() || !consumed->is_array() ||
        !std::all_of(consumed->begin(), consumed->end(), isTile))
        return false;
    const auto count = consumed->size();
    if (type == "ankan" ? count != 4 :
        type == "kakan" ? (count != 3 && count != 4) :
        count != (type == "daiminkan" ? 3 : 2))
        return false;
    if (type == "chi") return true;
    if (type == "ankan" && e.contains("pai") && !hasTile(e, "pai")) return false;
    const auto& pai = e.contains("pai") ? e["pai"] : consumed->front();
    const int index = tileIndex(pai.get_ref<const std::string&>());
    return std::all_of(consumed->begin(), consumed->end(), [index](const json& tile) {
        return tileIndex(tile.get_ref<const std::string&>()) == index;
    });
}

struct PonHistory {
    std::array<std::array<std::vector<std::string>, kTileTypes>, 3> bySeat;

    bool accept(const json& event, const std::string& type) {
        if (type == "start_kyoku" || type == "end_kyoku" || type == "end_game") {
            bySeat = {};
            return true;
        }
        if (type != "pon" && type != "kakan") return true;

        const auto& pai = event["pai"].get_ref<const std::string&>();
        auto& pon = bySeat[event["actor"].get<int>()][tileIndex(pai)];
        auto tiles = event["consumed"].get<std::vector<std::string>>();
        if (type == "pon") {
            tiles.push_back(pai);
            std::sort(tiles.begin(), tiles.end());
            pon = std::move(tiles);
            return true;
        }

        // MJAI lists the original pon, while the simulator lists all
        // four tiles and may omit the red suffix on the added tile (pai).
        std::sort(tiles.begin(), tiles.end());
        if (pon.empty() ||
            (tiles.size() == 3 ? tiles != pon :
             !std::includes(tiles.begin(), tiles.end(), pon.begin(), pon.end())))
            return false;
        pon.clear();
        return true;
    }
};

// Feeds one event to the tracker; mirrors the bot's trackEvent.
void feedTracker(PublicTracker& tr, const json& e) {
    const std::string t = e.value("type", "");
    const int actor = e.value("actor", -1);
    if (t == "start_kyoku") tr.resetKyoku();
    else if (t == "tsumo") tr.onTsumo(actor);
    else if (t == "dahai") tr.onDahai(actor, tileIndex(e.value("pai", "")));
    else if (t == "reach") tr.onReach(actor);
    else if (t == "reach_accepted") tr.onReachAccepted(actor);
    else if (t == "nukidora") tr.onNukidora(actor);
    else if (t == "pon" || t == "chi" || t == "daiminkan")
        tr.onCall(actor, CallKind::Open);
    else if (t == "ankan") tr.onCall(actor, CallKind::Ankan);
    else if (t == "kakan") tr.onCall(actor, CallKind::Kakan);
    else if (t == "hora") tr.onHora(actor, e.value("target", -1));
    else if (t == "ryukyoku" || t == "end_kyoku") tr.onKyokuEnd();
}

bool isTransparent(const std::string& t) {
    return t == "reach" || t == "reach_accepted" || t == "dora" ||
           t == "start_game" || t == "end_game";
}

// Independent per-kyoku recomputation with lookahead resolution.
struct Oracle {
    PublicInfo info;
    bool reachPending[3] = {};
    int acceptedIdx[3] = {-1, -1, -1};
    // Open window (at most one dahai window can be open).
    bool wOpen = false;
    int wSeat = -1, wTile = -1, wDahaiIdx = -1, wDecisiveIdx = -1;
    bool wRonned = false;
    int anomalies = 0;

    void reset() {
        info.resetKyoku();
        for (int p = 0; p < 3; ++p) {
            reachPending[p] = false;
            acceptedIdx[p] = -1;
        }
        wOpen = false;
    }

    // Credit the open window's pass if it resolved as passed.
    void resolveWindow() {
        if (!wOpen) return;
        if (!wRonned)
            for (int q = 0; q < 3; ++q)
                if (q != wSeat && acceptedIdx[q] >= 0 &&
                    acceptedIdx[q] < wDahaiIdx)
                    info.seats[q].passedAfterRiichi[wTile] = true;
        wOpen = false;
    }

    // Step over event i of the kyoku (kev is the kyoku's full
    // event list, needed for the window lookahead).
    void step(const std::vector<json>& kev, int i, bool& doubleRon) {
        const json& e = kev[i];
        const std::string t = e.value("type", "");
        const int actor = e.value("actor", -1);
        // A window whose resolving event is THIS event closes
        // before the event itself is processed.
        if (wOpen && i == wDecisiveIdx) resolveWindow();
        if (actor < 0 || actor >= 3) return;
        if (t == "tsumo") {
            // Phase 4.1a: per-seat draw counts (labeler
            // SeatSt::draws semantics; rinshan draws are tsumo
            // events and count).
            info.seats[actor].draws++;
        } else if (t == "dahai") {
            if (wOpen) ++anomalies; // previous window never resolved
            const int tile = tileIndex(e.value("pai", ""));
            if (tile < 0) {
                // Invalid or missing pai: never index the state
                // with it. The tracker ignores such an event
                // (PublicTracker::onDahai validates its input),
                // so mirror that: count a stream anomaly and
                // leave the recomputed state untouched.
                ++anomalies;
                return;
            }
            SeatPublicInfo& s = info.seats[actor];
            s.discardCounts[tile]++;
            s.dahaiCount++;
            if (reachPending[actor]) {
                reachPending[actor] = false;
                s.riichiDeclared = true;
                s.riichiDeclTile = tile;
                s.riichiDeclOrdinal = s.dahaiCount;
            }
            // Lookahead: find the resolving event.
            wOpen = true;
            wSeat = actor;
            wTile = tile;
            wDahaiIdx = i;
            wRonned = false;
            wDecisiveIdx = static_cast<int>(kev.size()); // kyoku end
            for (int j = i + 1; j < static_cast<int>(kev.size()); ++j) {
                const std::string tj = kev[j].value("type", "");
                if (isTransparent(tj)) continue;
                if (tj == "hora") {
                    const int target = kev[j].value("target", -1);
                    const int hactor = kev[j].value("actor", -1);
                    if (target == actor) {
                        wRonned = true;
                        wDecisiveIdx = j;
                        // A second hora on the same discard right
                        // after is a double ron.
                        if (j + 1 < static_cast<int>(kev.size()) &&
                            kev[j + 1].value("type", "") == "hora" &&
                            kev[j + 1].value("target", -1) == actor)
                            doubleRon = true;
                    } else if (hactor != target) {
                        ++anomalies; // ron on a third party mid-window
                    }
                    // A tsumo hora (actor == target != discarder)
                    // cannot resolve this window; keep scanning is
                    // wrong though -- it ends the kyoku, and the
                    // discard before it already resolved earlier.
                    // Treat any hora as decisive-passed fallback:
                    if (!wRonned && wDecisiveIdx ==
                                         static_cast<int>(kev.size()))
                        wDecisiveIdx = j;
                    break;
                }
                wDecisiveIdx = j; // any other decisive event: passed
                break;
            }
        } else if (t == "reach") {
            reachPending[actor] = true;
        } else if (t == "reach_accepted") {
            info.seats[actor].riichi = true;
            acceptedIdx[actor] = i;
        } else if (t == "nukidora") {
            info.seats[actor].nukiCount++;
        } else if (t == "pon" || t == "chi" || t == "daiminkan") {
            info.seats[actor].meldCount++;
            info.seats[actor].openMeldCount++;
        } else if (t == "ankan") {
            // Closed kan: a meld for progression, but the hand
            // stays closed (openMeldCount unchanged).
            info.seats[actor].meldCount++;
        }
        // kakan: converts a pon, both counts unchanged. All
        // other event types carry no public-info change.
    }

    // After the kyoku's last event: a still-open window resolved
    // as passed at kyoku end (its decisive index is kev.size()).
    void finish() { resolveWindow(); }
};

std::string diffInfo(const PublicInfo& a, const PublicInfo& b) {
    for (int p = 0; p < 3; ++p) {
        const auto& x = a.seats[p];
        const auto& y = b.seats[p];
        std::string who = "seat " + std::to_string(p) + " ";
        if (x.discardCounts != y.discardCounts) return who + "discardCounts";
        if (x.dahaiCount != y.dahaiCount) return who + "dahaiCount";
        if (x.draws != y.draws) return who + "draws";
        if (x.riichi != y.riichi) return who + "riichi";
        if (x.riichiDeclared != y.riichiDeclared)
            return who + "riichiDeclared";
        if (x.riichiDeclTile != y.riichiDeclTile)
            return who + "riichiDeclTile";
        if (x.riichiDeclOrdinal != y.riichiDeclOrdinal)
            return who + "riichiDeclOrdinal";
        if (x.passedAfterRiichi != y.passedAfterRiichi)
            return who + "passedAfterRiichi";
        if (x.nukiCount != y.nukiCount) return who + "nukiCount";
        if (x.meldCount != y.meldCount) return who + "meldCount";
        if (x.openMeldCount != y.openMeldCount)
            return who + "openMeldCount";
    }
    return "unknown";
}

struct FileResult {
    long kyokus = 0;
    long prefixes = 0;
    long windows = 0;
    long playEvents = 0;
    long mismatches = 0;
    long anomalies = 0;
    bool doubleRon = false;
};

FileResult runFile(const std::string& path, bool verbose) {
    FileResult fr;
    std::ifstream in(path);
    if (!in) {
        std::printf("%s: cannot open\n", path.c_str());
        fr.mismatches++;
        return fr;
    }
    std::vector<json> events;
    PonHistory ponHistory{};
    std::string line;
    size_t lineNumber = 0;
    while (std::getline(in, line)) {
        ++lineNumber;
        if (line.empty()) continue;
        const json e = json::parse(line, nullptr, false);
        const std::string type = e.is_object() && e.contains("type") && e["type"].is_string()
                                     ? e["type"].get<std::string>() : "";
        if (type == "review_meta") continue;
        if (type.empty() || !validEvent(e, type)) {
            std::fprintf(stderr, "%s:%zu: malformed event (%s)\n",
                         path.c_str(), lineNumber, type.c_str());
            ++fr.anomalies;
            continue;
        }
        if (!ponHistory.accept(e, type)) {
            std::fprintf(stderr, "%s:%zu: kakan does not match an active pon\n",
                         path.c_str(), lineNumber);
            ++fr.anomalies;
            continue;
        }
        events.push_back(e);
    }
    // Split into kyokus: start_kyoku .. end_kyoku inclusive.
    PublicTracker tr;
    size_t i = 0;
    while (i < events.size()) {
        if (events[i].value("type", "") != "start_kyoku") {
            const auto type = events[i].value("type", "");
            if (isPlayEvent(type)) {
                std::fprintf(stderr, "%s: play event outside kyoku (%s)\n",
                             path.c_str(), type.c_str());
                ++fr.anomalies;
            }
            ++i;
            continue;
        }
        size_t j = i;
        std::vector<json> kev;
        while (j < events.size()) {
            kev.push_back(events[j]);
            ++j;
            if (kev.back().value("type", "") == "end_kyoku") break;
            if (kev.size() > 1 &&
                kev.back().value("type", "") == "start_kyoku") {
                kev.pop_back(); // previous kyoku lacked end_kyoku
                --j;
                break;
            }
        }
        ++fr.kyokus;
        Oracle oracle;
        oracle.reset();
        tr.resetKyoku();
        bool dr = false;
        for (int k = 0; k < static_cast<int>(kev.size()); ++k) {
            feedTracker(tr, kev[k]);
            const int anomaliesBefore = oracle.anomalies;
            oracle.step(kev, k, dr);
            ++fr.prefixes;
            if (oracle.wOpen && oracle.wDecisiveIdx == k + 1)
                ++fr.windows; // informational only
            if (tr.info() != oracle.info) {
                if (fr.mismatches < 5 || verbose)
                    std::printf(
                        "%s kyoku %ld event %d (%s): mismatch %s\n",
                        path.c_str(), fr.kyokus, k,
                        kev[k].value("type", "").c_str(),
                        diffInfo(tr.info(), oracle.info).c_str());
                fr.mismatches++;
            } else if (oracle.anomalies == anomaliesBefore &&
                       isPlayEvent(kev[k].value("type", ""))) {
                ++fr.playEvents;
            }
        }
        oracle.finish();
        tr.onKyokuEnd();
        if (tr.info() != oracle.info) {
            std::printf("%s kyoku %ld end: mismatch %s\n", path.c_str(),
                        fr.kyokus, diffInfo(tr.info(), oracle.info).c_str());
            fr.mismatches++;
        }
        if (dr) fr.doubleRon = true;
        fr.anomalies += oracle.anomalies;
        i = j;
    }
    if (fr.prefixes == 0) {
        std::fprintf(stderr, "%s: no prefixes compared\n", path.c_str());
        ++fr.anomalies;
    } else if (fr.playEvents == 0) {
        std::fprintf(stderr, "%s: no play events compared\n", path.c_str());
        ++fr.anomalies;
    }
    return fr;
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::fprintf(stderr, "defense_oracle: no input logs\n");
        return 1;
    }
    long kyokus = 0, prefixes = 0, mismatches = 0, anomalies = 0;
    int files = 0, filesOk = 0, doubleRonFiles = 0;
    for (int a = 1; a < argc; ++a) {
        FileResult fr = runFile(argv[a], false);
        ++files;
        kyokus += fr.kyokus;
        prefixes += fr.prefixes;
        mismatches += fr.mismatches;
        anomalies += fr.anomalies;
        if (fr.doubleRon) {
            ++doubleRonFiles;
            std::printf("%s: contains a double-ron window\n", argv[a]);
        }
        if (fr.mismatches == 0 && fr.anomalies == 0) ++filesOk;
        else
            std::printf("%s: mismatches=%ld anomalies=%ld\n", argv[a],
                        fr.mismatches, fr.anomalies);
    }
    std::printf("defense_oracle: %d/%d files clean, %ld kyokus, "
                "%ld prefixes compared, %ld mismatches, %ld anomalies, "
                "%d files with double ron\n",
                filesOk, files, kyokus, prefixes, mismatches, anomalies,
                doubleRonFiles);
    return (mismatches == 0 && anomalies == 0) ? 0 : 1;
}
