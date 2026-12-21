// Copyright (C) 2026 s25coop contributors
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "LocalGameFixture.h"
#include "RTTR_Version.h"
#include "RttrConfig.h"
#include "WindowManager.h"
#include "controls/ctrlButton.h"
#include "controls/ctrlTable.h"
#include "controls/ctrlText.h"
#include "desktops/dskFrontEndInternet.h"
#include "desktops/dskFrontEndWatch.h"
#include "files.h"
#include "warpzone/WarpzoneBridge.h"
#include <boost/filesystem.hpp>
#include <boost/test/unit_test.hpp>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <future>
#include <string>
#include <thread>

// B11e2 against the real Warpzone server, both directions with a headless ai-battle on the other end (only with
// S25COOP_WARPZONE_TEST_HOMES and S25COOP_AI_BATTLE, tools/coop/test-warpzone-spectate.sh).
BOOST_AUTO_TEST_SUITE(WarpzoneSpectateTests)

#if defined(RTTR_WITH_WARPZONE) && !defined(_WIN32)
namespace {
struct SpectateFixture : uiHelper::Fixture, rttr::test::LocalGameFixture
{};

/// A process whose output is read on a thread; its first line may name its pid (`echo $$; exec ...`)
struct Child
{
    FILE* pipe = nullptr;
    std::promise<std::string> firstRoom;
    std::future<std::string> output;
    explicit Child(const std::string& command)
    {
        pipe = popen(command.c_str(), "r");
        BOOST_TEST_REQUIRE(pipe);
        output = std::async(std::launch::async, [this] {
            std::string all;
            char line[4096];
            bool roomSeen = false;
            while(fgets(line, sizeof(line), pipe))
            {
                all += line;
                const std::string text(line);
                if(!roomSeen && text.rfind("Warpzone room: ", 0) == 0)
                {
                    roomSeen = true;
                    firstRoom.set_value(text.substr(15, text.find_last_not_of("\r\n") - 14));
                }
            }
            if(!roomSeen)
                firstRoom.set_value("");
            return all;
        });
    }
    ~Child()
    {
        if(pipe)
            pclose(pipe);
    }
};

std::string quoted(const std::string& s)
{
    return "'" + s + "'";
}
} // namespace

// Without a reachable Warpzone the watch page says so and leaves nothing of the watch behind, and neither does a
// page that is left before the game was set up (a later classic replay must not be taken for a watched game).
BOOST_FIXTURE_TEST_CASE(WatchPageLeavesNothingBehind, SpectateFixture)
{
    BOOST_TEST_REQUIRE(!warpzone::Bridge::get().Running());
    WINDOWMANAGER.switchTo(std::make_unique<dskFrontEndWatch>("someroom"));
    WINDOWMANAGER.draw();
    auto* page = dynamic_cast<dskFrontEndWatch*>(WINDOWMANAGER.getCurrentDesktop());
    BOOST_TEST_REQUIRE(page);
    BOOST_TEST(GAMECLIENT.IsWzSpectating());
    static_cast<Window*>(page)->msgTimer(dskFrontEndWatch::ID_Timer);
    BOOST_TEST(!GAMECLIENT.IsWzSpectating());
    BOOST_TEST(!GAMECLIENT.isReplayModeOn());
    BOOST_TEST(page->getCtrl<ctrlText>(dskFrontEndWatch::ID_Status)->getText() == "Warpzone is not reachable.");

    WINDOWMANAGER.switchTo(std::make_unique<dskFrontEndWatch>("someroom"));
    WINDOWMANAGER.draw();
    BOOST_TEST(GAMECLIENT.IsWzSpectating());
    WINDOWMANAGER.switchTo(std::make_unique<Desktop>(nullptr));
    WINDOWMANAGER.draw();
    BOOST_TEST(!GAMECLIENT.IsWzSpectating());
    BOOST_TEST((GAMECLIENT.getState() == ClientState::Stopped));
}

