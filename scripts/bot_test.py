#!/usr/bin/env python3
"""Bot v1 scenario tests: drive build/sanma_bot with scripted mjai
event streams and assert on the emitted action JSON.

Scenarios:
  0. --heuristic smoke input still yields a dahai (v0 behavior kept)
  1. EV bot: every reply is valid JSON; own-tsumo reply is a legal dahai
  2. pinfu ryanmen tenpai declares riichi (EV riichi > dama EV)
  5. after that riichi, an opponent's discard of a wait tile is ronned
  3. dama ron: non-riichi bot rons a yaku-completing discard
  4. furiten: same final hand, but own discards contain another
     winning tile -> ron is refused; control run without that discard
     history rons it
  6. tsumo hora fires on a winning draw
  8. pon visible count: a called tile is counted once in the EV
     `visible` set (at its dahai), not again at the pon -- with the
     old double count the EV discard on this stream flips to 3p
  9. nuki guard: a kokushi tenpai holding its only North does not
     nukidora (both bot modes); a floating North on a standard
     hand still does
 10. pass furiten: a yakuless tenpai pass (a wait tile the bot
     cannot legally ron) must NOT set furiten -- a later discard
     of the yaku-giving wait is ronned
 11. chankan: a kakan of a wait tile is ronned (yakuhai shanpon)
 12. chankan as the sole yaku: a yakuless shape completing on a
     kakan tile is ronned (situational-only win)
 13. ankan ron: kokushi ron on an opponent's ankan fires; a
     non-kokushi hand must NOT ron an ankan
 14. nukidora ron: ron on an opponent's nukied North fires
     (kokushi wait and yakuhai tanki wait; plain ron, no chankan)
 15. houtei: a yakuless shape is ronned on the final discard
     (wall exhausted); the same discard mid-kyoku is passed
 16. furiten control in a response window: a hand furiten on its
     own discard passes a chankan it could otherwise ron
 17. rinshan draw: after its own nukidora, the rinshan draw
     completing the hand is taken (tsumo win on a rinshan draw)
 18. heuristic furiten: the --heuristic bot must refuse a ron on
     a tile in its own river (it used to check shape only and
     hora); a clean riichi ron still fires in heuristic mode
 19. nuki at wall end: with the wall exhausted by the bot's own
     draw (no rinshan tile exists), a floating North must NOT be
     nukied in either mode -- the sim engine rejects that action
"""
import json
import os
import subprocess
import sys

BOT = "./build/sanma_bot"
PASS = 0
FAIL = 0
# Raw bot replies, in scenario order (must-fix 6: the printed
# PASS/FAIL report alone does not establish raw response parity
# between trees). When BOT_TEST_RAW_OUT is set, every raw reply
# line is written to that path at the end of the run so the
# OFF gate can byte-compare the replies themselves against a
# baseline tree's.
RAW_LINES = []


def check(name, ok, detail=""):
    global PASS, FAIL
    if ok:
        PASS += 1
        print(f"PASS {name}")
    else:
        FAIL += 1
        print(f"FAIL {name}" + (f": {detail}" if detail else ""))


def run_bot(lines, args=()):
    proc = subprocess.run(
        [BOT, *args], input="\n".join(lines) + "\n",
        capture_output=True, text=True, timeout=600)
    if proc.returncode != 0:
        raise RuntimeError(f"bot exited {proc.returncode}: {proc.stderr}")
    replies = []
    for line in proc.stdout.splitlines():
        RAW_LINES.append(line)
        replies.append(json.loads(line))  # raises if not valid JSON
    assert len(replies) == len(lines), (len(replies), len(lines))
    return replies


def ev(obj):
    return json.dumps([obj])


def start_game():
    return ev({"type": "start_game", "id": 0, "names": ["bot", "B", "C"]})


def start_kyoku(tehai, oya, marker="9m"):
    others = ["?"] * 13
    return ev({
        "type": "start_kyoku", "bakaze": "E", "kyoku": 1, "honba": 0,
        "kyotaku": 0, "oya": oya, "scores": [35000, 35000, 35000],
        "dora_marker": marker, "tehai": [tehai, others, others]})


def opponent_draw(actor):
    return ev({"type": "tsumo", "actor": actor, "pai": "?"})


def opponent_turn(actor, tile):
    return [opponent_draw(actor), ev({"type": "dahai", "actor": actor, "pai": tile})]


PINFU = ["2p", "3p", "4p", "4p", "5p", "6p",
         "3s", "4s", "5s", "6s", "7s", "9s", "9s"]  # waits 5s/8s


def scenario_heuristic_smoke():
    with open("bot/smoke_input.jsonl") as f:
        lines = [ln.rstrip("\n") for ln in f if ln.strip()]
    replies = run_bot(lines, args=("--heuristic",))
    check("0 heuristic smoke dahai", replies[-1].get("type") == "dahai",
          str(replies[-1]))


def scenario_valid_and_legal():
    tehai = ["1m", "9m", "3p", "4p", "5p", "3s", "4s",
             "6s", "7s", "E", "E", "S", "2p"]
    lines = [
        start_game(),
        start_kyoku(tehai, oya=0),
        ev({"type": "tsumo", "actor": 0, "pai": "9p"}),
        ev({"type": "dahai", "actor": 0, "pai": "9p"}),
        opponent_draw(1),
        ev({"type": "dahai", "actor": 1, "pai": "1p", "tsumogiri": True}),
    ]
    replies = run_bot(lines)
    check("1 all replies valid JSON with type",
          all("type" in r for r in replies))
    r = replies[2]
    legal = set(tehai) | {"9p"}
    check("1 EV dahai is a held tile",
          r.get("type") == "dahai" and r.get("pai") in legal, str(r))
    check("1 non-winning discard not ronned",
          replies[-1].get("type") == "none", str(replies[-1]))


def scenario_riichi_and_riichi_ron():
    lines = [
        start_game(),
        start_kyoku(PINFU, oya=0),
        ev({"type": "tsumo", "actor": 0, "pai": "W"}),
        ev({"type": "reach", "actor": 0}),
        ev({"type": "dahai", "actor": 0, "pai": "W", "tsumogiri": True}),
        ev({"type": "reach_accepted", "actor": 0}),
        opponent_draw(1),
        ev({"type": "dahai", "actor": 1, "pai": "8s", "tsumogiri": False}),
    ]
    replies = run_bot(lines)
    check("2 riichi declared on pinfu ryanmen tenpai",
          replies[2].get("type") == "reach", str(replies[2]))
    check("2 reach follow-up discards the drawn junk tile",
          replies[3].get("type") == "dahai" and replies[3].get("pai") == "W",
          str(replies[3]))
    check("5 riichi ron fires",
          replies[-1].get("type") == "hora" and replies[-1].get("target") == 1
          and replies[-1].get("pai") == "8s", str(replies[-1]))


