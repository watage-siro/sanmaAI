#include "legal.h"

#include <algorithm>
#include <iostream>
#include <random>
#include <tuple>

namespace {

using namespace sanma;
using K = LegalActionKind;

int passed = 0, failed = 0;

#define CHECK(name, condition) do { \
    const bool ok = (condition); \
    ++(ok ? passed : failed); \
    std::cout << (ok ? "PASS " : "FAIL ") << name << '\n'; \
} while (false)

const WindowContext draw{};
const int west = tileIndex("W");
const int nineSou = tileIndex("9s");
const int fivePin = tileIndex("5p");

Meld set(MeldKind kind, const char* tile) {
    return {kind, std::vector<int>(kind == MeldKind::Pon ? 3 : 4, tileIndex(tile))};
}

LegalState state(std::vector<std::string> tiles, const char* drawn = nullptr) {
    LegalState s;
    s.hand = countsFromTiles(tiles);
    s.hasDrawn = drawn != nullptr;
    if (drawn) s.drawnType = tileIndex(drawn);
    s.drawable = 10;
    s.score = 35000;
    s.liveDraws = 2;
    return s;
}

void testRiichiAndDiscard() {
    auto s = state({"1p","2p","3p","4p","5p","6p","1s","2s","3s","7s","8s","N","N","W"}, "W");
    const LegalAction riichi{K::Riichi, west};
    s.drawable = 2;
    CHECK("riichi needs three live tiles", !isLegal(s, draw, riichi));
    s.drawable = 3;
    CHECK("riichi with exactly three live tiles", isLegal(s, draw, riichi));
    s.score = 999;
    CHECK("riichi at 999 points", !isLegal(s, draw, riichi));
    s.score = 1000;
    CHECK("riichi at 1000 points", isLegal(s, draw, riichi));
    CHECK("riichi discard must leave tenpai", !isLegal(s, draw, {K::Riichi, kNorth}));
    CHECK("discard absent tile", !isLegal(s, draw, {K::Discard, tileIndex("C")}));
    s.riichi = true;
    CHECK("already in riichi", !isLegal(s, draw, riichi));
    CHECK("riichi can discard drawn tile", isLegal(s, draw, {K::Discard, west}));
    CHECK("riichi cannot discard held tile", !isLegal(s, draw, {K::Discard, kNorth}));
    s.hasDrawn = false;
    CHECK("riichi cannot discard without a draw", legalActions(s, draw).empty());
    s.riichi = false;
    CHECK("riichi predicate has no draw gate", isLegal(s, draw, riichi));

    s = state({"1p","2p","3p","4p","5p","6p","7s","8s","N","N","W"});
    s.melds = {set(MeldKind::Pon, "W")};
    s.ponCalledType = west;
    CHECK("open hand cannot riichi", !isLegal(s, draw, riichi));
    CHECK("kuikae after pon", !isLegal(s, draw, {K::Discard, west}));
    CHECK("other discard after pon", isLegal(s, draw, {K::Discard, kNorth}));
    CHECK("cannot extract North after pon", !isLegal(s, draw, {K::Nuki}));
    CHECK("cannot upgrade pon immediately after calling", !isLegal(s, draw, {K::Kakan, west}));
    s.melds = {set(MeldKind::Ankan, "E")};
    s.hasDrawn = true;
    s.drawnType = west;
    s.nukidora = 1;
    CHECK("riichi with fixed ankan and prior nuki", isLegal(s, draw, riichi));

    s = state({"1m","1m","9m","9m","1p","1p","4p","4p","7s","7s","E","E","N","W"}, "W");
    CHECK("riichi on chiitoi tenpai", isLegal(s, draw, riichi));
}

