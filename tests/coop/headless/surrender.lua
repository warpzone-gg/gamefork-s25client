-- Copyright (C) 2026 s25coop contributors
--
-- SPDX-License-Identifier: GPL-2.0-or-later

-- Warpzone replay stats (B11d): player 2 gives up and loses its land at frame 300, so player 1 holds all the land
-- and wins. Runs in the map script, so a replay viewer sees the same defeat and victory.

function getRequiredLuaVersion()
    return 1
end

function onGameFrame(gf)
    if gf == 300 then
        rttr:GetPlayer(1):Surrender(true)
    end
end

function onTestEnd(gf)
    assert(rttr:GetPlayer(1):IsDefeated(), "player 2 did not give up")
    assert(not rttr:GetPlayer(0):IsDefeated(), "player 1 was defeated")
end
