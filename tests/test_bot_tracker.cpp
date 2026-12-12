// Production bot batch-path tests for the defense D1 phase-1
// tracker (Codex verify must-fix 1): the bot's OWN event loop --
// Bot::process from bot/main.cpp,
// included below with its main() renamed out of the way -- is
// driven with one fixed mjai stream, split into batches at the
// boundaries the verify flagged:
//
//   * after a dahai,
//   * after reach_accepted and after an immediate dora event,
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

static json makeBatch(const std::vector<json>& events, size_t from,
                      size_t to) {
    json batch = json::array();
    for (size_t i = from; i < to; ++i) batch.push_back(events[i]);
    return batch;
}

// Seat 1 completes an ankan, declares riichi, and passes a discard
// by seat 2. On seat 2's next turn both other seats ron.
static std::vector<json> makeStream() {
    json hidden = json::array();
    for (int i = 0; i < 13; ++i) hidden.push_back("?");
    json tehai0 = {"2p", "3p", "4p", "4p", "5p", "6p",
                   "3s", "4s", "5s", "6s", "7s", "9s", "9s"};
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
    ev.push_back({{"type", "ankan"}, {"actor", 1}, {"consumed", {"P", "P", "P", "P"}}});
    ev.push_back({{"type", "dora"}, {"pai", "3s"}});
    ev.push_back({{"type", "tsumo"}, {"actor", 1}, {"pai", "?"}});
    ev.push_back({{"type", "reach"}, {"actor", 1}});
    ev.push_back({{"type", "dahai"},
                  {"actor", 1},
                  {"pai", "E"},
                  {"tsumogiri", false}}); // declaration discard
    ev.push_back({{"type", "reach_accepted"}, {"actor", 1}}); // 5
    ev.push_back({{"type", "tsumo"}, {"actor", 2}, {"pai", "?"}});
    ev.push_back({{"type", "dahai"},
                  {"actor", 2},
                  {"pai", "5p"},
                  {"tsumogiri", true}}); // Pass window for seat 1.
    ev.push_back({{"type", "tsumo"}, {"actor", 0}, {"pai", "1m"}});
    ev.push_back({{"type", "dahai"}, {"actor", 0}, {"pai", "1m"}, {"tsumogiri", true}});
    ev.push_back({{"type", "tsumo"}, {"actor", 1}, {"pai", "?"}});
    ev.push_back({{"type", "dahai"},
                  {"actor", 1},
                  {"pai", "2s"},
                  {"tsumogiri", true}});
    ev.push_back({{"type", "tsumo"}, {"actor", 2}, {"pai", "?"}});
    ev.push_back({{"type", "dahai"},
                  {"actor", 2},
                  {"pai", "8s"},
                  {"tsumogiri", true}}); // ronned discard
    ev.push_back({{"type", "hora"},
                  {"actor", 1},
                  {"target", 2},
                  {"pai", "8s"}}); // first ron record
    ev.push_back({{"type", "hora"},
                  {"actor", 0},
                  {"target", 2},
                  {"pai", "8s"}}); // second ron record
    ev.push_back({{"type", "end_kyoku"}});
    return ev;
}

static json event(const char* type, int actor, const char* pai) {
    return {{"type", type}, {"actor", actor}, {"pai", pai}};
}

static json dahai(int actor, const char* pai) {
    auto ev = event("dahai", actor, pai);
    ev["tsumogiri"] = true;
    return ev;
}

