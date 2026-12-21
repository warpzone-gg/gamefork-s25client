// Copyright (C) 2005 - 2026 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "GameLobby.h"
#include "ILobbyClient.hpp"
#include "JoinPlayerInfo.h"
#include "RTTR_Version.h"
#include "Savegame.h"
#include "WindowManager.h"
#include "controls/ctrlButton.h"
#include "controls/ctrlCheck.h"
#include "controls/ctrlComboBox.h"
#include "controls/ctrlGroup.h"
#include "controls/ctrlList.h"
#include "controls/ctrlOptionGroup.h"
#include "controls/ctrlTextButton.h"
#include "coop/CoopLobby.h"
#include "desktops/dskGameLobby.h"
#include "desktops/dskLobby.h"
#include "desktops/dskSelectMap.h"
#include "network/CreateServerInfo.h"
#include "network/GameClient.h"
#include "network/GameMessages.h"
#include "uiHelper/uiHelpers.hpp"
#include "liblobby/LobbyServerInfo.h"
#include <rttr/test/LogAccessor.hpp>
#include <turtle/mock.hpp>
#include <boost/test/unit_test.hpp>
#include <algorithm>

//-V:MOCK_METHOD:813
//-V:MOCK_EXPECT:807

BOOST_AUTO_TEST_SUITE(UI)

MOCK_BASE_CLASS(MockLobbyClient, ILobbyClient)
{
    MOCK_METHOD(isLoggedIn, 0);
    MOCK_METHOD(addListener, 1);
    MOCK_METHOD(removeListener, 1);
    MOCK_METHOD(sendServerJoinRequest, 0);
    MOCK_METHOD(sendChat, 1);
};

BOOST_FIXTURE_TEST_CASE(LobbyChat, uiHelper::Fixture)
{
    rttr::test::LogAccessor logAcc;

    GameLobby gameLobby(false, true, 2);
    JoinPlayerInfo& player = gameLobby.getPlayer(0);
    player.ps = PlayerState::Occupied;
    player.name = "TestName";
    player.isHost = true;

    auto client = std::make_unique<MockLobbyClient>();
    mock::sequence s, s2;
    MOCK_EXPECT(client->isLoggedIn).at_least(1).in(s2).returns(true);
    MOCK_EXPECT(client->addListener).exactly(1).in(s);
    MOCK_EXPECT(client->removeListener).exactly(1).in(s);
    MOCK_EXPECT(client->sendServerJoinRequest).exactly(1).in(s2);
    MOCK_EXPECT(client->sendChat).exactly(1);

    // TODO: How to trigger through dskGameLobby?
    client->sendChat("");

    auto* desktop = WINDOWMANAGER.switchTo(std::make_unique<dskGameLobby>(
      ServerType::Lobby, std::shared_ptr<GameLobby>(&gameLobby, [](auto) {}), 0, std::move(client)));
    auto* ci = dynamic_cast<ClientInterface*>(desktop);
    auto* li = dynamic_cast<LobbyInterface*>(desktop);
    BOOST_TEST_REQUIRE((ci && li));
    std::vector<ctrlOptionGroup*> chatTab = desktop->getCtrls<ctrlOptionGroup>();
    BOOST_TEST_REQUIRE(chatTab.size() == 1u);
    std::vector<ctrlButton*> chatBts = chatTab.front()->getCtrls<ctrlButton>();
    BOOST_TEST_REQUIRE(chatBts.size() == 2u);

    WINDOWMANAGER.draw();

    // Send a chat message via lobby chat and game chat with either visible
    for(unsigned i = 0; i < 3; i++)
    {
        ci->CI_Chat(0, ChatDestination::All, "Test2");
        RTTR_REQUIRE_LOG_CONTAINS("<TestName>", false);
        li->LC_Chat("OtherPlayer", "Test");
        RTTR_REQUIRE_LOG_CONTAINS("<OtherPlayer>", false);
        desktop->msgOptionGroupChange(chatTab.front()->getID(), chatBts[i % 2]->getID());
    }
    // Free desktop etc to trigger mock verification
    WINDOWMANAGER.cleanUp();
}