void testPhysicalWaitsAndRed() {
    const int one = tileIndex("1p");
    auto s = state({"1p","4p","5p","6p","7p","8p","9p","1s","2s","3s","W"}, "W");
    s.melds = {set(MeldKind::Pon, "1p")};
    CHECK("pon plus dead tanki cannot riichi", !isLegal(s, draw, {K::Riichi, west}));

    // A closed control isolates exhaustion from the menzen restriction.
    s = state({"N","1p","2p","3p","4p","5p","6p","1s","2s","3s","7s","8s","9s","W"}, "W");
    s.nukidora = 3;
    CHECK("no fifth North riichi", !isLegal(s, draw, {K::Riichi, west}));
    s.nukidora = 2;
    s.ownDiscardCounts[kNorth] = 1;
    CHECK("river exhaustion permits riichi", isLegal(s, draw, {K::Riichi, west}));

    // 11123p has 1p/4p shape waits both before and after fixing 1111p.
    // The remaining 1p changes from one to zero. No other type changes use.
    s = state({"1p","1p","1p","2p","3p","4s","5s","6s","7s","8s","9s","E","E","1p"}, "1p");
    s.riichi = true;
    Counts before = s.hand;
    --before[one];
    Counts after = s.hand;
    after[one] = 0;
    const auto pre = waitCopies(before, {}, 0);
    const auto post = waitCopies(after, {set(MeldKind::Ankan, "1p")}, 0);
    CHECK("kan exhausts 1p only", pre[one] == 1 && post[one] == 0 &&
          pre[one+3] == 4 && post[one+3] == 4);
    CHECK("riichi kan changes physical waits", !isLegal(s, draw, {K::Ankan, one}));

    s = state({"5p","5pr","1p","2p","3p","1s","2s","3s","4s","5s","6s","E","E","E"}, "5p");
    const LegalAction normal{K::Discard, fivePin}, red{K::Discard, fivePin, true};
    CHECK("red distinguishes actions", !(normal == red));
    CHECK("unlocked discard copies", isLegal(s, draw, red) && isLegal(s, draw, normal));
    CHECK("unlocked red riichi", isLegal(s, draw, {K::Riichi, fivePin, true}));
    CHECK("red honor rejected", !isLegal(s, draw, {K::Discard, 27, true}) &&
          !isLegal(s, draw, {K::Riichi, 27, true}));
    s.riichi = true;
    CHECK("ordinary draw locks ordinary five", isLegal(s, draw, normal) && !isLegal(s, draw, red));
    s.drawnRed = true;
    CHECK("red draw locks red five", isLegal(s, draw, red) && !isLegal(s, draw, normal));
}

void testKansAndNuki() {
    auto s = state({"W","W","W","1p","2p","3p","4p","5p","6p","7s","8s","N","N","W"}, "W");
    const LegalAction ankan{K::Ankan, west};
    s.kansBy = {0, 1, 2};
    CHECK("ankan with three prior kans", isLegal(s, draw, ankan));
    s.kansBy = {0, 2, 2};
    CHECK("ankan with four prior kans", !isLegal(s, draw, ankan));
    s.kansBy = {};
    s.drawable = 0;
    CHECK("ankan with empty wall", !isLegal(s, draw, ankan));
    s.drawable = 1;
    s.hasDrawn = false;
    CHECK("ankan without draw", !isLegal(s, draw, ankan));
    s.hasDrawn = true;
    CHECK("held North can be extracted", isLegal(s, draw, {K::Nuki}));
    s.riichi = true;
    CHECK("riichi ankan preserves waits", isLegal(s, draw, ankan));
    CHECK("riichi cannot extract held North", !isLegal(s, draw, {K::Nuki}));
    s.drawnType = kNorth;
    CHECK("riichi cannot kan a held quad on another draw", !isLegal(s, draw, ankan));
    CHECK("riichi can extract drawn North", isLegal(s, draw, {K::Nuki}));
    s.drawable = 0;
    CHECK("nuki with empty wall", !isLegal(s, draw, {K::Nuki}));

    s = state({"5p","5p","5p","5pr","6p","7p","1s","2s","3s","7s","8s","9s","W","E"}, "E");
    s.riichi = true;
    CHECK("riichi okurikikan", !isLegal(s, draw, {K::Ankan, fivePin}));
    s = state({"1p","1p","1p","2p","3p","4p","5p","7s","8s","9s","N","N","N","1p"}, "1p");
    s.riichi = true;
    CHECK("riichi ankan changes waits", !isLegal(s, draw, {K::Ankan, tileIndex("1p")}));

    s = state({"W","1p","2p","3p","4p","5p","6p","7s","8s","N","N"}, "W");
    const LegalAction kakan{K::Kakan, west};
    s.melds = {set(MeldKind::Pon, "E")};
    CHECK("kakan needs a matching pon", !isLegal(s, draw, kakan));
    s.melds = {set(MeldKind::Pon, "W")};
    CHECK("kakan with matching pon", isLegal(s, draw, kakan));
    s.kansBy = {0, 2, 2};
    CHECK("kakan with four prior kans", !isLegal(s, draw, kakan));
}

