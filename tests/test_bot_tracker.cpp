// Production bot batch-path tests for the defense D1 phase-1
// tracker (Codex verify must-fix 1): the bot's OWN event loop --
// Bot::processBatch from bot/main.cpp,
// included below with its main() renamed out of the way -- is
// driven with one fixed mjai stream, split into batches at the
// boundaries the verify flagged:
//
//   * after a dahai,
//   * after reach_accepted (and after the following dora event),
//   * between the two hora records of a double ron.
//
// The tracked public state (PublicInfo) must be a pure function
// of the event PREFIX: identical at every batch boundary of
// every split, identical to the one-event-per-batch reference,
// and identical for the unsplit stream. The earlier replay
// adapters (oracle / sim fixtures) bypass Bot::trackEvent, so
// the production forwarding itself was untested until now.

#include <cstdio>
#include <string>
#include <vector>

#define main sanma_bot_production_main
#include "../bot/main.cpp"
#undef main

static int g_pass = 0, g_fail = 0;
static void check(const char* name, bool ok) {
    if (ok) {
        ++g_pass;
        std::printf("PASS %s\n", name);
    } else {
        ++g_fail;
        std::printf("FAIL %s\n", name);
    }
}

static void processBatch(Bot& bot, const json& batch) {
    (void)bot.processBatch(batch);
}

static json makeBatch(const std::vector<json>& events, size_t from,
                      size_t to) {
    json batch = json::array();
    for (size_t i = from; i < to; ++i) batch.push_back(events[i]);
    return batch;
}

// The fixed stream (bot = seat 0, observing):
//   seat 1 declares riichi (declaration discard E), accepted;
//   a dora event follows the acceptance; seat 2 sheds 5p, which
//   seat 1 lets pass when seat 0 draws; seat 0 sheds P,
//   seat 1 sheds 2s; seat 2 sheds 8s and BOTH
//   seat 1 and the bot ron it (double ron).
static std::vector<json> makeStream() {
    json hidden = json::array();
    for (int i = 0; i < 13; ++i) hidden.push_back("?");
    json tehai0 = {"1p", "2p", "3p", "4p", "6p", "7p", "8p",
                   "9p", "2s", "3s", "4s", "6s", "8s"};
    std::vector<json> ev;
    ev.push_back({{"type", "start_game"}, {"id", 0}});
    ev.push_back({{"type", "start_kyoku"},
                  {"bakaze", "E"},
                  {"kyoku", 1},
                  {"honba", 0},
                  {"kyotaku", 0},
                  {"oya", 1},
                  {"scores", {35000, 35000, 35000}},
                  {"dora_marker", "9p"},
                  {"tehai", {tehai0, hidden, hidden}}});
    ev.push_back({{"type", "tsumo"}, {"actor", 1}, {"pai", "?"}});
    ev.push_back({{"type", "reach"}, {"actor", 1}});
    ev.push_back({{"type", "dahai"},
                  {"actor", 1},
                  {"pai", "E"},
                  {"tsumogiri", false}}); // 4: declaration discard
    ev.push_back({{"type", "reach_accepted"}, {"actor", 1}}); // 5
    ev.push_back({{"type", "dora"}, {"pai", "3s"}});          // 6
    ev.push_back({{"type", "tsumo"}, {"actor", 2}, {"pai", "?"}});
    ev.push_back({{"type", "dahai"},
                  {"actor", 2},
                  {"pai", "5p"},
                  {"tsumogiri", true}}); // 8: pass window for seat 1
    ev.push_back({{"type", "tsumo"}, {"actor", 0}, {"pai", "P"}});
    ev.push_back({{"type", "dahai"}, {"actor", 0}, {"pai", "P"}});
    ev.push_back({{"type", "tsumo"}, {"actor", 1}, {"pai", "?"}});
    ev.push_back({{"type", "dahai"},
                  {"actor", 1},
                  {"pai", "2s"},
                  {"tsumogiri", true}});
    ev.push_back({{"type", "tsumo"}, {"actor", 2}, {"pai", "?"}});
    ev.push_back({{"type", "dahai"},
                  {"actor", 2},
                  {"pai", "8s"},
                  {"tsumogiri", true}}); // 14: ronned discard
    ev.push_back({{"type", "hora"},
                  {"actor", 1},
                  {"target", 2},
                  {"pai", "8s"}}); // 15: first ron record
    ev.push_back({{"type", "hora"},
                  {"actor", 0},
                  {"target", 2},
                  {"pai", "8s"}}); // 16: second ron record
    ev.push_back({{"type", "end_kyoku"}});
    return ev;
}