static void inputRegressions() {
    const json none = {{"type", "none"}};
    const auto draw1 = event("tsumo", 1, "?");
    auto feed = [](Bot& bot, const json& ev) {
        return bot.process(json::array({ev}));
    };
    auto init = [&](Bot& bot, int dealer = 1) {
        bot.useEv = false;
        auto stream = makeStream();
        stream[1]["oya"] = dealer;
        bot.process(makeBatch(stream, 0, 2));
    };

    Bot bot;
    init(bot);
    auto rejected = [&](const char* label, const json& bad, bool withPrefix = true) {
        const auto tracker = bot.pub.info();
        const auto hand = bot.hand;
        const auto visible = bot.visible;
        const auto phase = bot.phase;
        const int wall = bot.wallLeft;
        const int seat = bot.turn;
        const json batch = withPrefix ? json::array({draw1, bad}) : json::array({bad});
        check(label, bot.process(batch) == none && bot.pub.info() == tracker &&
              bot.hand == hand && bot.visible == visible && bot.wallLeft == wall &&
              bot.phase == phase && bot.turn == seat && !bot.pendingReach &&
              bot.replacements == 0 && bot.totalKans() == 0 && bot.seats[1].river.empty());
    };
    auto kakan = event("kakan", 1, "C");
    kakan["consumed"] = {"C", "C", "C"};
    rejected("input: kakan without pon rolls back draw", kakan);
    rejected("input: chi rolls back draw",
             {{"type", "chi"}, {"actor", 2}, {"target", 1},
              {"pai", "5p"}, {"consumed", {"3p", "4p"}}});
    rejected("input: duplicate draw rolls back draw", draw1);
    rejected("input: unknown event rolls back draw", {{"type", "unexpected"}});
    rejected("input: missing pai rolls back draw", {{"type", "dahai"}, {"actor", 1}});
    rejected("input: non-sanma tile rolls back draw", dahai(1, "2m"));
    rejected("input: nuki must be North", event("nukidora", 1, "E"));
    rejected("input: nuki with explicit null is invalid",
             {{"type", "nukidora"}, {"actor", 1}, {"pai", nullptr}});
    rejected("input: seat cannot wrap integer range",
             {{"type", "tsumo"}, {"actor", 4294967297ULL}, {"pai", "?"}}, false);
    rejected("input: scalar element rolls back draw", 7);
    rejected("input: hora_scores outside end of round rolls back draw",
             {{"type", "hora_scores"}, {"scores", {35000, 35000, 35000}}});

    Bot own;
    init(own, 0);
    const auto ownDraw = event("tsumo", 0, "W");
    check("input: discarded batch never runs own-draw policy",
          own.process(json::array({ownDraw, {{"type", "unknown"}}})) == none &&
          own.phase == InputMachine::Phase::AwaitDraw && own.hand.size() == 13 &&
          !own.pendingReach && own.pub.info().seats[0].draws == 0);
    check("input: replaying own draw after rollback executes the policy once",
          feed(own, ownDraw).value("type", "") == "reach" && own.pendingReach &&
          own.pub.info().seats[0].draws == 1);
    feed(own, dahai(0, "W"));
    check("input: discard without reach echo clears the tentative declaration",
          !own.pendingReach && !own.riichiDeclared && !own.seats[0].declaring);

    auto ready = makeStream()[1];
    ready["tehai"][0] = {"2p", "3p", "4p", "4p", "5p", "6p",
                       "2s", "3s", "4s", "6s", "7s", "8s", "5s"};
    Bot copies;
    feed(copies, {{"type", "start_game"}, {"id", 0}});
    auto impossible = ready;
    impossible["tehai"][1][0] = "5sr";
    impossible["tehai"][2][0] = "5sr";
    check("input: duplicate red copies reject the whole deal",
          feed(copies, impossible) == none && copies.phase == InputMachine::Phase::KyokuIdle);
    for (int i = 0; i < 4; ++i) impossible["tehai"][1][i] = "2p";
    impossible["tehai"][2][0] = "?";
    check("input: fifth copy rejects the whole deal",
          feed(copies, impossible) == none && copies.phase == InputMachine::Phase::KyokuIdle);
    feed(copies, ready);
    auto redMismatch = dahai(1, "5p");
    check("input: revealed draw must match tsumogiri red identity",
          copies.process(json::array({event("tsumo", 1, "5pr"), redMismatch})) == none &&
          copies.wallLeft == 55 && copies.phase == InputMachine::Phase::AwaitDraw);
    check("input: own drawn tile cannot be hidden",
          feed(copies, event("tsumo", 0, "?")) == none && copies.wallLeft == 55);

    const json declaration = {{"type", "reach"}, {"actor", 1}};
    const json accepted = {{"type", "reach_accepted"}, {"actor", 1}};
    const json score = {{"type", "hora_scores"}, {"scores", {19000, 35000, 51000}}};
    Bot window;
    feed(window, {{"type", "start_game"}, {"id", 0}});
    feed(window, ready);
    check("input: declaration discard still answers with trailing acceptance",
          window.process(json::array({draw1, declaration, dahai(1, "5s"), accepted}))
              .value("type", "") == "hora");
    check("input: side event never replays ron on another line",
          feed(window, accepted) == none &&
          window.phase == InputMachine::Phase::ResponseWindow);
    const json firstRon = {{"type", "hora"}, {"actor", 2}, {"target", 1}};
    const json secondRon = {{"type", "hora"}, {"actor", 0}, {"target", 1}, {"pai", "5s"}};
    check("input: winning batch closes window and cancels riichi",
          window.process(json::array({firstRon, score})) == none &&
          window.phase == InputMachine::Phase::KyokuOver && window.winners[2] &&
          !window.seats[1].accepted && !window.pub.info().seats[1].riichi);
    check("input: double ron on next line counts the winning tile once",
          feed(window, secondRon) == none && window.winners[0] &&
          window.visible[tileIndex("5s")] == 1);

    Bot called;
    init(called);
    const json pon = {{"type", "pon"}, {"actor", 2}, {"target", 1},
                      {"pai", "5pr"}, {"consumed", {"5p", "5p"}}};
    feed(called, draw1);
    feed(called, declaration);
    feed(called, dahai(1, "5pr"));
    check("nuki: riichi declaration before acceptance is pressure",
          !called.seats[1].accepted && called.nukiThreatPresent());
    auto mismatched = pon;
    mismatched["pai"] = "5p";
    check("input: pon must match exact discard including red",
          feed(called, mismatched) == none && !called.seats[1].river.back().called);
    feed(called, pon);
    check("input: pon accepts riichi, clears ippatsu and moves one physical tile",
          called.seats[1].accepted && !called.seats[1].ippatsu &&
          called.pub.info().seats[1].riichi && called.seats[1].river.back().called &&
          called.seats[2].concealed.size() == 11 && called.turn == 2 &&
          called.visible[tileIndex("5p")] == 3);

    {
        Bot added;
        init(added, 2);
        const auto draw2 = event("tsumo", 2, "?");
        const json call = {{"type", "pon"}, {"actor", 1}, {"target", 2},
                           {"pai", "C"}, {"consumed", {"C", "C"}}};
        // A discard after pon cannot be tsumogiri.
        auto discard = dahai(1, "W");
        discard["tsumogiri"] = false;
        added.process(json::array({draw2, dahai(2, "C"), call, discard,
                                   draw2, dahai(2, "S"), event("tsumo", 0, "W"),
                                   dahai(0, "W"), draw1}));
        check("nuki: pon is one meld", added.seats[1].melds.size() == 1 &&
              added.seats[1].melds.front().kind == "pon" && !added.nukiThreatPresent());
        auto mixed = added;
        added.process(json::array({kakan, draw1}));
        check("nuki: kakan replaces pon without adding pressure",
              added.seats[1].melds.size() == 1 &&
              added.seats[1].melds.front().kind == "kakan" && !added.nukiThreatPresent());
        for (Bot* state : {&mixed, &added}) {
            state->process(json::array({{{"type", "ankan"}, {"actor", 1},
                                         {"consumed", {"E", "E", "E", "E"}}},
                                        {{"type", "dora"}, {"pai", "3p"}}, draw1}));
            check("nuki: ankan plus pon or kakan affects only nuki pressure",
                  state->seats[1].melds.size() == 2 && state->nukiThreatPresent() &&
                  !state->makeEvCtx().opponentPressure);
        }
    }
    {
        Bot candidate;
        init(candidate, 0);
        const Counts hand = countsFromTiles({"2p","2p","8p","2s","3s","5s","8s",
                                      "8s","S","N","N","N","P","C"});
        check("nuki: positive structural fixture", candidate.chooseNukiEv(hand));
        candidate.riichiDeclared = true;
        check("nuki: declaration excludes estimator", !candidate.chooseNukiEv(hand));
        candidate.riichiDeclared = false;
        candidate.riichi = true;
        check("nuki: accepted riichi excludes estimator", !candidate.chooseNukiEv(hand));
        candidate.riichi = false;
        candidate.seats[0].melds.push_back({"pon", 1, "E", {"E","E","E"}});
        check("nuki: own meld excludes estimator", !candidate.chooseNukiEv(hand));
    }

    Bot nuki;
    init(nuki);
    feed(nuki, draw1);
    feed(nuki, {{"type", "nukidora"}, {"actor", 1}});
    check("input: omitted nuki pai opens a North response window",
          nuki.phase == InputMachine::Phase::ResponseWindow &&
          nuki.windowTile == "N" && nuki.supplement["pai"] == "N" &&
          nuki.seats[1].concealed.size() == 14 && nuki.replacements == 0);
    check("input: replacement must be same seat and aborted batch spends nothing",
          nuki.process(json::array({draw1, draw1})) == none && nuki.replacements == 0 &&
          nuki.seats[1].norths == 0 && nuki.wallLeft == 54);
    feed(nuki, draw1);
    feed(nuki, dahai(1, "W"));
    check("input: nuki settlement draws once and tags rinshan discard",
          nuki.seats[1].norths == 1 && nuki.replacements == 1 &&
          nuki.seats[1].concealed.size() == 13 && nuki.wallLeft == 53 &&
          !nuki.discardFromLiveDraw);

    Bot delayed;
    feed(delayed, {{"type", "start_game"}, {"id", 0}});
    feed(delayed, ready);
    feed(delayed, draw1);
    feed(delayed, dahai(1, "C"));
    json daiminkan = {{"type", "daiminkan"}, {"actor", 2}, {"target", 1},
                      {"pai", "C"}, {"consumed", {"C", "C", "C"}}};
    feed(delayed, daiminkan);
    const json dora = {{"type", "dora"}, {"dora_marker", "7p"}};
    check("input: daiminkan cannot reveal dora before replacement or discard",
          feed(delayed, dora) == none && delayed.doraIndicators.size() == 1 &&
          delayed.phase == InputMachine::Phase::AwaitDraw && delayed.turn == 2);
    feed(delayed, event("tsumo", 2, "?"));
    auto split = delayed;
    check("input: trailing dora preserves a newly opened ron opportunity",
          delayed.process(json::array({dahai(2, "5s"), dora})).value("type", "") == "hora" &&
          delayed.doraIndicators.size() == 2 &&
          delayed.phase == InputMachine::Phase::ResponseWindow && delayed.turn == 2);
    check("input: dora_marker alias on next line has no response",
          feed(split, dahai(2, "5s")).value("type", "") == "hora" &&
          feed(split, dora) == none && split.doraIndicators.size() == 2);

    for (bool multiSeat : {false, true}) {
        Bot four;
        init(four);
        feed(four, draw1);
        auto ankan = [&](int actor, const char* tile, const char* marker) {
            feed(four, {{"type", "ankan"}, {"actor", actor},
                        {"consumed", {tile, tile, tile, tile}}});
            feed(four, {{"type", "dora"}, {"pai", marker}});
            feed(four, event("tsumo", actor, "?"));
        };
        ankan(1, "C", "3p");
        check("nuki: one ankan is below pressure threshold",
              four.seats[1].melds.size() == 1 && !four.nukiThreatPresent());
        ankan(1, "E", "5pr");
        check("nuki: two ankan affect only nuki pressure",
              four.seats[1].melds.size() == 2 && four.nukiThreatPresent() &&
              !four.makeEvCtx().opponentPressure);
        ankan(1, "S", "6p");
        const int actor = multiSeat ? 2 : 1;
        if (multiSeat) {
            feed(four, dahai(1, "1m"));
            feed(four, event("tsumo", 2, "?"));
        }
        ankan(actor, "N", "7p");
        check(multiSeat ? "input: shared fourth kan has a replacement win window"
                        : "input: single-seat fourth kan has a replacement win window",
              four.phase == InputMachine::Phase::AwaitDiscard && four.totalKans() == 4 &&
              four.fourKanAbort() == multiSeat && !four.discardFromLiveDraw);
        feed(four, dahai(actor, "9m"));
        if (multiSeat) {
            auto ron = four;
            feed(ron, {{"type", "hora"}, {"actor", 1}, {"target", 2}});
            check("input: ron takes priority over four-kan abort",
                  ron.phase == InputMachine::Phase::KyokuOver && ron.winners[1]);
            feed(four, event("tsumo", 0, "1s"));
            check("input: shared fourth kan blocks normal continuation",
                  four.phase == InputMachine::Phase::ResponseWindow && four.turn == 2);
            feed(four, {{"type", "ryukyoku"}, {"reason", "suukaikan"}});
            check("input: shared fourth kan can abort after discard",
                  four.phase == InputMachine::Phase::KyokuOver);
        } else {
            feed(four, event("tsumo", 2, "?"));
            check("input: single-seat fourth kan allows normal continuation",
                  four.phase == InputMachine::Phase::AwaitDiscard && four.turn == 2);
        }
    }

    for (const char* five : {"5p", "5s"}) {
        auto deal = makeStream()[1];
        const int idx = tileIndex(five);
        deal["dora_marker"] = five;
        deal["tehai"][1][0] = five;
        deal["tehai"][2][0] = five;
        Bot indicator;
        feed(indicator, {{"type", "start_game"}, {"id", 0}});
        feed(indicator, deal);
        feed(indicator, event("tsumo", 1, five));
        check("input: fourth five exceeds stock even with an unspecified indicator",
              indicator.phase == InputMachine::Phase::AwaitDraw);
        // With the three known ordinary copies, the indicator can be red.
        feed(indicator, draw1);
        feed(indicator, dahai(1, "C"));
        const auto red = std::string(five) + "r";
        feed(indicator, event("tsumo", 2, red.c_str()));
        check("input: fifth physical copy of indicator type is rejected",
              indicator.phase == InputMachine::Phase::ResponseWindow &&
              indicator.unspecifiedRedIndicators[idx] == 1);

        deal["tehai"][2][0] = "?";
        Bot drawThird;
        feed(drawThird, {{"type", "start_game"}, {"id", 0}});
        feed(drawThird, deal);
        feed(drawThird, event("tsumo", 1, five));
        check("input: legal third ordinary five is accepted with an ambiguous indicator",
              drawThird.phase == InputMachine::Phase::AwaitDiscard &&
              drawThird.wallLeft == 54);
    }
}