BOOST_AUTO_TEST_CASE(CheckServerVersionValidity)
{
    LobbyServerInfo info;
    // Empty is invalid
    info.setVersion("");
    BOOST_TEST(!isServerVersionValid(info));
    // Exact match
    info.setVersion(rttr::version::getReadableVersion());
    BOOST_TEST(isServerVersionValid(info));
    // Build with same revision but on 30.07.2012
    info.setVersion("v20120730 - " + rttr::version::getShortRevision());
    BOOST_TEST(isServerVersionValid(info));
    // Build with same revision on a tag
    info.setVersion("v0.8.9 - " + rttr::version::getShortRevision());
    BOOST_TEST(isServerVersionValid(info));
    // Wrong revision (purposely non-hex char to avoid accidental match)
    info.setVersion("v0.8.9 - a1b2z3d");
    BOOST_TEST(!isServerVersionValid(info));
    rttr::test::LogAccessor logAcc;
    // Invalid format (can't get revision)
    info.setVersion("v20120730 " + rttr::version::getShortRevision());
    BOOST_TEST(!isServerVersionValid(info));
    RTTR_REQUIRE_LOG_CONTAINS("Can't get server revision", true);
}

namespace {
// s25coop: the co-player controls, found by what they say rather than by their (private) ids
// (find_if keeps every line covered: the coverage gate wants 100 % of a test file)
template<typename T>
T* findByTooltip(Window& wnd, const std::string& start)
{
    const std::vector<T*> ctrls = wnd.getCtrls<T>();
    const auto it =
      std::find_if(ctrls.begin(), ctrls.end(), [&start](T* ctrl) { return ctrl->getTooltip().rfind(start, 0) == 0; });
    return it == ctrls.end() ? nullptr : *it;
}
ctrlComboBox* findCoopCombo(Window& wnd)
{
    // The co-player combo is the only one left of the settings column
    const std::vector<ctrlComboBox*> combos = wnd.getCtrls<ctrlComboBox>();
    const auto it =
      std::find_if(combos.begin(), combos.end(), [](ctrlComboBox* combo) { return combo->getPos().x < 100; });
    return it == combos.end() ? nullptr : *it;
}
std::vector<std::string> comboItems(Window& wnd)
{
    ctrlComboBox* combo = findCoopCombo(wnd);
    BOOST_TEST_REQUIRE(combo);
    std::vector<std::string> result;
    result.reserve(combo->getNumItems());
    for(unsigned i = 0; i < combo->getNumItems(); i++)
        result.push_back(combo->getCtrl<ctrlList>(0)->getItemText(i));
    return result;
}
std::string rowName(Window& wnd, unsigned row)
{
    // Player rows are the groups, in order; the name is the first text control of each
    const auto groups = wnd.getCtrls<ctrlGroup>();
    BOOST_TEST_REQUIRE(row < groups.size());
    return groups[row]->getCtrls<ctrlBaseText>().front()->getText();
}
void setCoopMembers(bool allowed, std::vector<CoopMemberInfo> members)
{
    // As the server's broadcast would arrive
    GameMessage_Coop_Members msg(allowed, std::move(members));
    msg.run(&GAMECLIENT, 0);
}
} // namespace

