"""Small CLI fixtures for log identity, EV seat metadata, and honba rates."""
import csv
import json
from pathlib import Path
import re
import subprocess
import tempfile


def write_log(path, events, **kwargs):
    path.write_text("".join(json.dumps(ev, **kwargs) + "\n" for ev in events))


def run(tool, *args, error=None):
    result = subprocess.run(
        [f"./build/{tool}", *map(str, args)], capture_output=True, text=True, check=False
    )
    if error is None:
        assert result.returncode == 0, result.stderr
    else:
        assert result.returncode == 1 and error in result.stderr, result
    return result.stdout


def test_groups(root):
    logs = root / "groups"
    logs.mkdir()
    events = [
        {"type": "review_meta", "review_id": "a", "nplayer": 3},
        {"type": "start_game", "review_id": "a", "id": 0},
        {"type": "end_game"},
    ]
    write_log(logs / "a.jsonl", events, sort_keys=True)
    events[0]["review_id"] = events[1]["review_id"] = "b"
    write_log(logs / "b.jsonl", events, separators=(",", ":"))
    events[0]["review_id"] = events[1]["review_id"] = "c"
    events[1]["id"] = 1
    write_log(logs / "c.jsonl", events)
    index = root / "group-index.csv"
    index.write_text("id,date,platform,placement,final_score,opponents,decisions,differing,rules_tag\n"
                     + "".join(f"{review},,雀魂,,,,,,ranked\n" for review in "abc"))
    out = root / "labels"
    run("defense_labels", logs, index, out)
    with (out / "manifest.csv").open() as stream:
        groups = {row["review_id"]: row["group_id"] for row in csv.DictReader(stream)}
    assert groups == {"a": "a", "b": "a", "c": "c"}, groups


def start_kyoku(honba=0):
    return {
        "type": "start_kyoku", "bakaze": "E", "kyoku": 1, "oya": 0,
        "honba": honba, "kyotaku": 0, "dora_marker": "9s",
        "scores": [35000] * 3,
        "tehai": ["1p 2p 3p 4p 5p 6p 7p 8p 9p 3s 4s E E".split(), [], []],
    }


def test_ev_seat(root):
    log = root / "sim.jsonl"
    out = root / "corpus.txt"
    commands = [("evcorpus", "capture", out), ("equiv", "build", out), ("handbuild",)]
    good_game = [{"type": "start_game", "ev_seat": 2}, {"type": "end_game"}]
    for invalid in ({}, {"ev_seat": 2.0}, {"ev_seat": -1}, {"ev_seat": 2**64 - 1}):
        # A valid previous game must not supply the missing seat of a later game.
        write_log(log, [*good_game, {"type": "start_game", **invalid}])
        for tool, *args in commands:
            run(tool, *args, log, error="start_game requires an integer ev_seat")
        assert not out.exists()
    write_log(log, [start_kyoku()])
    for tool, *args in commands:
        run(tool, *args, log, error="missing start_game with ev_seat")

    # Fixed seat 2 in two hanchan. The only draws belong to seat 2.
    deal = start_kyoku()
    deal["tehai"].reverse()
    game = [
        {"type": "start_game", "ev_seat": 2},
        deal,
        {"type": "tsumo", "actor": 2, "pai": "W"},
        {"type": "dahai", "actor": 2, "pai": "W"},
        {"type": "end_kyoku"},
        {"type": "end_game"},
    ]
    write_log(log, game * 2)
    # A directory as the output path stops after candidate selection,
    # before evcorpus evaluates its expensive built-in fixtures.
    report = run("evcorpus", "capture", root, log, error="cannot write")
    assert "capture: 2 replayed decisions" in report, report
    report = run("handbuild", log)
    assert "discard decisions captured: 2" in report, report
    run("equiv", "build", out, log)
    assert " seat=29 " in out.read_text(), out.read_text()


def test_sim_run_logs(root):
    fixed, crn, none = (root / name for name in ("fixed.jsonl", "crn.jsonl", "none.jsonl"))

    def generate(path, *args):
        run("sim_run", "--games", 1, "--seed", 1, "--log", path, *args)
        events = map(json.loads, path.read_text().splitlines())
        return [ev for ev in events if ev["type"] == "start_game"]

    assert [ev["ev_seat"] for ev in generate(fixed, "--ev-seat", 2)] == [2]
    assert [ev["ev_seat"] for ev in generate(crn, "--crn")] == [0, 1, 2]
    starts = generate(none, "--ev-seat-profile", "none")
    assert len(starts) == 1 and "ev_seat" not in starts[0]

    # Replay both files in one invocation to evaluate built-in fixtures once.
    commands = [
        ("evcorpus", "capture", root / "real.txt", "--sim-max", 1,
         "--live-max", 1, "--mid-max", 1, "--wide-max", 1),
        ("equiv", "build", root / "real-equiv.txt"),
        ("handbuild",),
    ]
    for command in commands:
        run(*command, fixed, crn)
        run(*command, none, error="start_game requires an integer ev_seat")


def test_calibrate(root):
    logs = root / "calibration"
    logs.mkdir()
    index = root / "corpus-index.csv"
    index.write_text('id,notes,rules_tag\nranked,"with, comma",ranked\n'
                     'tournament,,tournament\nunknown,,unclassified\n')

    # Keep the base points fixed across rules and vary only the surcharge.
    for review, rate in (("ranked", 200), ("tournament", 1000), ("unknown", 2000)):
        events = [{"type": "review_meta", "player_id": 0, "nplayer": 3}]
        for win_kind in ("ron", "tsumo"):
            deal = start_kyoku(2)
            deal["tehais"] = deal.pop("tehai")
            events.append(deal)
            for actor, tile in ((0, "W"), (1, "1m"), (2, "9m")):
                events.extend([
                    {"type": "tsumo", "actor": actor, "pai": tile},
                    {"type": "dahai", "actor": actor, "pai": tile},
                ])
            if win_kind == "ron":
                # The extra own draw makes the sample eligible in legacy mode.
                events.extend([
                    {"type": "tsumo", "actor": 0, "pai": "S"},
                    {"type": "dahai", "actor": 0, "pai": "S"},
                    {"type": "tsumo", "actor": 1, "pai": "2s"},
                    {"type": "dahai", "actor": 1, "pai": "2s"},
                ])
                gain = 3900 + 2 * rate
                target, deltas = 1, [gain, -gain, 0]
            else:
                events.append({"type": "tsumo", "actor": 0, "pai": "2s"})
                payment = 2000 + rate
                target, deltas = 0, [2 * payment, -payment, -payment]
            events.extend([
                {"type": "hora", "actor": 0, "target": target, "deltas": deltas},
                {"type": "end_kyoku"},
            ])
        write_log(logs / f"{review}.jsonl", events)

    out = root / "calibration.md"
    for flags in ((), ("--legacy", "--index", index)):
        report = run("calibrate", *flags, logs, out)
        assert "Reviews replayed: 2, kyoku: 4" in report, report
        assert "Reviews excluded for unknown rules_tag: 1" in report, report
        pattern = r"vs mean realized points 3950\.0\)" if not flags else r"\| 3950\.0 \|"
        assert re.search(pattern, report), report


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as directory:
        root = Path(directory)
        test_groups(root)
        test_ev_seat(root)
        test_sim_run_logs(root)
        test_calibrate(root)
    print("test_analysis_tools: passed")