static void wallConventionRegressions() {
    using Phase = InputMachine::Phase;
    // A full wall trajectory, with no calls and a known stock for discards.
    auto deal = makeStream()[1];
    deal["oya"] = 0;
    deal["tehais"] = deal["tehai"];
    deal.erase("tehai");
    const auto initial = deal["tehais"][0].get<std::vector<std::string>>();
    std::vector<std::string> stock;
    for (int idx = 0; idx < kTileTypes; ++idx) {
        if (idx > 0 && idx < 8) continue;
        const std::string name = tileName(idx);
        const int copies = (name == "5p" || name == "5s") ? 3 : 4;
        const int used = std::count(initial.begin(), initial.end(), name) + (name == "9p");
        for (int i = used; i < copies; ++i) stock.push_back(name);
    }
    for (bool implicit : {false, true}) {
        Bot bot;
        bot.useEv = false;
        auto feed = [&](const json& ev) { bot.process(json::array({ev})); };
        auto start = deal;
        if (implicit) start["tehais"][0].push_back(stock[0]);
        feed({{"type", "start_game"}, {"id", 0}});
        feed(start);
        check("input: tehais deal starts in the correct wall convention",
              bot.phase == (implicit ? Phase::AwaitDiscard : Phase::AwaitDraw) &&
              bot.wallLeft == (implicit ? 54 : 55) &&
              bot.ownDrawCount == (implicit ? 1 : 0) &&
              bot.pub.info().seats[0].draws == (implicit ? 1 : 0));
        bool drawCounts = true;
        for (int i = 0; i < 55; ++i) {
            const int actor = i % 3;
            const char* pai = stock[i].c_str();
            if (i != 0 || !implicit) feed(event("tsumo", actor, actor == 0 ? pai : "?"));
            drawCounts &= bot.phase == Phase::AwaitDiscard && bot.wallLeft == 54 - i;
            if (i == 51 || i == 52) {
                Bot probe = bot;
                probe.process(json::array({{{"type", "reach"}, {"actor", actor}}}));
                check("input: reach accepted at three draws left and rejected at two",
                      probe.seats[actor].declaring == (i == 51));
            }
            feed(dahai(actor, pai));
        }
        check("input: both deal formats exhaust the wall on the last live discard",
              drawCounts && bot.phase == Phase::ResponseWindow &&
              bot.wallLeft == 0 && bot.discardFromLiveDraw);
        feed({{"type", "ryukyoku"}});
        check("input: exhaustive draw ends the round", bot.phase == Phase::KyokuOver);
        feed({{"type", "end_kyoku"}});
        feed(deal);
        check("input: next round starts after exhaustive draw",
              bot.phase == Phase::AwaitDraw && bot.wallLeft == 55);
    }
}

