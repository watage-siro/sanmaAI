// Layer A and fixtures compare independent derivation, the shared legality API
// via View, and the engine predicates. Keep Game reconstruction to detect drift
// between the Game-to-LegalState and View-to-LegalState adapters.
// Layer B probes replay flow; layer C checks player selections and engine counters.
#include <bitset>
#include <charconv>
#include <iostream>
#include <numeric>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string_view>

#include "legal.h"
#include "../sim/engine.cpp" // layer A only: access to the translation unit's Game
#include "players.h"

namespace {

using namespace sim;
using namespace sanma;
using nlohmann::json;

enum class Window { Draw, Discard, Kan, Nuki };

struct Context {
    Window window = Window::Draw;
    int actor = -1; // Other seat that opened a response window.
    PhysTile tile{};
    bool riichiDeclaration = false;
    KanWindow kan = KanWindow::Kakan;
};

struct Decision {
    View view;
    Context context;
    Action chosen;
};

// discardRed is a legality key for locked discards. Probe both copies.
bool sameAction(Action a, Action b) {
    return a.type == b.type && a.tileType == b.tileType && a.discardRed == b.discardRed;
}

bool contains(const std::vector<Action>& actions, Action wanted) {
    return std::any_of(actions.begin(), actions.end(),
                       [&](Action action) { return sameAction(action, wanted); });
}

struct PublicHand {
    explicit PublicHand(const View& v) : view(v), counts(countsOf(v.hand)) {
        for (int seat = 0; seat < 3; ++seat) {
            for (const auto& meld : v.melds[seat]) {
                if (meld.kind == MeldKind::Ankan || meld.kind == MeldKind::Kakan ||
                    meld.kind == MeldKind::Daiminkan)
                    ++kans[seat];
                if (seat == v.self && meld.kind == MeldKind::Pon)
                    pons.set(meld.tiles.front().type);
            }
        }
    }

    int kanCount() const { return std::accumulate(kans.begin(), kans.end(), 0); }
    bool fourKanAbort() const {
        return kanCount() == 4 && std::none_of(kans.begin(), kans.end(),
                                               [](int n) { return n == 4; });
    }

