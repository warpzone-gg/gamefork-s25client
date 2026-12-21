// Copyright (C) 2026 s25coop contributors
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "BuildingRegister.h"
#include "Game.h"
#include "GamePlayer.h"
#include "LocalGameFixture.h"
#include "MenuPadFixture.h"
#include "PointOutput.h"
#include "Settings.h"
#include "ai/random.h"
#include "desktops/dskFrontEndOptions.h"
#include "desktops/dskHome.h"
#include "desktops/dskTitle.h"
#include "frontend/MenuShell.h"
#include "network/GameClient.h"
#include "random/Random.h"
#include "world/GameWorld.h"
#include "gameData/GameConsts.h"
#include "rttr/test/ConfigOverride.hpp"
#include "rttr/test/TmpFolder.hpp"
#include <boost/test/unit_test.hpp>
#include <chrono>

// F11: the living menu background. Simulation and camera without graphics (the test driver has no textures);
// what a player sees is checked on the real client (NOTES.md).

using frontend::MenuShell;
using namespace std::chrono_literals;

namespace {
MenuShell::Options simulationOnly()
{
    MenuShell::Options options;
    options.map = MenuShell::DefaultMap();
    options.warmupGFs = 0;
    options.loadGraphics = false;
    return options;
}

unsigned numBuildings(const GamePlayer& player)
{
    const BuildingRegister& reg = player.getBuildingRegister();
    const BuildingCount count = reg.getBuildingNums();
    unsigned n = static_cast<unsigned>(reg.getBuildingSites().size());
    for(const auto num : count.buildings)
        n += num;
    return n;
}

struct ShellFixture : rttr::test::MenuPadFixture
{
    rttr::test::TmpFolder userData;
    rttr::test::ConfigOverride userDataOverride{"USERDATA", userData};
    rttr::test::ConfigOverride gameOverride{"GAME", userData};
    const bool savedLiving = SETTINGS.interface.livingMenu;

    ShellFixture() { SETTINGS.interface.livingMenu = true; }
    // NOLINTNEXTLINE(bugprone-exception-escape)
    ~ShellFixture() override
    {
        MenuShell::StopRunning();
        SETTINGS.interface.livingMenu = savedLiving;
        WINDOWMANAGER.switchTo(std::make_unique<Desktop>(nullptr));
        WINDOWMANAGER.draw();
    }
};
// The mock GUI driver must exist before LocalGameFixture constructs its GameManager
struct GameStartFixture : uiHelper::Fixture, rttr::test::LocalGameFixture
{};
} // namespace

BOOST_AUTO_TEST_SUITE(MenuShellTests)

BOOST_AUTO_TEST_CASE(CameraRestsOnEachSettlementAndGlidesTheShortWayRound)
{
    const DrawPoint mapSize(1000, 800);
    const std::vector<DrawPoint> targets{DrawPoint(20, 100), DrawPoint(960, 120), DrawPoint(500, 700)};
    constexpr double period = MenuShell::HoldSeconds + MenuShell::GlideSeconds;
    // Starts on the first one and drifts slowly while resting there
    BOOST_TEST(MenuShell::CameraPath(targets, 0, mapSize) == targets[0]);
    const DrawPoint rested = MenuShell::CameraPath(targets, MenuShell::HoldSeconds, mapSize);
    BOOST_TEST(rested != targets[0]);
    BOOST_TEST(std::abs(rested.x - targets[0].x) < 200);
    // Arrives on the next one after a full period, and on the first one again after the round
    BOOST_TEST(MenuShell::CameraPath(targets, period, mapSize) == targets[1]);
    BOOST_TEST(MenuShell::CameraPath(targets, 2 * period, mapSize) == targets[2]);
    BOOST_TEST(MenuShell::CameraPath(targets, 3 * period, mapSize) == targets[0]);
    // From x=20 to x=960 on a 1000 wide map is 60 pixels to the left, across the edge - not 940 to the right
    const DrawPoint halfway =
      MenuShell::CameraPath(targets, MenuShell::HoldSeconds + MenuShell::GlideSeconds / 2, mapSize);
    BOOST_TEST(halfway.x < rested.x);
    BOOST_TEST(halfway.x > rested.x - 200);
    // Smooth: no step between two frames is larger than a few pixels
    DrawPoint last = MenuShell::CameraPath(targets, 0, mapSize);
    for(double t = 1. / 60; t < 3 * period; t += 1. / 60)
    {
        const DrawPoint cur = MenuShell::CameraPath(targets, t, mapSize);
        int dx = std::abs(cur.x - last.x), dy = std::abs(cur.y - last.y);
        dx = std::min(dx, mapSize.x - dx);
        dy = std::min(dy, mapSize.y - dy);
        BOOST_TEST_REQUIRE(dx + dy <= 3 * 60, "jump at " << t << "s");
        last = cur;
    }
}

