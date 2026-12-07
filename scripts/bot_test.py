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
"""
import json
import subprocess
import sys

BOT = "./build/sanma_bot"
PASS = 0
FAIL = 0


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
        start_kyoku(tehai, oya=1),
        ev({"type": "tsumo", "actor": 0, "pai": "9p"}),
        ev({"type": "tsumo", "actor": 1, "pai": "?"}),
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
          replies[4].get("type") == "none", str(replies[4]))


def scenario_riichi_and_riichi_ron():
    lines = [
        start_game(),
        start_kyoku(PINFU, oya=0),
        ev({"type": "tsumo", "actor": 0, "pai": "W"}),
        ev({"type": "reach", "actor": 0}),
        ev({"type": "dahai", "actor": 0, "pai": "W", "tsumogiri": True}),
        ev({"type": "reach_accepted", "actor": 0}),
        ev({"type": "dahai", "actor": 1, "pai": "8s", "tsumogiri": False}),
    ]
    replies = run_bot(lines)
    check("2 riichi declared on pinfu ryanmen tenpai",
          replies[2].get("type") == "reach", str(replies[2]))
    check("2 reach follow-up discards the drawn junk tile",
          replies[3].get("type") == "dahai" and replies[3].get("pai") == "W",
          str(replies[3]))
    check("5 riichi ron fires",
          replies[6].get("type") == "hora" and replies[6].get("target") == 1
          and replies[6].get("pai") == "8s", str(replies[6]))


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
        ev({"type": "dahai", "actor": 1, "pai": "1s", "tsumogiri": False}),
    ]
    replies = run_bot(control)
    check("4 control: same hand rons 1s when not furiten",
          replies[2].get("type") == "hora" and replies[2].get("pai") == "1s",
          str(replies[2]))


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
        start_kyoku(kokushi, oya=1),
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
        start_kyoku(control, oya=1),
        ev({"type": "tsumo", "actor": 0, "pai": "2s"}),
    ]
    for args in ((), ("--heuristic",)):
        r = run_bot(lines, args=args)[2]
        check(f"9 floating North still nukies {args or '(ev)'}",
              r.get("type") == "nukidora", str(r))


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
[{"type": "start_kyoku", "bakaze": "E", "kyoku": 1, "honba": 0, "kyotaku": 0, "oya": 1, "scores": [35000, 35000, 35000], "dora_marker": "9m", "tehai": [["9s", "6s", "5s", "7s", "6p", "2p", "S", "8s", "F", "E", "1s", "3p", "2p"], ["?", "?", "?", "?", "?", "?", "?", "?", "?", "?", "?", "?", "?"], ["?", "?", "?", "?", "?", "?", "?", "?", "?", "?", "?", "?", "?"]]}]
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

if __name__ == "__main__":
    scenario_heuristic_smoke()
    scenario_valid_and_legal()
    scenario_riichi_and_riichi_ron()
    scenario_dama_ron()
    scenario_furiten()
    scenario_riichi_not_overriding_better_dama()
    scenario_tsumo_hora()
    scenario_pon_visible_count()
    scenario_nuki_guard()
    print(f"bot_test: {PASS} passed, {FAIL} failed")
    sys.exit(1 if FAIL else 0)
