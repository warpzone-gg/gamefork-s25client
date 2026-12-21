-- Copyright (C) 2026 s25coop contributors
--
-- SPDX-License-Identifier: GPL-2.0-or-later

-- ROADMAP 13g: a co-op mission variant played to its end headless. Loaded with ai-battle --test-script next to
-- campaigns/<c>/coop/<mission>.lua; every human tribe is a computer player (allied, --teams), the mission's enemies
-- are as it sets them. The mission must be won through its own final trigger (event 99, an occupied spot), by any
-- of the human tribes, within the frames given.
--
-- The computer players build their economy and army themselves, but they do not know where the mission's goal is.
-- Like a player with the mission text, this script steers: every few thousand frames each human tribe gets a
-- military building on its border towards the goal spot (coopGoalSpot of the variant), a scout from there, and sends
-- soldiers against
-- the enemy building nearest to that border and against the enemy HQs in reach. The later missions' enemies out-build
-- computer players, so every ASSIST_EVERY frames each surviving human tribe also gets reinforcements (soldiers, beer
-- and weapons, as a mission's own AddPeople/AddWares would); the log counts them. See escalate() for stalemates. What this tests is the mission's
-- logic with several tribes to its very end, not the balance. Everything goes through the same commands a player gives.

-- A plain (single-tribe) mission has none of the co-op helpers: player 0 is the only human tribe. Its goal spot
-- comes from a wrapper that sets coopGoalSpot before loading this file (tests/coop/CMakeLists.txt, ROADMAP 14 OF1).
if not coopIsHuman then
    function coopIsHuman(p)
        return p == 0
    end
    function coopHumans()
        return {0}
    end
end

local STEER_EVERY = 2500
local ASSIST_EVERY = 10000
local assists = 0

-- A long stalemate tests nothing about the mission's logic: after ESCALATE_AFTER frames without a win the enemies
-- give up (their computer players stop, their buildings stay and must still be taken), after ESCALATE_AGAIN their
-- buildings go too. Logged, so a run that needed it says so.
local ESCALATE_AFTER = 300000
local ESCALATE_AGAIN = 600000
local escalated = 0

local function escalate(gf)
    local level = gf >= ESCALATE_AGAIN and 2 or (gf >= ESCALATE_AFTER and 1 or 0)
    if level <= escalated then
        return
    end
    escalated = level
    for e = 0, rttr:GetPlayerCount() - 1 do
        local enemy = rttr:GetPlayer(e)
        if not coopIsHuman(e) and not enemy:IsClosed() and not enemy:IsFree() then
            enemy:Surrender(level == 2)
        end
    end
    rttr:Log("coop victory: enemies " .. (level == 2 and "removed" or "surrendered") .. " at gf " .. gf)
end

local function assist(gf)
    escalate(gf)
    for _, i in ipairs(coopHumans()) do
        local p = rttr:GetPlayer(i)
        if p:GetNumBuildings(BLD_HEADQUARTERS) > 0 then
            p:AddPeople({[JOB_PRIVATE] = 6, [JOB_SERGEANT] = 3, [JOB_GENERAL] = 2, [JOB_SCOUT] = 1})
            p:AddWares({[GD_BEER] = 6, [GD_SWORD] = 6, [GD_SHIELD] = 6})
            assists = assists + 1
        end
    end
end
local steered = {}
local lastSteer = {}

local function steer(gf)
    if not coopGoalSpot then
        return
    end
    for _, i in ipairs(coopHumans()) do
        if rttr:GetPlayer(i):GetNumBuildings(BLD_HEADQUARTERS) > 0 then
            -- The own building spot nearest to the goal is the border towards it
            local x, y = test:FindBuildingSpot(i, BLD_BARRACKS, coopGoalSpot.x, coopGoalSpot.y, 250)
            -- The same spot again: the site was refused or lost; try it anew every few rounds
            local again = steered[i] and steered[i].x == x and steered[i].y == y
            if again then
                steered[i].rounds = steered[i].rounds + 1
            end
            if x >= 0 and (not again or steered[i].rounds % 4 == 0) then
                if test:SetBuildingSite(i, x, y, BLD_BARRACKS) then
                    if not again then
                        steered[i] = {x = x, y = y, rounds = 0}
                    end
                    local fx, fy = test:GetFlagPos(x, y)
                    test:ConnectToNetwork(i, fx, fy, 14)
                end
            end
            -- A scout from the border flag towards the goal: soldiers only attack what the tribe can see
            if steered[i] then
                local fx, fy = test:GetFlagPos(steered[i].x, steered[i].y)
                test:CallSpecialist(i, fx, fy, JOB_SCOUT)
            end
            -- Soldiers against the enemy building nearest to the way: around the own border spot towards the goal
            -- (or the goal itself once nothing of ours is near), then the enemy HQs
            local ax, ay = coopGoalSpot.x, coopGoalSpot.y
            if x >= 0 then
                ax, ay = x, y
            end
            local tx, ty = test:FindAttackTarget(i, ax, ay, 40)
            lastSteer[i] = string.format("spot %d,%d target %d,%d", x, y, tx, ty)
            if tx >= 0 then
                test:Attack(i, tx, ty, 40, true)
            end
            for e = 0, rttr:GetPlayerCount() - 1 do
                local enemy = rttr:GetPlayer(e)
                if not coopIsHuman(e) and not enemy:IsClosed() and not enemy:IsFree()
                   and enemy:GetNumBuildings(BLD_HEADQUARTERS) > 0 then
                    local hx, hy = enemy:GetHQPos()
                    test:Attack(i, hx, hy, 40, true)
                end
            end
        end
    end
end

local missionOnGameFrame = onGameFrame
function onGameFrame(gf, ...)
    if gf > 0 and gf % STEER_EVERY == 0 then
        steer(gf)
    end
    if gf > 0 and gf % ASSIST_EVERY == 0 then
        assist(gf)
    end
    if missionOnGameFrame then
        return missionOnGameFrame(gf, ...)
    end
end

local wonAt = nil
local missionEvent = MissionEvent

function MissionEvent(e, onLoad, ...)
    local before = eState and eState[99]
    local r = missionEvent(e, onLoad, ...)
    -- (a loaded game replays its history with onLoad: not a new win)
    if e == 99 and not onLoad and before and before > 0 and eState[99] <= 0 and not wonAt then
        wonAt = rttr:GetGF()
        rttr:Log("coop victory: mission won at gf " .. wonAt .. " (" .. assists .. " reinforcements, escalation "
                 .. escalated .. ")")
        test:Finish()
    end
    return r
end

function onTestEnd(gf)
    local humans = {}
    for _, i in ipairs(coopHumans()) do
        local p = rttr:GetPlayer(i)
        local military = 0
        for _, b in ipairs({BLD_BARRACKS, BLD_GUARDHOUSE, BLD_WATCHTOWER, BLD_FORTRESS}) do
            military = military + p:GetNumBuildings(b)
        end
        humans[#humans + 1] = i .. ":" .. p:GetNumBuildings(BLD_HEADQUARTERS) .. "hq/" .. military .. "mil/"
                              .. p:GetStatisticsValue(STAT_MILITARY) .. "army (" .. (lastSteer[i] or "-") .. ")"
    end
    rttr:Log("coop victory: human tribes " .. table.concat(humans, " "))
    for i = 0, rttr:GetPlayerCount() - 1 do
        if not coopIsHuman(i) and not rttr:GetPlayer(i):IsClosed() and not rttr:GetPlayer(i):IsFree() then
            rttr:Log("coop victory: enemy " .. i .. " hq " .. rttr:GetPlayer(i):GetNumBuildings(BLD_HEADQUARTERS)
                     .. " army " .. rttr:GetPlayer(i):GetStatisticsValue(STAT_MILITARY))
        end
    end
    if eHist then
        local fired = {}
        for i = 1, eHist["n"] do
            fired[#fired + 1] = tostring(eHist[i])
        end
        rttr:Log("coop victory: events fired " .. table.concat(fired, " "))
    end
    assert(wonAt, "the mission was not won in " .. gf .. " frames")
end