BOOST_AUTO_TEST_CASE(AIsSettleTheMapAtNormalSpeed)
{
    RANDOM.init(42);
    AI::getRandomGenerator().seed(42);
    const auto t0 = MenuShell::Clock::now();
    auto shell = MenuShell::create(simulationOnly(), t0);
    BOOST_TEST_REQUIRE(!!shell);
    const GameWorld& world = shell->getWorld();
    BOOST_TEST_REQUIRE(world.getNumPlayers() == 4u);
    BOOST_TEST(shell->getGF() == 0u);
    std::vector<unsigned> before;
    for(unsigned i = 0; i < 4; ++i)
    {
        BOOST_TEST_REQUIRE(world.getPlayer(i).getHQPos().isValid());
        before.push_back(numBuildings(world.getPlayer(i)));
    }

    // Normal speed: one GF per 50 ms of wall time, with the time between two GFs handed to the drawing code
    const auto gfLength = shell->GetFrames().gf_length;
    BOOST_TEST((gfLength == 50ms));
    shell->Advance(t0 + 20ms);
    BOOST_TEST(shell->getGF() == 0u);
    BOOST_TEST((shell->GetFrames().frameTime == 20ms));
    shell->Advance(t0 + 120ms);
    BOOST_TEST(shell->getGF() == 2u);
    BOOST_TEST((shell->GetFrames().frameTime == 20ms));
    // A stall (a minute without a frame) is skipped, not raced through
    shell->Advance(t0 + 60s);
    BOOST_TEST(shell->getGF() <= 6u);
    BOOST_TEST((shell->GetFrames().frameTime < gfLength));

    // Two and a half minutes of game: every AI has started building
    auto t = t0 + 60s;
    for(unsigned i = 0; i < 3000; ++i)
    {
        t += gfLength;
        shell->Advance(t);
    }
    BOOST_TEST(shell->getGF() >= 3000u);
    for(unsigned i = 0; i < 4; ++i)
        BOOST_TEST(numBuildings(world.getPlayer(i)) > before[i] + 2, "player " << i);
}

BOOST_AUTO_TEST_CASE(WarmupStartsWithSettlementsButStaysWithinItsBudget)
{
    auto options = simulationOnly();
    options.warmupGFs = 100000;
    options.warmupBudget = 150ms;
    const auto start = std::chrono::steady_clock::now();
    auto shell = MenuShell::create(options);
    BOOST_TEST_REQUIRE(!!shell);
    // Map loading comes on top of the budget; the warmup itself stops on time
    BOOST_TEST((std::chrono::steady_clock::now() - start < 5s));
    BOOST_TEST(shell->getGF() > 0u);
    BOOST_TEST(shell->getGF() < 100000u);
}

BOOST_AUTO_TEST_CASE(AMissingMapLeavesTheStillPicture)
{
    auto options = simulationOnly();
    options.map = MenuShell::DefaultMap().parent_path() / "NoSuchMap.SWD";
    BOOST_TEST(!MenuShell::create(options));
}