void testKyushuAndTsumo() {
    auto s = state({"1m","9m","1p","9p","1s","9s","E","S","2p","3p","4s","6s","7s","N"}, "N");
    s.liveDraws = 1;
    CHECK("kyushu with nine kinds", isLegal(s, draw, {K::Kyushu}));
    s.callsMade = 1;
    CHECK("kyushu after a call", !isLegal(s, draw, {K::Kyushu}));
    s.callsMade = 0;
    s.liveDraws = 2;
    CHECK("kyushu after the first live draw", !isLegal(s, draw, {K::Kyushu}));
    s.liveDraws = 1;
    --s.hand[kNorth];
    ++s.hand[tileIndex("1m")];
    s.drawnType = tileIndex("1m");
    CHECK("kyushu with eight kinds", !isLegal(s, draw, {K::Kyushu}));

    s = state({"5p","6p","7p","3s","4s","5s","6s","7s","8s","9s","9s"}, "9s");
    s.melds = {set(MeldKind::Pon, "P")};
    CHECK("tsumo with yakuhai", isLegal(s, draw, {K::Tsumo}));
    s.melds = {set(MeldKind::Pon, "2p")};
    CHECK("tsumo without yaku", !isLegal(s, draw, {K::Tsumo}));
    s.drawable = 0;
    CHECK("haitei-only tsumo", isLegal(s, draw, {K::Tsumo}));
    s.drawable = 1;
    s.drawnFromRinshan = true;
    CHECK("rinshan-only tsumo", isLegal(s, draw, {K::Tsumo}));
    s.hasDrawn = false;
    CHECK("tsumo without draw", !isLegal(s, draw, {K::Tsumo}));
}

void testRon() {
    auto s = state({"5p","6p","7p","3s","4s","5s","6s","7s","8s","9s"});
    const WindowContext discard{DecisionWindow::DiscardResponse, nineSou};
    const WindowContext nuki{DecisionWindow::NukiResponse, kNorth};
    s.melds = {set(MeldKind::Pon, "P")};
    CHECK("discard ron with yakuhai", isLegal(s, discard, {K::Ron}));
    s.ownDiscardCounts[nineSou] = 1;
    CHECK("own discard furiten", !isLegal(s, discard, {K::Ron}));
    s.ownDiscardCounts = {};
    s.tempFuriten = true;
    CHECK("temporary furiten", !isLegal(s, discard, {K::Ron}));
    s.tempFuriten = false;
    s.riichiFuriten = true;
    CHECK("riichi furiten", !isLegal(s, discard, {K::Ron}));
    s.riichiFuriten = false;
    s.melds = {set(MeldKind::Pon, "2p")};
    CHECK("ordinary ron without yaku", !isLegal(s, discard, {K::Ron}));
    s.drawable = 0;
    CHECK("houtei-only ron", isLegal(s, discard, {K::Ron}));
    auto afterRinshan = discard;
    afterRinshan.discardFromLiveDraw = false;
    CHECK("last replacement discard gives no houtei",
          !isLegal(s, afterRinshan, {K::Ron}));
    // 67s waits on 8s without holding a copy. The opponent can
    // have the other three 8s in a pon and use the fourth for kakan.
    auto rob = state({"5p","6p","7p","3s","4s","5s","6s","7s","9s","9s"});
    rob.melds = {set(MeldKind::Pon, "2p")};
    rob.drawable = 1;
    const WindowContext kakan{DecisionWindow::KanResponse, tileIndex("8s")};
    CHECK("kakan fixture leaves four copies available to the caller",
          rob.hand[kakan.tileType] == 0);
    CHECK("chankan-only ron on kakan", isLegal(rob, kakan, {K::Ron}));
    rob.tempFuriten = true;
    CHECK("furiten blocks kakan ron", !isLegal(rob, kakan, {K::Ron}));
    s.drawable = 1;

    --s.hand[nineSou];
    ++s.hand[kNorth];
    s.melds = {set(MeldKind::Pon, "P")};
    CHECK("North ron with yakuhai", isLegal(s, nuki, {K::Ron}));
    s.melds = {set(MeldKind::Pon, "2p")};
    CHECK("North ron without yaku", !isLegal(s, nuki, {K::Ron}));
    s.drawable = 0;
    CHECK("North ron gets no houtei", !isLegal(s, nuki, {K::Ron}));

    s = state({"1m","9m","1p","9p","1s","9s","E","S","W","N","P","F","1m"});
    WindowContext ankan{DecisionWindow::KanResponse, tileIndex("C"), false, false, KanKind::Ankan};
    CHECK("kokushi ron on ankan", isLegal(s, ankan, {K::Ron}));

    s = state({"1p","1p","1p","4p","4p","4p","7s","7s","7s","N","N","N","W"});
    ankan.tileType = west;
    CHECK("suuankou tanki can ron a discard",
          isLegal(s, {DecisionWindow::DiscardResponse, west}, {K::Ron}));
    CHECK("suuankou tanki cannot ron ankan", !isLegal(s, ankan, {K::Ron}));
}

