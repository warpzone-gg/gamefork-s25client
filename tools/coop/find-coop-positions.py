#!/usr/bin/env python3
# Copyright (C) 2026 s25coop contributors
#
# SPDX-License-Identifier: GPL-2.0-or-later
"""Finds start positions for the extra tribes of a co-op mission variant (ROADMAP 13g), headless.

  tools/coop/find-coop-positions.py <ai-battle> <S2 dir> roman MISS201 [--want 3]

Candidates lie on rings around the first tribe's HQ, away from the mission's goal spots (the coordinates its
onOccupied checks) and from every start of the map. Each candidate gets one extra tribe (a computer
player) in a short headless run of the co-op variant; the spots where it builds most win, spread apart. Prints the
POSITIONS line for make-coop-missions.py.
"""
import argparse
import math
import os
import re
import struct
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
sys.path.insert(0, os.path.join(ROOT, "tools", "coop"))
import importlib.util  # noqa: E402

spec = importlib.util.spec_from_file_location("mcm", os.path.join(ROOT, "tools", "coop", "make-coop-missions.py"))
mcm = importlib.util.module_from_spec(spec)
spec.loader.exec_module(mcm)

PROBE = """
local missionOnStart = onStart
function onStart(...) if missionOnStart then return missionOnStart(...) end end
function onTestEnd(gf)
    local p = rttr:GetPlayer(%d)
    local n = 0
    for _, b in ipairs({BLD_WOODCUTTER, BLD_QUARRY, BLD_SAWMILL, BLD_FORESTER, BLD_FISHERY, BLD_GUARDHOUSE,
                        BLD_BARRACKS}) do
        n = n + p:GetNumBuildings(b) + p:GetNumBuildingSites(b)
    end
    local x, y = p:GetHQPos()
    rttr:Log("PROBE " .. tostring(x) .. "," .. tostring(y) .. " " .. n)
end
"""


def header(path):
    """Player count and each slot's start (None: the map has none for it)"""
    d = open(path, "rb").read()
    n = d[35]
    xs = struct.unpack("<7H", d[56:70])
    ys = struct.unpack("<7H", d[70:84])
    return n, [(x, y) if x != 0xFFFF else None for x, y in zip(xs[:n], ys[:n])]


def dist(a, b):
    return math.hypot(a[0] - b[0], a[1] - b[1])


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("ai_battle")
    ap.add_argument("s2")
    ap.add_argument("campaign")
    ap.add_argument("mission")
    ap.add_argument("--want", type=int, default=3)
    ap.add_argument("--gf", type=int, default=4000)
    args = ap.parse_args()
    folder = os.path.join(ROOT, "data", "RTTR", "campaigns", args.campaign)
    script = open(os.path.join(folder, args.mission + ".lua"), encoding="utf-8").read()
    mapfile = os.path.join(args.s2, "DATA", "MAPS", args.mission + ".WLD")
    numPlayers, slotStarts = header(mapfile)
    starts = [p for p in slotStarts if p]
    # Spots the mission wants occupied: another tribe's land there would block them (explored ones need no room:
    # every human tribe may explore them)
    occupied = re.search(r"function onOccupied\(.*?\nend", script, re.S)
    goals = [(int(x), int(y)) for x, y in
             re.findall(r"x\s*==\s*(\d+)\s*\)\s*and\s*\(\s*y\s*==\s*(\d+)", occupied.group(0) if occupied else "")]
    hq0 = starts[0]
    cands = []
    for r in (11, 14, 17, 20, 24):
        for k in range(16):
            a = 2 * math.pi * k / 16
            c = (int(round(hq0[0] + r * math.cos(a))), int(round(hq0[1] + r * math.sin(a))))
            if min(c) < 2 or any(dist(c, g) < 12 for g in goals) or any(dist(c, s) < 11 for s in starts):
                continue
            cands.append(c)
    print("candidates:", len(cands), file=sys.stderr)
    slot = numPlayers
    ais = ["--ai", "aijh"]
    for start in slotStarts[1:]:
        ais += ["--ai", "dummy" if start else "none"]
    ais += ["--ai", "aijh"]
    results = []
    with tempfile.TemporaryDirectory() as tmp:
        probe = os.path.join(tmp, "probe.lua")
        with open(probe, "w") as f:
            f.write(PROBE % slot)
        for c in cands:
            variant = os.path.join(tmp, "v.lua")
            with open(variant, "w", encoding="utf-8") as f:
                f.write(mcm.adapt(script, args.mission, [c]))
            out = subprocess.run([args.ai_battle, "--test", "--objective", "none", "--map", mapfile, "--lua", variant,
                                  "--test-script", probe, *ais, "--teams", "0,%d" % slot, "--random_init", "1",
                                  "--random_ai_init", "1", "--maxGF", str(args.gf)],
                                 env=dict(os.environ, RTTR_GAME_DIR=args.s2), capture_output=True, text=True,
                                 timeout=300)
            m = re.search(r"PROBE (\d+),(\d+) (\d+)", out.stdout)
            if not m:
                print(c, "no probe:", (out.stdout + out.stderr)[-300:], file=sys.stderr)
            if m and int(m.group(1)) == c[0]:
                results.append((int(m.group(3)), c))
                print(c, m.group(3), file=sys.stderr)
    results.sort(reverse=True)
    chosen = []
    for score, c in results:
        if score > 0 and all(dist(c, o) >= 14 for o in chosen):
            chosen.append(c)
        if len(chosen) >= args.want:
            break
    print('"%s": %s,' % (args.mission, [tuple(c) for c in chosen]))


if __name__ == "__main__":
    main()