static void dealerOpeningRegressions() {
    const auto stream = makeStream();
    auto deal = stream[1];
    deal["oya"] = 0;
    for (bool useEv : {false, true}) {
        for (bool winning : {false, true}) {
            const char* pai = winning ? "8s" : "9p";
            auto start = deal;
            if (!winning) {
                start["tehai"][0] = {"1m", "9m", "3p", "4p", "5p", "3s", "4s",
                                     "6s", "7s", "E", "E", "S", "2p"};
            }
            Bot explicitDraw, implicitDraw;
            explicitDraw.useEv = implicitDraw.useEv = useEv;
            explicitDraw.process(json::array({stream[0], start}));
            const auto expected = explicitDraw.process(json::array({event("tsumo", 0, pai)}));
            start["tehai"][0].push_back(pai);
            const auto actual = implicitDraw.process(json::array({stream[0], start}));
            const auto state = implicitDraw.legalState(true);
            check("input: own dealer opening draw matches explicit draw",
                  actual == expected && state.drawnType == tileIndex(pai) &&
                  state.liveDraws == 1 && state.callsMade == 0 && state.isDealer &&
                  implicitDraw.wallLeft == 54 && implicitDraw.pub.info().seats[0].draws == 1);
            if (winning) {
                check("input: own dealer complete deal returns hora with the winning tile",
                      actual == json({{"type", "hora"}, {"actor", 0}, {"target", 0}, {"pai", pai}}));
            } else {
                check("input: own dealer non-winning deal returns dahai with correct tsumogiri",
                      actual.value("type", "") == "dahai" &&
                      actual.value("tsumogiri", false) == (actual.value("pai", "") == pai));
            }
            implicitDraw.process(json::array({actual}));
            check("input: own dealer opening action is accepted on echo",
                  implicitDraw.phase == (winning ? InputMachine::Phase::KyokuOver
                                                 : InputMachine::Phase::ResponseWindow));
        }
    }
}