    const View& view;
    Counts counts;
    std::bitset<kTileTypes> pons;
    std::array<int, 3> kans{};
};

std::vector<Action> candidates(const PublicHand& hand, Window window) {
    if (window == Window::Discard)
        return {{ActType::Pass}, {ActType::Ron}, {ActType::Pon}, {ActType::Daiminkan}};
    if (window != Window::Draw) return {{ActType::Pass}, {ActType::Ron}};

    std::vector<Action> out;
    bool addedAbsent = false;
    bool addedNonPon = false;
    for (int tile = 0; tile < kTileTypes; ++tile) {
        if (isSanmaPhantom(tile)) continue;
        const int copies = hand.counts[tile];
        if (copies || !addedAbsent) {
            out.push_back({ActType::Discard, tile});
            out.push_back({ActType::Riichi, tile});
            if (tile == 13 || tile == 22) {
                out.push_back({ActType::Discard, tile, true});
                out.push_back({ActType::Riichi, tile, true});
            }
            if (!copies) addedAbsent = true;
        }
        if (copies >= 2 || tile == hand.view.drawn.type)
            out.push_back({ActType::Ankan, tile});
        if (hand.pons.test(tile) || (copies && !addedNonPon)) {
            out.push_back({ActType::Kakan, tile});
            if (!hand.pons.test(tile)) addedNonPon = true;
        }
    }
    for (ActType type : {ActType::Nuki, ActType::Tsumo, ActType::Kyushu, ActType::Pass,
                         ActType::Ron, ActType::Pon, ActType::Daiminkan})
        out.push_back({type});
    return out;
}

constexpr std::array<int, 13> orphans{0, 8, 9, 17, 18, 26, 27, 28, 29, 30, 31, 32, 33};

int fixedShanten(const Counts& counts, int fixedSets) {
    return fixedSets ? shantenStandardFor(counts, 4 - fixedSets) : shantenFast(counts);
}

std::bitset<kTileTypes> waits(Counts counts, int fixedSets) {
    std::bitset<kTileTypes> result;
    for (int t = 0; t < kTileTypes; ++t) {
        if (isSanmaPhantom(t) || counts[t] == 4) continue;
        ++counts[t];
        result.set(t, fixedShanten(counts, fixedSets) == -1);
        --counts[t];
    }
    return result;
}

bool kokushi(const Counts& complete, int fixedSets) {
    return fixedSets == 0 &&
           std::all_of(orphans.begin(), orphans.end(),
                       [&](int t) { return complete[t] > 0; }) &&
           std::accumulate(orphans.begin(), orphans.end(), 0,
                           [&](int n, int t) { return n + complete[t]; }) == 14;
}

bool wins(const PublicHand& hand, PhysTile tile, bool tsumo, bool situational) {
    const View& v = hand.view;
    const auto& melds = v.melds[v.self];
    Counts closed = hand.counts;
    if (tsumo) --closed[tile.type];

    // ScoreContext::ippatsu stays false and uraIndicators stays empty:
    // ippatsu adds to an existing riichi yaku, and ura dora are not a yaku.
    ScoreContext ctx;
    ctx.seatWind = 27 + (v.self - v.dealer + 3) % 3;
    ctx.roundWind = v.roundWind;
    ctx.tsumo = tsumo;
    ctx.riichi = v.dblRiichi[v.self] ? 2 : v.riichi[v.self] ? 1 : 0;
    const bool firstUninterruptedDraw = tsumo && v.liveDraws == 1 && v.callsMade == 0;
    ctx.tenhou = firstUninterruptedDraw && v.self == v.dealer;
    ctx.chiihou = firstUninterruptedDraw && v.self != v.dealer;
    ctx.doraIndicators = v.doraIndicators;
    ctx.nukidora = v.nuki[v.self];
    ctx.redFives = redsOf(v.hand) + redsOfMelds(melds) + (!tsumo && tile.red);
    const auto scoreMelds = toScoreMelds(melds);
    return scoreHand(closed, scoreMelds, tile.type, ctx).win ||
           (situational && fuForCompleteHand(closed, scoreMelds, tile.type, ctx) > 0);
}

std::vector<Action> derive(const PublicHand& hand, const Context& c) {
    const View& v = hand.view;
    const int self = v.self;
    const bool riichi = v.riichi[self];
    const auto& melds = v.melds[self];
    const int fixedSets = static_cast<int>(melds.size());
    const bool canKan = v.drawable > 0 && hand.kanCount() < 4;
    std::vector<Action> out;

    if (c.window != Window::Draw) {
        out.push_back({ActType::Pass});
        const bool ankan = c.window == Window::Kan && c.kan == KanWindow::Ankan;
        const bool situational = c.window == Window::Kan ||
                                 (c.window == Window::Discard && v.drawable == 0);
        Counts complete = hand.counts;
        ++complete[c.tile.type];
        if (!v.selfTempFuriten && !v.selfRiichiFuriten &&
            (ankan ? kokushi(complete, fixedSets) : wins(hand, c.tile, false, situational))) {
            const auto winningTypes = waits(hand.counts, fixedSets);
            bool ownDiscardFuriten = false;
            for (int t = 0; t < kTileTypes; ++t)
                ownDiscardFuriten |= winningTypes.test(t) && v.discardCounts[self][t] > 0;
            if (!ownDiscardFuriten) out.push_back({ActType::Ron});
        }
        // Call predicates are compared here. Four-kan masking is applied in flow.
        if (c.window == Window::Discard && !riichi && v.drawable > 0) {
            if (hand.counts[c.tile.type] >= 2) out.push_back({ActType::Pon});
            if (canKan && hand.counts[c.tile.type] >= 3) out.push_back({ActType::Daiminkan});
        }
        return out;
    }

    const bool closedHand = std::all_of(melds.begin(), melds.end(),
                                       [](const MeldState& m) { return m.kind == MeldKind::Ankan; });
    // Standard-rule assumptions specified by D01-1 and absent from the notes:
    // a riichi deposit requires 1000 points and at least three live tiles remain.
    Counts fixed{};
    fixed[kNorth] = v.nuki[self];
    for (const auto& m : melds)
        for (auto tile : m.tiles) ++fixed[tile.type];
    auto available = [&](const Counts& closed, int kan = -1) {
        Counts result{};
        auto shape = waits(closed, fixedSets + (kan >= 0));
        for (int t = 0; t < kTileTypes; ++t)
            if (shape[t] && t != kan) result[t] = std::max(0, 4 - fixed[t] - closed[t]);
        return result;
    };
    const bool canDeclare = v.hasDrawn && !riichi && closedHand &&
                            v.scores[self] >= 1000 && v.drawable >= 3;
    for (int t = 0; t < kTileTypes; ++t) {
        if (!hand.counts[t]) continue;
        const bool five = t == 13 || t == 22;
        if (riichi) {
            if (v.hasDrawn && t == v.drawn.type) out.push_back({ActType::Discard, t, v.drawn.red});
        } else if (v.hasDrawn || t != v.ponCalledType) {
            out.push_back({ActType::Discard, t});
            if (five) out.push_back({ActType::Discard, t, true});
        }
        if (canDeclare) {
            Counts remaining = hand.counts;
            --remaining[t];
            if (fixedShanten(remaining, fixedSets) == 0 && available(remaining) != Counts{}) {
                out.push_back({ActType::Riichi, t});
                if (five) out.push_back({ActType::Riichi, t, true});
            }
        }
        if (!v.hasDrawn || !canKan) continue;
        if (hand.pons.test(t)) out.push_back({ActType::Kakan, t});
        if (hand.counts[t] != 4) continue;
        if (!riichi) {
            out.push_back({ActType::Ankan, t});
        } else if (t == v.drawn.type) {
            Counts locked = hand.counts;
            --locked[t];
            Counts afterKan = hand.counts;
            afterKan[t] = 0;
            if (available(locked) == available(afterKan, t))
                out.push_back({ActType::Ankan, t});
        }
    }
    if (v.hasDrawn) {
        if (wins(hand, v.drawn, true, v.drawnFromRinshan || v.drawable == 0))
            out.push_back({ActType::Tsumo});
        if (v.drawable > 0 && hand.counts[kNorth] && (!riichi || v.drawn.type == kNorth))
            out.push_back({ActType::Nuki});
        if (v.liveDraws == 1 && v.callsMade == 0 &&
            std::count_if(orphans.begin(), orphans.end(), [&](int t) {
                return hand.counts[t] > 0;
            }) >= 9)
            out.push_back({ActType::Kyushu});
    }
    return out;
}

Game reconstruct(const View& v) {
    Game game;
    game.scores = v.scores;
    game.honba = v.honba;
    game.pool = v.pool;
    game.dealer = v.dealer;
    game.roundWindIdx = v.roundWind - 27;
    game.callsMade = v.callsMade;
    game.drawPtr = game.liveEnd - v.drawable;
    // Hidden ura must have a valid placeholder index for scoring. Ura adds
    // dora, not a yaku; the unavailable ippatsu flag only adds to riichi.
    game.wall.resize(108, {0, false});
    game.indicatorsRevealed = static_cast<int>(v.doraIndicators.size());
    for (int k = 0; k < game.indicatorsRevealed; ++k)
        game.wall[98 + 2 * k] = {v.doraIndicators[k], false};
    for (int p = 0; p < 3; ++p) {
        auto& st = game.st[p];
        st.melds = v.melds[p];
        st.river = v.rivers[p];
        st.discardCounts = v.discardCounts[p];
        st.nukiTiles.assign(v.nuki[p], {kNorth, false});
        st.riichi = v.riichi[p];
        st.dblRiichi = v.dblRiichi[p];
        for (const auto& meld : st.melds) {
            if (meld.kind == MeldKind::Ankan || meld.kind == MeldKind::Kakan ||
                meld.kind == MeldKind::Daiminkan) {
                ++game.kansBy[p];
                ++game.totalKans;
            }
        }
    }
    auto& self = game.st[v.self];
    self.hand = v.hand;
    self.ponCalledType = v.ponCalledType;
    // This snapshot only tests predicates, which read missed.any().
    self.missed.set(0, v.selfTempFuriten);
    self.riichiFuriten = v.selfRiichiFuriten;
    self.liveDraws = v.liveDraws;
    self.allDraws = v.ownDraws;
    return game;
}

// The View-to-LegalState adapter is shared with the simulator players.
// These adapters only translate inputs to the API. The legality rules in
// derive() remain independent.
WindowContext legalWindowFor(const Context& c) {
    WindowContext window;
    switch (c.window) {
        case Window::Draw: window.window = DecisionWindow::Draw; break;
        case Window::Discard: window.window = DecisionWindow::DiscardResponse; break;
        case Window::Kan: window.window = DecisionWindow::KanResponse; break;
        case Window::Nuki: window.window = DecisionWindow::NukiResponse; break;
    }
    window.tileType = c.tile.type;
    window.tileRed = c.tile.red;
    window.riichiDeclaration = c.riichiDeclaration;
    window.kan = c.kan == KanWindow::Kakan ? KanKind::Kakan : KanKind::Ankan;
    return window;
}

LegalAction legalActionFor(Action a) {
    switch (a.type) {
        case ActType::Pass: return {LegalActionKind::Pass};
        case ActType::Discard: return {LegalActionKind::Discard, a.tileType, a.discardRed};
        case ActType::Riichi: return {LegalActionKind::Riichi, a.tileType, a.discardRed};
        case ActType::Tsumo: return {LegalActionKind::Tsumo};
        case ActType::Ron: return {LegalActionKind::Ron};
        case ActType::Pon: return {LegalActionKind::Pon};
        case ActType::Daiminkan: return {LegalActionKind::Daiminkan};
        case ActType::Ankan: return {LegalActionKind::Ankan, a.tileType};
        case ActType::Kakan: return {LegalActionKind::Kakan, a.tileType};
        case ActType::Nuki: return {LegalActionKind::Nuki};
        case ActType::Kyushu: return {LegalActionKind::Kyushu};
        case ActType::None: break;
    }
    throw std::logic_error("unknown oracle action type");
}

bool apiLegal(const LegalState& state, const WindowContext& window, Action a) {
    return isLegal(state, window, legalActionFor(a));
}

bool enumerationMatches(const LegalState& state, const WindowContext& window,
                        const std::vector<LegalAction>& listed) {
    if (!std::all_of(listed.begin(), listed.end(),
                     [&](LegalAction a) { return isLegal(state, window, a); }))
        return false;

    auto agrees = [&](LegalAction a) {
        const bool present = std::find(listed.begin(), listed.end(), a) != listed.end();
        return present == isLegal(state, window, a);
    };
    for (auto kind : {LegalActionKind::Pass, LegalActionKind::Tsumo, LegalActionKind::Ron,
                      LegalActionKind::Pon, LegalActionKind::Daiminkan,
                      LegalActionKind::Nuki, LegalActionKind::Kyushu})
        if (!agrees({kind})) return false;
    for (auto kind : {LegalActionKind::Discard, LegalActionKind::Riichi,
                      LegalActionKind::Ankan, LegalActionKind::Kakan})
        for (int tile = 0; tile < kTileTypes; ++tile)
            if (!agrees({kind, tile})) return false;
    return true;
}

bool engineLegal(const Game& game, const Decision& d, Action a) {
    const View& v = d.view;
    const Context& c = d.context;
    const int self = v.self;
    if (c.window == Window::Draw)
        return game.legalDrawAction(self, a, v.hasDrawn, v.drawn, v.drawnFromRinshan);
    if (a.type == ActType::Pass) return true;
    if (c.window == Window::Kan) return game.kanRonLegal(self, c.kan, c.tile);
    if (a.type == ActType::Pon) return game.legalPon(self, c.tile);
    if (a.type == ActType::Daiminkan) return game.legalDaiminkan(self, c.tile);
    return game.legalRon(self, c.tile, c.window == Window::Nuki
                                         ? DecisionWindow::NukiResponse
                                         : DecisionWindow::DiscardResponse);
}

constexpr std::array<std::string_view, 12> categoryNames{
    "draw", "draw-riichi", "draw-rinshan", "draw-haitei", "post-pon", "first-draw",
    "response", "response-haitei", "response-suukaikan", "chankan-kakan",
    "chankan-ankan", "nuki-window"
};
using Categories = std::bitset<categoryNames.size()>;

Categories categories(const Decision& d, bool fourKanAbort) {
    const View& v = d.view;
    Categories tags;
    switch (d.context.window) {
        case Window::Draw:
            if (!v.hasDrawn) return tags.set(4);
            tags.set(0, !v.riichi[v.self] && !v.drawnFromRinshan && v.drawable > 0);
            tags.set(1, v.riichi[v.self]);
            tags.set(2, v.drawnFromRinshan);
            tags.set(3, v.drawable == 0);
            tags.set(5, v.liveDraws == 1);
            break;
        case Window::Discard:
            tags.set(6, v.drawable != 0 && !fourKanAbort);
            tags.set(7, v.drawable == 0);
            tags.set(8, fourKanAbort);
            break;
        case Window::Kan:
            tags.set(d.context.kan == KanWindow::Kakan ? 9 : 10);
            break;
        case Window::Nuki:
            tags.set(11);
            break;
    }
    return tags;
}

std::string categoryList(Categories tags) {
    std::string result;
    for (size_t i = 0; i < tags.size(); ++i) {
        if (!tags.test(i)) continue;
        if (!result.empty()) result += ',';
        result += categoryNames[i];
    }
    return result;
}

std::string actionName(Action a) {
    const std::array<std::string_view, 12> names{
        "none", "discard", "riichi", "tsumo", "ron", "pon", "daiminkan",
        "ankan", "kakan", "nuki", "kyushu", "pass"
    };
    std::string name(names.at(static_cast<size_t>(a.type)));
    if (a.tileType >= 0) name += "(" + tileName(a.tileType) + ")";
    return name;
}

struct ReplayStop {};

struct Trial {
    const Decision& target;
    size_t index;
    Action candidate;
    std::ostringstream& log;
    bool reached = false;
    bool illegal = false;
    std::streamoff offset = 0;
};

class Session {
public:
    std::vector<Decision> decisions;
    std::vector<std::streamoff> offsets;
    std::ostringstream* baselineLog = nullptr;
    Trial* trial = nullptr;