def scenario_dama_ron():
    tehai = ["2p", "3p", "4p", "4p", "5p", "6p",
             "2s", "3s", "4s", "6s", "7s", "8s", "5s"]  # tanyao tanki 5s
    lines = [
        start_game(),
        start_kyoku(tehai, oya=1),
        ev({"type": "tsumo", "actor": 1, "pai": "?"}),
        ev({"type": "dahai", "actor": 1, "pai": "5s", "tsumogiri": False}),
    ]
    replies = run_bot(lines)
    r = replies[3]
    check("3 dama ron fires (tanyao)",
          r.get("type") == "hora" and r.get("target") == 1
          and r.get("pai") == "5s", str(r))


def scenario_furiten():
    # Recorded from the bot's own play (random wall, seed 3; opponents
    # tsumogiri). The bot discards 1s early, later reaches a tenpai
    # (iipeikou shape) whose waits include 1s, declares riichi, and
    # must then refuse the ron on 1s: it is in its own pond.
    lines = FURITEN_STREAM
    replies = run_bot(lines)
    check("4 bot discarded 1s early",
          replies[8].get("type") == "dahai" and replies[8].get("pai") == "1s",
          str(replies[8]))
    check("4 bot later declares riichi",
          replies[56].get("type") == "reach", str(replies[56]))
    check("4 furiten: ron on own discard refused",
          replies[-1].get("type") == "none", str(replies[-1]))

    control = [
        start_game(),
        start_kyoku(FURITEN_FINAL_HAND, oya=1),
        opponent_draw(1),
        ev({"type": "dahai", "actor": 1, "pai": "1s", "tsumogiri": False}),
    ]
    replies = run_bot(control)
    check("4 control: same hand rons 1s when not furiten",
          replies[-1].get("type") == "hora" and replies[-1].get("pai") == "1s",
          str(replies[-1]))


def scenario_heuristic_furiten():
    # Bug 9 (Codex trial finding 2): replaying the scenario-4
    # furiten stream in --heuristic mode, the v0 bot declared hora
    # on the final 1s -- a tile in its own river -- because its ron
    # response checked shape only. Furiten is legality, not a
    # heuristic choice: the ron must be refused, as the EV bot
    # refuses it in scenario 4.
    replies = run_bot(FURITEN_STREAM, args=("--heuristic",))
    check("18 heuristic furiten: ron on own discard refused",
          replies[-1].get("type") == "none", str(replies[-1]))

    # Control: the scenario-2 riichi script in heuristic mode --
    # a clean wait discard (no wait tile in the bot's river) is
    # still ronned.
    lines = [
        start_game(),
        start_kyoku(PINFU, oya=0),
        ev({"type": "tsumo", "actor": 0, "pai": "W"}),
        ev({"type": "reach", "actor": 0}),
        ev({"type": "dahai", "actor": 0, "pai": "W", "tsumogiri": True}),
        ev({"type": "reach_accepted", "actor": 0}),
        opponent_draw(1),
        ev({"type": "dahai", "actor": 1, "pai": "8s", "tsumogiri": False}),
    ]
    replies = run_bot(lines, args=("--heuristic",))
    check("18 heuristic control: riichi ron fires when not furiten",
          replies[-1].get("type") == "hora"
          and replies[-1].get("pai") == "8s", str(replies[-1]))


def scenario_nuki_wall_end():
    # Bug 12 (Codex trial finding): the bot declared nukidora on
    # the haitei draw -- wallLeft hit 0 with the draw, so no
    # rinshan tile exists and the sim engine would reject the
    # action (legalDrawAction requires drawable() > 0). Stream:
    # the scenario-9 control hand (floating North), 54 filler
    # draws, then the bot draws 2s as the 55th and last tile.
    hand = ["2p", "3p", "4p", "4p", "5p", "6p",
            "3s", "4s", "5s", "6s", "7s", "9s", "N"]
    lines = [start_game(), start_kyoku(hand, oya=0)]
    for n in range(54):
        a = n % 3
        if a == 0:
            lines.append(ev({"type": "tsumo", "actor": 0, "pai": "1p"}))
            lines.append(ev({"type": "dahai", "actor": 0, "pai": "1p",
                             "tsumogiri": True}))
        else:
            lines.append(ev({"type": "tsumo", "actor": a, "pai": "?"}))
            lines.append(ev({"type": "dahai", "actor": a, "pai": "9m",
                             "tsumogiri": True}))
    lines.append(ev({"type": "tsumo", "actor": 0, "pai": "2s"}))
    for args in ((), ("--heuristic",)):
        replies = run_bot(lines, args=args)
        # The assertion is the bug-12 property itself: no nukidora
        # without a rinshan tile. (What the bot does instead --
        # dahai, or a reach declaration -- is a separate policy /
        # legality question, noted in the trial verdicts.)
        check(f"19 no nukidora on the haitei draw {args or '(ev)'}",
              replies[-1].get("type") in ("dahai", "reach"),
              str(replies[-1]))