// The real client hosts: GameClient streams its recording while the Warpzone bridge hosts the room, and a headless
// spectator follows it in sync (every recorded checksum compared).
BOOST_FIXTURE_TEST_CASE(WarpzoneSpectatorWatchesTheClientsGame, SpectateFixture)
{
    const char* homes = std::getenv("S25COOP_WARPZONE_TEST_HOMES");
    const char* aiBattle = std::getenv("S25COOP_AI_BATTLE");
    if(!homes || !aiBattle)
    {
        BOOST_TEST_MESSAGE("skipped: S25COOP_WARPZONE_TEST_HOMES or S25COOP_AI_BATTLE is not set");
        return;
    }
    auto& bridge = warpzone::Bridge::get();
    struct Cleanup
    {
        ~Cleanup()
        {
            GAMECLIENT.stop();
            warpzone::Bridge::get().SetSpectatorsAllowed(false);
            warpzone::Bridge::get().stop();
        }
    } cleanup;
    BOOST_TEST_REQUIRE((bridge.start(rttr::version::getVersion(), {}, std::string(homes) + "/host")
                        == warpzone::Launch::None));
    bridge.SetSpectatorsAllowed(true);
    hostAndEnterLobby();
    lobby().setPlayerState(1, PlayerState::AI, AI::Info(AI::Type::Dummy));
    lobby().setPlayerState(2, PlayerState::AI, AI::Info(AI::Type::Dummy));
    pumpUntil([] { return GAMECLIENT.getGameLobby()->getPlayer(2).ps == PlayerState::AI; }, "AIs in slots 1 and 2");
    bridge.Host(GAMECLIENT.GetServerPort(), 4, "Spectator test", false, "");
    pumpUntil([&] { return bridge.GetStatus().state == warpzone::State::Hosting; }, "the room to open");
    const std::string room = bridge.GetStatus().room;
    BOOST_TEST_REQUIRE(!room.empty());

    Child watcher(std::string(aiBattle) + " --wz-watch " + room + " --wz-home " + quoted(std::string(homes) + "/guest")
                  + " --wz-watch-ticks 300 --wz-timeout 120 --map " + quoted(mapPath().string()) + " 2>&1");
    startGame();
    unsigned mostSpectators = 0;
    pumpUntil(
      [&] {
          mostSpectators = std::max(mostSpectators, bridge.GetStatus().spectators);
          return watcher.output.wait_for(std::chrono::seconds(0)) == std::future_status::ready;
      },
      "the spectator to watch 300 frames", std::chrono::seconds(150));
    const std::string out = watcher.output.get();
    BOOST_TEST_MESSAGE(out.substr(out.size() > 600 ? out.size() - 600 : 0));
    BOOST_TEST(out.find("Spectator in sync: 300 ticks") != std::string::npos);
    BOOST_TEST(mostSpectators == 1u);
    // 10 s behind: the host was well past frame 300 + 200 when the spectator saw frame 300
    BOOST_TEST(GAMECLIENT.getGFNumber() >= 450u);
}