    template<class Delegate>
    Action decide(const View& v, Context c, Delegate delegate) {
        if (!trial) {
            const Action action = delegate();
            decisions.push_back({v, c, action});
            if (baselineLog) offsets.push_back(baselineLog->tellp());
            return action;
        }

        const size_t current = next_++;
        const Context& targetContext = trial->target.context;
        const bool response = targetContext.window != Window::Draw;
        const int firstResponder = (targetContext.actor + 1) % 3;
        // The two response callbacks are consecutive and neither action is
        // resolved between them. Mask the sibling even when it is asked first.
        const size_t first = trial->index -
                             (response && trial->target.view.self != firstResponder);
        if (response && (current == first || current == first + 1) &&
            current != trial->index) {
            if (c.window != targetContext.window || c.actor != targetContext.actor)
                throw ReplayStop{};
            return {};
        }
        if (current < trial->index) return delegate();
        if (current == trial->index) {
            const View& expected = trial->target.view;
            if (v.self != expected.self || v.hand != expected.hand ||
                v.drawable != expected.drawable || !(v.drawn == expected.drawn) ||
                c.window != targetContext.window || c.actor != targetContext.actor ||
                !(c.tile == targetContext.tile) || c.kan != targetContext.kan ||
                c.riichiDeclaration != targetContext.riichiDeclaration ||
                !sameAction(delegate(), trial->target.chosen))
                throw ReplayStop{};
            trial->reached = true;
            trial->offset = trial->log.tellp();
            return trial->candidate;
        }
        // A draw-turn kan/nuki is committed only after its own response window.
        // Pass both replies so a win cannot hide the action's mjai event.
        const ActType type = trial->candidate.type;
        if (!response && c.actor == trial->target.view.self &&
            current <= trial->index + 2 &&
            ((c.window == Window::Nuki && type == ActType::Nuki) ||
             (c.window == Window::Kan &&
              ((c.kan == KanWindow::Ankan && type == ActType::Ankan) ||
               (c.kan == KanWindow::Kakan && type == ActType::Kakan)))))
            return {};
        // No follow-up decision is needed once the action has been resolved.
        throw ReplayStop{};
    }

private:
    size_t next_ = 0;
};

class WrappedPlayer : public Player {
public:
    WrappedPlayer(Player& player, Session& session) : player_(player), session_(session) {}
    const char* name() const override { return player_.name(); }