def scenario_riichi_wall_guard():
    # Redesign stage 4 (2026-12-08): the sim engine rejects a
    # reach declaration with fewer than 3 drawable tiles left
    # after the draw, but the bot declared riichi at wallLeft 1-2
    # (found during the bug-12 round). Stream: PINFU shape plus a
    # floating E (1-shanten); filler draws run the wall down; the
    # final draw (9s) completes the tenpai. At wallLeft >= 3 the
    # bot declares reach (control); at wallLeft 2 and 1 it must
    # play a plain dahai instead, in both EV and heuristic modes.
    hand = ["2p", "3p", "4p", "4p", "5p", "6p",
            "3s", "4s", "5s", "6s", "7s", "9s", "E"]

    def stream(filler):
        dealer = -filler % 3
        lines = [start_game(), start_kyoku(hand, oya=dealer)]
        for n in range(filler):
            a = (dealer + n) % 3
            if a == 0:
                lines.append(ev({"type": "tsumo", "actor": 0,
                                 "pai": "W"}))
                lines.append(ev({"type": "dahai", "actor": 0,
                                 "pai": "W", "tsumogiri": True}))
            else:
                lines.append(ev({"type": "tsumo", "actor": a,
                                 "pai": "?"}))
                lines.append(ev({"type": "dahai", "actor": a,
                                 "pai": "9m", "tsumogiri": True}))
        lines.append(ev({"type": "tsumo", "actor": 0, "pai": "9s"}))
        return lines

    # 51 filler + final = 52 draws -> wallLeft 3 at the decision.
    for args in ((), ("--heuristic",)):
        replies = run_bot(stream(51), args=args)
        check(f"38 control: reach declared at wallLeft 3 {args or '(ev)'}",
              replies[-1].get("type") == "reach", str(replies[-1]))
    # 52 filler + final = 53 draws -> wallLeft 2; 53 + 1 -> 1.
    for filler in (52, 53):
        for args in ((), ("--heuristic",)):
            replies = run_bot(stream(filler), args=args)
            check(f"38 no reach at wallLeft {55 - filler - 1} "
                  f"{args or '(ev)'}",
                  replies[-1].get("type") == "dahai",
                  str(replies[-1]))


def scenario_riichi_not_overriding_better_dama():
    # Audit 2026-12-06, finding 8-2. All-pinzu (honitsu) hand:
    # 1p 2222p 333p 4p 678p 99p + drawn 2p. Discarding 3p leaves a
    # tenpai whose riichi EV (15548) beats its own dama EV (14593),
    # but discarding 2p leaves a stronger dama tenpai (EV 19783).
    # The riichi decision must not override the discard evaluation:
    # the bot must play 2p as a plain dahai, not declare reach.
    # (Numbers from the engine at turns=12, marker 9m, dealer.)
    tehai = ["1p", "2p", "2p", "2p", "3p", "3p", "3p",
             "4p", "6p", "7p", "8p", "9p", "9p"]
    lines = [
        start_game(),
        start_kyoku(tehai, oya=0),
        ev({"type": "tsumo", "actor": 0, "pai": "2p"}),
    ]
    replies = run_bot(lines)
    r = replies[2]
    check("7 riichi does not override better dama discard",
          r.get("type") == "dahai" and r.get("pai") == "2p", str(r))


def scenario_pon_visible_count():
    # The bot's 13-tile hand is 1-shanten with 2p among its ukeire
    # tiles. Seat 1 discards 2p and seat 2 pons it (consumed 2p, 2p):
    # physically, 3 copies of 2p are visible -- the discard itself
    # plus the two from seat 2's hand -- so exactly 1 copy remains.
    # The bot then draws 1s and must discard. With the correct count
    # the EV keeps the 2p line open and discards 1p; the old double
    # count (dahai + pon = 4 visible, 0 copies left) killed that
    # line and the bot discarded 3p instead.
    tehai = ["1m", "1m", "1p", "3p", "2s", "3s", "4s",
             "5s", "5s", "5s", "7s", "9s", "P"]
    lines = [
        start_game(),
        start_kyoku(tehai, oya=1),
        ev({"type": "tsumo", "actor": 1, "pai": "?"}),
        ev({"type": "dahai", "actor": 1, "pai": "2p", "tsumogiri": True}),
        ev({"type": "pon", "actor": 2, "target": 1, "pai": "2p",
            "consumed": ["2p", "2p"]}),
        ev({"type": "dahai", "actor": 2, "pai": "1m", "tsumogiri": False}),
        ev({"type": "tsumo", "actor": 0, "pai": "1s"}),
    ]
    replies = run_bot(lines)
    check("8 pon: no ron on the called tile (1-shanten)",
          replies[3].get("type") == "none", str(replies[3]))
    r = replies[6]
    check("8 pon: called tile counted once, EV discards 1p",
          r.get("type") == "dahai" and r.get("pai") == "1p", str(r))


def scenario_nuki_guard():
    # Close-out review (pack section 6): the bot nukied every
    # North out of a kokushi hand, stranding the 13th tile type.
    # Kokushi tenpai holding its only North must NOT nukidora;
    # a floating North on a standard hand still nukies.
    kokushi = ["1m", "9m", "1p", "9p", "1s", "9s", "E",
               "E", "S", "W", "N", "P", "F"]  # tenpai, waits C
    lines = [
        start_game(),
        start_kyoku(kokushi, oya=0),
        ev({"type": "tsumo", "actor": 0, "pai": "F"}),
    ]
    for args in ((), ("--heuristic",)):
        r = run_bot(lines, args=args)[2]
        check(f"9 kokushi North is kept {args or '(ev)'}",
              r.get("type") in ("dahai", "reach"), str(r))
    control = ["2p", "3p", "4p", "4p", "5p", "6p", "3s",
               "4s", "5s", "6s", "7s", "9s", "N"]
    lines = [
        start_game(),
        start_kyoku(control, oya=0),
        ev({"type": "tsumo", "actor": 0, "pai": "2s"}),
    ]
    for args in ((), ("--heuristic",)):
        r = run_bot(lines, args=args)[2]
        check(f"9 floating North still nukies {args or '(ev)'}",
              r.get("type") == "nukidora", str(r))


def scenario_kyushu_kyuhai():
    # Batch C1: on the first draw the EV bot declares kyushu
    # kyuhai (mjai: a ryukyoku action answering its own tsumo)
    # when the hand fails the kokushi root screen badly -- exactly
    # 9 yaochu kinds and no competing route within 5 shanten.
    # The frozen --heuristic mode never declares.
    stranded = ["1m", "9m", "1p", "9p", "1s", "9s", "E", "S", "W",
                "2p", "3p", "4p", "5s"]  # + drawn 6s = the fixture
    lines = [
        start_game(),
        start_kyoku(stranded, oya=0),
        ev({"type": "tsumo", "actor": 0, "pai": "6s"}),
    ]
    r = run_bot(lines)[2]
    check("44 kyushu declared on stranded 9-kind first draw",
          r.get("type") == "ryukyoku", str(r))
    r = run_bot(lines, args=("--heuristic",))[2]
    check("44 heuristic mode never declares kyushu",
          r.get("type") == "dahai", str(r))
    # 10 kinds: kokushi pursuit is sanctioned, no abort.
    ten = ["1m", "9m", "1p", "9p", "1s", "9s", "E", "S", "W",
           "N", "2p", "4p", "6p"]  # + drawn 3s
    lines = [
        start_game(),
        start_kyoku(ten, oya=0),
        ev({"type": "tsumo", "actor": 0, "pai": "3s"}),
    ]
    r = run_bot(lines)[2]
    check("44 no kyushu at 10 kinds", r.get("type") == "dahai", str(r))
    # A call by an opponent before our first draw voids the abort
    # (callsMade > 0): the same stranded hand must play on. The
    # opponent pons our left neighbour's discard first.
    lines = [
        start_game(),
        start_kyoku(stranded, oya=1),
        ev({"type": "tsumo", "actor": 1, "pai": "?"}),
        ev({"type": "dahai", "actor": 1, "pai": "C", "tsumogiri": True}),
        ev({"type": "pon", "actor": 2, "target": 1, "pai": "C",
            "consumed": ["C", "C"]}),
        ev({"type": "dahai", "actor": 2, "pai": "1s", "tsumogiri": False}),
        ev({"type": "tsumo", "actor": 0, "pai": "6s"}),
    ]
    r = run_bot(lines)[-1]
    check("44 no kyushu after an opponent call",
          r.get("type") == "dahai", str(r))


