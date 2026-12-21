// Copyright (C) 2026 s25coop contributors
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "GameLobby.h"
#include "ILobbyClient.hpp"
#include "JoinPlayerInfo.h"
#include "LocalGameFixture.h"
#include "MenuPadFixture.h"
#include "controls/ctrlCheck.h"
#include "controls/ctrlComboBox.h"
#include "controls/ctrlTextButton.h"
#include "desktops/dskGameLobby.h"
#include "gameData/MaxPlayers.h"
#include <boost/test/unit_test.hpp>
#include <algorithm>
#include <array>
#include <memory>
#include <stdexcept>

namespace {
constexpr PadDeviceId hostPad = 110;
constexpr PadDeviceId guestPad = 111;
constexpr unsigned seatButton = 48 + 2 * MAX_PLAYERS;
constexpr unsigned seatLabel = seatButton + MAX_VIEWPORTS;
constexpr unsigned togetherId = seatLabel + 7;
constexpr unsigned goalsId = 21;
constexpr std::array<VideoMode, 4> sizes{{{800, 600}, {1280, 800}, {1280, 720}, {1920, 1080}}};

bool overlaps(const Rect& a, const Rect& b)
{
    return a.left < b.right && b.left < a.right && a.top < b.bottom && b.top < a.bottom;
}

struct LobbyLayoutFixture : rttr::test::LocalGameFixture, rttr::test::MenuPadFixture
{
    const decltype(SETTINGS.video) savedVideo = SETTINGS.video;
    const VideoMode savedSize = VIDEODRIVER.getWindowSize();
    const DisplayMode savedDisplayMode = VIDEODRIVER.getDisplayMode();

    void frame() override
    {
        GAMECLIENT.run();
        GAMESERVER.run();
        MenuPadFixture::frame();
    }

    void enter(const VideoMode size, const bool campaign = false)
    {
        hostAndEnterLobby();
        GAMECLIENT.SetHostingCampaign(campaign);
        VIDEODRIVER.resizeScreen(size, DisplayMode::Windowed);
        WINDOWMANAGER.switchTo(std::make_unique<dskGameLobby>(ServerType::Local, GAMECLIENT.getGameLobby(),
                                                            GAMECLIENT.getPlayerId(), nullptr));
        frame();
        // The desktop queues the initial AI slots; Config alone does not mean their
        // server broadcasts have arrived. Take policy snapshots only after that roundtrip.
        pumpUntil(
          [] {
              const auto& players = GAMECLIENT.getGameLobby()->getPlayers();
              return std::all_of(players.begin(), players.end(), [](const JoinPlayerInfo& player) {
                  return player.isHost
                         || (player.ps == PlayerState::AI && player.aiInfo.type == AI::Type::Default
                             && player.aiInfo.level == AI::Level::Easy);
              });
          },
          "initial local AI slots to arrive from the server");
    }

    static dskGameLobby& screen()
    {
        auto* lobby = desktopAs<dskGameLobby>();
        BOOST_TEST_REQUIRE(lobby != nullptr);
        return *lobby;
    }

    static ctrlCheck& together()
    {
        auto* check = screen().getCtrl<ctrlCheck>(togetherId);
        BOOST_TEST_REQUIRE(check != nullptr);
        return *check;
    }

    void cleanup()
    {
        WINDOWMANAGER.switchTo(std::make_unique<Desktop>(nullptr));
        WINDOWMANAGER.draw();
        VIDEODRIVER.resizeScreen(savedSize, savedDisplayMode);
        SETTINGS.video = savedVideo;
    }

    template<class Body>
    void guarded(const Body& body)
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

    void focusTogether()
    {
        // Start at the first control even when the previous toggle left focus at the end.
        for(unsigned i = 0; i < 100; ++i)
        {
            const auto* before = focused(0);
            press(hostPad, PadButton::LeftShoulder);
            if(focused(0) == before)
                break;
        }
        for(unsigned i = 0; i < 100 && focused(0) != &together(); ++i)
            press(hostPad, PadButton::RightShoulder);
        BOOST_TEST_REQUIRE(focused(0) == &together());
    }

    void mouseToggle()
    {
        // ctrlCheck toggles on mouse-down, unlike the neighbouring buttons.
        MouseCoords mouse(together().getDrawRect().getOrigin() + DrawPoint(5, 5));
        WINDOWMANAGER.msgMouseMove(mouse);
        mouse.ldown = true;
        WINDOWMANAGER.msgLeftDown(mouse);
        mouse.ldown = false;
        WINDOWMANAGER.msgLeftUp(mouse);
        frame();
    }

    static void expectSeparated()
    {
        const auto& lobby = screen();
        const auto* check = lobby.getCtrl<ctrlCheck>(togetherId);
        BOOST_TEST_REQUIRE(check != nullptr);
        BOOST_TEST_REQUIRE(check->isVisible());
        const Rect rect = check->getDrawRect();
        const Rect bounds = lobby.getDrawRect();
        BOOST_TEST(rect.left >= bounds.left);
        BOOST_TEST(rect.top >= bounds.top);
        BOOST_TEST(rect.right <= bounds.right);
        BOOST_TEST(rect.bottom <= bounds.bottom);
        // Include labels, map preview and settings as well as every seat card. This catches
        // a move that fixes Goals but covers a different control instead.
        for(const auto* control : lobby.getCtrls<Window>())
        {
            if(control == check || !control->isVisible())
                continue;
            BOOST_TEST_CONTEXT("Neighbour control " << control->getID())
            {
                BOOST_TEST(!overlaps(rect, control->getBoundaryRect()));
            }
        }
        const unsigned numCards = check->isChecked() ?
                                    MAX_VIEWPORTS :
                                    std::min<unsigned>(MAX_VIEWPORTS, GAMECLIENT.getGameLobby()->getNumPlayers());
        for(unsigned i = 0; i < numCards; ++i)
        {
            const auto* card = lobby.getCtrl<ctrlTextButton>(seatButton + i);
            BOOST_TEST_REQUIRE(card != nullptr);
            const Rect cardRect = card->getDrawRect();
            BOOST_TEST(cardRect.bottom < rect.top);
            BOOST_TEST(cardRect.left >= bounds.left);
            BOOST_TEST(cardRect.right <= bounds.right);
        }
    }