    Action onDraw(const View& v) override {
        return session_.decide(v, {}, [&] { return player_.onDraw(v); });
    }
    Action onDiscard(const View& v, int actor, PhysTile tile, bool declaration) override {
        return session_.decide(v, {Window::Discard, actor, tile, declaration},
                               [&] { return player_.onDiscard(v, actor, tile, declaration); });
    }
    Action onKan(const View& v, int actor, KanWindow kind, int tile) override {
        return session_.decide(v, {Window::Kan, actor, {tile, false}, false, kind},
                               [&] { return player_.onKan(v, actor, kind, tile); });
    }
    Action onNuki(const View& v, int actor) override {
        return session_.decide(v, {Window::Nuki, actor, {kNorth, false}},
                               [&] { return player_.onNuki(v, actor); });
    }

private:
    Player& player_;
    Session& session_;
};

HanchanResult play(uint64_t seed, int gameIndex, Session& session, const EngineOptions& opt) {
    RandomPlayer r1(seed * 1000003ULL), r2(seed * 1000003ULL + 1),
                 r3(seed * 1000003ULL + 2);
    HeuristicPlayer h1, h2;
    std::array<Player*, 3> lineup;
    switch (gameIndex % 4) {
        case 0: lineup = {&r1, &h1, &r2}; break;
        case 1: lineup = {&h1, &r1, &h2}; break;
        case 2: lineup = {&r1, &r2, &r3}; break;
        default: lineup = {&h1, &h2, &r1}; break;
    }
    WrappedPlayer p0(*lineup[0], session), p1(*lineup[1], session), p2(*lineup[2], session);
    return playHanchan({&p0, &p1, &p2}, seed, opt);
}

enum class Outcome { Accepted, Illegal, Ignored };

const char* outcomeName(Outcome outcome) {
    switch (outcome) {
        case Outcome::Accepted: return "accepted";
        case Outcome::Illegal: return "illegal";
        case Outcome::Ignored: return "ignored";
    }
    throw std::logic_error("unknown probe outcome");
}

bool callMasked(const Context& c, bool fourKanAbort, Action a) {
    return c.window == Window::Discard && fourKanAbort &&
           (a.type == ActType::Pon || a.type == ActType::Daiminkan);
}

Outcome expectedFlow(const Decision& d, bool fourKanAbort, Action a, bool legal) {
    // Pass is legal in a response window, but emits no action event.
    if (callMasked(d.context, fourKanAbort, a) ||
        (d.context.window != Window::Draw && a.type == ActType::Pass))
        return Outcome::Ignored;
    return legal ? Outcome::Accepted : Outcome::Illegal;
}

bool actionEvent(std::istream& events, const Decision& d, Action a) {
    const Context& c = d.context;
    const int self = d.view.self;
    bool reach = false;
    std::string line;
    while (std::getline(events, line)) {
        const json e = json::parse(line);
        const std::string type = e.at("type");
        if (type == "end_kyoku" || type == "start_kyoku") break;
        if (a.type == ActType::Kyushu && type == "ryukyoku" &&
            e.value("reason", "") == std::string_view("kyushu kyuhai"))
            return true;
        if (e.value("actor", -1) != self) continue;
        const int tile = tileIndex(e.value("pai", ""));
        const int target = e.value("target", -1);
        switch (a.type) {
            case ActType::Discard:
            case ActType::Riichi:
                if (type == "reach") reach = true;
                if (type == "dahai" && tile == a.tileType &&
                    reach == (a.type == ActType::Riichi))
                    return true;
                break;
            case ActType::Tsumo:
                if (type == "hora" && target == self && tile == d.view.drawn.type)
                    return true;
                break;
            case ActType::Ron:
                if (type == "hora" && target == c.actor && tile == c.tile.type) return true;
                break;
            case ActType::Pon:
            case ActType::Daiminkan:
                if (type == actionName(a) && target == c.actor && tile == c.tile.type)
                    return true;
                break;
            case ActType::Ankan:
                if (type == "ankan" && tileIndex(e.at("consumed").at(0)) == a.tileType)
                    return true;
                break;
            case ActType::Kakan:
                if (type == "kakan" && tile == a.tileType) return true;
                break;
            case ActType::Nuki:
                if (type == "nukidora") return true;
                break;
            default:
                break;
        }
    }
    return false;
}

std::optional<Outcome> probe(uint64_t seed, int gameIndex, const Decision& d, size_t index,
                             Action a, std::string_view prefix, long baselineFallbacks) {
    std::ostringstream log;
    Trial trial{d, index, a, log};
    Session session;
    session.trial = &trial;
    EngineOptions opt;
    opt.validate = true;
    opt.log = &log;
    opt.onViolation = [&](const std::string& message) {
        if (trial.reached && message.find("illegal") != std::string::npos)
            trial.illegal = true;
    };
    try {
        const auto result = play(seed, gameIndex, session, opt);
        // Baseline failures may be in the unchanged prefix. Never attribute
        // those to the injected action based solely on the total.
        if (baselineFallbacks == 0 && result.fallbacks > 0) trial.illegal = true;
    } catch (const ReplayStop&) {
        // Resolution complete, or target fingerprint failed before injection.
    }
    if (!trial.reached) return std::nullopt;
    const std::string trace = log.str();
    const auto offset = static_cast<size_t>(trial.offset);
    if (std::string_view(trace).substr(0, offset) != prefix) return std::nullopt;
    if (trial.illegal) return Outcome::Illegal;
    std::istringstream events(trace.substr(offset));
    return actionEvent(events, d, a) ? Outcome::Accepted : Outcome::Ignored;
}

struct Options {
    uint64_t seed = 20261210;
    int games = 60;
    int probeGames = 12;
    int probePerCategory = 24;
};

template<class Integer>
void parseNumber(std::string_view arg, Integer& value) {
    const auto end = arg.data() + arg.size();
    const auto result = std::from_chars(arg.data(), end, value);
    if (result.ec != std::errc{} || result.ptr != end || value < 0)
        throw std::invalid_argument("invalid nonnegative integer: " + std::string(arg));
}

Options parseOptions(int argc, char** argv) {
    Options opt;
    for (int i = 1; i < argc; i += 2) {
        const std::string_view key = argv[i];
        if (i + 1 >= argc)
            throw std::invalid_argument("missing value for " + std::string(key));
        if (key == "--seed") parseNumber(argv[i + 1], opt.seed);
        else if (key == "--games") parseNumber(argv[i + 1], opt.games);
        else if (key == "--probe-games") parseNumber(argv[i + 1], opt.probeGames);
        else if (key == "--probe-per-category") parseNumber(argv[i + 1], opt.probePerCategory);
        else throw std::invalid_argument("unknown option: " + std::string(key));
    }
    if (opt.games == 0) throw std::invalid_argument("--games must be positive");
    return opt;
}

struct Report {
    size_t kyoku = 0;
    size_t decisions = 0;
    size_t candidates = 0;
    size_t samples = 0;
    size_t probes = 0;
    size_t layerA = 0;
    size_t layerAApi = 0;
    size_t layerAEnumeration = 0;
    size_t known = 0;
    size_t layerB = 0;
    size_t layerC = 0;
    size_t selfFailures = 0;
    size_t matchedSamples = 0;
    size_t illegalPassChecks = 0;
    size_t kyushu = 0;
    size_t tsumo = 0;
    size_t ron = 0;
    size_t fourKans = 0;
    size_t fixtures = 0;
    size_t fixtureFailures = 0;
    std::array<int, categoryNames.size()> sampleCounts{};
    std::array<size_t, categoryNames.size()> categoryCounts{};
    std::vector<std::string> details;

