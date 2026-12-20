#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Read-only check of the two tar_m04aa return-after-refusal branches.

Usage: python3 tests/test_serum_dialogue.py /path/to/KOTOR1_PC [--alias /path/to/hasserum.ncs]
The installed NCS conditions run in a deliberately small evaluator with mock
speaker and inventory. There is no guess about how the game handles missing code.
"""
import argparse
from collections import Counter
from pathlib import Path
import struct
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import verify_game as v


def evaluate(data, actions, state, inventory):
    """Interpret only the short condition functions and state setters used here."""
    code = v.decode_hooks(data, actions)
    after = dict(zip(code, list(code)[1:]))
    at, stack, returns = 13, [], []
    for _ in range(80):
        op, value = code[at]
        nxt = after.get(at)
        if op == 2:  # RSADDI
            stack.append(0)
        elif op == 4:
            stack.append(value)
        elif op in (1, 3):
            offset, size = struct.unpack_from(">iH", data, at + 2)
            v.require(size == 4 and offset % 4 == 0 and offset < 0, "Unexpected copy")
            if op == 1:
                stack[offset // 4] = stack[-1]
            else:
                stack.append(stack[offset // 4])
        elif op == 27:
            offset, = struct.unpack_from(">i", data, at + 2)
            v.require(offset < 0 and offset % 4 == 0, "Unexpected stack adjustment")
            del stack[offset // 4:]
        elif op == 11:
            stack.append(int(stack.pop() == stack.pop()))
        elif op == 30:
            returns.append(nxt)
            nxt = value
        elif op == 29:
            nxt = value
        elif op == 32:
            if not returns:
                v.require(len(stack) <= 1, "Invalid condition return stack")
                return stack[0] if stack else None
            nxt = returns.pop()
        elif op == 5:
            name, argc = value
            args = [stack.pop() for _ in range(argc)]
            if name == "GetGlobalNumber":
                stack.append(state[args[0]])
            elif name == "SetGlobalNumber":
                state[args[0]] = args[1]
            elif name == "GetPCSpeaker":
                stack.append("speaker")
            elif name == "GetItemPossessedBy":
                v.require(args[0] == "speaker", "Wrong inventory owner")
                stack.append(args[1].lower() if args[1].lower() in inventory else None)
            elif name == "GetIsObjectValid":
                stack.append(int(args[0] is not None))
            else:
                raise ValueError(f"Unexpected script action {name}")
        else:
            raise ValueError(f"Unexpected opcode {op}")
        at = nxt
    raise ValueError("Exceeded instruction limit")


def verify(game, alias=None):
    index = {}
    _, global_scripts, actions = v.read_key(game, index)
    strings = v.read_tlk(game)
    module = game / "modules"
    data = v.read_rim(module / "tar_m04aa.rim", Counter())
    data.update(v.read_rim(module / "tar_m04aa_s.rim", Counter()))
    scripts = {n: d for (n, typ), d in data.items() if typ == v.NCS}
    v.require("hasserum" not in scripts and "hasserum" not in global_scripts, "Unexpected stock alias")
    original = scripts["k_ptar_hasserum"]
    proposed = alias.read_bytes() if alias else original
    v.require(proposed == original, "Proposed alias differs from the local original")
    git = next(d for (_, typ), d in data.items() if typ == 2023)
    area = v.rows_of(git, 2023, strings)
    placed = {area[i]["templateresref"] for i in area[0]["creature list"]}
    key = "TAR_OUT_DISEASE"
    checks = 0
    for creature in ("tar04_infectm041", "tar04_infectedf"):
        v.require(creature in placed, "Missing actor")
        dlg = v.rows_of(data[creature, v.UTC], v.UTC, strings)[0]["conversation"]
        rows = v.rows_of(data[dlg, v.DLG], v.DLG, strings)
        entries = [rows[i] for i in rows[0]["entrylist"]]
        replies = [rows[i] for i in rows[0]["replylist"]]
        starts = [rows[i] for i in rows[0]["startinglist"]]

        def start(state):
            return next(link["index"] for link in starts if not link["active"] or
                        evaluate(scripts[link["active"]], actions, state, set()))

        state = {key: 0}
        v.require(start(state) == 0, "Unexpected first conversation")
        v.require(any(rows[i]["index"] == 2 and not rows[i]["active"] for i in entries[0]["replieslist"]),
                  "Initial refusal not reachable")
        route = rows[replies[2]["entrieslist"][0]]
        v.require(route["index"] == 2 and not route["active"], "Refusal leads elsewhere")
        evaluate(scripts[entries[2]["script"]], actions, state, set())
        v.require(state == {key: 1} and start(state) == 17, "Return after refusal did not reach entry 17")
        v.require(start({key: 2}) == 18 and start({key: 99}) == 16, "Wrong alternate start")
        links = [rows[i] for i in entries[17]["replieslist"]]
        siblings = [24, 8, 2, 23] if creature == "tar04_infectm041" else [8, 24, 2, 23]
        v.require([(r["index"], r["active"]) for r in links] ==
                  [(14, "hasserum")] + [(index, "") for index in siblings], "Wrong reply conditions")
        for entry in (0, 4, 18):
            v.require(any(rows[i]["active"] == "k_ptar_hasserum" and rows[i]["index"] == 10
                          for i in entries[entry]["replieslist"]), "Parallel cure condition changed")
        # Alias resolves only the absent condition. Check both inventory states
        # and verify the four unconditional alternatives retain their order.
        resolved = {**scripts, "hasserum": proposed}
        for inventory in (set(), {"unrelated"}, {"rakghoulserum"}):
            visible = [link["index"] for link in links if not link["active"] or
                       evaluate(resolved[link["active"]], actions, state, inventory)]
            expect = ([14] if "rakghoulserum" in inventory else []) + siblings
            v.require(visible == expect and state == {key: 1}, "Incorrect inventory test or side effect")
            checks += 1
        for reply, entry in ((14, 10), (15, 11), (16, 12)):
            edge = rows[replies[reply]["entrieslist"][0]]
            v.require(edge["index"] == entry and not edge["active"], "Cure path disconnected")
            if entry < 12:
                link = rows[entries[entry]["replieslist"][0]]
                v.require(link["index"] == reply + 1 and not link["active"], "Cure reply disconnected")
        v.require(entries[12]["quest"] == "tar_infectedoutcasts" and entries[12]["questentry"] == 99,
                  "Cure no longer reaches completion")
    print(f"Confirmed both missing conditions and {checks} corrected reply lists with mock inventories.")


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("game", type=Path)
    cli.add_argument("--alias", type=Path)
    args = cli.parse_args()
    verify(args.game, args.alias)
