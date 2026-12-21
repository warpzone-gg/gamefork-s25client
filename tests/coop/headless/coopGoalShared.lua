-- Copyright (C) 2026 s25coop contributors
--
-- SPDX-License-Identifier: GPL-2.0-or-later

-- ROADMAP 13g: in a co-op variant (campaigns/<c>/coop/) every human tribe counts for the mission's goals. Loaded with
-- ai-battle --test-script next to roman/coop/MISS200.lua with slots 0 and 1 played: the arc taken by tribe 1 wins the
-- mission for everybody, while the same spot reported for a closed slot does nothing.

local step = 0

function onGameFrame(gf, ...)
    if gf == 50 and step == 0 then
        assert(coopIsHuman(0) and coopIsHuman(1), "the played tribes are not all human tribes")
        assert(not coopIsHuman(4), "a closed slot counts as a human tribe")
        -- Every human tribe got the mission's start goods (addPlayerRes ran for each)
        for i = 1, 1 do
            assert(rttr:GetPlayer(i):GetNumWares(GD_BEER) == rttr:GetPlayer(0):GetNumWares(GD_BEER),
                   "tribe " .. i .. " did not get the mission's start goods")
        end
        onOccupied(4, 14, 8)
        assert(eState[99] > 0, "a closed slot finished the mission")
        step = 1
    elseif gf == 60 and step == 1 then
        onOccupied(1, 14, 8)
        step = 2
    end
end

function onTestEnd(gf)
    assert(step == 2, "the test did not get through its steps")
    assert(eState[99] <= 0, "the arc taken by tribe 1 did not finish the mission")
end
