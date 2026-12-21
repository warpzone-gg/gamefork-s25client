// Copyright (C) 2026 s25coop contributors
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "frontend/PlayerProfiles.h"
#include "s25util/colors.h"
#include <boost/test/unit_test.hpp>

using frontend::PlayerProfiles;

BOOST_AUTO_TEST_SUITE(PlayerProfilesTests)

BOOST_AUTO_TEST_CASE(NamesAreCleanAndUnique)
{
    BOOST_TEST(PlayerProfiles::CleanName("  Anna \t") == "Anna");
    BOOST_TEST(PlayerProfiles::CleanName("a\nb") == "a b");
    BOOST_TEST(PlayerProfiles::CleanName("   ").empty());
    // Characters, as the name field counts them, not bytes
    BOOST_TEST(PlayerProfiles::CleanName("ÄÄÄÄÄÄÄÄÄÄÄÄ") == "ÄÄÄÄÄÄÄÄÄÄÄÄ");
    BOOST_TEST(PlayerProfiles::CleanName("abcdefghij klmnopqrstuvwxyz") == "abcdefghij klmnopqrs");
    BOOST_TEST(PlayerProfiles::CleanName("abcdefghijklmnopqrs tuv") == "abcdefghijklmnopqrs"); // no trailing space

    PlayerProfiles profiles;
    BOOST_TEST_REQUIRE(profiles.add("Anna", PLAYER_COLORS[2], Nation::Vikings));
    BOOST_TEST(!profiles.add("Anna", PLAYER_COLORS[3], Nation::Romans));
    BOOST_TEST(!profiles.add("", PLAYER_COLORS[3], Nation::Romans));
    BOOST_TEST(!profiles.add(" Ida", PLAYER_COLORS[3], Nation::Romans)); // callers clean first
    BOOST_TEST_REQUIRE(profiles.add("Ida", PLAYER_COLORS[3], Nation::Romans));
    BOOST_TEST(!profiles.Rename("Ida", "Anna"));
    BOOST_TEST(profiles.Rename("Ida", "Ida H"));
    BOOST_TEST((profiles.IndexOf("Ida H") == 1u));
    BOOST_TEST(profiles.update("Anna", PLAYER_COLORS[5], Nation::Africans));
    BOOST_TEST(profiles.find("Anna")->color == PLAYER_COLORS[5]);
    BOOST_TEST((profiles.find("Anna")->nation == Nation::Africans));
    BOOST_TEST(profiles.remove("Anna"));
    BOOST_TEST(!profiles.find("Anna"));
    BOOST_TEST(profiles.size() == 1u);
}

BOOST_AUTO_TEST_CASE(AtMostSixteen)
{
    PlayerProfiles profiles;
    for(unsigned i = 0; i < PlayerProfiles::MaxProfiles; ++i)
        BOOST_TEST_REQUIRE(profiles.add("P" + std::to_string(i), PLAYER_COLORS[0], Nation::Romans));
    BOOST_TEST(!profiles.add("One more", PLAYER_COLORS[0], Nation::Romans));
}

BOOST_AUTO_TEST_CASE(SaveDataRoundTrip)
{
    PlayerProfiles profiles;
    BOOST_TEST_REQUIRE(profiles.add("Anna, the brave", PLAYER_COLORS[4], Nation::Japanese));
    BOOST_TEST_REQUIRE(profiles.add("Ida", PLAYER_COLORS[1], Nation::Babylonians));
    profiles.SetLastHost("Ida");
    profiles.SetLastHost("Nobody"); // not a profile: forgotten
    BOOST_TEST(profiles.GetLastHost().empty());
    profiles.SetLastHost("Ida");

    PlayerProfiles loaded;
    std::string lastHost;
    for(const auto& [key, value] : profiles.CreateSaveData())
    {
        if(key == "last_host")
            lastHost = value;
        else
            loaded.ReadSaveData(key, value);
    }
    loaded.SetLastHost(lastHost);
    BOOST_TEST_REQUIRE(loaded.size() == 2u);
    BOOST_TEST(loaded.get()[0].name == "Anna, the brave");
    BOOST_TEST(loaded.get()[0].color == PLAYER_COLORS[4]);
    BOOST_TEST((loaded.get()[0].nation == Nation::Japanese));
    BOOST_TEST(loaded.get()[1].name == "Ida");
    BOOST_TEST((loaded.get()[1].nation == Nation::Babylonians));
    BOOST_TEST(loaded.GetLastHost() == "Ida");

    // Damaged entries are skipped or repaired, never crash.
    PlayerProfiles damaged;
    damaged.ReadSaveData("01", "garbage");
    damaged.ReadSaveData("02", "zz,1,Bad colour");
    damaged.ReadSaveData("03", "123456,99,Odd values");
    damaged.ReadSaveData("04", "ff0000,1,   ");
    BOOST_TEST_REQUIRE(damaged.size() == 1u);
    BOOST_TEST(damaged.get()[0].name == "Odd values");
    BOOST_TEST(damaged.get()[0].color == PLAYER_COLORS[0]);
    BOOST_TEST((damaged.get()[0].nation == Nation::Romans));
}

BOOST_AUTO_TEST_SUITE_END()