BOOST_FIXTURE_TEST_CASE(CoopMembersHostView, uiHelper::Fixture)
{
    rttr::test::LogAccessor logAcc;
    GameLobby gameLobby(false, true, 3);
    gameLobby.getPlayer(0).ps = PlayerState::Occupied;
    gameLobby.getPlayer(0).name = "Ida";
    gameLobby.getPlayer(0).isHost = true;
    gameLobby.getPlayer(1).ps = PlayerState::Occupied;
    gameLobby.getPlayer(1).name = "Anna";

    auto* desktop = WINDOWMANAGER.switchTo(std::make_unique<dskGameLobby>(
      ServerType::Direct, std::shared_ptr<GameLobby>(&gameLobby, [](auto) {}), 0, nullptr));
    WINDOWMANAGER.draw();
    auto* allow = findByTooltip<ctrlCheck>(*desktop, "Others may join");
    auto* remove = findByTooltip<ctrlButton>(*desktop, "Send the chosen co-player away");
    BOOST_TEST_REQUIRE(allow);
    BOOST_TEST_REQUIRE(remove);
    BOOST_TEST(!allow->isChecked());
    BOOST_TEST(!allow->isReadOnly());
    BOOST_TEST(!remove->getEnabled());
    BOOST_TEST(comboItems(*desktop) == std::vector<std::string>{"Co-players are not allowed"});

    setCoopMembers(true, {{7, 0, "Max"}, {8, 1, "Lea"}, {9, 0, "Tom"}});
    // The row is rebuilt: find the controls again
    allow = findByTooltip<ctrlCheck>(*desktop, "Others may join");
    remove = findByTooltip<ctrlButton>(*desktop, "Send the chosen co-player away");
    BOOST_TEST_REQUIRE(remove);
    BOOST_TEST(allow->isChecked());
    BOOST_TEST(remove->getEnabled());
    BOOST_TEST(comboItems(*desktop)
               == (std::vector<std::string>{"Max (with Ida)", "Lea (with Anna)", "Tom (with Ida)"}));
    BOOST_TEST(rowName(*desktop, 0) == "Ida +2");
    BOOST_TEST(rowName(*desktop, 1) == "Anna +1");
    // Not connected: this only must not crash
    desktop->msgButtonClick(remove->getID());

    setCoopMembers(true, {});
    BOOST_TEST(comboItems(*desktop) == std::vector<std::string>{"No co-players yet"});
    BOOST_TEST(rowName(*desktop, 0) == "Ida");
    WINDOWMANAGER.cleanUp();
    setCoopMembers(false, {});
}

BOOST_FIXTURE_TEST_CASE(CoopMembersPlayerView, uiHelper::Fixture)
{
    rttr::test::LogAccessor logAcc;
    GameLobby gameLobby(false, false, 4);
    gameLobby.getPlayer(0).ps = PlayerState::Occupied;
    gameLobby.getPlayer(0).name = "Ida";
    gameLobby.getPlayer(0).isHost = true;
    gameLobby.getPlayer(1).ps = PlayerState::Occupied;
    gameLobby.getPlayer(1).name = "Me";
    gameLobby.getPlayer(2).ps = PlayerState::AI;
    gameLobby.getPlayer(2).name = "Computer";
    gameLobby.getPlayer(3).ps = PlayerState::Occupied;
    gameLobby.getPlayer(3).name = "Anna";

    auto* desktop = WINDOWMANAGER.switchTo(std::make_unique<dskGameLobby>(
      ServerType::Direct, std::shared_ptr<GameLobby>(&gameLobby, [](auto) {}), 1, nullptr));
    WINDOWMANAGER.draw();
    auto* allow = findByTooltip<ctrlCheck>(*desktop, "Others may join");
    BOOST_TEST_REQUIRE(allow);
    // Only the host decides
    BOOST_TEST(allow->isReadOnly());
    auto* join = findByTooltip<ctrlButton>(*desktop, "Give up your own slot");
    BOOST_TEST_REQUIRE(join);
    BOOST_TEST(!join->getEnabled());
    BOOST_TEST(comboItems(*desktop) == std::vector<std::string>{"Co-players are not allowed"});

    setCoopMembers(true, {});
    join = findByTooltip<ctrlButton>(*desktop, "Give up your own slot");
    BOOST_TEST(join->getEnabled());
    // Humans only, not ourselves, not the AI
    BOOST_TEST(comboItems(*desktop) == (std::vector<std::string>{"Play Ida's tribe", "Play Anna's tribe"}));
    // A choice survives the rebuild when some player changes, and the list follows who is human
    auto* coopCombo = findCoopCombo(*desktop);
    coopCombo->setSelection(1);
    gameLobby.getPlayer(2).ps = PlayerState::Occupied;
    gameLobby.getPlayer(2).name = "Lea";
    dynamic_cast<ClientInterface*>(desktop)->CI_PlayerDataChanged(2);
    BOOST_TEST(comboItems(*desktop)
               == (std::vector<std::string>{"Play Ida's tribe", "Play Lea's tribe", "Play Anna's tribe"}));
    BOOST_TEST(findCoopCombo(*desktop)->getSelection().value_or(99) == 2u);
    WINDOWMANAGER.cleanUp();
    setCoopMembers(false, {});
}

