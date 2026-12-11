#!/usr/bin/env python3
"""Bot defense failure-path tests (phase 4, addendum 6.4 / 10):
drive build/sanma_bot --defense --defense-trace with scripted
mjai streams and assert on the stderr defense trace.

The root non-finite failure of addendum 6.4 cannot be injected
into the bot through the mjai stream (its EvParams are fixed),
so the bot-side failure path is exercised through the other
global-failure class of the same section: an invalid shared
supply. A start_kyoku whose honba is null leaves the bot
without a valid honba supply; with --defense the shared
validator rejects it and the whole decision falls back to the
recorded A0 action -- the same dahai the OFF bot makes on the
identical stream -- with a FALLBACK trace naming the reason
and the fallback counter moving. The honba=0 control runs the
selector normally (no fallback).

Kept out of scripts/bot_test.py on purpose: that harness's raw
reply stream is byte-compared against the pre-phase-4 baseline
for the OFF gate, so its scenarios must stay runnable by the
baseline bot, which has no --defense flag.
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


def ev(obj):
    return json.dumps([obj])


TEHAI = ["1m", "9m", "3p", "4p", "5p", "3s", "4s",
         "6s", "7s", "E", "E", "S", "2p"]


def stream(honba):
    kyoku = {"type": "start_kyoku", "bakaze": "E", "kyoku": 1,
             "honba": honba, "kyotaku": 0, "oya": 1,
             "scores": [35000, 35000, 35000], "dora_marker": "9m",
             "tehai": [TEHAI, ["?"] * 13, ["?"] * 13]}
    return [ev({"type": "start_game", "id": 0,
                "names": ["bot", "B", "C"]}),
            ev(kyoku),
            ev({"type": "tsumo", "actor": 1, "pai": "?"}),
            ev({"type": "dahai", "actor": 1, "pai": "W"}),
            ev({"type": "tsumo", "actor": 2, "pai": "?"}),
            ev({"type": "dahai", "actor": 2, "pai": "P"}),
            ev({"type": "tsumo", "actor": 0, "pai": "9p"})]


def run_bot(lines, args=()):
    proc = subprocess.run(
        [BOT, *args], input="\n".join(lines) + "\n",
        capture_output=True, text=True, timeout=600)
    if proc.returncode != 0:
        raise RuntimeError(f"bot exited {proc.returncode}: {proc.stderr}")
    replies = [json.loads(ln) for ln in proc.stdout.splitlines()]
    assert len(replies) == len(lines), (len(replies), len(lines))
    traces = [json.loads(ln) for ln in proc.stderr.splitlines()
              if '"defense_decision"' in ln]
    counters = [json.loads(ln) for ln in proc.stderr.splitlines()
                if '"defense_counters"' in ln]
    return replies, traces, counters


def main():
    # Invalid supply: honba null -> whole-decision fallback.
    replies, traces, counters = run_bot(
        stream(None), args=("--defense", "--defense-trace"))
    off_replies, _, _ = run_bot(stream(None))
    check("bot defense invalid honba: FALLBACK trace fires",
          len(traces) == 1 and traces[0].get("fallback") is True and
          traces[0].get("label") == "FALLBACK" and
          "honba" in (traces[0].get("fallback_reason") or ""),
          str(traces))
    # The fallback action is exactly the A0 action: the same
    # dahai the OFF bot makes on this stream (3s, tile 20),
    # recorded as both a0_tile and selected in the trace.
    check("bot defense invalid honba: fallback action is the A0 action",
          replies[-1].get("type") == "dahai" and
          replies[-1].get("pai") == off_replies[-1].get("pai") == "3s" and
          traces[0].get("fallback_action") == "dahai" and
          traces[0].get("a0_tile") == 20 and
          traces[0].get("selected") == 20,
          f"reply={replies[-1]} off={off_replies[-1]} trace={traces}")
    check("bot defense invalid honba: counters record the fallback",
          len(counters) == 1 and counters[0].get("decisions") == 1 and
          counters[0].get("fallbacks") == 1,
          str(counters))
    # Control: valid honba -> the selector runs, no fallback.
    replies, traces, counters = run_bot(
        stream(0), args=("--defense", "--defense-trace"))
    check("bot defense valid honba: no fallback (control)",
          len(traces) == 1 and traces[0].get("fallback") is False and
          len(counters) == 1 and counters[0].get("fallbacks") == 0 and
          replies[-1].get("type") == "dahai",
          f"traces={traces} counters={counters}")
    print(f"bot_defense_test: {PASS} passed, {FAIL} failed")
    sys.exit(1 if FAIL else 0)


if __name__ == "__main__":
    main()