static void testPhase5MixedRoot() {
    Bot bot;
    bot.id = 0;
    bot.oya = 0;
    bot.jikaze = bot.bakaze = 27;
    bot.honbaValid = true;
    bot.scores = {35000,35000,35000};
    bot.hand = {"1m","9m","1p","9p","1s","9s","E","S","W","N","F","F","3p","4p"};
    bot.drawn = "4p";
    bot.wallLeft = 7;
    bot.oppRiichi[1] = true;
    bot.pub.onReach(1);
    bot.pub.onDahai(1, 0);
    bot.pub.onReachAccepted(1);
    bot.visible[0] = 1;
    bot.defense = true;
    bot.phase5 = false;  // baseline is the pre-phase5 pipeline
    auto& params = bot.evParams;
    params.tierCapsEnabled = false;
    params.gamma = params.gammaPressure = params.gammaLate = params.gammaPressureLate =
        std::numeric_limits<double>::quiet_NaN();
    const auto baseline = bot.actOnTsumoEv();
    bot.phase5 = bot.defenseTrace = true;
    std::ostringstream trace;
    auto* previous = std::cerr.rdbuf(trace.rdbuf());
    const auto pick = bot.actOnTsumoEv();
    std::cerr.rdbuf(previous);
    const auto row = json::parse(trace.str().substr(0, trace.str().find('\n')));
    const auto& counts = bot.defCounters.phase5[static_cast<int>(Phase5Path::RootNonFinite)];
    check("phase5 bot mixed root compares against surviving pipeline",
          baseline.value("pai","") == "1m" && pick == baseline &&
          row.at("old_a0prime_tile") == 0 && row.at("legacy_tile") == 0 &&
          row.at("selected_tile") == 0 && row.at("changed") == false &&
          counts.scored == 1 && counts.changed == 0);
}

