#!/usr/bin/env python3
# Copyright (C) 2026 s25coop contributors
#
# SPDX-License-Identifier: GPL-2.0-or-later
"""Co-op variants of campaign mission scripts (ROADMAP 13g): every player gets a tribe of their own on the mission map.

  tools/coop/make-coop-missions.py            (re)writes data/RTTR/campaigns/<campaign>/coop/<MISSION>.lua

Each variant is the official script, mechanically adapted, so fixes there carry over on the next run:
- coopStartPositions (world/CoopSlots.h) adds player slots after the map's own, one per position below;
- every call on player 0 (rttr:GetPlayer(0):...) goes to every human tribe (its getters sum over them; colour
  and portrait stay player 0's), mission statements and goals go to every human tribe;
- tribe setup called for player 0 only (addPlayerRes(0, ...)) runs for every human tribe;
- "only the human player" checks (p ~= 0, p == 0) accept every human tribe, so any of them can reach a goal;
- the human tribes are allied (one team) and Roman.
Mission progress (eState) is the script's own and so shared. Only missions listed in POSITIONS get a variant.
"""
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))

# Start positions of the extra tribes, per campaign and mission: on free land some way off the first HQ, checked
# headless (each extra tribe's AI builds there). (x, y) adds a slot after the map's own; (x, y, slot) uses a slot of
# the map that has no start position and that the mission closes (its Close() is dropped from the variant).
POSITIONS = {
    "roman": {
        "MISS200": [(48, 6, 1)],
        # tools/coop/find-coop-positions.py, 2026-12-13
        "MISS201": [(30, 84), (23, 55), (14, 66)],
        "MISS202": [(33, 79), (43, 105), (18, 81)],
        "MISS203": [(25, 36), (25, 20), (41, 28)],
        "MISS204": [(78, 41), (89, 24), (100, 33)],
        "MISS205": [(61, 35), (47, 34), (39, 46)],
        "MISS206": [(98, 36), (83, 34), (68, 27)],
        "MISS207": [(87, 26), (76, 40), (60, 33)],
        "MISS208": [(30, 59), (27, 44), (17, 71)],
        "MISS209": [(91, 88), (113, 86), (101, 78)],
    },
}

# Getters on player 0 the variant answers with the sum over all human tribes (shared goals)
SUMMED = {"GetBuildingCount", "GetBuildingSitesCount", "GetWareCount", "GetPeopleCount", "GetNumBuildings",
          "GetNumBuildingSites", "GetNumWares", "GetNumPeople", "GetStatisticsValue"}

PRELUDE = """-- Co-op variant made by tools/coop/make-coop-missions.py from ../{mission}.lua: do not edit, run the tool.
-- Every player gets a tribe of their own; goals, unlocks and progress are shared (ROADMAP 13g).
coopStartPositions = {{{positions}}}

-- The slots of the extra human tribes (slot 0 is the first one): a map slot named by `slot`, else the next one after
-- the map's own (world/CoopSlots.h)
function coopExtraSlots()
    local slots, appended = {{}}, 0
    for _, pos in ipairs(coopStartPositions) do
        if not pos.slot then
            appended = appended + 1
        end
    end
    local nextSlot = rttr:GetPlayerCount() - appended
    for _, pos in ipairs(coopStartPositions) do
        if pos.slot then
            slots[#slots + 1] = pos.slot
        else
            slots[#slots + 1] = nextSlot
            nextSlot = nextSlot + 1
        end
    end
    return slots
end

function coopIsHuman(p)
    if p == 0 then
        return true
    end
    for _, slot in ipairs(coopExtraSlots()) do
        if slot == p and p < rttr:GetPlayerCount() then
            local player = rttr:GetPlayer(p)
            return not player:IsFree() and not player:IsClosed()
        end
    end
    return false
end

function coopHumans()
    local list = {{}}
    for i = 0, rttr:GetPlayerCount() - 1 do
        if coopIsHuman(i) then
            list[#list + 1] = i
        end
    end
    return list
end

local coopFirstOnly = {{SetColor = true, SetPortrait = true}}

-- Stands in for rttr:GetPlayer(0): calls go to every human tribe, numbers add up
function coopAll()
    return setmetatable({{}}, {{__index = function(_, name)
        return function(_, ...)
            local result
            for _, i in ipairs(coopHumans()) do
                if i == 0 or not coopFirstOnly[name] then
                    local player = rttr:GetPlayer(i)
                    local r = player[name](player, ...)
                    if type(r) == "number" then
                        result = (result or 0) + r
                    elseif result == nil then
                        result = r
                    end
                end
            end
            return result
        end
    end}})
end

-- Stands in for f(0, ...) on the tribe setup functions (MISS200 sets up only player 0)
function coopEach(f, ...)
    for _, i in ipairs(coopHumans()) do
        f(i, ...)
    end
end

function coopMissionStatement(...)
    for _, i in ipairs(coopHumans()) do
        rttr:MissionStatement(i, ...)
    end
end

function coopSetMissionGoal(...)
    for _, i in ipairs(coopHumans()) do
        rttr:SetMissionGoal(i, ...)
    end
end

"""

