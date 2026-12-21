// Copyright (C) 2026 s25coop contributors
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "world/CoopSlots.h"
#include "gameData/MaxPlayers.h"
#include "rttr/test/TmpFolder.hpp"
#include <boost/nowide/fstream.hpp>
#include <boost/test/unit_test.hpp>
#include <string>

namespace {
std::vector<coop::StartPosition> read(const rttr::test::TmpFolder& dir, const std::string& script)
{
    const auto file = dir.get() / "mission.lua";
    boost::nowide::ofstream(file) << script;
    return coop::ReadExtraStartPositions(file);
}
} // namespace

BOOST_AUTO_TEST_SUITE(CoopSlotsTests)

// ROADMAP 13g: the table is read as text, a literal of integers at the start of a line
BOOST_AUTO_TEST_CASE(ExtraStartPositionsAreALiteralTable)
{
    rttr::test::TmpFolder dir;
    const auto two = read(dir, "-- mission\ncoopStartPositions = {\n  {x = 20, y = 30},\n  { x=40 , y= 12 , },\n}\n"
                               "function onStart() error('never run') end\n");
    BOOST_TEST_REQUIRE(two.size() == 2u);
    BOOST_TEST((two[0].pt == MapPoint(20, 30)));
    BOOST_TEST(!two[0].slot);
    BOOST_TEST((two[1].pt == MapPoint(40, 12)));
    // A map slot of its own
    const auto slotted = read(dir, "coopStartPositions = {{x = 5, y = 6, slot = 2}, {x = 7, y = 8}}");
    BOOST_TEST_REQUIRE(slotted.size() == 2u);
    BOOST_TEST((slotted[0].slot == 2u));
    BOOST_TEST(!slotted[1].slot);
    // Commented out, computed, or absent: none
    BOOST_TEST(read(dir, "-- coopStartPositions = {{x = 1, y = 2}}\n").empty());
    BOOST_TEST(read(dir, "coopStartPositions = {{x = math.random(9), y = 2}}\n").empty());
    BOOST_TEST(read(dir, "function getRequiredLuaVersion() return 1 end\n").empty());
    // Stops at the first entry it cannot read; too large a number ends it too
    BOOST_TEST(read(dir, "coopStartPositions = {{x = 1, y = 2}, {x = -3, y = 4}, {x = 5, y = 6}}").size() == 1u);
    BOOST_TEST(read(dir, "coopStartPositions = {{x = 99999, y = 2}}").empty());
    BOOST_TEST(coop::ReadExtraStartPositions(dir.get() / "missing.lua").empty());
    // Slots: header + extras, at most MAX_PLAYERS
    boost::nowide::ofstream(dir.get() / "many.lua")
      << "coopStartPositions = {{x=1,y=1},{x=2,y=2},{x=3,y=3},{x=4,y=4},{x=5,y=5},{x=6,y=6},{x=7,y=7},{x=8,y=8},{x=9,y=9}}";
    BOOST_TEST(coop::NumPlayersWithExtras(3, dir.get() / "many.lua") == MAX_PLAYERS);
    BOOST_TEST(coop::NumPlayersWithExtras(3, dir.get() / "missing.lua") == 3u);
    // Positions for map slots add none
    boost::nowide::ofstream(dir.get() / "slots.lua") << "coopStartPositions = {{x=1,y=1,slot=1},{x=2,y=2}}";
    BOOST_TEST(coop::NumPlayersWithExtras(3, dir.get() / "slots.lua") == 4u);
}

BOOST_AUTO_TEST_SUITE_END()