    void expectSharedJoin()
    {
        pickUp(guestPad);
        press(guestPad, PadButton::A);
        frame();
        BOOST_TEST(GAMECLIENT.GetSharedLocalViews() == 1u);
        BOOST_TEST(GAMECLIENT.GetAdditionalLocalPlayers().empty());
        BOOST_TEST(router().GetSlot(guestPad) == 1u);
        press(guestPad, PadButton::B);
        frame();
        BOOST_TEST(GAMECLIENT.GetSharedLocalViews() == 0u);
    }
};

[[noreturn]] void throwAfterLayoutProbe()
{
    throw std::runtime_error("layout cleanup probe");
}
} // namespace

BOOST_AUTO_TEST_SUITE(MenuPadLobbyLayoutTests)

BOOST_FIXTURE_TEST_CASE(SeatModeIsSeparateAtCommonResolutionsAndAfterResize, LobbyLayoutFixture)
{
    guarded([&] {
        enter(sizes.front());
        pickUp(hostPad);
        for(const auto size : sizes)
        {
            VIDEODRIVER.resizeScreen(size, DisplayMode::Windowed);
            frame();
            expectSeparated();
            focusTogether();
            press(hostPad, PadButton::A);
            BOOST_TEST_REQUIRE(together().isChecked());
            // Toggling rebuilds the cards at the current resolution.
            expectSeparated();
            expectSharedJoin();
            focusTogether();
            press(hostPad, PadButton::A);
            BOOST_TEST_REQUIRE(!together().isChecked());
            expectSeparated();
        }
    });
}

BOOST_FIXTURE_TEST_CASE(MouseToggleKeepsGameGoalsAndPlayerSlots, LobbyLayoutFixture)
{
    guarded([&] {
        enter(VideoMode(1280, 800));
        pickUp(hostPad);
        auto* goals = screen().getCtrl<ctrlComboBox>(goalsId);
        BOOST_TEST_REQUIRE(goals != nullptr);
        const auto selection = goals->getSelection();
        const auto objective = GAMECLIENT.getGameLobby()->getSettings().objective;
        const auto players = GAMECLIENT.getGameLobby()->getPlayers();
        mouseToggle();
        BOOST_TEST_REQUIRE(together().isChecked());
        expectSeparated();
        expectSharedJoin();
        mouseToggle();
        BOOST_TEST(!together().isChecked());
        BOOST_TEST((goals->getSelection() == selection));
        BOOST_TEST((GAMECLIENT.getGameLobby()->getSettings().objective == objective));
        const auto& currentPlayers = GAMECLIENT.getGameLobby()->getPlayers();
        BOOST_TEST_REQUIRE(currentPlayers.size() == players.size());
        for(unsigned i = 0; i < players.size(); ++i)
        {
            BOOST_TEST_CONTEXT("Player slot " << i)
            {
                BOOST_TEST((currentPlayers[i].ps == players[i].ps));
                BOOST_TEST((currentPlayers[i].aiInfo == players[i].aiInfo));
            }
        }
    });
}

BOOST_FIXTURE_TEST_CASE(CampaignModeIsSeparateAndReadonly, LobbyLayoutFixture)
{
    guarded([&] {
        enter(VideoMode(1280, 800), true);
        pickUp(hostPad);
        BOOST_TEST_REQUIRE(together().isChecked());
        BOOST_TEST_REQUIRE(together().isReadOnly());
        expectSeparated();
        mouseToggle();
        BOOST_TEST(together().isChecked());
        expectSharedJoin();
    });
}

BOOST_FIXTURE_TEST_CASE(SeatModeVisibilityFollowsConnectedPads, LobbyLayoutFixture)
{
    guarded([&] {
        enter(VideoMode(800, 600));
        BOOST_TEST(!together().isVisible());
        connect(hostPad);
        frame();
        expectSeparated();
        disconnect(hostPad);
        frame();
        BOOST_TEST(!together().isVisible());
    });
}

BOOST_FIXTURE_TEST_CASE(ExceptionRestoresVideoBeforeFixtureDestruction, LobbyLayoutFixture)
{
    bool reachedProbe = false;
    BOOST_CHECK_THROW(guarded([&] {
                          enter(VideoMode(1280, 800));
                          pickUp(hostPad);
                          expectSeparated();
                          reachedProbe = true;
                          throwAfterLayoutProbe();
                      }),
                      std::runtime_error);
    BOOST_TEST(reachedProbe);
    BOOST_TEST(desktopAs<dskGameLobby>() == nullptr);
    BOOST_TEST((VIDEODRIVER.getWindowSize() == savedSize));
    BOOST_TEST((VIDEODRIVER.getDisplayMode() == savedDisplayMode));
    BOOST_TEST((SETTINGS.video.windowedSize == savedVideo.windowedSize));
}

BOOST_AUTO_TEST_SUITE_END()
