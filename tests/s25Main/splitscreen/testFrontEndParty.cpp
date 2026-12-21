// Copyright (C) 2026 s25coop contributors
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "DeckLayoutCheck.h"
#include "Game.h"
#include "GameLobby.h"
#include "GlobalGameSettings.h"
#include "JoinPlayerInfo.h"
#include "Loader.h"
#include "LocalGameFixture.h"
#include "MenuPadFixture.h"
#include "PadFixture.h"
#include "controls/ctrlLobbyPlayerCard.h"
#include "controls/ctrlText.h"
#include "controls/ctrlTextButton.h"
#include "desktops/dskFrontEndCampaigns.h"
#include "desktops/dskFrontEndConnect.h"
#include "desktops/dskFrontEndHost.h"
#include "desktops/dskFrontEndInternet.h"
#include "desktops/dskFrontEndLan.h"
#include "desktops/dskFrontEndLoad.h"
#include "desktops/dskFrontEndMaps.h"
#include "desktops/dskFrontEndMissions.h"
#include "desktops/dskFrontEndOnline.h"
#include "desktops/dskFrontEndOptions.h"
#include "desktops/dskGameLoader.h"
#include "desktops/dskHome.h"
#include "desktops/dskParty.h"
#include "desktops/dskTitle.h"
#include "driver/KeyEvent.h"
#include "driver/MouseCoords.h"
#include "frontend/MenuRoutes.h"
#include "ingameWindows/iwAddons.h"
#include "ingameWindows/iwConnecting.h"
#include "ingameWindows/iwControllerKeyboard.h"
#include "ingameWindows/iwMsgbox.h"
#include "postSystem/PostBox.h"
#include "postSystem/PostManager.h"
#include "rttr/test/Fixture.hpp"
#include "rttr/test/ConfigOverride.hpp"
#include "warpzone/Accounts.h"
#include <boost/filesystem/fstream.hpp>
#include "rttr/test/LocaleResetter.hpp"
#include "rttr/test/TmpFolder.hpp"
#include "rttr/test/random.hpp"
#include "s25util/Socket.h"
#include <boost/nowide/fstream.hpp>
#include <boost/test/unit_test.hpp>
#include <chrono>
#include <thread>
#include <memory>

// The full-screen party page (F7b) for campaign starts from the new menus, through the real title join,
// mission page, local server and client.

namespace {
constexpr PadDeviceId pad = 71;

[[noreturn]] void cleanupProbe()
{
    throw std::runtime_error("deliberate party-page cleanup probe");
}

struct PartyFixture : rttr::test::LocalGameFixture, rttr::test::MenuPadFixture
{
    rttr::test::TmpFolder data;
    rttr::test::ConfigOverride userOverride{"USERDATA", data / "user"};
    const boost::filesystem::path originalWorld = RTTRCONFIG.expandPath(s25::folders::gamedata) / "world";
    rttr::test::ConfigOverride rttrOverride{"RTTR", data / "rttr"};
    const CampaignSettings savedCampaigns = SETTINGS.campaigns;
    const frontend::PlayerProfiles savedProfiles = SETTINGS.profiles;
    const uint16_t savedPort = SETTINGS.server.localPort;
    const frontend::MenuStyle savedStyle = frontend::GetMenuStyle();

    PartyFixture()
    {
        const auto world = RTTRCONFIG.expandPath(s25::folders::gamedata) / "world";
        boost::filesystem::create_directories(world);
        for(boost::filesystem::directory_iterator it(originalWorld), end; it != end; ++it)
            boost::filesystem::copy_file(it->path(), world / it->path().filename());
        const auto folder = RTTRCONFIG.expandPath(s25::folders::campaignsUser) / "Party";
        boost::filesystem::create_directories(folder);
        boost::filesystem::copy_file(rttr::test::rttrBaseDir / "tests" / "testData" / "maps" / "LuaFunctions.SWD",
                                     folder / "Mission1.SWD");
        boost::nowide::ofstream(folder / "Mission1.lua")
          << "function getRequiredLuaVersion() return 1 end\nfunction onStart(first) rttr:SetMissionGoal(0,'M1') end\n";
        boost::nowide::ofstream(folder / "campaign.lua")
          << "function getRequiredLuaVersion() return 1 end\ncampaign={uid='f7b-party',version=1,author='A',"
             "name='Party',shortDescription='Coop',longDescription='D',maxHumanPlayers=1,difficulty='easy',"
             "chaptersEnabled={0},maps={'Mission1.SWD'}}\n";
        boost::filesystem::create_directories(RTTRCONFIG.expandPath(s25::folders::mapsPlayed));
        boost::filesystem::create_directories(RTTRCONFIG.expandPath(s25::folders::replays));
    }