void testCallsAndActionForm() {
    auto s = state({"W","W","W","1p","2p","4p","6p","7p","9p","1s","3s","5s","7s"});
    WindowContext w{DecisionWindow::DiscardResponse, west};
    CHECK("pon with copies in hand", isLegal(s, w, {K::Pon}));
    CHECK("daiminkan with copies in hand", isLegal(s, w, {K::Daiminkan}));
    w.riichiDeclaration = true;
    CHECK("pon on riichi declaration", isLegal(s, w, {K::Pon}));
    CHECK("daiminkan on riichi declaration", isLegal(s, w, {K::Daiminkan}));
    s.riichi = true;
    CHECK("riichi blocks pon", !isLegal(s, w, {K::Pon}));
    CHECK("riichi blocks daiminkan", !isLegal(s, w, {K::Daiminkan}));
    s.riichi = false;
    s.drawable = 0;
    CHECK("last discard blocks pon", !isLegal(s, w, {K::Pon}));
    CHECK("last discard blocks daiminkan", !isLegal(s, w, {K::Daiminkan}));
    s.drawable = 1;
    s.kansBy = {1, 2, 1};
    CHECK("four distributed kans allow pon at the predicate layer", isLegal(s, w, {K::Pon}));
    CHECK("four kans block daiminkan", !isLegal(s, w, {K::Daiminkan}));
    s.kansBy = {0, 4, 0};
    CHECK("four kans by one seat allow pon", isLegal(s, w, {K::Pon}));
    s.kansBy = {};
    --s.hand[west];
    CHECK("two copies still allow pon", isLegal(s, w, {K::Pon}));
    CHECK("two copies cannot daiminkan", !isLegal(s, w, {K::Daiminkan}));
    --s.hand[west];
    CHECK("one copy cannot pon", !isLegal(s, w, {K::Pon}));

    s.hand[west] = 3;
    bool responsePass = true;
    bool drawActionsRejected = true;
    bool callsRejected = true;
    for (auto window : {DecisionWindow::DiscardResponse, DecisionWindow::KanResponse,
                        DecisionWindow::NukiResponse}) {
        w.window = window;
        const auto actions = legalActions(s, w);
        responsePass &= std::find(actions.begin(), actions.end(), LegalAction{K::Pass}) != actions.end();
        drawActionsRejected &= !isLegal(s, w, {K::Discard, west}) &&
                               !isLegal(s, w, {K::Riichi, west}) &&
                               !isLegal(s, w, {K::Tsumo}) &&
                               !isLegal(s, w, {K::Ankan, west}) &&
                               !isLegal(s, w, {K::Kakan, west}) &&
                               !isLegal(s, w, {K::Nuki}) && !isLegal(s, w, {K::Kyushu});
        if (window != DecisionWindow::DiscardResponse)
            callsRejected &= !isLegal(s, w, {K::Pon}) && !isLegal(s, w, {K::Daiminkan});
    }
    CHECK("every response window includes pass", responsePass);
    CHECK("response windows reject draw actions", drawActionsRejected);
    CHECK("kan and nuki windows reject calls", callsRejected);
    const auto actions = legalActions(s, draw);
    CHECK("draw window excludes pass",
          std::find(actions.begin(), actions.end(), LegalAction{K::Pass}) == actions.end());
    CHECK("draw window rejects response actions",
          !isLegal(s, draw, {K::Pass}) && !isLegal(s, draw, {K::Ron}) &&
          !isLegal(s, draw, {K::Pon}) && !isLegal(s, draw, {K::Daiminkan}));
    w.window = DecisionWindow::DiscardResponse;
    CHECK("noncanonical response tile keys",
          !isLegal(s, w, {K::Pass, west}) && !isLegal(s, w, {K::Pon, west}) &&
          !isLegal(s, w, {K::Daiminkan, west}));
    CHECK("out of range draw tile keys",
          !isLegal(s, draw, {K::Discard, -1}) && !isLegal(s, draw, {K::Discard, 34}));
}