def scenario_pass_furiten_yakuless(with_dora=False):
    # Bug 4 (GPT P1-6): pass furiten must arise only from passing a
    # tile the bot could actually have ronned. Shanpon tenpai:
    # 345p 678p 234s + FF pair + 99m pair. Ron on F is yakuhai
    # (genuine win); ron on 9m completes the shape but has NO yaku
    # (F is only the pair), so passing 9m is not a ron pass and
    # must not set temporary furiten. The old code set furiten on
    # any shape-completing pass, so the F ron after it was refused.
    tehai = ["3p", "4p", "5p", "6p", "7p", "8p", "2s",
             "3s", "4s", "F", "F", "9m", "9m"]
    lines = [
        start_game(),
        start_kyoku(tehai, oya=1),
        opponent_draw(1),
        ev({"type": "dahai", "actor": 1, "pai": "9m",
            "tsumogiri": False}),
        opponent_draw(2),
        ev({"type": "dahai", "actor": 2, "pai": "F",
            "tsumogiri": False}),
    ]
    if with_dora:
        lines[-1] = json.dumps(json.loads(lines[-1]) +
                              [{"type": "dora", "pai": "1s"}])
    replies = run_bot(lines)
    if with_dora:
        check("10 batched dahai and dora: F ron fires",
              replies[-1] == {"type": "hora", "actor": 0, "target": 2, "pai": "F"},
              str(replies[-1]))
        return
    check("10 yakuless 9m pass is a plain none",
          replies[3].get("type") == "none", str(replies[3]))
    check("10 no furiten from yakuless pass: F ron fires",
          replies[-1].get("type") == "hora" and replies[-1].get("target") == 2
          and replies[-1].get("pai") == "F", str(replies[-1]))


def scenario_chankan_ron():
    # Bug 6 (GPT P1-9): respond() never routed kakan events, so
    # even a plain yakuhai ron on a kakan was dropped. Shanpon
    # tenpai (same hand as scenario 10): ron on F is yakuhai.
    tehai = ["3p", "4p", "5p", "6p", "7p", "8p", "2s",
             "3s", "4s", "F", "F", "9m", "9m"]
    lines = [
        start_game(),
        start_kyoku(tehai, oya=1),
        opponent_draw(1),
        ev({"type": "kakan", "actor": 1, "pai": "F",
            "consumed": ["F", "F", "F", "F"]}),
    ]
    replies = run_bot(lines)
    r = replies[-1]
    check("11 chankan ron fires on kakan",
          r.get("type") == "hora" and r.get("target") == 1
          and r.get("pai") == "F", str(r))


def scenario_chankan_only_ron():
    # Chankan as the SOLE yaku: 111p 345p 678p 234s + 5s tanki has
    # no yaku on a plain ron; on a kakan tile the chankan han is
    # the win (sim evalWin: fuForCompleteHand path).
    tehai = ["1p", "1p", "1p", "3p", "4p", "5p", "6p",
             "7p", "8p", "2s", "3s", "4s", "5s"]
    lines = [
        start_game(),
        start_kyoku(tehai, oya=2),
        opponent_draw(2),
        ev({"type": "kakan", "actor": 2, "pai": "5s",
            "consumed": ["5s", "5s", "5s", "5s"]}),
    ]
    replies = run_bot(lines)
    r = replies[-1]
    check("12 chankan-only ron fires",
          r.get("type") == "hora" and r.get("target") == 2
          and r.get("pai") == "5s", str(r))


def scenario_ankan_kokushi_ron():
    # Only kokushi may ron an ankan (rules-notes; sim
    # collectChankan). Kokushi tenpai waiting on C.
    kokushi = ["1m", "9m", "1p", "9p", "1s", "9s", "E",
               "S", "W", "N", "P", "F", "F"]  # waits C
    lines = [
        start_game(),
        start_kyoku(kokushi, oya=1),
        opponent_draw(1),
        ev({"type": "ankan", "actor": 1,
            "consumed": ["C", "C", "C", "C"]}),
    ]
    replies = run_bot(lines)
    r = replies[-1]
    check("13 kokushi ron on ankan fires",
          r.get("type") == "hora" and r.get("target") == 1
          and r.get("pai") == "C", str(r))

    # Negative: a normal tenpai must NOT ron an ankan, even on its
    # wait tile (ankan is ron-proof except for kokushi).
    lines = [
        start_game(),
        start_kyoku(PINFU, oya=1),
        opponent_draw(1),
        ev({"type": "ankan", "actor": 1,
            "consumed": ["8s", "8s", "8s", "8s"]}),
    ]
    replies = run_bot(lines)
    check("13 non-kokushi hand passes ankan",
          replies[-1].get("type") == "none", str(replies[-1]))


def scenario_nukidora_ron():
    # Ron on a nukied North is a plain ron (no chankan yaku;
    # rules-notes 2026-12-06). Kokushi tenpai waiting on N.
    kokushi = ["1m", "9m", "1p", "9p", "1s", "9s", "E",
               "S", "W", "P", "F", "C", "C"]  # waits N
    lines = [
        start_game(),
        start_kyoku(kokushi, oya=2),
        opponent_draw(2),
        ev({"type": "nukidora", "actor": 2, "pai": "N"}),
    ]
    replies = run_bot(lines)
    r = replies[-1]
    check("14 kokushi ron on nukied North fires",
          r.get("type") == "hora" and r.get("target") == 2
          and r.get("pai") == "N", str(r))

    # Normal hand: yakuhai tanki wait on N.
    tehai = ["2p", "3p", "4p", "3p", "4p", "5p", "6s",
             "7s", "8s", "F", "F", "F", "N"]  # waits N (yakuhai)
    lines = [
        start_game(),
        start_kyoku(tehai, oya=1),
        opponent_draw(1),
        ev({"type": "nukidora", "actor": 1, "pai": "N"}),
    ]
    replies = run_bot(lines)
    r = replies[-1]
    check("14 yakuhai tanki ron on nukied North fires",
          r.get("type") == "hora" and r.get("target") == 1
          and r.get("pai") == "N", str(r))


