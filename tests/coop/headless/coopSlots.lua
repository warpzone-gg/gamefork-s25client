-- Copyright (C) 2026 s25coop contributors
--
-- SPDX-License-Identifier: GPL-2.0-or-later

-- ROADMAP 13g G1: a mission script gives the map a player slot past its header (world/CoopSlots.h). Run with one
-- more --ai than the map has players; the extra one must start with its own HQ at the declared spot, and the game
-- must run with it.

coopStartPositions = {{x = 40, y = 42}}

local frames = 0

function getRequiredLuaVersion()
    return 1
end

function onStart(isFirstStart)
    assert(isFirstStart, "a new game must start as first start")
    local extra = rttr:GetPlayerCount() - 1
    assert(extra >= 1, "no extra slot")
    for i = 0, extra do
        assert(rttr:GetPlayer(i):GetNumBuildings(BLD_HEADQUARTERS) == 1, "player " .. i .. " has no HQ at start")
    end
    local x, y = rttr:GetPlayer(extra):GetHQPos()
    assert(x == coopStartPositions[1].x and y == coopStartPositions[1].y,
           "extra HQ at " .. tostring(x) .. "," .. tostring(y))
end

function onGameFrame(gf)
    frames = frames + 1
end

function onTestEnd(gf)
    assert(frames > 0, "no game frames")
    local extra = rttr:GetPlayerCount() - 1
    assert(rttr:GetPlayer(extra):GetNumBuildings(BLD_HEADQUARTERS) == 1, "the extra tribe lost its HQ")
    -- It plays: its computer player builds like the others
    assert(rttr:GetPlayer(extra):GetNumBuildings(BLD_WOODCUTTER) >= 1, "the extra tribe built nothing")
    rttr:Log("coop slots: " .. rttr:GetPlayerCount() .. " players, extra tribe has "
             .. rttr:GetPlayer(extra):GetNumBuildings(BLD_WOODCUTTER) .. " woodcutters")
end