POSTLUDE = """

-- Co-op: the extra tribes are Roman, all human tribes one allied team
local coopMissionSettingsReady = onSettingsReady
function onSettingsReady(...)
    if coopMissionSettingsReady then
        coopMissionSettingsReady(...)
    end
    for _, i in ipairs(coopExtraSlots()) do
        if i < rttr:GetPlayerCount() then
            rttr:GetPlayer(i):SetNation(NAT_ROMANS)
            rttr:GetPlayer(i):SetTeam(TM_TEAM4)
        end
    end
    rttr:GetPlayer(0):SetTeam(TM_TEAM4)
end
"""


def adapt(script, mission, positions):
    out = script
    for p in positions:
        if len(p) == 3:
            closes = re.compile(r"^[ \t]*rttr:GetPlayer\(%d\):Close\(\)[^\n]*\n" % p[2], re.M)
            if not closes.search(out):
                sys.exit(f"{mission}: slot {p[2]} is not one the mission closes")
            out = closes.sub("", out)
    out = out.replace("rttr:GetPlayer(0)", "coopAll()")
    out = re.sub(r"\b(addPlayer\w+)\(0,", r"coopEach(\1,", out)
    out = out.replace("rttr:MissionStatement(0,", "coopMissionStatement(")
    out = out.replace("rttr:SetMissionGoal(0,", "coopSetMissionGoal(")
    # The callbacks' player arguments, outside comments: (?<![.\w]) keeps out fields like pos.p, (?![.\d]) 0.5
    def code(line, fn):
        cut = line.find("--")
        return fn(line) if cut < 0 else fn(line[:cut]) + line[cut:]
    # o: onExplored's owner of the explored spot
    def players(text):
        text = re.sub(r"(?<![.\w])([po])\s*~=\s*0(?![.\d\w])", r"not coopIsHuman(\1)", text)
        return re.sub(r"(?<![.\w])([po])\s*==\s*0(?![.\d\w])", r"coopIsHuman(\1)", text)
    out = "\n".join(code(line, players) for line in out.split("\n"))
    # Only getters that make sense summed over the tribes; any other answer of "player 0" needs a person to decide
    calls = set(re.findall(r"coopAll\(\):(Get\w+|Is\w+)", out))
    unknown = calls - SUMMED
    if unknown:
        sys.exit(f"{mission}: getters on player 0 the tool cannot share: {sorted(unknown)}")
    left = re.findall(r"rttr:\w+\(0\b|GetPlayer\(0\)|\baddPlayer\w+\(0\b", out)
    if left:
        sys.exit(f"{mission}: calls on player 0 left that the tool cannot adapt: {sorted(set(left))}")
    pos = ", ".join("{x = %d, y = %d%s}" % (p[0], p[1], ", slot = %d" % p[2] if len(p) == 3 else "") for p in positions)
    # The spot whose occupation wins the mission, for tests that play it to the end (tests/coop/headless)
    goal = re.search(r"x\s*==\s*(\d+)\s*\)\s*and\s*\(\s*y\s*==\s*(\d+)\s*\)\s*\)\s*then\s*MissionEvent\(99\)", script)
    spot = "coopGoalSpot = {x = %s, y = %s}\n" % goal.groups() if goal else ""
    return PRELUDE.format(mission=mission, positions=pos) + spot + out.rstrip("\n") + "\n" + POSTLUDE


def main():
    for campaign, missions in POSITIONS.items():
        folder = os.path.join(ROOT, "data", "RTTR", "campaigns", campaign)
        os.makedirs(os.path.join(folder, "coop"), exist_ok=True)
        for mission, positions in missions.items():
            with open(os.path.join(folder, mission + ".lua"), encoding="utf-8") as f:
                script = f.read()
            target = os.path.join(folder, "coop", mission + ".lua")
            with open(target, "w", encoding="utf-8", newline="\n") as f:
                f.write(adapt(script, mission, positions))
            print("wrote", os.path.relpath(target, ROOT))


if __name__ == "__main__":
    main()