def _houtei_stream(final_discard):
    """Drive the bot's wall estimate to the last draw, then have
    seat 1 discard `final_discard`. The bot holds a yakuless
    tenpai (111p 345p 678p 234s + 5s tanki; ron on 5s has no yaku)
    and a 500 score so it never declares riichi. Opponents discard
    W throughout; the bot tsumogiris its drawn C (the echo lines
    below fix its state regardless of its chosen reply)."""
    tehai = ["1p", "1p", "1p", "3p", "4p", "5p", "6p",
             "7p", "8p", "2s", "3s", "4s", "5s"]  # waits 5s only
    lines = [start_game(),
             ev({"type": "start_kyoku", "bakaze": "E", "kyoku": 1,
                 "honba": 0, "kyotaku": 0, "oya": 1,
                 "scores": [500, 35000, 35000], "dora_marker": "9m",
                 "tehai": [tehai, ["?"] * 13, ["?"] * 13]})]
    # 55 draws total (wallLeft 55 -> 0); turn i is actor (1+i)%3,
    # so the 55th draw (i=54) belongs to seat 1.
    for i in range(55):
        actor = (1 + i) % 3
        if actor == 0:
            lines.append(ev({"type": "tsumo", "actor": 0, "pai": "C"}))
            lines.append(ev({"type": "dahai", "actor": 0, "pai": "C",
                             "tsumogiri": True}))
        else:
            lines.append(ev({"type": "tsumo", "actor": actor, "pai": "?"}))
            pai = final_discard if i == 54 else "W"
            lines.append(ev({"type": "dahai", "actor": actor, "pai": pai,
                             "tsumogiri": True}))
    return lines


def scenario_houtei_ron():
    # The final discard (wall exhausted) of the bot's wait: houtei
    # is the sole yaku, so the ron must fire.
    replies = run_bot(_houtei_stream("5s"))
    r = replies[-1]
    check("15 houtei ron on the final discard fires",
          r.get("type") == "hora" and r.get("target") == 1
          and r.get("pai") == "5s", str(r))

    # Control: the same yakuless completion discarded mid-kyoku
    # (wall far from empty) is NOT a win and must be passed.
    tehai = ["1p", "1p", "1p", "3p", "4p", "5p", "6p",
             "7p", "8p", "2s", "3s", "4s", "5s"]
    lines = [
        start_game(),
        start_kyoku(tehai, oya=1),
        opponent_draw(1),
        ev({"type": "dahai", "actor": 1, "pai": "5s",
            "tsumogiri": False}),
    ]
    replies = run_bot(lines)
    check("15 control: yakuless discard mid-kyoku passed",
          replies[-1].get("type") == "none", str(replies[-1]))


def scenario_window_furiten_control():
    # Negative control (bug 6): furiten stays in force inside the
    # new windows. The bot is steered (event echoes fix its state;
    # intermediate replies are not asserted) into a shanpon tenpai
    # whose F wait is in its own pond, then seat 1 kakans F: the
    # chankan ron must be refused.
    tehai = ["3p", "4p", "5p", "6p", "7p", "8p", "2s",
             "3s", "4s", "F", "F", "F", "9m"]  # 1-shanten, FFF+9m
    lines = [
        start_game(),
        ev({"type": "start_kyoku", "bakaze": "E", "kyoku": 1,
            "honba": 0, "kyotaku": 0, "oya": 0,
            "scores": [500, 35000, 35000], "dora_marker": "9m",
            "tehai": [tehai, ["?"] * 13, ["?"] * 13]}),
        ev({"type": "tsumo", "actor": 0, "pai": "E"}),
        ev({"type": "dahai", "actor": 0, "pai": "F",
            "tsumogiri": False}),  # F enters the bot's pond
        *opponent_turn(1, "W"),
        *opponent_turn(2, "S"),
        ev({"type": "tsumo", "actor": 0, "pai": "9m"}),
        ev({"type": "dahai", "actor": 0, "pai": "E",
            "tsumogiri": False}),  # tenpai: shanpon F/9m, F furiten
        opponent_draw(1),
        ev({"type": "kakan", "actor": 1, "pai": "F",
            "consumed": ["F", "F", "F", "F"]}),
    ]
    replies = run_bot(lines)
    check("16 furiten: chankan on own-discard wait refused",
          replies[-1].get("type") == "none", str(replies[-1]))


def scenario_rinshan_draw_win():
    # Characterization: the draw after the bot's own nukidora is a
    # rinshan draw; a hand completed by it must be taken. (For
    # this menzen-only bot the win also carries menzen tsumo, so
    # the rinshan-only fu path is defensive; what is pinned here
    # is that the post-nuki draw is treated as a live win check.)
    tehai = ["1p", "1p", "1p", "3p", "4p", "5p", "6p",
             "7p", "8p", "2s", "3s", "4s", "N"]  # 1-shanten + N
    lines = [
        start_game(),
        start_kyoku(tehai, oya=0),
        ev({"type": "tsumo", "actor": 0, "pai": "5s"}),
        ev({"type": "nukidora", "actor": 0, "pai": "N"}),
        ev({"type": "tsumo", "actor": 0, "pai": "5s"}),  # rinshan
    ]
    replies = run_bot(lines)
    check("17 bot nukies the floating North",
          replies[2].get("type") == "nukidora", str(replies[2]))
    r = replies[4]
    check("17 rinshan draw win fires",
          r.get("type") == "hora" and r.get("target") == 0
          and r.get("pai") == "5s", str(r))


def scenario_tsumo_hora():
    lines = [
        start_game(),
        start_kyoku(PINFU, oya=0),
        ev({"type": "tsumo", "actor": 0, "pai": "8s"}),
    ]
    replies = run_bot(lines)
    r = replies[2]
    check("6 tsumo hora fires",
          r.get("type") == "hora" and r.get("target") == 0
          and r.get("pai") == "8s", str(r))