int main() {
    const std::vector<json> events = makeStream();
    const size_t n = events.size();

    {
        Bot bot;
        json start = events[1];
        json hands = start["tehai"];
        std::swap(hands[0], hands[2]);
        hands.push_back(hands[0]); // a converter can include a dummy fourth seat
        start["tehais"] = hands;
        start.erase("tehai");
        processBatch(bot, json::array({{{"type", "start_game"}, {"id", 2}}, start}));
        check("bot-batch: tehais supplies the hand for our seat",
              json(bot.hand) == hands[2]);

        const int marker = tileIndex("3s");
        const json dora = {{"type", "dora"}, {"dora_marker", "3s"}};
        processBatch(bot, json::array({dora}));
        check("bot-batch: dora_marker updates indicators and visibility once",
              bot.doraIndicators == std::vector<int>{tileIndex("9p"), marker} &&
                  bot.visible[marker] == 1);

        start.erase("tehais");
        processBatch(bot, json::array({dora, start}));
        check("bot-batch: missing hand rejects the whole batch",
              json(bot.hand) == hands[2] && bot.doraIndicators.size() == 2 &&
                  bot.visible[marker] == 1);
    }

    {
        json start = events[1];
        start["tehai"][0] = {"3p", "4p", "5pr", "6p", "7p", "8p",
                             "2s", "3s", "4s", "F", "F", "9m", "9m"};
        start["dora_marker"] = "5sr";
        json ownDeal = start;
        ownDeal["oya"] = 0;
        const json selfDraw = {{"type", "tsumo"}, {"actor", 0}, {"pai", "C"}};
        const json selfDiscard = {{"type", "dahai"}, {"actor", 0}, {"pai", "C"}};
        const json firstDiscard = {{"type", "dahai"}, {"actor", 1}, {"pai", "W"}};
        const json secondDraw = {{"type", "tsumo"}, {"actor", 2}, {"pai", "?"}};
        const json ronDiscard = {{"type", "dahai"}, {"actor", 2}, {"pai", "F"}};
        const json ron = {{"type", "hora"}, {"actor", 0}, {"target", 2}, {"pai", "F"}};

        auto checkRejected = [&](const std::string& name, const json& invalid) {
            Bot bot;
            const json none = {{"type", "none"}};
            processBatch(bot, json::array({events[0], ownDeal, selfDraw, none}));
            const auto priorHand = bot.hand;
            const auto priorInfo = bot.pub.info();
            auto batch = json::array({selfDiscard});
            const auto type = invalid.value("type", "");
            if (type == "kakan" || type == "ankan" || type == "nukidora" || type == "dahai")
                batch.push_back(events[2]); // seat 1 must draw before its action
            if (type == "tsumo")
                batch.insert(batch.end(), {events[2], firstDiscard, secondDraw, ronDiscard});
            batch.push_back(invalid);
            const auto reply = bot.processBatch(batch);
            check(name.c_str(),
                  reply == json{{"type", "none"}} &&
                      bot.hand == priorHand &&
                      bot.doraIndicators == std::vector<int>{tileIndex("5sr")} &&
                      bot.ownDiscards[tileIndex("C")] == 0 &&
                      bot.pub.info() == priorInfo &&
                      bot.processBatch(json::array({selfDiscard, events[2], firstDiscard,
                                                    secondDraw, ronDiscard})) == ron);
        };

        checkRejected("bot-batch: unknown event rejects preceding self discard",
                      {{"type", "not_an_event"}});
        {
            Bot bot;
            const json summary = {{"type", "hora_scores"}, {"scores", {35000, 35000, 35000}}};
            const auto reply = bot.processBatch(json::array(
                {events[0], start, events[2], firstDiscard, secondDraw, summary,
                 ronDiscard, summary}));
            check("bot-batch: skips hora_scores and responds to the discard",
                  bot.wallLeft == 53 && reply == ron);
        }
        checkRejected("bot-batch: rejects mismatched pon tiles",
                      {{"type", "pon"}, {"actor", 1}, {"target", 0},
                       {"pai", "F"}, {"consumed", {"1p", "2p"}}});
        checkRejected("bot-batch: rejects mismatched daiminkan tiles",
                      {{"type", "daiminkan"}, {"actor", 1}, {"target", 0},
                       {"pai", "5p"}, {"consumed", {"5pr", "5p", "6p"}}});
        checkRejected("bot-batch: rejects mismatched three-tile kakan",
                      {{"type", "kakan"}, {"actor", 1}, {"pai", "5p"},
                       {"consumed", {"1s", "2s", "3s"}}});
        checkRejected("bot-batch: rejects mismatched four-tile kakan",
                      {{"type", "kakan"}, {"actor", 1}, {"pai", "5p"},
                       {"consumed", {"5pr", "5p", "5p", "6p"}}});
        checkRejected("bot-batch: rejects mixed ankan without pai",
                      {{"type", "ankan"}, {"actor", 1},
                       {"consumed", {"5pr", "5p", "5p", "6p"}}});
        checkRejected("bot-batch: rejects ankan with mismatched pai",
                      {{"type", "ankan"}, {"actor", 1}, {"pai", "6p"},
                       {"consumed", {"5pr", "5p", "5p", "5p"}}});
        checkRejected("bot-batch: rejects pon pai 2m",
                      {{"type", "pon"}, {"actor", 1}, {"target", 0},
                       {"pai", "2m"}, {"consumed", {"2p", "2p"}}});
        checkRejected("bot-batch: rejects kakan consumed 1pr",
                      {{"type", "kakan"}, {"actor", 1}, {"pai", "1p"},
                       {"consumed", {"1p", "1p", "1pr"}}});
        checkRejected("bot-batch: rejects hora pai 5mr",
                      {{"type", "hora"}, {"actor", 1}, {"target", 0}, {"pai", "5mr"}});
        checkRejected("bot-batch: rejects numeric hora pai",
                      {{"type", "hora"}, {"actor", 1}, {"target", 0}, {"pai", 5}});
        checkRejected("bot-batch: rejects scalar kakan consumed",
                      {{"type", "kakan"}, {"actor", 1}, {"pai", "1p"}, {"consumed", "1p"}});
        checkRejected("bot-batch: rejects pon without pai",
                      {{"type", "pon"}, {"actor", 1}, {"target", 0},
                       {"consumed", {"2p", "2p"}}});
        checkRejected("bot-batch: rejects hora without target",
                      {{"type", "hora"}, {"actor", 1}});
        checkRejected("bot-batch: rejects kakan without consumed",
                      {{"type", "kakan"}, {"actor", 1}, {"pai", "1p"}});
        checkRejected("bot-batch: rejects kakan with empty consumed",
                      {{"type", "kakan"}, {"actor", 1}, {"pai", "1p"},
                       {"consumed", json::array()}});
        checkRejected("bot-batch: rejects non-N nukidora",
                      {{"type", "nukidora"}, {"actor", 1}, {"pai", "1p"}});

        {
            Bot bot;
            bot.useEv = false;
            processBatch(bot, makeBatch(events, 0, 15));
            json win = events[15];
            win.erase("pai"); // Real replay hora records omit the winning tile.
            json next = start;
            next["kyoku"] = 2;
            next["oya"] = 0;
            const json draw = {{"type", "tsumo"}, {"actor", 0}, {"pai", "F"}};
            const auto reply = bot.processBatch(json::array({win, events.back(), next, draw}));
            check("bot-batch: hora without pai allows the next round's own draw",
                  reply == json{{"type", "hora"}, {"actor", 0}, {"target", 0}, {"pai", "F"}} &&
                      bot.ownDrawCount == 1 && bot.hand.size() == 14);
        }

        json badDeal = start;
        badDeal["tehai"][0][0] = "5pr";
        checkRejected("bot-batch: rejects two red 5p in a hand", badDeal);
        badDeal = start;
        for (int i = 0; i < 5; ++i) badDeal["tehai"][0][i] = "1p";
        checkRejected("bot-batch: rejects five 1p in a hand", badDeal);
        badDeal = start;
        for (int i = 0; i < 4; ++i) badDeal["tehai"][1][i] = "5p";
        checkRejected("bot-batch: counts normal and red 5p across seats", badDeal);
        badDeal = start;
        badDeal["tehais"] = badDeal["tehai"];
        badDeal["tehais"][1][0] = "5sr";
        badDeal["tehais"][2][0] = "5sr";
        checkRejected("bot-batch: rejects two dealt red 5s in secondary alias", badDeal);

        for (const char* alias : {"tehai", "tehais"}) {
            for (const std::string five : {"5p", "5s"}) {
                json deal = start;
                deal.erase("tehai");
                deal[alias] = events[1]["tehai"];
                for (int i = 0; i < 3; ++i) deal[alias][i][0] = five;
                deal["dora_marker"] = five + "r";
                Bot bot;
                processBatch(bot, json::array({events[0], deal}));
                check("bot-batch: accepts three normal fives and red initial marker",
                      json(bot.hand) == deal[alias][0] &&
                          bot.doraIndicators == std::vector<int>{tileIndex(five)});

                badDeal = deal;
                badDeal["dora_marker"] = "9p";
                badDeal[alias][2][1] = five;
                checkRejected(std::string(alias) + ": rejects four normal " + five, badDeal);
                badDeal = deal;
                badDeal[alias][0][0] = five + "r";
                checkRejected(std::string(alias) + ": counts red marker " + five, badDeal);

                deal["dora_marker"] = five;
                for (int i = 0; i < 3; ++i) deal[alias][0][i] = five;
                deal[alias][1][0] = "?";
                deal[alias][2][0] = "?";
                Bot ambiguousMarkerBot;
                processBatch(ambiguousMarkerBot, json::array({events[0], deal}));
                check((std::string(alias) + ": accepts three normal " + five +
                       " with an ambiguous initial marker").c_str(),
                      json(ambiguousMarkerBot.hand) == deal[alias][0] &&
                          ambiguousMarkerBot.doraIndicators == std::vector<int>{tileIndex(five)});

                badDeal = deal;
                badDeal.erase("dora_marker");
                badDeal[alias][0][3] = five;
                checkRejected(std::string(alias) + ": rejects four normal " + five +
                              " without an initial marker", badDeal);
                badDeal = deal;
                badDeal[alias][0][3] = five + "r";
                checkRejected(std::string(alias) + ": rejects all four " + five +
                              " with an ambiguous initial marker", badDeal);
            }
            badDeal = start;
            badDeal.erase("tehai");
            badDeal[alias] = events[1]["tehai"];
            badDeal[alias][1][0] = "1p";
            badDeal[alias][2][0] = "1p";
            badDeal[alias][2][1] = "1p";
            badDeal["dora_marker"] = "1p";
            checkRejected(std::string(alias) + ": counts 1p marker across seats", badDeal);
        }

        for (const auto& consumed : {json{"1p", "1p", "1p"},
                                     json{"1p", "1p", "1p", "1p"},
                                     json{"5pr", "5p", "5p"},
                                     json{"5pr", "5p", "5p", "5p"}}) {
            const std::string pai = consumed.back();
            Bot bot;
            processBatch(bot, json::array({events[0], start, events[2]}));
            processBatch(bot, json::array({{{"type", "kakan"}, {"actor", 1},
                                          {"pai", pai}, {"consumed", consumed}}}));
            check("bot-batch: applies kakan with three or four consumed tiles",
                  bot.kansBy[1] == 1 && bot.visible[tileIndex(pai)] == 1);
        }
        for (const auto& nuki : {json{{"type", "nukidora"}, {"actor", 1}},
                                 json{{"type", "nukidora"}, {"actor", 1}, {"pai", "N"}}}) {
            Bot bot;
            processBatch(bot, json::array({events[0], start, events[2], nuki}));
            check("bot-batch: applies nukidora with implicit or explicit North",
                  bot.visible[tileIndex("N")] == 1);
        }

        checkRejected("bot-batch: rejects malformed secondary dora alias",
                      {{"type", "dora"}, {"pai", "1p"}, {"dora_marker", nullptr}});
        json badAlias = start;
        badAlias["tehais"] = badAlias["tehai"];
        badAlias["tehais"][1] = "1p";
        checkRejected("bot-batch: rejects malformed hand in secondary alias", badAlias);
        for (const std::string tile : {"2m", "1pr", "5mr"}) {
            json badStart = start;
            badStart["tehai"][0][0] = tile;
            checkRejected("bot-batch: rejects deal with " + tile, badStart);
            badStart = start;
            badStart["tehai"][1][0] = tile;
            checkRejected("bot-batch: rejects revealed opponent deal with " + tile, badStart);
            badStart = start;
            badStart["dora_marker"] = tile;
            checkRejected("bot-batch: rejects initial dora marker " + tile, badStart);
            checkRejected("bot-batch: rejects draw with " + tile,
                          {{"type", "tsumo"}, {"actor", 0}, {"pai", tile}});
            checkRejected("bot-batch: rejects discard with " + tile,
                          {{"type", "dahai"}, {"actor", 1}, {"pai", tile}});
            checkRejected("bot-batch: rejects dora with " + tile,
                          {{"type", "dora"}, {"pai", tile}});
            checkRejected("bot-batch: rejects aliased dora with " + tile,
                          {{"type", "dora"}, {"dora_marker", tile}});
        }

        Bot bot;
        const json dora = {{"type", "dora"}, {"pai", "1m"}};
        const json end = {{"type", "end_game"}};
        processBatch(bot, json::array({events[0], start, dora, end}));
        check("bot-batch: valid reds and end_game preserve batch acceptance",
              json(bot.hand) == start["tehai"][0] &&
                  bot.doraIndicators == std::vector<int>{tileIndex("5sr"), tileIndex("1m")});
    }

    // Reference: one event per batch; ref[k] = tracked state
    // after the first k events.
    std::vector<PublicInfo> ref(n + 1);
    {
        Bot bot;
        bot.useEv = false; // heuristic replies; tracker is mode-blind
        ref[0] = bot.pub.info();
        for (size_t i = 0; i < n; ++i) {
            processBatch(bot, makeBatch(events, i, i + 1));
            ref[i + 1] = bot.pub.info();
        }
    }

    // Semantic expectations on the reference trajectory.
    const PublicInfo& fin = ref[n];
    check("bot-batch: declaration paired (tile E, ordinal 1)",
          fin.seats[1].riichiDeclared &&
              fin.seats[1].riichiDeclTile == 27 &&
              fin.seats[1].riichiDeclOrdinal == 1);
    check("bot-batch: riichi accepted", fin.seats[1].riichi);
    check("bot-batch: pass not published while window open",
          !ref[9].seats[1].passedAfterRiichi[13]);
    check("bot-batch: 5p pass published at window close",
          ref[10].seats[1].passedAfterRiichi[13] &&
              fin.seats[1].passedAfterRiichi[13]);
    check("bot-batch: no pass at first hora of the double ron",
          !ref[16].seats[1].passedAfterRiichi[25]);
    check("bot-batch: no pass after second hora either",
          !ref[17].seats[1].passedAfterRiichi[25] &&
              !fin.seats[1].passedAfterRiichi[25]);
    check("bot-batch: discard histories complete",
          fin.seats[1].dahaiCount == 2 &&
              fin.seats[1].discardCounts[27] == 1 &&
              fin.seats[1].discardCounts[19] == 1 &&
              fin.seats[2].dahaiCount == 2 &&
              fin.seats[2].discardCounts[13] == 1 &&
              fin.seats[2].discardCounts[25] == 1);
    check("bot-batch: bot seat tracks its own discard",
          fin.seats[0].dahaiCount == 1 && fin.seats[0].discardCounts[tileIndex("P")] == 1);
    check("bot-batch: draw counts tracked per seat",
          fin.seats[0].draws == 1 && fin.seats[1].draws == 2 &&
              fin.seats[2].draws == 2);
    // Phase 4.1a supply: honba read from start_kyoku, reset by
    // the next kyoku's start_kyoku.
    {
        Bot bot;
        json kyoku1 = json::array();
        kyoku1.push_back({{"type", "start_game"}, {"id", 0}});
        json sk1 = makeStream()[1];
        sk1["honba"] = 3;
        kyoku1.push_back(sk1);
        processBatch(bot, kyoku1);
        check("bot-batch: honba read from start_kyoku", bot.honba == 3);
        check("bot-batch: honba supply valid", bot.honbaValid);
        json kyoku2 = json::array();
        json sk2 = makeStream()[1];
        sk2["honba"] = 1;
        kyoku2.push_back(sk2);
        processBatch(bot, kyoku2);
        check("bot-batch: honba reset per kyoku", bot.honba == 1);
        // Must-fix 1 (Codex phase-4 verification): a null honba
        // must not abort the bot (the baseline ignored the
        // field), and a missing honba is an invalid supply --
        // both are tracked, never fatal.
        json kyoku3 = json::array();
        json sk3 = makeStream()[1];
        sk3["honba"] = nullptr;
        kyoku3.push_back(sk3);
        processBatch(bot, kyoku3);
        check("bot-batch: null honba tolerated, supply invalid",
              !bot.honbaValid && bot.honba == 0);
        json kyoku4 = json::array();
        json sk4 = makeStream()[1];
        sk4.erase("honba");
        kyoku4.push_back(sk4);
        processBatch(bot, kyoku4);
        check("bot-batch: missing honba is an invalid supply",
              !bot.honbaValid);
    }

    // Split configurations: batch sizes; every boundary snapshot
    // must equal the reference state at the same event count.
    struct Split {
        const char* name;
        std::vector<size_t> sizes;
    };
    const std::vector<Split> splits = {
        {"unsplit", {n}},
        {"split after dahai (declaration)", {5, n - 5}},
        {"split after reach_accepted", {6, n - 6}},
        {"split after dora", {7, n - 7}},
        {"split after dahai (pass window)", {9, n - 9}},
        {"split between the two hora records", {16, n - 16}},
        {"all flagged boundaries at once", {5, 1, 1, 2, 7, n - 16}},
    };
    for (const auto& sp : splits) {
        Bot bot;
        bot.useEv = false;
        size_t at = 0;
        bool ok = true;
        for (size_t sz : sp.sizes) {
            processBatch(bot, makeBatch(events, at, at + sz));
            at += sz;
            if (bot.pub.info() != ref[at]) ok = false;
        }
        if (at != n || bot.pub.info() != fin) ok = false;
        check(sp.name, ok);
    }

    std::printf("test_bot_tracker: %d passed, %d failed\n", g_pass,
                g_fail);
    return g_fail ? 1 : 0;
}