// Boundary cases added after the chunk-1 Codex verification
// (should-fix items): furiten via a non-ron wait, adjacent kan
// thresholds, situational yaku on an incomplete shape, and window
// rejection for actions that are legal in their own window.
void testBoundariesExtra() {
    const WindowContext discard{DecisionWindow::DiscardResponse, nineSou};
    auto s = state({"5p","6p","7p","3s","4s","5s","6s","7s","8s","9s"});
    s.melds = {set(MeldKind::Pon, "P")};
    // Waits are 6s and 9s; discarding the other wait furitens the ron.
    s.ownDiscardCounts[tileIndex("6s")] = 1;
    CHECK("furiten via the other wait", !isLegal(s, discard, {K::Ron}));

    s = state({"W","1p","2p","3p","4p","5p","6p","7s","8s","N","N"}, "W");
    s.melds = {set(MeldKind::Pon, "W")};
    s.drawable = 0;
    CHECK("kakan with empty wall", !isLegal(s, draw, {K::Kakan, west}));
    s.drawable = 1;
    CHECK("kakan with one live tile", isLegal(s, draw, {K::Kakan, west}));

    s = state({"W","W","W","1p","2p","3p","4p","5p","6p","7s","8s","N","N","E"}, "E");
    CHECK("ankan needs four copies", !isLegal(s, draw, {K::Ankan, west}));

    s = state({"W","W","W","1p","2p","4p","6p","7p","9p","1s","3s","5s","7s"});
    s.kansBy = {1, 1, 1};
    CHECK("daiminkan with three prior kans",
          isLegal(s, {DecisionWindow::DiscardResponse, west}, {K::Daiminkan}));

    s = state({"5p","6p","7p","3s","4s","5s","6s","7s","8s","1s"});
    s.melds = {set(MeldKind::Pon, "2p")};
    s.drawable = 0;
    CHECK("houtei cannot complete an incomplete shape",
          !isLegal(s, discard, {K::Ron}));

    // Each action below is legal in the draw window for its state;
    // the same state in a response window must reject it.
    s = state({"1m","9m","1p","9p","1s","9s","E","S","2p","3p","4s","6s","7s","N"}, "N");
    s.liveDraws = 1;
    CHECK("draw actions legal in draw window",
          isLegal(s, draw, {K::Kyushu}) && isLegal(s, draw, {K::Nuki}) &&
          isLegal(s, draw, {K::Discard, kNorth}));
    CHECK("draw actions rejected in response window",
          !isLegal(s, discard, {K::Kyushu}) && !isLegal(s, discard, {K::Nuki}) &&
          !isLegal(s, discard, {K::Discard, kNorth}));
    s = state({"5p","6p","7p","3s","4s","5s","6s","7s","8s","9s","9s"}, "9s");
    s.melds = {set(MeldKind::Pon, "P")};
    CHECK("tsumo legal in draw window", isLegal(s, draw, {K::Tsumo}));
    CHECK("tsumo rejected in response window", !isLegal(s, discard, {K::Tsumo}));
    s = state({"W","W","W","1p","2p","3p","4p","5p","6p","7s","8s","N","N","W"}, "W");
    CHECK("ankan legal in draw window", isLegal(s, draw, {K::Ankan, west}));
    CHECK("ankan rejected in response window",
          !isLegal(s, discard, {K::Ankan, west}));
    s = state({"W","1p","2p","3p","4p","5p","6p","7s","8s","N","N"}, "W");
    s.melds = {set(MeldKind::Pon, "W")};
    CHECK("kakan legal in draw window", isLegal(s, draw, {K::Kakan, west}));
    CHECK("kakan rejected in response window",
          !isLegal(s, discard, {K::Kakan, west}));
}