# --- furiten scenario data: recorded stream (bot's own play) ---
FURITEN_FINAL_HAND = ["6s", "5s", "7s", "2p", "3p", "2p", "5s",
                      "2s", "2p", "3s", "7s", "6s", "4p"]
FURITEN_STREAM = [ln for ln in """
[{"type": "start_game", "id": 0, "names": ["bot", "B", "C"]}]
[{"type": "start_kyoku", "bakaze": "E", "kyoku": 1, "honba": 0, "kyotaku": 0, "oya": 1, "scores": [35000, 35000, 35000], "dora_marker": "9m", "tehai": [["9s", "6s", "5s", "7s", "6p", "2p", "S", "8s", "F", "E", "1s", "3p", "2p"], ["?", "?", "?", "?", "?", "?", "?", "?", "?", "?", "?", "?", "?"], ["?", "?", "?", "?", "?", "?", "?", "?", "?", "?", "?", "?", "?"]]}, {"type": "tsumo", "actor": 1, "pai": "?"}, {"type": "dahai", "actor": 1, "pai": "W"}, {"type": "tsumo", "actor": 2, "pai": "?"}, {"type": "dahai", "actor": 2, "pai": "P"}]
[{"type": "tsumo", "actor": 0, "pai": "5s"}]
[{"type": "dahai", "actor": 0, "pai": "S", "tsumogiri": false}]
[{"type": "tsumo", "actor": 1, "pai": "?"}]
[{"type": "dahai", "actor": 1, "pai": "1s", "tsumogiri": true}]
[{"type": "tsumo", "actor": 2, "pai": "?"}]
[{"type": "dahai", "actor": 2, "pai": "7s", "tsumogiri": true}]
[{"type": "tsumo", "actor": 0, "pai": "2s"}]
[{"type": "dahai", "actor": 0, "pai": "1s", "tsumogiri": false}]
[{"type": "tsumo", "actor": 1, "pai": "?"}]
[{"type": "dahai", "actor": 1, "pai": "8p", "tsumogiri": true}]
[{"type": "tsumo", "actor": 2, "pai": "?"}]
[{"type": "dahai", "actor": 2, "pai": "5p", "tsumogiri": true}]
[{"type": "tsumo", "actor": 0, "pai": "2p"}]
[{"type": "dahai", "actor": 0, "pai": "E", "tsumogiri": false}]
[{"type": "tsumo", "actor": 1, "pai": "?"}]
[{"type": "dahai", "actor": 1, "pai": "1m", "tsumogiri": true}]
[{"type": "tsumo", "actor": 2, "pai": "?"}]
[{"type": "dahai", "actor": 2, "pai": "9m", "tsumogiri": true}]
[{"type": "tsumo", "actor": 0, "pai": "3s"}]
[{"type": "dahai", "actor": 0, "pai": "F", "tsumogiri": false}]
[{"type": "tsumo", "actor": 1, "pai": "?"}]
[{"type": "dahai", "actor": 1, "pai": "9s", "tsumogiri": true}]
[{"type": "tsumo", "actor": 2, "pai": "?"}]
[{"type": "dahai", "actor": 2, "pai": "4p", "tsumogiri": true}]
[{"type": "tsumo", "actor": 0, "pai": "C"}]
[{"type": "dahai", "actor": 0, "pai": "C", "tsumogiri": true}]
[{"type": "tsumo", "actor": 1, "pai": "?"}]
[{"type": "dahai", "actor": 1, "pai": "N", "tsumogiri": true}]
[{"type": "tsumo", "actor": 2, "pai": "?"}]
[{"type": "dahai", "actor": 2, "pai": "1p", "tsumogiri": true}]
[{"type": "tsumo", "actor": 0, "pai": "C"}]
[{"type": "dahai", "actor": 0, "pai": "C", "tsumogiri": true}]
[{"type": "tsumo", "actor": 1, "pai": "?"}]
[{"type": "dahai", "actor": 1, "pai": "8p", "tsumogiri": true}]
[{"type": "tsumo", "actor": 2, "pai": "?"}]
[{"type": "dahai", "actor": 2, "pai": "1p", "tsumogiri": true}]
[{"type": "tsumo", "actor": 0, "pai": "9m"}]
[{"type": "dahai", "actor": 0, "pai": "9m", "tsumogiri": true}]
[{"type": "tsumo", "actor": 1, "pai": "?"}]
[{"type": "dahai", "actor": 1, "pai": "2s", "tsumogiri": true}]
[{"type": "tsumo", "actor": 2, "pai": "?"}]
[{"type": "dahai", "actor": 2, "pai": "7p", "tsumogiri": true}]
[{"type": "tsumo", "actor": 0, "pai": "7s"}]
[{"type": "dahai", "actor": 0, "pai": "6p", "tsumogiri": false}]
[{"type": "tsumo", "actor": 1, "pai": "?"}]
[{"type": "dahai", "actor": 1, "pai": "9m", "tsumogiri": true}]
[{"type": "tsumo", "actor": 2, "pai": "?"}]
[{"type": "dahai", "actor": 2, "pai": "W", "tsumogiri": true}]
[{"type": "tsumo", "actor": 0, "pai": "6s"}]
[{"type": "dahai", "actor": 0, "pai": "9s", "tsumogiri": false}]
[{"type": "tsumo", "actor": 1, "pai": "?"}]
[{"type": "dahai", "actor": 1, "pai": "3p", "tsumogiri": true}]
[{"type": "tsumo", "actor": 2, "pai": "?"}]
[{"type": "dahai", "actor": 2, "pai": "3s", "tsumogiri": true}]
[{"type": "tsumo", "actor": 0, "pai": "4p"}]
[{"type": "reach", "actor": 0}]
[{"type": "dahai", "actor": 0, "pai": "8s", "tsumogiri": false}]
[{"type": "reach_accepted", "actor": 0}]
[{"type": "dahai", "actor": 1, "pai": "1s", "tsumogiri": false}]
""".splitlines() if ln.strip()]

