// Copyright (C) 2005 - 2026 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "AsyncChecksum.h"
#include "GamePlayer.h"
#include "LocalGameFixture.h"
#include "Replay.h"
#include "factories/GameCommandFactory.h"
#include "variant.h"
#include "gameTypes/MapInfo.h"
#include <boost/filesystem.hpp>
#include <boost/test/unit_test.hpp>
#include <chrono>
#include <optional>

namespace {
// Re-encode through Replay so a checksum mismatch remains a valid replay, including compressed recordings.
std::optional<unsigned> copyRecording(const boost::filesystem::path& sourcePath,
                                      const boost::filesystem::path& targetPath, const bool corruptChecksum)
{
    Replay source;
    BOOST_TEST_REQUIRE(source.loadHeader(sourcePath));
    MapInfo map;
    BOOST_TEST_REQUIRE(source.loadGameData(map));
    map.title = source.getMapName();
    Replay target;
    target.ggs = source.ggs;
    for(unsigned player = 0; player < source.getNumPlayers(); ++player)
        target.addPlayer(source.getPlayer(player));
    BOOST_TEST_REQUIRE(target.startRecording(targetPath, map, source.getSeed()));

    std::optional<unsigned> changedGF;
    unsigned numGameCommands = 0;
    for(auto gf = source.readGF(); gf; gf = source.readGF())
    {
        auto command = source.readCommand();
        visit(composeVisitor(
                // LCOV_EXCL_START: the recorded test replay carries no chat
                [&](const Replay::ChatCommand& chat) { target.addChatCommand(*gf, chat.player, chat.dest, chat.msg); },
                // LCOV_EXCL_STOP
                [&](Replay::GameCommand& game) {
                    numGameCommands += game.cmds.gcs.size();
                    // Zero is the legacy marker for "no checksum"; retain the valid marker and
                    // corrupt exactly one object-count field instead.
                    if(corruptChecksum && !changedGF && game.cmds.checksum.randChecksum != 0)
                    {
                        game.cmds.checksum.objCt ^= 1u;
                        changedGF = *gf;
                    }
                    target.addGameCommand(*gf, game.player, game.cmds);
                }),
              command);
    }
    BOOST_TEST_REQUIRE(numGameCommands > 0u);
    BOOST_TEST_REQUIRE((!corruptChecksum || changedGF.has_value()));
    target.updateLastGF(source.getLastGF());
    BOOST_TEST_REQUIRE(target.stopRecording());
    return changedGF;
}

// Initialize the mock GUI driver before LocalGameFixture constructs the settings-dependent GameManager.
struct ReplayChecksumFixture : uiHelper::Fixture, rttr::test::LocalGameFixture
{
    void beginReplay(const boost::filesystem::path& path)
    {
        GAMECLIENT.stop();
        BOOST_TEST_REQUIRE(!GAMECLIENT.isReplayModeOn());
        BOOST_TEST(!GAMECLIENT.isReplayFOWDisabled());
        ci().numErrors = 0;
        ci().numReplayAsync = 0;
        ci().replayEnded = false;
        GAMECLIENT.setInterface(&ci());
        BOOST_TEST_REQUIRE(GAMECLIENT.startReplay(path));
        GAMECLIENT.gameLoaded();
        GAMECLIENT.setPause(false);
        GAMECLIENT.skiptogf = GAMECLIENT.getLastReplayGF();
    }
};
} // namespace

BOOST_AUTO_TEST_SUITE(ClientReplayChecksumTests)

BOOST_FIXTURE_TEST_CASE(ACorruptedChecksumPausesTheRealClientButAnUnchangedCopyReplaysInSync, ReplayChecksumFixture)
{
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
    const MilitarySettings military{{1, 2, 3, 4, 5, 6, 7, 8}};
    BOOST_TEST_REQUIRE(GAMECLIENT.GetGCFactory(0)->ChangeMilitary(military));
    pumpUntilGF(GAMECLIENT.getGFNumber() + 40u);
    const auto expectedFinalGF = GAMECLIENT.getGFNumber();
    const auto expectedChecksum = AsyncChecksum::create(*ci().game);
    const auto recording = RTTRCONFIG.expandPath(s25::folders::replays) / GAMECLIENT.getReplayFilename();
    GAMECLIENT.stop();
    BOOST_TEST_REQUIRE(boost::filesystem::is_regular_file(recording));

    const auto cleanCopy = recording.parent_path() / "checksum-control.rpl";
    const auto brokenCopy = recording.parent_path() / "checksum-corrupt.rpl";
    BOOST_TEST(!copyRecording(recording, cleanCopy, false));
    const auto changedGF = copyRecording(recording, brokenCopy, true);
    BOOST_TEST_REQUIRE(changedGF.has_value());

    beginReplay(cleanCopy);
    pumpUntil([this] { return ci().replayEnded || ci().numReplayAsync > 0 || ci().numErrors > 0; },
              "unchanged replay to finish");
    BOOST_TEST_REQUIRE(ci().replayEnded);
    BOOST_TEST(ci().numReplayAsync == 0u);
    BOOST_TEST(ci().numErrors == 0u);
    BOOST_TEST(GAMECLIENT.getGFNumber() == expectedFinalGF);
    BOOST_TEST((AsyncChecksum::create(*ci().game) == expectedChecksum));
    for(unsigned i = 0; i < military.size(); ++i)
        BOOST_TEST(world().getPlayer(0).getMilitarySetting(i) == military[i]);

    beginReplay(brokenCopy);
    pumpUntil([this] { return ci().numReplayAsync > 0 || ci().replayEnded || ci().numErrors > 0; },
              "corrupted checksum to be reported");
    BOOST_TEST(ci().numReplayAsync == 1u);
    BOOST_TEST(ci().numErrors == 0u);
    BOOST_TEST(!ci().replayEnded);
    BOOST_TEST_REQUIRE(GAMECLIENT.isPaused());
    BOOST_TEST(GAMECLIENT.skiptogf == 0u);
    BOOST_TEST(GAMECLIENT.getGFNumber() == *changedGF + 1u);
    const auto pausedGF = GAMECLIENT.getGFNumber();
    const auto frameLength = GAMECLIENT.getGFLength();
    BOOST_TEST_REQUIRE(frameLength.count() > 0);
    const auto deadline = std::chrono::steady_clock::now() + frameLength * 3;
    do
    {
        pump();
    } while(std::chrono::steady_clock::now() < deadline);
    BOOST_TEST(GAMECLIENT.getGFNumber() == pausedGF);
    BOOST_TEST(ci().numReplayAsync == 1u);
    BOOST_TEST(!ci().replayEnded);
    GAMECLIENT.stop();
    BOOST_TEST_REQUIRE(!GAMECLIENT.isReplayModeOn());
    BOOST_TEST(!GAMECLIENT.isReplayFOWDisabled());
}

BOOST_AUTO_TEST_SUITE_END()