void testEnumeration() {
    std::mt19937 rng(129032);
    std::vector<int> stock;
    for (int t = 0; t < kTileTypes; ++t)
        if (!isSanmaPhantom(t))
            stock.insert(stock.end(), 4, t);

    bool matches = true, ordered = true;
    for (int i = 0; i < 256; ++i) {
        std::shuffle(stock.begin(), stock.end(), rng);
        for (auto window : {DecisionWindow::Draw, DecisionWindow::DiscardResponse,
                            DecisionWindow::KanResponse, DecisionWindow::NukiResponse}) {
            LegalState s;
            s.hasDrawn = window == DecisionWindow::Draw;
            const int size = s.hasDrawn ? 14 : 13;
            for (int j = 0; j < size; ++j) ++s.hand[stock[j]];
            if (s.hasDrawn) s.drawnType = stock[size - 1];
            s.drawable = rng() % 5;
            s.score = (rng() % 2) ? 1000 : 999;
            s.riichi = rng() % 2;
            s.dblRiichi = s.riichi && rng() % 2;
            s.liveDraws = 1 + rng() % 4;
            s.callsMade = rng() % 3;
            s.kansBy[1] = rng() % 3;
            s.kansBy[2] = rng() % 3;
            s.tempFuriten = rng() % 8 == 0;
            s.riichiFuriten = s.riichi && rng() % 8 == 0;
            ++s.ownDiscardCounts[stock[size + 1]];

            WindowContext w{window, window == DecisionWindow::NukiResponse ? kNorth : stock[size]};
            w.kan = rng() % 2 ? KanKind::Kakan : KanKind::Ankan;
            const auto actions = legalActions(s, w);
            for (std::size_t j = 1; j < actions.size(); ++j) {
                const auto& a = actions[j - 1];
                const auto& b = actions[j];
                ordered &= std::tie(a.kind, a.tileType) < std::tie(b.kind, b.tileType);
            }
            for (int kind = static_cast<int>(K::Pass); kind <= static_cast<int>(K::Kyushu); ++kind) {
                for (int t = -1; t < kTileTypes; ++t) {
                    const LegalAction a{static_cast<K>(kind), t};
                    const bool listed = std::find(actions.begin(), actions.end(), a) != actions.end();
                    matches &= isLegal(s, w, a) == listed;
                }
            }
        }
    }
    CHECK("enumeration and predicate agree for all 394240 candidates", matches);
    CHECK("enumeration is strictly ordered by kind and tile", ordered);
}

} // namespace

int main() {
    testRiichiAndDiscard();
    testPhysicalWaitsAndRed();
    testKansAndNuki();
    testKyushuAndTsumo();
    testRon();
    testCallsAndActionForm();
    testBoundariesExtra();
    testEnumeration();
    std::cout << passed << " passed, " << failed << " failed\n";
    return failed != 0;
}