// The real client watches: a headless host streams, the Internet page lists its room as watchable, Watch opens the
// watch page, whose stream sets the game up in replay mode and plays it in sync; leaving stops watching.
BOOST_FIXTURE_TEST_CASE(WarpzoneWatchFromTheInternetPage, SpectateFixture)
{
    namespace bfs = boost::filesystem;
    const char* homes = std::getenv("S25COOP_WARPZONE_TEST_HOMES");
    const char* aiBattle = std::getenv("S25COOP_AI_BATTLE");
    if(!homes || !aiBattle)
    {
        BOOST_TEST_MESSAGE("skipped: S25COOP_WARPZONE_TEST_HOMES or S25COOP_AI_BATTLE is not set");
        return;
    }
    // The spectator finds the map by name among its own maps, as a player would have it
    const bfs::path ownMaps = RTTRCONFIG.expandPath(s25::folders::mapsOwn);
    bfs::create_directories(ownMaps);
    const bfs::path map = ownMaps / "WatchTest.SWD";
    bfs::copy_file(mapPath(), map, bfs::copy_options::overwrite_existing);
    const bfs::path record = bfs::temp_directory_path() / bfs::unique_path("watch-%%%%%%.wzreplay");

    auto host = std::make_unique<Child>("echo \"pid $$\"; exec " + std::string(aiBattle) + " --map " + quoted(map.string())
                                        + " --ai aijh --ai aijh --maxGF 1200 --gf-ms 50 --wz-replay "
                                        + quoted(record.string()) + " --wz-host "
                                        + quoted(std::string(homes) + "/host") + " --wz-timeout 30 2>&1");
    auto& bridge = warpzone::Bridge::get();
    struct Cleanup
    {
        std::unique_ptr<Child>& host;
        bfs::path record;
        ~Cleanup()
        {
            GAMECLIENT.stop();
            WINDOWMANAGER.switchTo(std::make_unique<Desktop>(nullptr));
            WINDOWMANAGER.draw();
            warpzone::Bridge::get().stop();
            host.reset();
            boost::system::error_code ec;
            bfs::remove(record, ec);
        }
    } cleanup{host, record};
    auto roomFuture = host->firstRoom.get_future();
    BOOST_TEST_REQUIRE((roomFuture.wait_for(std::chrono::seconds(60)) == std::future_status::ready));
    const std::string room = roomFuture.get();
    const auto hostStarted = std::chrono::steady_clock::now();
    BOOST_TEST_REQUIRE(!room.empty());
    BOOST_TEST_MESSAGE("watching room " << room);

    BOOST_TEST_REQUIRE((bridge.start(rttr::version::getVersion(), {}, std::string(homes) + "/guest")
                        == warpzone::Launch::None));
    WINDOWMANAGER.switchTo(std::make_unique<dskFrontEndInternet>());
    WINDOWMANAGER.draw();
    auto* internet = dynamic_cast<dskFrontEndInternet*>(WINDOWMANAGER.getCurrentDesktop());
    BOOST_TEST_REQUIRE(internet);
    auto* table = internet->getCtrl<ctrlTable>(dskFrontEndInternet::ID_Servers);
    auto* watch = internet->getCtrl<ctrlButton>(dskFrontEndInternet::ID_WzWatch);
    BOOST_TEST(watch->isVisible());
    // The room shows up (asked again every timer round) and is watchable
    pumpUntil(
      [&] {
          static_cast<Window*>(internet)->msgTimer(dskFrontEndInternet::ID_WzTimer);
          for(unsigned i = 0; i < table->getNumRows(); ++i)
          {
              table->setSelection(i);
              static_cast<Window*>(internet)->msgTableSelectItem(dskFrontEndInternet::ID_Servers, i);
              if(internet->GetSelectedRoom() == room)
                  return watch->getEnabled();
          }
          std::this_thread::sleep_for(std::chrono::milliseconds(200));
          return false;
      },
      "the room to be listed as watchable", std::chrono::seconds(60));
    // Join late: the host is ~600 frames in, so ~400 are there to catch up with
    pumpUntil([&] { return std::chrono::steady_clock::now() - hostStarted > std::chrono::seconds(30); }, "30 s",
              std::chrono::seconds(40));
    static_cast<Window*>(internet)->msgButtonClick(dskFrontEndInternet::ID_WzWatch);
    WINDOWMANAGER.draw();
    auto* page = dynamic_cast<dskFrontEndWatch*>(WINDOWMANAGER.getCurrentDesktop());
    BOOST_TEST_REQUIRE(page);
    BOOST_TEST(GAMECLIENT.IsWzSpectating());
    // No graphics in tests: the fixture plays the loader's part (as LocalGameFixture::startGame does)
    GAMECLIENT.setInterface(&ci());
    pumpUntil(
      [&] {
          static_cast<Window*>(page)->msgTimer(dskFrontEndWatch::ID_Timer);
          return GAMECLIENT.getState() == ClientState::Loading;
      },
      "the stream's keyframe to set the game up", std::chrono::seconds(60));
    BOOST_TEST(GAMECLIENT.isReplayModeOn());
    BOOST_TEST(GAMECLIENT.getGFNumber() == 0u); // nothing ran while loading
    GAMECLIENT.gameLoaded();
    pumpUntil([] { return GAMECLIENT.getState() == ClientState::Game; }, "the watched game to run");
    GAMECLIENT.onGameStart();
    const auto watchStarted = std::chrono::steady_clock::now();
    // It started at frame 0 although the host was further: it catches up, then plays as the stream arrives
    auto lastLog = std::chrono::steady_clock::now();
    pumpUntil(
      [&] {
          if(std::chrono::steady_clock::now() - lastLog > std::chrono::seconds(5))
          {
              lastLog = std::chrono::steady_clock::now();
              BOOST_TEST_MESSAGE("watched GF " << GAMECLIENT.getGFNumber() << " paused " << GAMECLIENT.isPaused());
          }
          return GAMECLIENT.getGFNumber() >= 300u;
      },
      "300 watched frames", std::chrono::seconds(90));
    // Real time would take 15 s for 300 frames
    const auto caughtUp =
      std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - watchStarted).count();
    BOOST_TEST_MESSAGE("300 frames after " << caughtUp << " ms");
    BOOST_TEST(caughtUp < 12000);
    BOOST_TEST(ci().numReplayAsync == 0u); // in sync with every checksum so far
    BOOST_TEST(!ci().replayEnded);
    BOOST_TEST((bridge.GetStatus().state == warpzone::State::Watching));

    // Leaving stops watching and leaves the room; the host notices
    GAMECLIENT.stop();
    BOOST_TEST(!GAMECLIENT.IsWzSpectating());
    pumpUntil([&] { return bridge.GetStatus().state == warpzone::State::Idle; }, "the room to be left");
    const std::string hostOut = host->output.get(); // the host ends once its game ran and nobody watches
    BOOST_TEST(hostOut.find("Spectators at the end: 0") != std::string::npos);
}
#endif

BOOST_AUTO_TEST_SUITE_END()