    void detail(std::string message) {
        if (details.size() < 20) details.push_back(std::move(message));
    }
};

std::string location(uint64_t seed, int game, size_t index, const Decision& d,
                     Categories tags, Action a) {
    const View& v = d.view;
    const Context& c = d.context;
    std::ostringstream out;
    out << "seed=" << seed << " game=" << game << " decision=" << index
        << " category=" << categoryList(tags) << " seat=" << v.self
        << " wind=" << tileName(v.roundWind) << " dealer=" << v.dealer
        << " honba=" << v.honba << " score=" << v.scores[v.self]
        << " hand=" << Game::tileArr(v.hand).dump() << " melds=";
    for (const auto& meld : v.melds[v.self])
        out << static_cast<int>(meld.kind) << Game::tileArr(meld.tiles).dump();
    out << " riichi=" << v.riichi[v.self] << " drawable=" << v.drawable
        << " target_actor=" << c.actor << " target_tile=";
    if (c.tile.type >= 0) out << mjaiName(c.tile);
    else out << '-';
    out << " drawn=";
    if (v.hasDrawn) out << mjaiName(v.drawn);
    else out << '-';
    out << " reach_discard=" << c.riichiDeclaration
        << " calls=" << v.callsMade << " live_draws=" << v.liveDraws
        << " temp_furiten=" << v.selfTempFuriten << " riichi_furiten=" << v.selfRiichiFuriten
        << " candidate=" << actionName(a);
    return out.str();
}

std::vector<PhysTile> fixtureTiles(const char* names) {
    std::istringstream input(names);
    std::vector<PhysTile> tiles;
    for (std::string name; input >> name;) {
        const int type = tileIndex(name);
        if (type < 0 || isSanmaPhantom(type))
            throw std::logic_error("invalid fixture tile " + name);
        tiles.push_back({type, isRedFive(name)});
    }
    return tiles;
}

Decision fixtureDraw(const char* tiles) {
    Decision d;
    d.view.hand = fixtureTiles(tiles);
    d.view.hasDrawn = true;
    d.view.drawn = d.view.hand.back(); // As in the engine, the draw is appended.
    return d;
}

Decision fixtureResponse(const char* tiles, int actor, int tile) {
    Decision d;
    d.view.hand = fixtureTiles(tiles);
    d.context = {Window::Discard, actor, {tile, false}};
    return d;
}

void fixtureHistory(Decision& d, std::array<int, 3> liveDraws,
                    std::vector<int> indicators) {
    View& v = d.view;
    v.scores = {35000, 35000, 35000};
    v.doraIndicators = std::move(indicators);
    v.draws = liveDraws;
    v.liveDraws = liveDraws[v.self];
    constexpr int initialDrawable = 108 - 14 - 3 * 13;
    v.drawable = initialDrawable - std::accumulate(liveDraws.begin(), liveDraws.end(), 0);
    auto riverSizes = liveDraws;
    riverSizes[v.self] -= v.hasDrawn;
    // Fill the public discard history from physical copies unused by the
    // visible hand, melds and indicators. Reserve the response tile for last.
    std::vector<PhysTile> stock;
    for (int t = 0; t < kTileTypes; ++t) {
        if (isSanmaPhantom(t)) continue;
        for (int copy = 0; copy < 4; ++copy)
            stock.push_back({t, copy == 3 && (t == 13 || t == 22)});
    }
    auto reserve = [&](PhysTile tile) {
        const auto it = std::find(stock.begin(), stock.end(), tile);
        if (it == stock.end()) throw std::logic_error("fixture overuses " + mjaiName(tile));
        stock.erase(it);
    };
    for (PhysTile tile : v.hand) reserve(tile);
    for (int t : v.doraIndicators) reserve({t, false});
    if (d.context.window == Window::Discard) {
        reserve(d.context.tile);
        --riverSizes[d.context.actor];
    }
    for (int seat = 0; seat < 3; ++seat) {
        for (const auto& meld : v.melds[seat]) {
            ++v.callsMade;
            if (meld.kind == MeldKind::Pon) {
                ++riverSizes[seat]; // Extra discard after pon.
            } else {
                ++v.draws[seat];
                ++riverSizes[seat];
                --v.drawable;
            }
            if (meld.from >= 0) {
                ++v.discardCounts[meld.from][meld.calledType];
                --riverSizes[meld.from]; // Claimed tile now lives in the meld.
            }
            for (PhysTile tile : meld.tiles) reserve(tile);
        }
        for (int i = 0; i < v.nuki[seat]; ++i) {
            reserve({kNorth, false});
            ++v.callsMade;
            ++v.draws[seat];
            ++riverSizes[seat];
            --v.drawable;
        }
    }
    v.ownDraws = v.draws[v.self];

    auto discard = [&](int seat, PhysTile tile) {
        v.rivers[seat].push_back(tile);
        ++v.discardCounts[seat][tile.type];
    };
    for (int seat = 0; seat < 3; ++seat) {
        // Keep synthetic filler discards from making the responder furiten
        // on the response tile.
        for (int i = 0; i < riverSizes[seat]; ++i) {
            const auto it = std::find_if(stock.begin(), stock.end(), [&](PhysTile tile) {
                return seat != v.self || tile.type != d.context.tile.type;
            });
            if (it == stock.end()) throw std::logic_error("fixture discard stock exhausted");
            const PhysTile tile = *it;
            reserve(tile);
            discard(seat, tile);
        }
        if (v.riichi[seat]) {
            v.scores[seat] -= 1000;
            ++v.pool;
            v.riichiDeclTile[seat] = v.rivers[seat].back().type;
            v.riichiDeclOrdinal[seat] = riverSizes[seat];
        }
    }
    if (d.context.window == Window::Discard) discard(d.context.actor, d.context.tile);
}

MeldState fixtureAnkan(int type) {
    return {MeldKind::Ankan, std::vector<PhysTile>(4, {type, false})};
}

void checkFixtures(Report& report) {
    auto check = [&](std::string_view name, const Decision& d, Action a, bool expected,
                     std::optional<Outcome> flow = std::nullopt) {
        ++report.fixtures;
        const PublicHand hand(d.view);
        const bool abort = hand.fourKanAbort();
        const bool candidate = contains(candidates(hand, d.context.window), a);
        const bool independent = contains(derive(hand, d.context), a);
        const bool actual = engineLegal(reconstruct(d.view), d, a);
        const LegalState state = legalStateFor(d.view);
        const WindowContext window = legalWindowFor(d.context);
        const bool api = apiLegal(state, window, a);
        const bool enumeration = enumerationMatches(state, window, legalActions(state, window));
        const Outcome predicted = expectedFlow(d, abort, a, independent);
        if (candidate && independent == expected && actual == expected && api == expected &&
            enumeration &&
            (!flow || predicted == *flow))
            return;

        ++report.fixtureFailures;
        std::ostringstream out;
        out << "FIXTURE " << name << ' '
            << location(0, -1, report.fixtures, d, categories(d, abort), a)
            << " kans=" << hand.kans[0] << '/' << hand.kans[1] << '/' << hand.kans[2]
            << " candidate_present=" << candidate << " expected=" << expected
            << " independent=" << independent << " engine=" << actual << " api=" << api
            << " enumeration_matches=" << enumeration;
        if (flow)
            out << " expected_flow=" << outcomeName(*flow)
                << " predicted_flow=" << outcomeName(predicted);
        report.detail(out.str());
    };

    const int west = tileIndex("W");
    const int white = tileIndex("P");
    const int green = tileIndex("F");
    const int red = tileIndex("C");
    const int east = tileIndex("E");
    const int south = tileIndex("S");
    const int oneMan = tileIndex("1m");
    const int nineMan = tileIndex("9m");
    const int fivePin = tileIndex("5p");
    const int twoSou = tileIndex("2s");

    auto distributed = [&](const char* tiles) {
        auto d = fixtureResponse(tiles, 1, west);
        // Seat 1 has just discarded after taking its second kan's rinshan draw.
        d.view.melds = {{{fixtureAnkan(white)}, {fixtureAnkan(east), fixtureAnkan(south)},
                         {fixtureAnkan(green)}}};
        fixtureHistory(d, {6, 6, 5}, {oneMan, nineMan, red, kNorth, twoSou});
        return d;
    };
    // Two copies enable Pon at the predicate layer. Post-discard four-kan
    // abort masks the call even though some live tiles remain.
    const auto ponDecision = distributed("W W 1p 2p 3p 4p 6p 7s 8s 9s");
    check("four-kan-distributed-pon", ponDecision, {ActType::Pon}, true, Outcome::Ignored);
    {
        ++report.fixtures;
        const auto state = legalStateFor(ponDecision.view);
        const auto window = legalWindowFor(ponDecision.context);
        auto missingPon = legalActions(state, window);
        const LegalAction pon{LegalActionKind::Pon};
        missingPon.erase(std::remove(missingPon.begin(), missingPon.end(), pon), missingPon.end());
        if (enumerationMatches(state, window, missingPon)) {
            ++report.fixtureFailures;
            report.detail("FIXTURE enumeration-missing-pon: legalActions omission went undetected");
        }
    }
    // Three copies would enable Daiminkan below the cap. The cap itself
    // forbids a fifth kan, before considering the four-kan flow mask.
    check("four-kan-distributed-daiminkan", distributed("W W W 1p 2p 3p 4p 6p 8s 9s"),
          {ActType::Daiminkan}, false);

    // The fourth kan is seat 0's second; this is its replacement draw,
    // before the abort can fire. Four 2s and the last West (with an open
    // West pon) satisfy the tile conditions for Ankan and Kakan respectively.
    auto fourthDraw = fixtureDraw("2s 2s 2s 2s W");
    fourthDraw.view.drawnFromRinshan = true;
    fourthDraw.view.melds = {{{fixtureAnkan(east), fixtureAnkan(south),
                               {MeldKind::Pon, fixtureTiles("W W W"), 2, west}},
                             {fixtureAnkan(white)}, {fixtureAnkan(green)}}};
    fixtureHistory(fourthDraw, {6, 6, 6}, {oneMan, nineMan, red, kNorth});
    check("four-kan-distributed-ankan", fourthDraw, {ActType::Ankan, twoSou}, false);
    check("four-kan-distributed-kakan", fourthDraw, {ActType::Kakan, west}, false);

    // Four kans by one seat do not schedule an abort, so Pon can resolve.
    auto single = fixtureResponse("W W 1p 2p 3p 4p 6p 7p 8p 9p 7s 8s 9s", 1, west);
    single.view.melds[1] = {fixtureAnkan(east), fixtureAnkan(south),
                           fixtureAnkan(white), fixtureAnkan(green)};
    fixtureHistory(single, {6, 6, 5}, {oneMan, nineMan, red, kNorth, twoSou});
    check("four-kan-single-seat-pon", single, {ActType::Pon}, true, Outcome::Accepted);

    // Discarding the drawn West leaves 6s/9s tenpai. Riichi requires at
    // least three drawable tiles and at least 1000 points independently.
    const char* riichiHand = "1p 2p 3p 4p 5p 6p 1s 2s 3s 7s 8s N N W";
    auto twoLeft = fixtureDraw(riichiHand);
    twoLeft.view.dealer = 2;
    fixtureHistory(twoLeft, {18, 17, 18}, {red});
    check("riichi-drawable-2", twoLeft, {ActType::Riichi, west}, false);

    auto threeLeft = fixtureDraw(riichiHand);
    fixtureHistory(threeLeft, {18, 17, 17}, {red});
    check("riichi-drawable-3", threeLeft, {ActType::Riichi, west}, true);
    // 999 is a synthetic threshold probe: normal scores use 100-point steps.
    threeLeft.view.scores = {999, 69001, 35000};
    check("riichi-score-999", threeLeft, {ActType::Riichi, west}, false);
    threeLeft.view.scores = {1000, 69000, 35000};
    check("riichi-score-1000", threeLeft, {ActType::Riichi, west}, true);

    // Kyushu counts distinct terminals/honors, including North. A prior
    // call (even the dealer's nuki on their first turn) closes the window.
    auto nine = fixtureDraw("1m 9m 1p 9p 1s 9s E S 2p 3p 4s 6s 7s N");
    fixtureHistory(nine, {1, 0, 0}, {red});
    check("kyushu-nine-kinds", nine, {ActType::Kyushu}, true);
    auto interrupted = fixtureDraw("1m 9m 1p 9p 1s 9s E S 2p 3p 4s 6s 7s N");
    interrupted.view.dealer = 1;
    interrupted.view.nuki[1] = 1;
    fixtureHistory(interrupted, {1, 1, 1}, {red});
    check("kyushu-after-call", interrupted, {ActType::Kyushu}, false);
    auto eight = fixtureDraw("1m 9m 1p 9p 1s 9s E S 2p 3p 4s 6s 7s 1m");
    fixtureHistory(eight, {1, 0, 0}, {red});
    check("kyushu-eight-kinds", eight, {ActType::Kyushu}, false);

    // Three held Wests satisfy both copy thresholds, but the final discard
    // is ron-only even when no kan has been used.
    auto lastCalls = fixtureResponse("W W W 1p 2p 4p 6p 7p 9p 1s 3s 5s 7s", 0, west);
    lastCalls.view.self = 1;
    fixtureHistory(lastCalls, {19, 18, 18}, {red});
    check("last-discard-pon", lastCalls, {ActType::Pon}, false);
    check("last-discard-daiminkan", lastCalls, {ActType::Daiminkan}, false);

    // Open 222s, 123p/456p/678s and a West tanki have no ordinary
    // ron yaku. With tiles left this is illegal; Houtei alone permits it.
    auto westTanki = [&](std::array<int, 3> draws) {
        auto d = fixtureResponse("1p 2p 3p 4p 5p 6p 6s 7s 8s W", 1, west);
        d.view.melds[0] = {{MeldKind::Pon, fixtureTiles("2s 2s 2s"), 2, twoSou}};
        fixtureHistory(d, draws, {red});
        return d;
    };
    check("last-discard-houtei-only", westTanki({18, 19, 18}), {ActType::Ron}, true);
    check("ordinary-discard-no-yaku", westTanki({17, 18, 17}), {ActType::Ron}, false);

    auto locked = [&](const char* tiles) {
        auto d = fixtureDraw(tiles);
        d.view.riichi[0] = true;
        fixtureHistory(d, {5, 4, 4}, {red});
        return d;
    };
    // With riichi accepted, only the drawn North may be extracted.
    check("riichi-nuki-held", locked(riichiHand), {ActType::Nuki}, false);
    check("riichi-nuki-drawn", locked("1p 2p 3p 4p 5p 6p 1s 2s 3s 7s 8s N N N"),
          {ActType::Nuki}, true);
    // The 1112345p block has extra waits (3p/6p) through a 1p pair;
    // fixing 1111p as a meld leaves only 2p/5p.
    check("riichi-ankan-changes-waits", locked("1p 1p 1p 2p 3p 4p 5p 7s 8s 9s N N N 1p"),
          {ActType::Ankan, tileIndex("1p")}, false);
    // West is a fixed triplet in the locked shape and the fourth West
    // leaves both 6s/9s waits intact.
    check("riichi-ankan-preserves-waits", locked("W W W 1p 2p 3p 4p 5p 6p 7s 8s N N W"),
          {ActType::Ankan, west}, true);
    // The four 5p already form a triplet plus 567p in the West-tanki
    // locked hand. Drawing East does not authorize a kan of those 5p.
    check("riichi-ankan-okurikikan", locked("5p 5p 5p 5pr 6p 7p 1s 2s 3s 7s 8s 9s W E"),
          {ActType::Ankan, fivePin}, false);
}

void checkGame(const Options& opt, int gameIndex, Report& report) {
    const uint64_t seed = opt.seed + static_cast<uint64_t>(gameIndex) * 7919;
    const bool probeGame = gameIndex < opt.probeGames && opt.probePerCategory > 0;
    std::ostringstream log;
    Session session;
    if (probeGame) session.baselineLog = &log;
    std::string firstViolation;
    EngineOptions engineOpt;
    engineOpt.validate = true;
    engineOpt.log = session.baselineLog;
    engineOpt.onViolation = [&](const std::string& message) {
        if (firstViolation.empty()) firstViolation = message;
    };
    const auto result = play(seed, gameIndex, session, engineOpt);
    report.kyoku += result.kyoku.size();
    report.decisions += session.decisions.size();
    if (result.violations || result.fallbacks) {
        ++report.layerC;
        std::ostringstream out;
        out << "C seed=" << seed << " game=" << gameIndex
            << " expected=zero engine_fallbacks=" << result.fallbacks
            << " engine_violations=" << result.violations << ' ' << firstViolation;
        report.detail(out.str());
    }

    const std::string baseline = log.str();
    for (size_t index = 0; index < session.decisions.size(); ++index) {
        const Decision& d = session.decisions[index];
        const PublicHand hand(d.view);
        const bool abort = hand.fourKanAbort();
        const auto legal = derive(hand, d.context);
        auto all = candidates(hand, d.context.window);
        const Game engine = reconstruct(d.view);
        const LegalState state = legalStateFor(d.view);
        const WindowContext window = legalWindowFor(d.context);
        const Categories tags = categories(d, abort);
        auto describe = [&](Action a) { return location(seed, gameIndex, index, d, tags, a); };

        if (!enumerationMatches(state, window, legalActions(state, window))) {
            ++report.layerAEnumeration;
            report.detail("A " + describe(d.chosen) + " legalActions differs from isLegal");
        }
        bool sampled = false;
        for (size_t k = 0; k < tags.size(); ++k) {
            if (!tags.test(k)) continue;
            ++report.categoryCounts[k];
            if (probeGame && report.sampleCounts[k] < opt.probePerCategory) {
                ++report.sampleCounts[k];
                sampled = true;
            }
        }
        report.kyushu += contains(legal, {ActType::Kyushu});
        report.tsumo += contains(legal, {ActType::Tsumo});
        report.ron += contains(legal, {ActType::Ron});
        report.fourKans += hand.kanCount() == 4;
        report.candidates += all.size();
        for (Action a : all) {
            const bool independent = contains(legal, a);
            const bool actual = engineLegal(engine, d, a);
            const bool api = apiLegal(state, window, a);
            const bool engineMismatch = independent != actual;
            const bool apiMismatch = independent != api;
            report.layerA += engineMismatch;
            report.layerAApi += apiMismatch;
            if (engineMismatch || apiMismatch) {
                report.detail("A " + describe(a) + " independent=" +
                              std::to_string(independent) + " engine=" + std::to_string(actual) +
                              " api=" + std::to_string(api));
            } else if (actual && callMasked(d.context, abort, a)) {
                ++report.known;
            }
        }
        if (!contains(legal, d.chosen)) {
            ++report.layerC;
            report.detail("C " + describe(d.chosen) + " independent=illegal player=selected");
        }
        if (!sampled) continue;

        ++report.samples;
        if (!contains(all, d.chosen)) all.push_back(d.chosen);
        const auto prefix = std::string_view(baseline).substr(0, session.offsets[index]);
        for (Action a : all) {
            const bool original = sameAction(a, d.chosen);
            if (original) a = d.chosen;
            const bool passOnDraw = d.context.window == Window::Draw && a.type == ActType::Pass;
            const Outcome expected = expectedFlow(d, abort, a, contains(legal, a));
            const auto actual = probe(seed, gameIndex, d, index, a, prefix, result.fallbacks);
            ++report.probes;
            const auto selfExpected = passOnDraw ? Outcome::Illegal :
                (a.type == ActType::Pass || callMasked(d.context, abort, a))
                    ? Outcome::Ignored : Outcome::Accepted;
            if (!actual || ((original || passOnDraw) && *actual != selfExpected)) {
                ++report.selfFailures;
                report.detail("SELF-CHECK " + describe(a) + " expected=" +
                              outcomeName(selfExpected) + " engine=" +
                              (actual ? outcomeName(*actual) : "replay-prefix-mismatch"));
            } else {
                report.matchedSamples += original;
                report.illegalPassChecks += passOnDraw;
            }
            if (actual && *actual != expected) {
                ++report.layerB;
                report.detail("B " + describe(a) + " independent=" + outcomeName(expected) +
                              " engine=" + outcomeName(*actual));
            }
        }
    }
}

int run(const Options& opt) {
    Report report;
    checkFixtures(report);
    for (int game = 0; game < opt.games; ++game) checkGame(opt, game, report);
    std::cout << "legal_oracle seed=" << opt.seed << " hanchan=" << opt.games
              << " kyoku=" << report.kyoku << " decisions=" << report.decisions
              << " candidates=" << report.candidates << " probe_games="
              << (opt.probePerCategory > 0 ? std::min(opt.games, opt.probeGames) : 0)
              << " sampled_decisions=" << report.samples << " probes=" << report.probes << '\n';
    for (size_t i = 0; i < categoryNames.size(); ++i)
        std::cout << "  " << categoryNames[i] << '=' << report.categoryCounts[i]
                  << " sampled=" << report.sampleCounts[i] << '\n';
    std::cout << "flags kyushu-legal=" << report.kyushu << " tsumo-legal=" << report.tsumo
              << " ron-legal=" << report.ron << " four-kans=" << report.fourKans << '\n'
              << "fixtures=" << report.fixtures << " failures=" << report.fixtureFailures << '\n'
              << "mismatches A-unexplained=" << report.layerA
              << " A-api-unexplained=" << report.layerAApi
              << " A-enumeration-unexplained=" << report.layerAEnumeration
              << " A-known-four-kan-call-masking=" << report.known
              << " B=" << report.layerB << " C=" << report.layerC << '\n'
              << "probe self-check original=" << report.matchedSamples
              << " draw-pass=" << report.illegalPassChecks
              << " failures=" << report.selfFailures << '\n';
    for (const auto& detail : report.details) std::cout << "  " << detail << '\n';
    if (report.candidates == 0) {
        std::cerr << "legal_oracle: no candidates compared\n";
        return 1;
    }
    return report.fixtureFailures || report.layerA || report.layerAApi ||
           report.layerAEnumeration || report.layerB || report.layerC || report.selfFailures ? 1 : 0;
}

} // namespace

int main(int argc, char** argv) {
    try {
        return run(parseOptions(argc, argv));
    } catch (const std::exception& error) {
        std::cerr << "legal_oracle: " << error.what() << '\n';
        return 1;
    }
}