static void testPhase5() {
    testPhase5MixedRoot();
    for (bool ev : {false, true}) {
        auto start = makeStream();
        start.resize(2);
        start[1]["oya"] = 0;
        start[1]["tehai"][0] = {"5p","5p","5pr","1s","2s","3s","4s","5s","6s",
                                "7s","8s","W","W"};
        Bot bot;
        bot.useEv = ev;
        bot.phase5 = true;
        const json draw = {{"type","tsumo"},{"actor",0},{"pai","5p"}};
        start.push_back({{"type","tsumo"},{"actor",0},{"pai","E"}});
        start.push_back({{"type","reach"},{"actor",0}});
        start.push_back({{"type","dahai"},{"actor",0},{"pai","E"},{"tsumogiri",true}});
        start.push_back({{"type","reach_accepted"},{"actor",0}});
        for (int p : {1,2}) {
            start.push_back({{"type","tsumo"},{"actor",p},{"pai","?"}});
            start.push_back({{"type","dahai"},{"actor",p},{"pai","P"},{"tsumogiri",true}});
        }
        bot.process(makeBatch(start, 0, start.size()));
        Bot nuki = bot, off = bot;
        off.phase5 = false;
        check("phase5 bot off", off.process(json::array({draw})).value("type","") == "dahai");
        const json north = {{"type","tsumo"},{"actor",0},{"pai","N"}};
        check("phase5 bot north", nuki.process(json::array({north})).value("type","") ==
              "nukidora" && nuki.defCounters.riichiNuki == 1);
        const auto reply = bot.process(json::array({draw}));
        check("phase5 bot red kan", reply == json{{"type","ankan"},{"actor",0},
              {"consumed",{"5p","5p","5pr","5p"}}});
        bot.process(json::array({reply}));
        check("phase5 pending", bot.hand.size() == 14 && bot.kansBy[0] == 0);
        Bot delayed = bot;
        const json dora = {{"type","dora"},{"pai","2p"}};
        const json win = {{"type","tsumo"},{"actor",0},{"pai","9s"}};
        off.process(json::array({reply}));
        Bot offDelayed = off;
        check("phase5 off after own kan matches 0064f40",
              off.process(json::array({dora,win})) == json{{"type","none"}} &&
              off.kansBy[0] == 1 && off.legalState(true).melds.empty());
        offDelayed.process(json::array({win}));
        check("phase5 off requires immediate indicator", offDelayed.kansBy[0] == 0);
        check("phase5 rinshan", bot.process(json::array({dora,win})).value("type","") == "hora");
        check("phase5 kan state", bot.hand.size() == 11 && bot.kansBy[0] == 1 &&
              bot.visible[13] == 4 && bot.legalState(true).melds.size() == 1 &&
              bot.legalState(true).redFives == 1 && bot.pub.info().seats[0].meldCount == 1);
        // Insert three opponent kans after seat 1's draw, before its discard.
        std::vector<json> kans;
        for (const char* t : {"1p","3p","4p"}) {
            kans.push_back({{"type","ankan"},{"actor",1},{"consumed",{t,t,t,t}}});
            kans.push_back({{"type","dora"},{"pai","7p"}});
            kans.push_back({{"type","tsumo"},{"actor",1},{"pai","?"}});
        }
        start.insert(start.end() - 3, kans.begin(), kans.end());
        Bot fourth;
        fourth.phase5 = true;
        fourth.useEv = ev;
        fourth.process(makeBatch(start, 0, start.size()));
        check("phase5 fourth kan declared", fourth.process(json::array({draw})) == reply);
        const auto extract = fourth.process(json::array({reply,dora,north}));
        check("phase5 fourth kan rinshan north", fourth.fourKanAbort() &&
              extract.value("type","") == "nukidora");
        fourth.process(json::array({extract}));
        check("phase5 fourth kan north replacement win",
              fourth.process(json::array({win})).value("type","") == "hora" &&
              fourth.kita == 1 && fourth.replacements == 5);

        const json miss = {{"type","tsumo"},{"actor",0},{"pai","C"}};
        const auto discard = delayed.process(json::array({miss}));
        check("phase5 kan tsumogiri", discard == json{{"type","dahai"},{"actor",0},
              {"pai","C"},{"tsumogiri",true}});
        delayed.process(json::array({discard,dora}));
        check("phase5 delayed indicator", delayed.doraIndicators.size() == 2 &&
              delayed.visible[13] == 4 && delayed.kansBy[0] == 1);
    }
}