BOOST_FIXTURE_TEST_CASE(CampaignTogetherOnlyOverTheNetwork, uiHelper::Fixture)
{
    // s25coop: "Create game" offers hosting a campaign mission; single player has its own campaign menu
    auto* desktop =
      WINDOWMANAGER.switchTo(std::make_unique<dskSelectMap>(CreateServerInfo(ServerType::Direct, 3665, "Test")));
    WINDOWMANAGER.draw();
    BOOST_TEST(findByTooltip<ctrlButton>(*desktop, "Play a campaign mission together"));
    desktop = WINDOWMANAGER.switchTo(std::make_unique<dskSelectMap>(CreateServerInfo(ServerType::Local, 3665, "Test")));
    WINDOWMANAGER.draw();
    BOOST_TEST(!findByTooltip<ctrlButton>(*desktop, "Play a campaign mission together"));
    WINDOWMANAGER.cleanUp();
}

BOOST_AUTO_TEST_CASE(CoopLobbyHelpers)
{
    GameLobby gameLobby(false, true, 3);
    gameLobby.getPlayer(0).ps = PlayerState::Occupied;
    gameLobby.getPlayer(0).name = "Ida";
    gameLobby.getPlayer(1).ps = PlayerState::Free;
    gameLobby.getPlayer(2).ps = PlayerState::Occupied;
    const std::vector<CoopMemberInfo> members{{1, 0, "Max"}, {2, 0, "Tom"}, {3, 200, "Bad"}};
    BOOST_TEST(coop::lobby::countMembers(members, 0) == 2u);
    BOOST_TEST(coop::lobby::countMembers(members, 2) == 0u);
    BOOST_TEST(coop::lobby::playerRowName("Ida", members, 0) == "Ida +2");
    BOOST_TEST(coop::lobby::playerRowName("Lea", members, 2) == "Lea");
    BOOST_TEST(coop::lobby::leaderCandidates(gameLobby, 0) == std::vector<unsigned>{2});
    BOOST_TEST(coop::lobby::leaderCandidates(gameLobby, 1) == (std::vector<unsigned>{0, 2}));
    BOOST_TEST(coop::lobby::memberLabel(gameLobby, members[0]) == "Max (with Ida)");
    // A leader the lobby does not know (yet): just the name
    BOOST_TEST(coop::lobby::memberLabel(gameLobby, members[2]) == "Bad");

    Savegame save;
    BasePlayerInfo human, ai, locked;
    human.ps = PlayerState::Occupied;
    ai.ps = PlayerState::AI;
    locked.ps = PlayerState::Locked;
    save.addPlayer(human);
    save.addPlayer(ai);
    save.addPlayer(locked);
    BOOST_TEST(coop::lobby::isSingleHumanSave(save));
    save.addPlayer(human);
    BOOST_TEST(!coop::lobby::isSingleHumanSave(save));
}

BOOST_AUTO_TEST_SUITE_END()
