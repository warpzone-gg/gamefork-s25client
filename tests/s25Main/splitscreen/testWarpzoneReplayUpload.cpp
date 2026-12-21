// Copyright (C) 2026 s25coop contributors
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "LocalGameFixture.h"
#include "warpzone/Accounts.h"
#include "warpzone/Replays.h"
#include "rttr/test/Fixture.hpp"
#include <boost/filesystem.hpp>
#include <boost/test/unit_test.hpp>
#include <chrono>
#include <cstdlib>
#include <algorithm>
#include <optional>
#include <thread>
#ifdef RTTR_WITH_WARPZONE
#    include <warpzone.h>
#endif

BOOST_AUTO_TEST_SUITE(WarpzoneReplayUploadTests)

#ifdef RTTR_WITH_WARPZONE
namespace {
struct UploadFixture : uiHelper::Fixture, rttr::test::LocalGameFixture
{};
template<class T>
bool waitFor(const T& ready, std::chrono::seconds timeout = std::chrono::seconds(60))
{
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    bool done = ready();
    while(!done && std::chrono::steady_clock::now() < deadline)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        done = ready();
    }
    return done;
}
} // namespace

// B11c against the real server (only with S25COOP_WARPZONE_TEST_HOMES, tools/coop/test-warpzone.sh): a game of over
// a minute played by the test account s25test-host is uploaded when it ends, the account's list has it, and once
// the file is gone here it downloads again and opens as a replay. The test replay is deleted from the server after.
BOOST_FIXTURE_TEST_CASE(WarpzoneReplayUploadedListedDownloaded, UploadFixture)
{
    namespace bfs = boost::filesystem;
    namespace acc = warpzone::accounts;
    const char* homes = std::getenv("S25COOP_WARPZONE_TEST_HOMES");
    if(!homes)
    {
        BOOST_TEST_MESSAGE("skipped: S25COOP_WARPZONE_TEST_HOMES is not set");
        return;
    }
    // A copy of the host identity, so the test leaves nothing in the shared home
    const bfs::path home = bfs::temp_directory_path() / bfs::unique_path("wzreplayup-%%%%%%");
    bfs::create_directories(home);
    bfs::copy_file(bfs::path(homes) / "host" / "identity.key", home / "identity.key");
    for(const char* dir : {"accounts"})
    {
        const bfs::path from = bfs::path(homes) / "host" / dir;
        for(const auto& entry : bfs::recursive_directory_iterator(from))
        {
            const bfs::path to = home / dir / bfs::relative(entry.path(), from);
            if(bfs::is_directory(entry.path()))
                bfs::create_directories(to);
            else
                bfs::copy_file(entry.path(), to);
        }
    }
    setenv("WARPZONE_HOME", home.string().c_str(), 1);
    std::string uploadedId;
    struct Cleanup
    {
        const bfs::path& home;
        std::string& id;
        ~Cleanup()
        {
            if(!id.empty())
                wz_replay_delete(nullptr, id.c_str(), nullptr);
            acc::shutdown();
            acc::CloseSaveScope();
            acc::Enable(false);
            rttr::test::resetWarpzoneHome();
            boost::system::error_code ec;
            bfs::remove_all(home, ec);
        }
    } cleanup{home, uploadedId};

    acc::Enable();
    acc::OpenSaveScope();
    BOOST_TEST_REQUIRE(acc::SaveAccount() == "primary");
    const auto serverId = acc::ServerAccountId("primary");
    BOOST_TEST_REQUIRE(serverId.has_value());

    hostAndEnterLobby();
    lobby().setPlayerState(1, PlayerState::AI, AI::Info(AI::Type::Dummy));
    lobby().setPlayerState(2, PlayerState::AI, AI::Info(AI::Type::Dummy));
    pumpUntil(
      [] {
          const auto lobby = GAMECLIENT.getGameLobby();
          return lobby->getPlayer(1).ps == PlayerState::AI && lobby->getPlayer(2).ps == PlayerState::AI;
      },
      "dummy AI slots to be configured");
    startGame();
    const unsigned targetGF = static_cast<unsigned>(acc::minUploadTicks) + 20u;
    pumpUntil([targetGF] { return GAMECLIENT.getGFNumber() >= targetGF; }, "a minute of play",
              std::chrono::seconds(240));
    const bfs::path folder = RTTRCONFIG.expandPath(s25::folders::replays);
    BOOST_TEST_REQUIRE(bfs::equivalent(folder.parent_path(), acc::SaveFolder())); // the account's REPLAYS
    GAMECLIENT.stop();

    // Noted in the index at once, uploaded by the worker
    std::string fileName;
    for(const auto& [name, entry] : acc::ReadReplayIndex(folder))
        fileName = name;
    BOOST_TEST_REQUIRE(!fileName.empty());
    const bfs::path file = folder / fileName;
    {
        const auto player = warpzone::replays::Player::open(file, {});
        BOOST_TEST_REQUIRE(static_cast<bool>(player));
        const auto header = warpzone::replays::ParseHeader(player->Header());
        BOOST_TEST_REQUIRE(header.has_value());
        BOOST_TEST(header->accounts.count(*serverId) == 1u);
    }
    BOOST_TEST_REQUIRE(waitFor([&] {
        const auto index = acc::ReadReplayIndex(folder);
        const auto it = index.find(fileName);
        return it != index.end() && (!it->second.id.empty() || it->second.tries > 0);
    }));
    uploadedId = acc::ReadReplayIndex(folder).at(fileName).id;
    BOOST_TEST_REQUIRE(acc::ValidReplayId(uploadedId));
    BOOST_TEST_MESSAGE("uploaded " << fileName << " as " << uploadedId);

    // The account's list has it
    BOOST_TEST_REQUIRE(acc::StartReplayList());
    std::optional<acc::JobResult> list;
    BOOST_TEST_REQUIRE(waitFor([&] { return (list = acc::TakeResult(acc::Job::ReplayList)).has_value(); }));
    BOOST_TEST_REQUIRE(list->ok);
    const auto replays = acc::ParseCloudReplays(list->name);
    const auto it = std::find_if(replays.begin(), replays.end(), [&](const auto& r) { return r.id == uploadedId; });
    BOOST_TEST_REQUIRE((it != replays.end()));
    BOOST_TEST(it->durationTicks >= acc::minUploadTicks);
    BOOST_TEST(it->players.find("s25test-host") != std::string::npos);

    // Gone here: downloaded again and playable (participants stripped by the server)
    bfs::remove(file);
    BOOST_TEST_REQUIRE(acc::StartReplayDownload(uploadedId));
    std::optional<acc::JobResult> download;
    BOOST_TEST_REQUIRE(waitFor([&] { return (download = acc::TakeResult(acc::Job::ReplayDownload)).has_value(); }));
    BOOST_TEST_REQUIRE(download->ok);
    const bfs::path downloaded = download->accountId;
    BOOST_TEST(downloaded == folder / (uploadedId + warpzone::replays::fileExtension));
    BOOST_TEST_REQUIRE(bfs::is_regular_file(downloaded));
    BOOST_TEST(!bfs::exists(downloaded.string() + ".part"));
    BOOST_TEST(acc::ReadReplayIndex(folder).at(downloaded.filename().string()).id == uploadedId);
    const auto player = warpzone::replays::Player::open(downloaded, {});
    BOOST_TEST_REQUIRE(static_cast<bool>(player));
    BOOST_TEST(warpzone::replays::ParseHeader(player->Header()).has_value());

    // A recording without the uploader among its participants is kept here only
    bfs::copy_file(downloaded, folder / "foreign.wzreplay");
    acc::QueueReplayUpload(folder / "foreign.wzreplay");
    BOOST_TEST_REQUIRE(waitFor([&] { return acc::ReadReplayIndex(folder).at("foreign.wzreplay").tries > 0; }));
    BOOST_TEST(acc::ReadReplayIndex(folder).at("foreign.wzreplay").tries == acc::maxUploadTries);
    BOOST_TEST(acc::ReadReplayIndex(folder).at("foreign.wzreplay").id.empty());

    // S25COOP_WARPZONE_KEEP_REPLAY: leave it in the account, to look at the Extras list of a real client by hand
    if(std::getenv("S25COOP_WARPZONE_KEEP_REPLAY"))
    {
        uploadedId.clear();
        return;
    }
    // Clean up on the server, and see it gone from the list
    BOOST_TEST(wz_replay_delete(nullptr, uploadedId.c_str(), nullptr) == 0);
    uploadedId.clear();
    BOOST_TEST_REQUIRE(acc::StartReplayList());
    BOOST_TEST_REQUIRE(waitFor([&] { return (list = acc::TakeResult(acc::Job::ReplayList)).has_value(); }));
    BOOST_TEST_REQUIRE(list->ok);
    for(const auto& r : acc::ParseCloudReplays(list->name))
        BOOST_TEST(r.id != downloaded.stem().string());
}
#endif

BOOST_AUTO_TEST_SUITE_END()