static void testMissedTiles() {
    // 11134s waits on 2s/5s. Pon F supplies yakuhai, and the discard
    // determines which of those two misses survives.
    auto scenario = [](const char* discard, bool both) {
        Bot bot;
        auto stream = makeStream();
        stream[1]["tehai"][0] = {"1s","1s","1s","3s","4s","4p","5p","6p","7p","8p","9p","F","F"};
        bot.process(makeBatch(stream, 0, 3));
        bot.process(json::array({dahai(1, "2s")}));
        check("2s miss recorded", bot.missed.test(tileIndex("2s")));
        // Seat 1 calls 5s to skip our live draw between the second miss and F.
        if (both) {
            const json skip = {{"type","pon"},{"actor",1},{"target",2},{"pai","5s"},
                               {"consumed",{"5s","5s"}}};
            auto f = dahai(1, "F");
            f["tsumogiri"] = false;
            bot.process(json::array({event("tsumo", 2, "?"), dahai(2, "5s"), skip, f}));
            check("two misses before pon", bot.missed.count() == 2 && bot.missed.test(tileIndex("5s")));
        } else {
            bot.process(json::array({event("tsumo", 2, "?"), dahai(2, "F")}));
        }
        auto out = dahai(0, discard);
        out["tsumogiri"] = false;
        const json pon = {{"type","pon"},{"actor",0},{"target",both ? 1 : 2},{"pai","F"},{"consumed",{"F","F"}}};
        bot.process(json::array({pon, out}));
        check("own pon and discard committed", bot.hand.size() == 10 && bot.ownDiscards[tileIndex(discard)]);
        return bot;
    };
    auto ron = [](const Bot& bot, const char* tile) {
        return isLegal(bot.legalState(false), {DecisionWindow::DiscardResponse, tileIndex(tile)},
                       {LegalActionKind::Ron});
    };
    auto changed = scenario("3s", false);
    check("pon changes to 4s tanki and restores ron", changed.missed.none() && ron(changed, "4s"));
    auto same = scenario("1s", false);
    check("pon keeps 2s and blocks 5s ron", same.missed.test(tileIndex("2s")) && !ron(same, "5s"));
    auto partial = scenario("4s", true);
    check("only 2s remains and blocks 3s ron", partial.missed.count() == 1 &&
          partial.missed.test(tileIndex("2s")) && !ron(partial, "3s"));
    partial.missed.reset();
    check("3s ron otherwise legal", ron(partial, "3s"));

    Bot kan;
    auto stream = makeStream();
    stream[1]["tehai"][0] = {"1s","1s","1s","3s","4s","4p","5p","6p","7p","8p","9p","F","F"};
    kan.process(makeBatch(stream, 0, 3));
    const json call = {{"type","daiminkan"},{"actor",0},{"target",2},{"pai","1s"},
                       {"consumed",{"1s","1s","1s"}}};
    kan.process(json::array({dahai(1, "2s"), event("tsumo", 2, "?"), dahai(2, "1s"),
                             call, event("tsumo", 0, "W")}));
    check("daiminkan rinshan retains miss", kan.lastDrawRinshan && kan.missed.test(tileIndex("2s")));
}