BOOST_FIXTURE_TEST_CASE(DrawingUsesTheShellClockOnlyWhileNoGameIsOn, ShellFixture)
{
    BOOST_TEST_REQUIRE((GAMECLIENT.getState() == ClientState::Stopped));
    const auto idleLength = GAMECLIENT.getGFLength();
    BOOST_TEST_REQUIRE(MenuShell::StartRunning(simulationOnly()));
    BOOST_TEST(MenuShell::IsRunning());
    BOOST_TEST((GAMECLIENT.getGFLength() == 50ms));
    MenuShell::StopRunning();
    BOOST_TEST(!MenuShell::IsRunning());
    BOOST_TEST((GAMECLIENT.getGFLength() == idleLength));
}

BOOST_FIXTURE_TEST_CASE(TheNewMenusKeepItAndEveryOtherDesktopEndsIt, ShellFixture)
{
    WINDOWMANAGER.switchTo(dskTitle::create());
    frame();
    BOOST_TEST_REQUIRE(MenuShell::StartRunning(simulationOnly()));
    WINDOWMANAGER.switchTo(dskHome::create());
    frame();
    BOOST_TEST(MenuShell::IsRunning());
    // The other new pages keep it (paused: only title and home draw and advance it), so Back is instant
    WINDOWMANAGER.switchTo(dskFrontEndPage::create([] { return std::make_unique<dskFrontEndOptions>(); }));
    frame();
    BOOST_TEST(MenuShell::IsRunning());
    // Any other desktop (classic menus, lobby, loading screen, game) ends it, so no second world can meet it
    WINDOWMANAGER.switchTo(std::make_unique<Desktop>(nullptr));
    frame();
    BOOST_TEST(!MenuShell::IsRunning());
}

BOOST_FIXTURE_TEST_CASE(SwitchedOffInTheOptionsItStopsAndTheStillPictureReturns, ShellFixture)
{
    WINDOWMANAGER.switchTo(dskHome::create());
    frame();
    BOOST_TEST_REQUIRE(MenuShell::StartRunning(simulationOnly()));
    SETTINGS.interface.livingMenu = false;
    BOOST_TEST(!MenuShell::DrawRunning(Rect(0, 0, 800, 600)));
    BOOST_TEST(!MenuShell::IsRunning());
    frame();
    BOOST_TEST(!MenuShell::IsRunning());
}

BOOST_FIXTURE_TEST_CASE(AGameStartEndsItAndThenRunsOnItsOwnClock, GameStartFixture)
{
    // The lobby is not a page with the living background, but a game can also start without any page switch
    // (a direct start): GameClient::startGame ends the shell before the game's world exists
    BOOST_TEST_REQUIRE(MenuShell::StartRunning(simulationOnly()));
    hostAndEnterLobby();
    lobby().setPlayerState(1, PlayerState::AI, AI::Info(AI::Type::Dummy));
    lobby().setPlayerState(2, PlayerState::AI, AI::Info(AI::Type::Dummy));
    pumpUntil(
      [] {
          const auto lobby = GAMECLIENT.getGameLobby();
          return lobby->getPlayer(1).ps == PlayerState::AI && lobby->getPlayer(2).ps == PlayerState::AI;
      },
      "AI slots");
    BOOST_TEST(MenuShell::IsRunning());
    startGame();
    BOOST_TEST(!MenuShell::IsRunning());
    pumpUntilGF(GAMECLIENT.getGFNumber() + 20);
    // Drawing follows the game's clock again, not the shell's
    BOOST_TEST((GAMECLIENT.getGFLength() == SPEED_GF_LENGTHS[ci().game->ggs_.speed]));
    BOOST_TEST(world().getPlayer(0).getHQPos().isValid());
}

BOOST_AUTO_TEST_SUITE_END()