def scenario_invalid_events():
    hand = ["3p", "4p", "5p", "6p", "7p", "8p", "2s",
            "3s", "4s", "F", "F", "9m", "9m"]
    discard = {"type": "dahai", "actor": 2, "pai": "F"}
    bad_events = [
        None, {"type": None},
        *[{**discard, "actor": actor} for actor in (None, -1, 3, 1.0, 2**64 - 1)],
        {"type": "dahai", "pai": "F"},
        {**discard, "pai": None},
        {"type": "pon", "actor": 1, "consumed": ["F", None]},
        {"type": "hora", "actor": 1, "target": None},
        {"type": "start_kyoku", "oya": 1},
    ]
    lines = [start_game(), start_kyoku(hand, oya=2), opponent_draw(2)]
    lines += [ev(bad) for bad in bad_events]
    lines += [json.dumps([discard, None]), ev(discard)]
    replies = run_bot(lines)
    for bad, reply in zip(bad_events + [[discard, None]], replies[3:-1]):
        check(f"invalid event returns none: {bad}", reply == {"type": "none"}, str(reply))
    check("valid discard after invalid input still receives ron",
          replies[-1] == {"type": "hora", "actor": 0, "target": 2, "pai": "F"},
          str(replies[-1]))


def scenario_batch_validation():
    hand = ["3p", "4p", "5p", "6p", "7p", "8p", "2s",
            "3s", "4s", "F", "F", "9m", "9m"]
    game = start_game()
    deal = start_kyoku(hand, oya=0)
    draw = {"type": "tsumo", "actor": 0, "pai": "F"}
    discard = ev({"type": "dahai", "actor": 2, "pai": "F"})
    own_turn = [{**draw, "pai": "C"}, {"type": "dahai", "actor": 0, "pai": "C"}]
    continuation = opponent_turn(1, "W") + [opponent_draw(2), discard]
    control = run_bot([game, deal, json.dumps(own_turn)] + continuation)[-1]
    check("batch control receives ron",
          control == {"type": "hora", "actor": 0, "target": 2, "pai": "F"},
          str(control))

    cases = [
        ("draw before deal", [game], [draw], [deal]),
        ("draw after round end", [game, deal, ev({"type": "end_kyoku"})],
         [draw], [deal]),
        ("duplicate draw", [game, deal], [draw, draw, {"type": "none"}], []),
        ("discard absent tile", [game, deal],
         [draw, {"type": "dahai", "actor": 0, "pai": "C"}], []),
        ("nuki absent North", [game, deal],
         [draw, {"type": "nukidora", "actor": 0}], []),
        ("draw after end within batch", [game, deal],
         [{"type": "end_kyoku"}, draw], []),
    ]
    for name, prefix, invalid, recovery in cases:
        replies = run_bot(prefix + [json.dumps(invalid)] + recovery + [json.dumps(own_turn)] + continuation)
        check(f"{name}: invalid batch returns none",
              replies[len(prefix)] == {"type": "none"}, str(replies[len(prefix)]))
        check(f"{name}: next legal response matches control",
              replies[-1] == control, str(replies[-1]))

    late_prefix = _houtei_stream("5s")[:2 + 2 * 52]
    late_prefix += [opponent_draw(2), ev({"type": "nukidora", "actor": 2})]
    # Apply the filler history without running a policy search on every own draw.
    late_prefix = [json.dumps([json.loads(line)[0] for line in late_prefix])]
    replacement = {"type": "tsumo", "actor": 2, "pai": "?"}
    late_discard = {"type": "dahai", "actor": 2, "pai": "5s"}
    suffix = [json.dumps([replacement, late_discard]),
              ev({"type": "tsumo", "actor": 0, "pai": "5s"})]
    expected = run_bot(late_prefix + suffix)[-2:]
    check("late control passes before haitei and wins on last draw",
          [r["type"] for r in expected] == ["none", "hora"], str(expected))

    for name, invalid in (
        ("duplicate opponent replacement draw", [replacement, replacement, late_discard]),
        ("wrong replacement actor", [{**replacement, "actor": 0, "pai": "5s"}]),
    ):
        result = run_bot(late_prefix + [json.dumps(invalid)] + suffix)
        check(f"{name}: invalid batch returns none",
              result[-3] == {"type": "none"}, str(result[-3]))
        check(f"{name}: subsequent legal replies match control",
              result[-2:] == expected, str(result[-2:]))

    # At 54 draws, a forged kan would consume the final draw and make
    # the yakuless 5s wait appear ronnable by houtei.
    call_prefix = late_prefix + [json.dumps([replacement, {**late_discard, "pai": "1m"}])]
    legal_draw = suffix[-1]
    legal_reply = run_bot(call_prefix + [legal_draw])[-1]
    check("after late discard the legal next draw wins",
          legal_reply == {"type": "hora", "actor": 0, "target": 0, "pai": "5s"},
          str(legal_reply))
    for call, count in (("pon", 2), ("daiminkan", 3)):
        wrong_call = {"type": call, "actor": 1, "target": 2,
                      "pai": "9s", "consumed": ["9s"] * count}
        forged = [wrong_call]
        if call == "daiminkan":
            forged.append({"type": "tsumo", "actor": 1, "pai": "?"})
        forged.append({**late_discard, "actor": 1})
        result = run_bot(call_prefix + [json.dumps(forged), legal_draw])
        check(f"wrong-tile {call}: rejects batch and preserves next legal draw",
              result[-2:] == [{"type": "none"}, legal_reply], str(result[-2:]))

    # 123p 456p 234s 66s plus a fixed East triplet is a complete
    # hand with round-wind yakuhai. Replacing East with West (seat
    # 0 is South when seat 2 deals) leaves the same shape without yaku.
    for called in ("E", "W"):
        concealed = ["1p", "2p", "3p", "4p", "5p", "6p", "2s",
                     "3s", "4s", "6s", "C", called, called]
        prefix = [game, start_kyoku(concealed, oya=2)] + opponent_turn(2, called)
        prefix.append(json.dumps([
            {"type": "pon", "actor": 0, "target": 2, "pai": called,
             "consumed": [called, called]},
            {"type": "dahai", "actor": 0, "pai": "C"},
        ]))
        ron = run_bot(prefix + opponent_turn(1, "6s"))[-1]
        expected_ron = ({"type": "hora", "actor": 0, "target": 1, "pai": "6s"}
                        if called == "E" else {"type": "none"})
        check(f"after {called} pon: ron respects fixed meld yaku", ron == expected_ron, str(ron))
        # Both modes use the same tsumo check. Use the heuristic for
        # the yakuless case to skip an unrelated discard EV search.
        args = () if called == "E" else ("--heuristic",)
        tsumo = run_bot(prefix + opponent_turn(1, "7s") + opponent_turn(2, "8s") +
                        [ev({"type": "tsumo", "actor": 0, "pai": "6s"})], args=args)[-1]
        expected_tsumo = {"type": "hora", "actor": 0, "target": 0, "pai": "6s"}
        check(f"after {called} pon: tsumo respects fixed meld yaku",
              tsumo == expected_tsumo if called == "E" else tsumo["type"] == "dahai",
              str(tsumo))

    # Upgrade the East triplet in place, then win with the same three
    # sequences and pair on the replacement draw.
    kan_hand = ["1p", "2p", "3p", "4p", "5p", "2s", "3s", "4s",
                "6s", "C", "E", "E", "E"]
    kan_events = [
        {"type": "tsumo", "actor": 2, "pai": "?"},
        {"type": "dahai", "actor": 2, "pai": "E"},
        {"type": "pon", "actor": 0, "target": 2, "pai": "E", "consumed": ["E"] * 2},
        {"type": "dahai", "actor": 0, "pai": "C"},
        {"type": "tsumo", "actor": 1, "pai": "?"},
        {"type": "dahai", "actor": 1, "pai": "7s"},
        {"type": "tsumo", "actor": 2, "pai": "?"},
        {"type": "dahai", "actor": 2, "pai": "8s"},
        {"type": "tsumo", "actor": 0, "pai": "6p"},
        {"type": "kakan", "actor": 0, "pai": "E", "consumed": ["E"] * 3},
        {"type": "tsumo", "actor": 0, "pai": "6s"},
    ]
    result = run_bot([game, start_kyoku(kan_hand, oya=2), json.dumps(kan_events)])
    check("own kakan replaces the fixed pon and permits rinshan tsumo",
          result[-1] == {"type": "hora", "actor": 0, "target": 0, "pai": "6s"},
          str(result[-1]))

    # A pon skips seat 2, a daiminkan transfers the draw to seat 2,
    # and dora announcements can appear within response windows.
    calls = [
        {"type": "tsumo", "actor": 1, "pai": "?"},
        {"type": "dahai", "actor": 1, "pai": "1s"},
        {"type": "pon", "actor": 0, "target": 1, "pai": "1s",
         "consumed": ["1s", "1s"]},
        {"type": "dahai", "actor": 0, "pai": "W"},
        {"type": "daiminkan", "actor": 2, "target": 0, "pai": "W",
         "consumed": ["W"] * 3},
        {"type": "dora", "dora_marker": "S"},
        {"type": "tsumo", "actor": 2, "pai": "?"},
        {"type": "ankan", "actor": 2, "consumed": ["E"] * 4},
        {"type": "tsumo", "actor": 2, "pai": "?"},
        {"type": "nukidora", "actor": 2},
        {"type": "tsumo", "actor": 2, "pai": "?"},
        {"type": "dahai", "actor": 2, "pai": "F"},
        {"type": "dora", "pai": "C"},
    ]
    open_hand = ["1s", "1s", "W", "3p", "4p", "5p", "6p",
                 "7p", "8p", "F", "F", "9m", "9m"]
    result = run_bot([game, start_kyoku(open_hand, oya=1), json.dumps(calls)])
    check("pon, daiminkan, ankan, nuki and dora preserve the final ron response",
          result[-1] == control, str(result[-1]))

    settlement = [
        {"type": "hora", "actor": 0, "target": 2},
        {"type": "hora", "actor": 1, "target": 2},
        {"type": "end_kyoku"},
        json.loads(deal)[0],
        draw,
    ]
    prefix = [game, start_kyoku(open_hand, oya=1), json.dumps(calls)]
    result = run_bot(prefix + [json.dumps(settlement)])
    check("double ron allows the next round in the same batch",
          result[-1] == {"type": "hora", "actor": 0, "target": 0, "pai": "F"},
          str(result[-1]))
    for accepted in (0, 1):
        # Duplicate the first winner within the same batch or across
        # batches, then try to advance to the next round in that batch.
        before = prefix + ([ev(settlement[0])] if accepted else [])
        duplicate = [settlement[0]] * (2 - accepted) + settlement[2:]
        result = run_bot(before + [json.dumps(duplicate), json.dumps(settlement[accepted:])])
        check(f"duplicate hora with {accepted} already accepted rolls back batch",
              result[-2:] == [{"type": "none"},
                              {"type": "hora", "actor": 0, "target": 0, "pai": "F"}],
              str(result[-2:]))