int main() {
    testMissedTiles();
    testPhase5();
    inputRegressions();
    wallConventionRegressions();
    dealerOpeningRegressions();
    const std::vector<json> events = makeStream();
    const size_t n = events.size();

    // Reference: one event per batch; ref[k] = tracked state
    // after the first k events.
    std::vector<PublicInfo> ref(n + 1);
    {
        Bot bot;
        bot.useEv = false; // heuristic replies; tracker is mode-blind
        ref[0] = bot.pub.info();
        for (size_t i = 0; i < n; ++i) {
            bot.process(makeBatch(events, i, i + 1));
            ref[i + 1] = bot.pub.info();
            if (i == 17)
                check("bot-batch: first ron retains the source and tile for a second winner",
                      bot.ronResult && bot.winners[1] && !bot.winners[0] &&
                      bot.turn == 2 && bot.windowTile == "8s");
            if (i == 18)
                check("bot-batch: second ron is committed in a separate batch",
                      bot.winners[1] && bot.winners[0]);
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
          !ref[11].seats[1].passedAfterRiichi[13]);
    check("bot-batch: 5p pass published at window close",
          ref[12].seats[1].passedAfterRiichi[13] &&
              fin.seats[1].passedAfterRiichi[13]);
    check("bot-batch: no pass at first hora of the double ron",
          !ref[18].seats[1].passedAfterRiichi[25]);
    check("bot-batch: no pass after second hora either",
          !ref[19].seats[1].passedAfterRiichi[25] &&
              !fin.seats[1].passedAfterRiichi[25]);
    check("bot-batch: discard histories complete",
          fin.seats[1].dahaiCount == 2 &&
              fin.seats[1].discardCounts[27] == 1 &&
              fin.seats[1].discardCounts[19] == 1 &&
              fin.seats[2].dahaiCount == 2 &&
              fin.seats[2].discardCounts[13] == 1 &&
              fin.seats[2].discardCounts[25] == 1);
    check("bot-batch: bot discard tracked",
          fin.seats[0].dahaiCount == 1 && fin.seats[0].discardCounts[0] == 1);
    check("bot-batch: draw counts tracked per seat",
          fin.seats[0].draws == 1 && fin.seats[1].draws == 3 &&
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
        bot.process(kyoku1);
        check("bot-batch: honba read from start_kyoku", bot.honba == 3);
        check("bot-batch: honba supply valid", bot.honbaValid);
        json kyoku2 = json::array();
        json sk2 = makeStream()[1];
        sk2["honba"] = 1;
        kyoku2.push_back(sk2);
        bot.process(makeBatch(events, 2, n));
        bot.process(kyoku2);
        check("bot-batch: honba reset per kyoku", bot.honba == 1);
        // Must-fix 1 (Codex phase-4 verification): a null honba
        // must not abort the bot (the baseline ignored the
        // field), and a missing honba is an invalid supply --
        // both are tracked, never fatal.
        json kyoku3 = json::array();
        json sk3 = makeStream()[1];
        sk3["honba"] = nullptr;
        kyoku3.push_back(sk3);
        bot.process(makeBatch(events, 2, n));
        bot.process(kyoku3);
        check("bot-batch: null honba tolerated, supply invalid",
              !bot.honbaValid && bot.honba == 0);
        json kyoku4 = json::array();
        json sk4 = makeStream()[1];
        sk4.erase("honba");
        kyoku4.push_back(sk4);
        bot.process(makeBatch(events, 2, n));
        bot.process(kyoku4);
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
        {"split after dahai (declaration)", {8, n - 8}},
        {"split after reach_accepted", {9, n - 9}},
        {"split after dora", {5, n - 5}},
        {"split after dahai (pass window)", {11, n - 11}},
        {"split between the two hora records", {18, n - 18}},
        {"all flagged boundaries at once", {5, 3, 1, 2, 7, n - 18}},
    };
    for (const auto& sp : splits) {
        Bot bot;
        bot.useEv = false;
        size_t at = 0;
        bool ok = true;
        for (size_t sz : sp.sizes) {
            bot.process(makeBatch(events, at, at + sz));
            at += sz;
            if (bot.pub.info() != ref[at]) ok = false;
        }
        if (at != n || bot.pub.info() != fin ||
            bot.phase != InputMachine::Phase::KyokuIdle ||
            !bot.winners[0] || !bot.winners[1]) ok = false;
        check(sp.name, ok);
    }

    std::printf("test_bot_tracker: %d passed, %d failed\n", g_pass,
                g_fail);
    return g_fail ? 1 : 0;
}