    void frame() override
    {
        video.tickCount_ += frameMs;
        pump();
        WINDOWMANAGER.draw();
    }
    template<class F>
    bool until(const F& done)
    {
        for(unsigned i = 0; i < 20000 && !done(); ++i)
        {
            frame();
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        return done();
    }
    void focus(unsigned slot, PadDeviceId device, unsigned id)
    {
        for(unsigned i = 0; i < 20 && focusedId(slot) != id; ++i)
            press(device, focusedId(slot) < id ? PadButton::RightShoulder : PadButton::LeftShoulder);
        BOOST_TEST_REQUIRE(focusedId(slot) == id);
    }
    void clickAt(const DrawPoint& pos)
    {
        MouseCoords mouse(pos);
        WINDOWMANAGER.msgMouseMove(mouse);
        mouse.ldown = true;
        WINDOWMANAGER.msgLeftDown(mouse);
        mouse.ldown = false;
        WINDOWMANAGER.msgLeftUp(mouse);
        frame();
    }
    void click(const Window& control) { clickAt(control.getDrawPos() + Position(control.getSize() / 2u)); }
    static iwMsgbox* question() { return dynamic_cast<iwMsgbox*>(WINDOWMANAGER.getTopMostWindow()); }
    static dskParty& party()
    {
        auto* page = desktopAs<dskParty>();
        BOOST_TEST_REQUIRE(page);
        return *page;
    }
    static const ctrlLobbyPlayerCard& card(unsigned seat)
    {
        const auto* card = party().getCtrl<ctrlLobbyPlayerCard>(dskParty::ID_Seat + seat);
        BOOST_TEST_REQUIRE(card);
        return *card;
    }

    /// `count` controllers join on the title page, then the first starts the campaign's mission.
    void open(unsigned count)
    {
        WINDOWMANAGER.switchTo(dskTitle::create());
        frame();
        for(unsigned i = 0; i < count; ++i)
        {
            connect(pad + i);
            press(pad + i, PadButton::A);
        }
        BOOST_TEST_REQUIRE(padInput().GetParty().Members().size() == count);
        press(pad, PadButton::A);
        BOOST_TEST_REQUIRE(desktopAs<dskHome>());
        // The first attempt meets a busy port, so the retry below is exercised and not only a fallback.
        Socket occupied;
        BOOST_TEST_REQUIRE(occupied.create(AF_INET6));
        const int disabled = 0;
        BOOST_TEST_REQUIRE(occupied.setSockOpt(SO_REUSEADDR, &disabled, sizeof(disabled), SOL_SOCKET));
        BOOST_TEST_REQUIRE(occupied.setSockOpt(IPV6_V6ONLY, &disabled, sizeof(disabled), IPPROTO_IPV6));
#ifdef _WIN32
        const int exclusive = 1;
        BOOST_TEST_REQUIRE(occupied.setSockOpt(SO_EXCLUSIVEADDRUSE, &exclusive, sizeof(exclusive), SOL_SOCKET));
#endif
        BOOST_TEST_REQUIRE(occupied.bind(0, true));
        BOOST_TEST_REQUIRE(listen(occupied.getSocket(), 1) == 0);
        address_t address{};
        socklen_t length = sizeof(address);
        BOOST_TEST_REQUIRE(getsockname(occupied.getSocket(), &address.sa, &length) == 0);
        bool ready = false;
        for(unsigned attempt = 0; attempt < 10 && !ready; ++attempt)
        {
            SETTINGS.server.localPort = attempt == 0 ? ntohs(address.sa_in6.sin6_port) :
                                                       static_cast<uint16_t>(rttr::test::randomValue(1024, 49151));
            focus(0, pad, dskHome::ID_Campaigns);
            press(pad, PadButton::A);
            BOOST_TEST_REQUIRE(desktopAs<dskFrontEndCampaigns>());
            press(pad, PadButton::A);
            BOOST_TEST_REQUIRE(desktopAs<dskFrontEndMissions>());
            tap(pad, PadButton::A);
            tap(pad, PadButton::A);
            frame();
            ready = until([] { return desktopAs<dskParty>() || question(); }) && desktopAs<dskParty>();
            if(attempt == 0)
                BOOST_TEST_REQUIRE(!ready);
            if(!ready)
            {
                occupied.close();
                GAMECLIENT.stop();
                GAMESERVER.stop();
                GAMECLIENT.setInterface(&ci());
                WINDOWMANAGER.switchTo(dskHome::create());
                frame();
            } // LCOV_EXCL_STOP
        }
        BOOST_TEST_REQUIRE(ready);
        BOOST_TEST_REQUIRE(until([count] { return GAMECLIENT.GetSharedLocalViews() == count - 1; }));
    }
    /// `count` controllers join on the title page, then the first starts an ordinary three-tribe map through
    /// Maps & scenarios.
    void openMap(unsigned count)
    {
        const auto maps = RTTRCONFIG.expandPath(s25::folders::mapsOwn);
        boost::filesystem::create_directories(maps);
        boost::filesystem::copy_file(rttr::test::rttrBaseDir / "tests" / "testData" / "maps" / "LuaFunctions.SWD",
                                     maps / "Three.SWD");
        WINDOWMANAGER.switchTo(dskTitle::create());
        frame();
        for(unsigned i = 0; i < count; ++i)
        {
            connect(pad + i);
            press(pad + i, PadButton::A);
        }
        BOOST_TEST_REQUIRE(padInput().GetParty().Members().size() == count);
        press(pad, PadButton::A);
        BOOST_TEST_REQUIRE(desktopAs<dskHome>());
        bool ready = false;
        for(unsigned attempt = 0; attempt < 10 && !ready; ++attempt)
        {
            SETTINGS.server.localPort = static_cast<uint16_t>(rttr::test::randomValue(1024, 49151));
            focus(0, pad, dskHome::ID_Maps);
            press(pad, PadButton::A);
            auto* maps = desktopAs<dskFrontEndMaps>();
            BOOST_TEST_REQUIRE(maps);
            BOOST_TEST_REQUIRE(maps->GetSelectedPath().filename() == "Three.SWD");
            click(*maps->getCtrl<Window>(dskFrontEndMaps::ID_Continue));
            ready = until([] { return desktopAs<dskParty>() || question(); }) && desktopAs<dskParty>();
            if(!ready)
            { // LCOV_EXCL_START only taken when the random port was busy
                GAMECLIENT.stop();
                GAMESERVER.stop();
                GAMECLIENT.setInterface(&ci());
                WINDOWMANAGER.switchTo(dskHome::create());
                frame();
            } // LCOV_EXCL_STOP
        }
        BOOST_TEST_REQUIRE(ready);
        BOOST_TEST_REQUIRE(GAMECLIENT.getGameLobby()->getNumPlayers() == 3u);
    }
    /// The seats on own tribes are confirmed by the server: each guest's slot is its idle placeholder AI.
    static bool ownTribesConfirmed(unsigned guests)
    {
        const auto& ids = GAMECLIENT.GetAdditionalLocalPlayers();
        return ids.size() == guests && std::all_of(ids.begin(), ids.end(), [](const uint8_t id) {
                   const auto& player = GAMECLIENT.getGameLobby()->getPlayer(id);
                   return player.ps == PlayerState::AI && player.aiInfo.type == AI::Type::Dummy;
               });
    }
    static const GlobalGameSettings& rules() { return party().GetRules(); }
    unsigned ruleFocus() const
    {
        const unsigned id = focusedId(0);
        BOOST_TEST_REQUIRE(id >= dskParty::ID_Rule);
        BOOST_TEST_REQUIRE(id <= dskParty::ID_RuleLast);
        return id - dskParty::ID_Rule;
    }
    /// Walk the drawer with the D-pad to `rule`.
    void focusRule(dskParty::Rule rule)
    {
        const auto target = static_cast<unsigned>(rule);
        for(unsigned i = 0; i < 12 && ruleFocus() != target; ++i)
            press(pad, ruleFocus() < target ? PadButton::DpadDown : PadButton::DpadUp);
        BOOST_TEST_REQUIRE(ruleFocus() == target);
    }
    void openRules()
    {
        focus(0, pad, dskParty::ID_Rules);
        press(pad, PadButton::A);
        BOOST_TEST_REQUIRE(party().IsRulesOpen());
    }
    /// The real start: loading and the game, with only the original-resource loading bypassed.
    void startedWith(unsigned views)
    {
        BOOST_TEST_REQUIRE(until([] { return GAMECLIENT.getState() == ClientState::Loading; }));
        BOOST_TEST_REQUIRE(ci().game);
        const auto view = std::make_unique<rttr::test::TestableGameInterface>(ci().game, GAMECLIENT.getNWFInfo(),
                                                                              GAMECLIENT.getPlayerId(), false);
        GAMECLIENT.gameLoaded();
        BOOST_TEST_REQUIRE(until([] { return GAMECLIENT.getState() == ClientState::Game; }));
        GAMECLIENT.onGameStart();
        BOOST_TEST(ci().game->world_.getPostMgr().getPostBox(0)->getCurrentMissionGoal() == "M1");
        BOOST_TEST_REQUIRE(view->GetNumViews() == views);
        for(unsigned i = 0; i < views; ++i)
            BOOST_TEST(view->GetPlayerView(i).getPlayerId() == GAMECLIENT.getPlayerId());
        GAMECLIENT.setInterface(&ci());
        const unsigned gf = GAMECLIENT.getGFNumber() + 12;
        BOOST_TEST_REQUIRE(until([gf] { return GAMECLIENT.getGFNumber() >= gf; }));
        BOOST_TEST(ci().numErrors == 0u);
        BOOST_TEST(ci().numAsync == 0u);
    }
    void cleanup()
    {
        GAMECLIENT.stop();
        GAMESERVER.stop();
        GAMECLIENT.setInterface(&ci());
        WINDOWMANAGER.switchTo(std::make_unique<Desktop>(nullptr));
        frame();
        SETTINGS.campaigns = savedCampaigns;
        SETTINGS.profiles = savedProfiles;
        SETTINGS.server.localPort = savedPort;
        frontend::SetMenuStyle(savedStyle);
        dskHome::ForgetLastChoice();
        padInput().reset();
        video.padEvents_.clear();
        BOOST_TEST((SETTINGS.campaigns.createSaveData() == savedCampaigns.createSaveData()));
        BOOST_TEST(SETTINGS.server.localPort == savedPort);
        BOOST_TEST((frontend::GetMenuStyle() == savedStyle));
    }
    template<class F>
    void checked(const F& body)
    {
        try
        {
            body();
        } catch(...)
        {
            cleanup();
            throw;
        }
        cleanup();
    }
};
} // namespace

BOOST_AUTO_TEST_SUITE(FrontEndPartyTests)

BOOST_FIXTURE_TEST_CASE(JoinedControllersSitTogetherAndTheHostStarts, PartyFixture)
{
    checked([&] {
        open(2);
        auto& page = party();
        BOOST_TEST(dskParty::IsFor(ServerType::Local));
        BOOST_TEST(dskParty::IsFor(ServerType::LAN)); // F7e: network campaigns get it too
        BOOST_TEST(page.GetSeats().IsTogether());
        BOOST_TEST_REQUIRE(page.GetSeats().size() == MAX_LOCAL_SEATS);
        BOOST_TEST(page.GetSeats().NumTaken() == 2u);
        BOOST_TEST(GAMECLIENT.GetAdditionalLocalPlayers().empty());
        BOOST_TEST(router().GetSlot(pad) == 0u);
        BOOST_TEST(router().GetSlot(pad + 1) == 1u);
        BOOST_TEST(card(0).IsJoined());
        BOOST_TEST(card(1).IsJoined());
        BOOST_TEST(!card(2).IsJoined());
        BOOST_TEST(card(2).getText() == "Player 3: press A to join");
        // A guest's card starts on its own seat, and its D-pad never leaves the cards for Start.
        BOOST_TEST(focusedId(1) == dskParty::ID_Seat + 1);
        pressN(pad + 1, PadButton::DpadDown, 6);
        BOOST_TEST(focusedId(1) == dskParty::ID_Seat + 1);
        // The guest cannot start the game for everybody.
        press(pad + 1, PadButton::Start);
        for(unsigned i = 0; i < 40; ++i)
            frame();
        BOOST_TEST((GAMECLIENT.getState() == ClientState::Config));
        BOOST_TEST_REQUIRE(desktopAs<dskParty>() == &page);

        // A third controller first only looks: without a seat, its B neither leaves nor asks to.
        connect(pad + 2);
        press(pad + 2, PadButton::DpadRight);
        BOOST_TEST_REQUIRE(router().GetSlot(pad + 2) == 2u);
        BOOST_TEST(page.GetSeats().NumTaken() == 2u);
        press(pad + 2, PadButton::B);
        BOOST_TEST(question() == nullptr);
        BOOST_TEST_REQUIRE(desktopAs<dskParty>() == &page);
        // It joins on a free seat with A and stands up again with B.
        BOOST_TEST_REQUIRE(focusedId(2) >= dskParty::ID_Seat + 2);
        BOOST_TEST_REQUIRE(focusedId(2) <= dskParty::ID_SeatLast);
        press(pad + 2, PadButton::A);
        BOOST_TEST(page.GetSeats().NumTaken() == 3u);
        BOOST_TEST(GAMECLIENT.GetSharedLocalViews() == 2u);
        BOOST_TEST(card(2).IsJoined());
        BOOST_TEST(card(2).GetCursorColor().has_value());
        press(pad + 2, PadButton::B);
        BOOST_TEST(page.GetSeats().NumTaken() == 2u);
        BOOST_TEST(GAMECLIENT.GetSharedLocalViews() == 1u);
        BOOST_TEST(!card(2).IsJoined());
        BOOST_TEST(question() == nullptr);

        GAMECLIENT.setInterface(&ci());
        press(pad, PadButton::Start);
        startedWith(2);
    });
}

BOOST_FIXTURE_TEST_CASE(UnpluggedGuestFreesItsSeat, PartyFixture)
{
    checked([&] {
        open(3);
        BOOST_TEST(party().GetSeats().NumTaken() == 3u);
        disconnect(pad + 2);
        frame();
        frame();
        BOOST_TEST(party().GetSeats().NumTaken() == 2u);
        BOOST_TEST(GAMECLIENT.GetSharedLocalViews() == 1u);
        GAMECLIENT.setInterface(&ci());
        click(*party().getCtrl<Window>(dskParty::ID_Start));
        startedWith(2);
    });
}

BOOST_FIXTURE_TEST_CASE(SeatsFreezeOnceStartIsAcceptedAndThePageHandsOverToTheLoader, PartyFixture)
{
    checked([&] {
        open(2);
        auto& page = party();
        connect(pad + 2);
        press(pad + 2, PadButton::DpadRight);
        BOOST_TEST_REQUIRE(router().GetSlot(pad + 2) == 2u);
        // Start and a newcomer's A in the same input batch: the seats Start validated are the ones that load.
        tap(pad, PadButton::Start);
        tap(pad + 2, PadButton::A);
        frame();
        BOOST_TEST(page.GetSeats().NumTaken() == 2u);
        BOOST_TEST(GAMECLIENT.GetSharedLocalViews() == 1u);
        // The page's own client interface switches to the loader (no test interface installed here).
        BOOST_TEST_REQUIRE(until([] { return desktopAs<dskGameLoader>() != nullptr; }));
        BOOST_TEST(GAMECLIENT.GetSharedLocalViews() == 1u);
    });
}

BOOST_FIXTURE_TEST_CASE(HostCardChangesTheSharedTribeOnlyThroughTheServer, PartyFixture)
{
    checked([&] {
        open(2);
        const unsigned before = GAMECLIENT.getGameLobby()->getPlayer(GAMECLIENT.getPlayerId()).color;
        BOOST_TEST(focusedId(0) == dskParty::ID_Start);
        focus(0, pad, dskParty::ID_Seat);
        BOOST_TEST(card(0).GetModel().GetLockReason().empty());
        press(pad, PadButton::DpadRight);
        BOOST_TEST_REQUIRE(
          until([before] { return GAMECLIENT.getGameLobby()->getPlayer(GAMECLIENT.getPlayerId()).color != before; }));
        frame();
        BOOST_TEST(card(0).GetModel().GetSnapshot().values.color
                   == GAMECLIENT.getGameLobby()->getPlayer(GAMECLIENT.getPlayerId()).color);
        // The guest's card shows the same tribe, and its rows are the host's to choose.
        BOOST_TEST(card(1).GetModel().GetSnapshot().values.color == card(0).GetModel().GetSnapshot().values.color);
        BOOST_TEST(card(1).GetModel().GetLockReason() == "Shared tribe: host chooses");
        const unsigned after = card(1).GetModel().GetSnapshot().values.color;
        press(pad + 1, PadButton::DpadRight);
        for(unsigned i = 0; i < 20; ++i)
            frame();
        BOOST_TEST(GAMECLIENT.getGameLobby()->getPlayer(GAMECLIENT.getPlayerId()).color == after);
        // The seat mode is fixed: a campaign has one human tribe.
        pressN(pad, PadButton::DpadDown, 3);
        BOOST_TEST((card(0).GetModel().GetRow() == LobbyPlayerCardModel::Row::SharedTribe));
        BOOST_TEST(card(0).GetModel().GetLockReason() == "One tribe required");
        // Below it the player's profile, then Start.
        press(pad, PadButton::DpadDown);
        BOOST_TEST((card(0).GetModel().GetRow() == LobbyPlayerCardModel::Row::Profile));
        press(pad, PadButton::DpadDown);
        BOOST_TEST(focusedId(0) == dskParty::ID_Start);
    });
}

BOOST_FIXTURE_TEST_CASE(LeavingAsksFirstAndReturnsHome, PartyFixture)
{
    checked([&] {
        open(1);
        BOOST_TEST(party().GetSeats().NumTaken() == 1u);
        // Escape asks; "No" keeps the game.
        WINDOWMANAGER.msgKeyDown(KeyEvent(KeyType::Escape));
        frame();
        BOOST_TEST_REQUIRE(question());
        press(pad, PadButton::A); // focus starts on "No"
        BOOST_TEST(question() == nullptr);
        BOOST_TEST(desktopAs<dskParty>());
        BOOST_TEST((GAMECLIENT.getState() == ClientState::Config));
        // B asks again. A guest's controller cannot answer the host's question.
        connect(pad + 1);
        press(pad + 1, PadButton::A); // the first press only picks the controller up
        press(pad + 1, PadButton::A);
        BOOST_TEST_REQUIRE(party().GetSeats().NumTaken() == 2u);
        press(pad, PadButton::B);
        auto* box = question();
        BOOST_TEST_REQUIRE(box);
        press(pad + 1, PadButton::A);
        press(pad + 1, PadButton::DpadLeft);
        press(pad + 1, PadButton::A);
        BOOST_TEST(question() == box);
        BOOST_TEST((GAMECLIENT.getState() == ClientState::Config));
        // "Yes" stops the hosted game and goes home.
        click(*box->getCtrl<Window>(2)); // Yes
        BOOST_TEST_REQUIRE(until([] { return desktopAs<dskHome>() != nullptr; }));
        BOOST_TEST((GAMECLIENT.getState() == ClientState::Stopped));
    });
}

BOOST_FIXTURE_TEST_CASE(PartyPageIsForEveryLocalHostOfTheNewMenus, PartyFixture)
{
    checked([&] {
        open(1);
        BOOST_TEST(dskParty::IsFor(ServerType::Local));
        BOOST_TEST(dskParty::IsFor(ServerType::LAN)); // F7e: network campaigns get it too
        // A campaign has no rules to choose: the mission script owns them.
        BOOST_TEST(!party().HasRules());
        BOOST_TEST(party().getCtrl<Window>(dskParty::ID_Rules) == nullptr);
        frontend::SetMenuStyle(frontend::MenuStyle::Classic);
        BOOST_TEST(!dskParty::IsFor(ServerType::Local));
        frontend::SetMenuStyle(frontend::MenuStyle::FrontEnd);
        // Ordinary maps (F7c) open it too.
        GAMECLIENT.SetHostingCampaign(false);
        BOOST_TEST(dskParty::IsFor(ServerType::Local));
        GAMECLIENT.SetHostingCampaign(true);
    });
}

BOOST_FIXTURE_TEST_CASE(OrdinaryMapSeatsEveryoneOnOwnTribesAndTheHostSwitchesToOneTribe, PartyFixture)
{
    checked([&] {
        openMap(2);
        auto& page = party();
        BOOST_TEST(page.HasRules());
        BOOST_TEST(!page.GetSeats().IsTogether());
        BOOST_TEST_REQUIRE(page.GetSeats().size() == 3u);
        BOOST_TEST(page.GetSeats().NumTaken() == 2u);
        BOOST_TEST(page.getCtrl<ctrlText>(dskParty::ID_Mode)->getText() == "Everyone plays a tribe of their own.");
        BOOST_TEST_REQUIRE(until([] { return ownTribesConfirmed(1); }));
        const unsigned guestTribe = GAMECLIENT.GetAdditionalLocalPlayers().front();
        BOOST_TEST(guestTribe == page.GetSeats()[1].playerId);
        BOOST_TEST(GAMECLIENT.GetSharedLocalViews() == 0u);
        frame();
        // The guest chooses its own tribe's colour; the host's stays.
        const auto* lobby = GAMECLIENT.getGameLobby().get();
        const unsigned hostColor = lobby->getPlayer(GAMECLIENT.getPlayerId()).color;
        const unsigned guestColor = lobby->getPlayer(guestTribe).color;
        BOOST_TEST(card(1).GetModel().GetLockReason().empty());
        press(pad + 1, PadButton::DpadRight);
        BOOST_TEST_REQUIRE(until([&] { return lobby->getPlayer(guestTribe).color != guestColor; }));
        BOOST_TEST(lobby->getPlayer(GAMECLIENT.getPlayerId()).color == hostColor);
        // Only the host chooses the seat mode.
        pressN(pad + 1, PadButton::DpadDown, 3);
        BOOST_TEST(card(1).GetModel().GetLockReason() == "Host chooses seat mode");
        press(pad + 1, PadButton::DpadRight);
        BOOST_TEST(!page.GetSeats().IsTogether());

        // The host's card: Tribes row, D-pad right = one tribe together. The guest keeps its seat.
        focus(0, pad, dskParty::ID_Seat);
        pressN(pad, PadButton::DpadDown, 3);
        BOOST_TEST_REQUIRE((card(0).GetModel().GetRow() == LobbyPlayerCardModel::Row::SharedTribe));
        BOOST_TEST(card(0).GetModel().GetLockReason().empty());
        press(pad, PadButton::DpadRight);
        BOOST_TEST_REQUIRE(desktopAs<dskParty>() == &page);
        BOOST_TEST(page.GetSeats().IsTogether());
        BOOST_TEST(page.GetSeats().size() == MAX_LOCAL_SEATS);
        BOOST_TEST(page.GetSeats().NumTaken() == 2u);
        BOOST_TEST(GAMECLIENT.GetSharedLocalViews() == 1u);
        BOOST_TEST(GAMECLIENT.GetAdditionalLocalPlayers().empty());
        BOOST_TEST(router().GetSlot(pad + 1) == 1u);
        BOOST_TEST(page.getCtrl<ctrlText>(dskParty::ID_Mode)->getText() == "Everyone plays one tribe together.");
        BOOST_TEST((card(0).GetModel().GetRow() == LobbyPlayerCardModel::Row::SharedTribe));
        // The guest's former slot is a computer player again, as before it sat down.
        BOOST_TEST_REQUIRE(until([&] {
            const auto& player = lobby->getPlayer(guestTribe);
            return player.ps == PlayerState::AI && player.aiInfo.type == AI::Type::Default;
        }));
        // And back: own tribes again, the guest on a tribe of its own.
        press(pad, PadButton::DpadLeft);
        BOOST_TEST(!page.GetSeats().IsTogether());
        BOOST_TEST(page.GetSeats().NumTaken() == 2u);
        BOOST_TEST_REQUIRE(until([] { return ownTribesConfirmed(1); }));
        BOOST_TEST(GAMECLIENT.GetSharedLocalViews() == 0u);

        GAMECLIENT.setInterface(&ci());
        press(pad, PadButton::Start);
        BOOST_TEST_REQUIRE(until([] { return GAMECLIENT.getState() == ClientState::Loading; }));
        BOOST_TEST_REQUIRE(ci().game);
        const auto view = std::make_unique<rttr::test::TestableGameInterface>(ci().game, GAMECLIENT.getNWFInfo(),
                                                                              GAMECLIENT.getPlayerId(), false);
        GAMECLIENT.gameLoaded();
        BOOST_TEST_REQUIRE(until([] { return GAMECLIENT.getState() == ClientState::Game; }));
        GAMECLIENT.onGameStart();
        BOOST_TEST_REQUIRE(view->GetNumViews() == 2u);
        BOOST_TEST(view->GetPlayerView(0).getPlayerId() == GAMECLIENT.getPlayerId());
        BOOST_TEST(view->GetPlayerView(1).getPlayerId() == GAMECLIENT.GetAdditionalLocalPlayers().front());
        BOOST_TEST(ci().numErrors == 0u);
    });
}

BOOST_FIXTURE_TEST_CASE(ProfilesAreNamedPickedRememberedAndStored, PartyFixture)
{
    checked([&] {
        SETTINGS.profiles.clear();
        openMap(2);
        auto& page = party();
        BOOST_TEST_REQUIRE(until([] { return ownTribesConfirmed(1); }));
        frame();
        const auto* lobby = GAMECLIENT.getGameLobby().get();
        const unsigned hostId = GAMECLIENT.getPlayerId();
        const unsigned guestTribe = GAMECLIENT.GetAdditionalLocalPlayers().front();
        using Row = LobbyPlayerCardModel::Row;
        const auto typeName = [&](const std::u32string& text) {
            for(const char32_t c : text)
                WINDOWMANAGER.msgKeyDown(KeyEvent(c));
        };

        // The host: last row of its card, no profile yet; A asks for a name on the controller keyboard.
        focus(0, pad, dskParty::ID_Seat);
        pressN(pad, PadButton::DpadDown, 4);
        BOOST_TEST_REQUIRE((card(0).GetModel().GetRow() == Row::Profile));
        BOOST_TEST(card(0).GetModel().GetSnapshot().profileLabel == "(none)");
        press(pad, PadButton::A);
        BOOST_TEST_REQUIRE(dynamic_cast<iwControllerKeyboard*>(WINDOWMANAGER.getTopMostWindow()));
        typeName(U"Anna");
        press(pad, PadButton::Start);
        frame();
        BOOST_TEST(!WINDOWMANAGER.getTopMostWindow());
        BOOST_TEST_REQUIRE(SETTINGS.profiles.size() == 1u);
        BOOST_TEST(page.GetSeatProfile(0) == "Anna");
        BOOST_TEST(card(0).getText() == "Player 1: Anna");
        BOOST_TEST(SETTINGS.profiles.GetLastHost() == "Anna");
        BOOST_TEST(SETTINGS.profiles.find("Anna")->color == lobby->getPlayer(hostId).color);
        // Down from the profile row reaches Start, as from the last row before.
        press(pad, PadButton::DpadDown);
        BOOST_TEST(focusedId(0) == dskParty::ID_Start);

        // Changing the nation on the card is remembered in the profile.
        focus(0, pad, dskParty::ID_Seat);
        pressN(pad, PadButton::DpadUp, 3);
        BOOST_TEST_REQUIRE((card(0).GetModel().GetRow() == Row::Nation));
        const Nation nationBefore = lobby->getPlayer(hostId).nation;
        press(pad, PadButton::DpadRight);
        BOOST_TEST_REQUIRE(until([&] { return lobby->getPlayer(hostId).nation != nationBefore; }));
        BOOST_TEST((SETTINGS.profiles.find("Anna")->nation == lobby->getPlayer(hostId).nation));

        // The guest: Anna is the host's, so stepping right lands on "+ New"; it names "Ben" with its controller.
        pressN(pad + 1, PadButton::DpadDown, 4);
        BOOST_TEST_REQUIRE((card(1).GetModel().GetRow() == Row::Profile));
        press(pad + 1, PadButton::DpadRight);
        BOOST_TEST(card(1).GetModel().GetSnapshot().profileLabel == "+ New");
        press(pad + 1, PadButton::A);
        auto* keyboard = dynamic_cast<iwControllerKeyboard*>(WINDOWMANAGER.getTopMostWindow());
        BOOST_TEST_REQUIRE(keyboard);
        press(pad, PadButton::Start); // not the host's keyboard
        BOOST_TEST(WINDOWMANAGER.getTopMostWindow() == keyboard);
        typeName(U"Ben");
        press(pad + 1, PadButton::Start);
        frame();
        BOOST_TEST(page.GetSeatProfile(1) == "Ben");
        BOOST_TEST(SETTINGS.profiles.find("Ben")->color == lobby->getPlayer(guestTribe).color);
        // Ben gets the guest's colour back when picked again after "none".
        const unsigned benColor = lobby->getPlayer(guestTribe).color;
        pressN(pad + 1, PadButton::DpadUp, 4);
        BOOST_TEST_REQUIRE((card(1).GetModel().GetRow() == Row::Color));
        press(pad + 1, PadButton::DpadRight);
        BOOST_TEST_REQUIRE(until([&] { return lobby->getPlayer(guestTribe).color != benColor; }));
        BOOST_TEST(SETTINGS.profiles.find("Ben")->color == lobby->getPlayer(guestTribe).color); // remembered
        const unsigned benNewColor = lobby->getPlayer(guestTribe).color;
        press(pad + 1, PadButton::DpadLeft);
        BOOST_TEST_REQUIRE(until([&] { return lobby->getPlayer(guestTribe).color == benColor; }));
        BOOST_TEST(SETTINGS.profiles.find("Ben")->color == benColor);
        // Profile none -> colour changes are not stored anywhere; then Ben again restores Ben's colour.
        pressN(pad + 1, PadButton::DpadDown, 4);
        press(pad + 1, PadButton::DpadLeft); // Ben -> (Anna is used) -> none
        BOOST_TEST(page.GetSeatProfile(1).empty());
        BOOST_TEST(card(1).getText() == "Player 2");
        pressN(pad + 1, PadButton::DpadUp, 4);
        press(pad + 1, PadButton::DpadRight);
        BOOST_TEST_REQUIRE(until([&] { return lobby->getPlayer(guestTribe).color != benColor; }));
        BOOST_TEST(SETTINGS.profiles.find("Ben")->color == benColor);
        pressN(pad + 1, PadButton::DpadDown, 4);
        press(pad + 1, PadButton::DpadLeft); // none -> + New -> Ben
        press(pad + 1, PadButton::DpadLeft);
        BOOST_TEST(page.GetSeatProfile(1) == "Ben");
        BOOST_TEST_REQUIRE(until([&] { return lobby->getPlayer(guestTribe).color == benColor; }));
        (void)benNewColor;

        // The mouse on the host's profile row: a click steps on (Ben is used: "+ New"), the next asks for a name.
        const auto& hostCard = card(0);
        const DrawPoint profileRow = hostCard.getDrawPos() + DrawPoint(40, 22 + 4 * 16 + 8);
        clickAt(profileRow);
        BOOST_TEST(hostCard.GetModel().GetSnapshot().profileLabel == "+ New");
        clickAt(profileRow);
        BOOST_TEST_REQUIRE(dynamic_cast<iwControllerKeyboard*>(WINDOWMANAGER.getTopMostWindow()));
        frame(); // a keyboard opened with the mouse has no controller that could leave
        BOOST_TEST_REQUIRE(dynamic_cast<iwControllerKeyboard*>(WINDOWMANAGER.getTopMostWindow()));
        typeName(U" Cleo ");
        WINDOWMANAGER.msgKeyDown(KeyEvent(KeyType::Return));
        frame();
        BOOST_TEST(page.GetSeatProfile(0) == "Cleo");
        BOOST_TEST(SETTINGS.profiles.size() == 3u);

        // Renamed to nothing: the profile is gone.
        press(pad + 1, PadButton::A);
        BOOST_TEST_REQUIRE(dynamic_cast<iwControllerKeyboard*>(WINDOWMANAGER.getTopMostWindow()));
        pressN(pad + 1, PadButton::B, 3); // delete "Ben"
        press(pad + 1, PadButton::Start);
        frame();
        BOOST_TEST(!SETTINGS.profiles.find("Ben"));
        BOOST_TEST(page.GetSeatProfile(1).empty());

        // Standing up takes the profile along: it is free for the next player again.
        press(pad + 1, PadButton::A);
        typeName(U"Eve");
        press(pad + 1, PadButton::Start);
        frame();
        BOOST_TEST_REQUIRE(page.GetSeatProfile(1) == "Eve");
        press(pad + 1, PadButton::B);
        frame();
        BOOST_TEST_REQUIRE(!page.GetSeats()[1].taken);
        BOOST_TEST(page.GetSeatProfile(1).empty());
        BOOST_TEST(SETTINGS.profiles.find("Eve"));

        // Stored in the settings file: read back after a restart.
        const auto stored = SETTINGS.profiles.CreateSaveData();
        SETTINGS.save();
        SETTINGS.profiles.clear();
        SETTINGS.load();
        BOOST_TEST((SETTINGS.profiles.CreateSaveData() == stored));
        BOOST_TEST(SETTINGS.profiles.GetLastHost() == "Cleo");
        BOOST_TEST(SETTINGS.profiles.size() == 3u); // Anna, Cleo, Eve
        BOOST_TEST(ci().numErrors == 0u);
    });
}

BOOST_FIXTURE_TEST_CASE(HostSeatStartsWithItsLastProfile, PartyFixture)
{
    checked([&] {
        SETTINGS.profiles.clear();
        BOOST_TEST_REQUIRE(SETTINGS.profiles.add("Dora", PLAYER_COLORS[5], Nation::Babylonians));
        SETTINGS.profiles.SetLastHost("Dora");
        openMap(1);
        auto& page = party();
        BOOST_TEST(page.GetSeatProfile(0) == "Dora");
        const auto* lobby = GAMECLIENT.getGameLobby().get();
        const unsigned hostId = GAMECLIENT.getPlayerId();
        BOOST_TEST_REQUIRE(until([&] {
            return lobby->getPlayer(hostId).color == PLAYER_COLORS[5]
                   && lobby->getPlayer(hostId).nation == Nation::Babylonians;
        }));
        BOOST_TEST(card(0).getText() == "Player 1: Dora");
    });
}

BOOST_FIXTURE_TEST_CASE(MorePlayersThanTribesPlayOneTribeTogether, PartyFixture)
{
    checked([&] {
        openMap(4);
        auto& page = party();
        BOOST_TEST(page.GetSeats().IsTogether());
        BOOST_TEST(page.GetSeats().NumTaken() == 4u);
        BOOST_TEST(question() == nullptr);
        BOOST_TEST_REQUIRE(until([] { return GAMECLIENT.GetSharedLocalViews() == 3u; }));
        // Own tribes would leave a player out, so the switch is refused with a reason.
        openRules();
        BOOST_TEST(ruleFocus() == static_cast<unsigned>(dskParty::Rule::Tribes));
        press(pad, PadButton::DpadRight);
        BOOST_TEST_REQUIRE(question());
        BOOST_TEST(page.GetSeats().IsTogether());
        BOOST_TEST(page.GetSeats().NumTaken() == 4u);
    });
}

BOOST_FIXTURE_TEST_CASE(RulesDrawerSetsTheGameRulesWithPadAndMouse, PartyFixture)
{
    checked([&] {
        openMap(1);
        auto& page = party();
        BOOST_TEST(!page.IsRulesOpen());
        BOOST_TEST(page.getCtrl<Window>(dskParty::ID_Rule)->isVisible() == false);
        openRules();
        BOOST_TEST(ruleFocus() == static_cast<unsigned>(dskParty::Rule::Tribes));
        BOOST_TEST(!page.getCtrl<Window>(dskParty::ID_Seat)->isVisible());
        BOOST_TEST(!page.getCtrl<Window>(dskParty::ID_Start)->isVisible());
        BOOST_TEST(page.getCtrl<Window>(dskParty::ID_RulesDone)->isVisible());
        const auto value = [&](dskParty::Rule rule) {
            return page.getCtrl<ctrlTextButton>(dskParty::ID_Rule + static_cast<unsigned>(rule))->getText();
        };

        // D-pad down walks the rules, left/right change the value under the focus.
        const GlobalGameSettings defaults = rules();
        focusRule(dskParty::Rule::Goals);
        press(pad, PadButton::DpadRight);
        BOOST_TEST((rules().objective != defaults.objective));
        press(pad, PadButton::DpadLeft);
        BOOST_TEST((rules().objective == defaults.objective));
        focusRule(dskParty::Rule::Exploration);
        press(pad, PadButton::DpadRight);
        BOOST_TEST((rules().exploration != defaults.exploration));
        // A mouse click steps forward too.
        click(*page.getCtrl<Window>(dskParty::ID_Rule + static_cast<unsigned>(dskParty::Rule::Speed)));
        BOOST_TEST((rules().speed != defaults.speed));
        click(*page.getCtrl<Window>(dskParty::ID_Rule + static_cast<unsigned>(dskParty::Rule::LockTeams)));
        BOOST_TEST(rules().lockedTeams != defaults.lockedTeams);
        BOOST_TEST(value(dskParty::Rule::LockTeams) == (defaults.lockedTeams ? "Off" : "On"));
        // Three changes in three frames: the server's echoes of the older ones do not undo the newer, and the
        // lobby's copy (only ever written by the server) ends up with all of them.
        const GlobalGameSettings changed = rules();
        BOOST_TEST_REQUIRE(until([&] {
            const auto& server = GAMECLIENT.getGameLobby()->getSettings();
            return server.lockedTeams == changed.lockedTeams && server.speed == changed.speed
                   && server.exploration == changed.exploration;
        }));
        BOOST_TEST(rules().lockedTeams == changed.lockedTeams);
        // Back to the defaults, so the next game of this process (the server keeps them) starts as usual.
        focusRule(dskParty::Rule::Exploration);
        press(pad, PadButton::DpadLeft);
        click(*page.getCtrl<Window>(dskParty::ID_Rule + static_cast<unsigned>(dskParty::Rule::LockTeams)));
        focusRule(dskParty::Rule::Speed);
        press(pad, PadButton::DpadLeft);
        BOOST_TEST_REQUIRE(until([&] {
            const auto& server = GAMECLIENT.getGameLobby()->getSettings();
            return server.lockedTeams == defaults.lockedTeams && server.speed == defaults.speed
                   && server.exploration == defaults.exploration && server.objective == defaults.objective;
        }));
        // Computer players for the tribes nobody sits on: none.
        focusRule(dskParty::Rule::Opponents);
        press(pad, PadButton::DpadLeft);
        BOOST_TEST((page.GetOpponents() == dskParty::Opponents::None));
        // Game options opens the addon window; closing it keeps the drawer.
        click(*page.getCtrl<Window>(dskParty::ID_Rule + static_cast<unsigned>(dskParty::Rule::Options)));
        auto* addons = dynamic_cast<iwAddons*>(WINDOWMANAGER.getTopMostWindow());
        BOOST_TEST_REQUIRE(addons);
        addons->close();
        frame();
        BOOST_TEST(page.IsRulesOpen());
        // B closes the drawer; the controller lands on Rules again and the cards are back.
        press(pad, PadButton::B);
        BOOST_TEST(!page.IsRulesOpen());
        BOOST_TEST(question() == nullptr);
        BOOST_TEST(focusedId(0) == dskParty::ID_Rules);
        BOOST_TEST(page.getCtrl<Window>(dskParty::ID_Seat)->isVisible());
        // Escape in the drawer closes it instead of asking to leave.
        openRules();
        WINDOWMANAGER.msgKeyDown(KeyEvent(KeyType::Escape));
        frame();
        BOOST_TEST(!page.IsRulesOpen());
        BOOST_TEST(question() == nullptr);
        // So do the header's Back button and Done.
        openRules();
        click(*page.getCtrl<Window>(dskFrontEndPage::ID_btBack));
        BOOST_TEST(!page.IsRulesOpen());
        BOOST_TEST(question() == nullptr);
        openRules();
        click(*page.getCtrl<Window>(dskParty::ID_RulesDone));
        BOOST_TEST(!page.IsRulesOpen());
        BOOST_TEST_REQUIRE(desktopAs<dskParty>() == &page);

        // The game starts with the free tribes closed.
        GAMECLIENT.setInterface(&ci());
        press(pad, PadButton::Start);
        BOOST_TEST_REQUIRE(until([] { return GAMECLIENT.getState() == ClientState::Loading; }));
        BOOST_TEST_REQUIRE(ci().game);
        BOOST_TEST((ci().game->ggs_.speed == GameSpeed::Normal));
        const auto& world = ci().game->world_;
        BOOST_TEST_REQUIRE(world.getNumPlayers() == 3u);
        for(unsigned id = 0; id < world.getNumPlayers(); ++id)
        {
            if(id != GAMECLIENT.getPlayerId())
                BOOST_TEST((world.getPlayer(id).ps == PlayerState::Locked));
        }
    });
}

BOOST_FIXTURE_TEST_CASE(ComputerOpponentsGetTheChosenLevelAtStart, PartyFixture)
{
    checked([&] {
        openMap(2);
        auto& page = party();
        BOOST_TEST_REQUIRE(until([] { return ownTribesConfirmed(1); }));
        openRules();
        focusRule(dskParty::Rule::Opponents);
        pressN(pad, PadButton::DpadRight, 2);
        BOOST_TEST((page.GetOpponents() == dskParty::Opponents::Hard));
        // s25coop: Strong comes after Hard, then None
        press(pad, PadButton::DpadRight);
        BOOST_TEST((page.GetOpponents() == dskParty::Opponents::Strong));
        press(pad, PadButton::DpadRight);
        BOOST_TEST((page.GetOpponents() == dskParty::Opponents::None));
        pressN(pad, PadButton::DpadLeft, 2);
        BOOST_TEST((page.GetOpponents() == dskParty::Opponents::Hard));
        press(pad, PadButton::B);
        GAMECLIENT.setInterface(&ci());
        press(pad, PadButton::Start);
        BOOST_TEST_REQUIRE(until([] { return GAMECLIENT.getState() == ClientState::Loading; }));
        BOOST_TEST_REQUIRE(ci().game);
        const auto& world = ci().game->world_;
        const unsigned guest = GAMECLIENT.GetAdditionalLocalPlayers().front();
        BOOST_TEST_REQUIRE(world.getNumPlayers() == 3u);
        for(unsigned id = 0; id < world.getNumPlayers(); ++id)
        {
            const auto& player = world.getPlayer(id);
            if(id == GAMECLIENT.getPlayerId())
                continue;
            // The guest's seat keeps its placeholder; the free tribe is a hard computer player.
            if(id == guest)
                BOOST_TEST((player.aiInfo.type == AI::Type::Dummy));
            else
                BOOST_TEST((player.ps == PlayerState::AI && player.aiInfo.type == AI::Type::Default
                            && player.aiInfo.level == AI::Level::Hard));
        }
    });
}

BOOST_FIXTURE_TEST_CASE(EconomyModeAsksAboutPeacefulModeBeforeStarting, PartyFixture)
{
    checked([&] {
        openMap(1);
        auto& page = party();
        openRules();
        focusRule(dskParty::Rule::Goals);
        while(rules().objective != GameObjective::EconomyMode)
            press(pad, PadButton::DpadRight);
        press(pad, PadButton::B);
        press(pad, PadButton::Start);
        auto* box = question();
        BOOST_TEST_REQUIRE(box);
        BOOST_TEST((GAMECLIENT.getState() == ClientState::Config));
        // Yes adjusts the rules for a peaceful game and lets the host review them.
        click(*box->getCtrl<Window>(2));
        BOOST_TEST(question() == nullptr);
        BOOST_TEST(rules().isEnabled(AddonId::PEACEFULMODE));
        for(unsigned i = 0; i < 40; ++i)
            frame();
        BOOST_TEST((GAMECLIENT.getState() == ClientState::Config));
        BOOST_TEST_REQUIRE(desktopAs<dskParty>() == &page);
        // With the goal back to none there is nothing to ask: Start starts. (The goal goes back anyway: the server
        // keeps it for the next game of this process.)
        openRules();
        focusRule(dskParty::Rule::Goals);
        press(pad, PadButton::DpadRight);
        BOOST_TEST((rules().objective == GameObjective::None));
        press(pad, PadButton::B);
        BOOST_TEST_REQUIRE(
          until([] { return GAMECLIENT.getGameLobby()->getSettings().objective == GameObjective::None; }));
        GAMECLIENT.setInterface(&ci());
        press(pad, PadButton::Start);
        BOOST_TEST(question() == nullptr);
        BOOST_TEST_REQUIRE(until([] { return GAMECLIENT.getState() == ClientState::Loading; }));
    });
}

BOOST_FIXTURE_TEST_CASE(ExceptionAfterOpeningStopsTheGameAndAllowsAnotherStart, PartyFixture)
{
    bool reached = false;
    BOOST_CHECK_THROW(checked([&] {
                          open(2);
                          reached = true;
                          cleanupProbe();
                      }),
                      std::runtime_error);
    BOOST_TEST_REQUIRE(reached);
    BOOST_TEST((GAMECLIENT.getState() == ClientState::Stopped));
    BOOST_TEST(SETTINGS.server.localPort == savedPort);
    checked([&] { open(2); });
}

// Deck auto-layout (roadmap siedler-deck-auto-layout): the whole path a Deck player takes, built at the Deck's
// first-run display (1280x800, automatic 125 % = 1024x640 units) and checked by one generic rule set per screen
// (DeckLayoutCheck.h): on screen, no partial overlap, labels fit their buttons.
template<class Screen>
struct ScreenPathFixture : PartyFixture
{
    void run()
    {
    checked([&] {
        const Screen screen;
        using rttr::test::CheckDeckLayout;
        // German: its labels are the long ones. English follows for the plain pages below.
        auto german = std::make_unique<rttr::test::LocaleResetter>("de");
        BOOST_TEST_REQUIRE(std::string(_("Woodcutter")) != "Woodcutter"); // the German catalog is really loaded
        // The campaign path with four controllers: title, home, campaigns, missions, party page, rules drawer.
        WINDOWMANAGER.switchTo(dskTitle::create());
        frame();
        for(unsigned i = 0; i < 4; ++i)
        {
            connect(pad + i);
            press(pad + i, PadButton::A);
        }
        BOOST_TEST_REQUIRE(desktopAs<dskTitle>());
        CheckDeckLayout(*desktopAs<dskTitle>(), "title with four players");
        press(pad, PadButton::A);
        BOOST_TEST_REQUIRE(desktopAs<dskHome>());
        CheckDeckLayout(*desktopAs<dskHome>(), "home");
        bool ready = false;
        for(unsigned attempt = 0; attempt < 10 && !ready; ++attempt)
        {
            SETTINGS.server.localPort = static_cast<uint16_t>(rttr::test::randomValue(1024, 49151));
            focus(0, pad, dskHome::ID_Campaigns);
            press(pad, PadButton::A);
            BOOST_TEST_REQUIRE(desktopAs<dskFrontEndCampaigns>());
            if(attempt == 0)
                CheckDeckLayout(*desktopAs<dskFrontEndCampaigns>(), "campaigns");
            press(pad, PadButton::A);
            BOOST_TEST_REQUIRE(desktopAs<dskFrontEndMissions>());
            if(attempt == 0)
                CheckDeckLayout(*desktopAs<dskFrontEndMissions>(), "missions");
            tap(pad, PadButton::A);
            tap(pad, PadButton::A);
            frame();
            ready = until([] { return desktopAs<dskParty>() || question(); }) && desktopAs<dskParty>();
            if(!ready)
            { // LCOV_EXCL_START only taken when the random port was busy
                GAMECLIENT.stop();
                GAMESERVER.stop();
                GAMECLIENT.setInterface(&ci());
                WINDOWMANAGER.switchTo(dskHome::create());
                frame();
            } // LCOV_EXCL_STOP
        }
        BOOST_TEST_REQUIRE(ready);
        BOOST_TEST_REQUIRE(until([] { return GAMECLIENT.GetSharedLocalViews() == 3u; }));
        frame();
        CheckDeckLayout(party(), "party page (campaign, four players)");
        GAMECLIENT.stop();
        GAMESERVER.stop();
        GAMECLIENT.setInterface(&ci());

        // Every other page of the new menus, as the home page and its sub-pages open them.
        LOADER.LoadDummyLanguageFiles(); // the options' language list
        const auto show = [&](std::unique_ptr<Desktop> page, const std::string& name) {
            WINDOWMANAGER.switchTo(std::move(page));
            frame();
            frame();
            const Desktop* shown = WINDOWMANAGER.getCurrentDesktop();
            BOOST_TEST_REQUIRE(shown);
            CheckDeckLayout(*shown, name);
        };
        for(const std::string language : {"de", "en"})
        {
            german.reset();
            const rttr::test::LocaleResetter locale{language.c_str()};
            BOOST_TEST_REQUIRE((std::string(_("Woodcutter")) == "Woodcutter") == (language == "en"));
            const auto pageShown = [&](std::unique_ptr<Desktop> page, const std::string& name) {
                show(std::move(page), name + " (" + language + ")");
            };
            pageShown(dskTitle::create(), "title");
            pageShown(dskHome::create(), "home");
            pageShown(std::make_unique<dskFrontEndMaps>(), "maps & scenarios");
            pageShown(std::make_unique<dskFrontEndLoad>(), "load game");
            using Section = dskFrontEndOptions::Section;
            for(const auto& [section, name] :
                {std::pair{Section::Overview, "options"}, std::pair{Section::Display, "options: display"},
                 std::pair{Section::Audio, "options: audio"}, std::pair{Section::Controls, "options: controls"},
                 std::pair{Section::Language, "options: language"}})
                pageShown(std::make_unique<dskFrontEndOptions>(section), name);
            pageShown(std::make_unique<dskFrontEndOnline>(), "online");
            pageShown(std::make_unique<dskFrontEndLan>(), "LAN games");
            pageShown(std::make_unique<dskFrontEndInternet>(), "internet (not logged in)");
            pageShown(std::make_unique<dskFrontEndConnect>(), "join by address");
            pageShown(std::make_unique<dskFrontEndHost>(ServerType::Direct), "host a network game");
        }
    });
    }
};

BOOST_FIXTURE_TEST_CASE(DeckFirstRunScreensFitWithoutClippingOrOverlap, ScreenPathFixture<rttr::test::DeckScreen>)
{
    run();
}

// PortMaster handhelds (ROADMAP M3.5 step 2): the same path on a 640x480 screen at 100 %.
BOOST_FIXTURE_TEST_CASE(SmallScreenFirstRunScreensFitWithoutClippingOrOverlap, ScreenPathFixture<rttr::test::SmallScreen>)
{
    run();
}

BOOST_FIXTURE_TEST_CASE(DeckOrdinaryMapPartyAndRulesDrawerFit, PartyFixture)
{
    checked([&] {
        const rttr::test::DeckScreen deck;
        const rttr::test::LocaleResetter german{"de"};
        BOOST_TEST_REQUIRE(std::string(_("Woodcutter")) != "Woodcutter");
        // An ordinary three-tribe map: every player on an own tribe, then the rules drawer.
        openMap(3);
        frame();
        rttr::test::CheckDeckLayout(party(), "party page (ordinary map, three tribes)");
        openRules();
        frame();
        rttr::test::CheckDeckLayout(party(), "party page with the rules drawer");
    });
}

#ifdef RTTR_WITH_WARPZONE
BOOST_FIXTURE_TEST_CASE(SeatOneAccountOwnsTheSaveData, PartyFixture)
{
    // Warpzone 0.3.24: progress, savegames and options belong to seat 1's account; picking another account on
    // the host's card switches them (a throw-away Warpzone home, offline).
    namespace bfs = boost::filesystem;
    rttr::test::TmpFolder home;
    setenv("WARPZONE_HOME", home.get().string().c_str(), 1);
    setenv("WARPZONE_SERVER", "http://127.0.0.1:9", 1);
    checked([&] {
        struct Restore
        {
            const CampaignSettings& campaigns;
            ~Restore()
            {
                // Also when a check fails: later tests must not save into this account's folder.
                warpzone::accounts::shutdown();
                warpzone::accounts::CloseSaveScope();
                warpzone::accounts::Enable(false);
                SETTINGS.campaigns = campaigns;
            }
        } restore{savedCampaigns};
        warpzone::accounts::Enable();
        const std::string robin = warpzone::accounts::create("ZzPartyRobin");
        BOOST_TEST_REQUIRE(!robin.empty());
        SETTINGS.campaigns.readSaveData("f7b-party", "2");
        warpzone::accounts::OpenSaveScope();
        BOOST_TEST_REQUIRE(warpzone::accounts::SaveAccount() == "primary");
        const std::string primaryFolder = warpzone::accounts::SaveFolder();
        bfs::ofstream(RTTRCONFIG.expandPath(s25::folders::save) / "primary.sav") << "x";
        SETTINGS.profiles.clear();
        BOOST_TEST_REQUIRE(warpzone::accounts::SyncProfiles(SETTINGS.profiles));
        BOOST_TEST_REQUIRE(SETTINGS.profiles.size() == 2u);
        SETTINGS.profiles.SetLastHost(SETTINGS.profiles.get()[0].name);
        openMap(1);
        auto& page = party();
        BOOST_TEST_REQUIRE(page.GetSeatProfile(0) == SETTINGS.profiles.get()[0].name);
        frame();
        BOOST_TEST(warpzone::accounts::SaveAccount() == "primary");

        // The host's profile row, one step on: Robin plays seat 1 now.
        focus(0, pad, dskParty::ID_Seat);
        pressN(pad, PadButton::DpadDown, 4);
        BOOST_TEST_REQUIRE((card(0).GetModel().GetRow() == LobbyPlayerCardModel::Row::Profile));
        press(pad, PadButton::DpadRight);
        BOOST_TEST_REQUIRE(page.GetSeatProfile(0) == SETTINGS.profiles.FindAccount(robin)->name);
        // The switch only try-locks the library (a background job may hold it): the page asks again each frame
        const auto frameUntilSaveAccount = [&](const std::string& account) {
            for(int i = 0; i < 200 && warpzone::accounts::SaveAccount() != account; ++i)
            {
                frame();
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
            }
        };
        frameUntilSaveAccount(robin);
        BOOST_TEST(warpzone::accounts::SaveAccount() == robin);
        BOOST_TEST(warpzone::accounts::SaveFolder() != primaryFolder);
        BOOST_TEST(SETTINGS.campaigns.createSaveData().count("f7b-party") == 0u);
        BOOST_TEST(!bfs::exists(RTTRCONFIG.expandPath(s25::folders::save) / "primary.sav"));

        // And back: the primary's progress and save again.
        press(pad, PadButton::DpadLeft);
        frameUntilSaveAccount("primary");
        BOOST_TEST(warpzone::accounts::SaveAccount() == "primary");
        BOOST_TEST(SETTINGS.campaigns.createSaveData().at("f7b-party") == "2");
        BOOST_TEST(bfs::exists(RTTRCONFIG.expandPath(s25::folders::save) / "primary.sav"));

    });
    rttr::test::resetWarpzoneHome();
    unsetenv("WARPZONE_SERVER");
}
#endif

BOOST_AUTO_TEST_SUITE_END()