def scenario_defense_trace_flag():
    lines = [start_game(), start_kyoku(PINFU, oya=0),
             ev({"type": "tsumo", "actor": 0, "pai": "C"})]
    proc = subprocess.run([BOT, "--defense-trace"], input="\n".join(lines) + "\n",
                          capture_output=True, text=True, timeout=600, check=True)
    records = [json.loads(line) for line in proc.stderr.splitlines()]
    check("defense-trace alone emits a decision on stderr",
          any(r.get("type") == "defense_decision" for r in records), proc.stderr)
    check("defense-trace alone emits counters on stderr",
          any(r.get("type") == "defense_counters" for r in records), proc.stderr)


if __name__ == "__main__":
    if sys.argv[1:] == ["--batch-validation"]:
        scenario_batch_validation()
        print(f"bot batch validation: {PASS} passed, {FAIL} failed")
        sys.exit(1 if FAIL else 0)
    scenario_heuristic_smoke()
    scenario_valid_and_legal()
    scenario_riichi_and_riichi_ron()
    scenario_dama_ron()
    scenario_furiten()
    scenario_riichi_not_overriding_better_dama()
    scenario_tsumo_hora()
    scenario_pon_visible_count()
    scenario_nuki_guard()
    scenario_pass_furiten_yakuless()
    scenario_chankan_ron()
    scenario_chankan_only_ron()
    scenario_ankan_kokushi_ron()
    scenario_nukidora_ron()
    scenario_houtei_ron()
    scenario_window_furiten_control()
    scenario_rinshan_draw_win()
    scenario_heuristic_furiten()
    scenario_nuki_wall_end()
    scenario_riichi_wall_guard()
    scenario_kyushu_kyuhai()
    scenario_pass_furiten_yakuless(with_dora=True)
    scenario_invalid_events()
    scenario_defense_trace_flag()
    print(f"bot_test: {PASS} passed, {FAIL} failed")
    raw_out = os.environ.get("BOT_TEST_RAW_OUT")
    if raw_out:
        with open(raw_out, "w") as f:
            f.write("\n".join(RAW_LINES) + "\n")
    sys.exit(1 if FAIL else 0)
