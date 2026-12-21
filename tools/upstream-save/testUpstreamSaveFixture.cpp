// Copyright (C) 2026 s25coop contributors
//
// SPDX-License-Identifier: GPL-2.0-or-later

// Writes a savegame with upstream Return to the Roots' own code, as a fixture for s25coop's compatibility tests.
// The workflow copies this file into an unmodified upstream checkout, so every byte of the save comes from
// upstream's Savegame/SerializedGameData. The world is upstream's own recorded game (tests/testData/200kGFs.rpl:
// one human tribe and seven hard AIs on "Big Slaughter v2"), replayed with checksum verification up to SAVE_GF.

#define BOOST_TEST_MODULE RTTR_UpstreamSaveFixture
#include "EventManager.h"
#include "Game.h"
#include "GamePlayer.h"
#include "PlayerInfo.h"
#include "Replay.h"
#include "Savegame.h"
#include "network/PlayerGameCommands.h"
#include "ogl/glAllocator.h"
#include "random/Random.h"
#include "variant.h"
#include "world/GameWorld.h"
#include "gameTypes/MapInfo.h"
#include "test/testConfig.h"
#include "libsiedler2/libsiedler2.h"
#include <rttr/test/Fixture.hpp>
#include <boost/test/unit_test.hpp>
#include <cstdlib>
#include <iostream>

namespace {
struct Fixture : rttr::test::Fixture
{
    Fixture() { libsiedler2::setAllocator(new GlAllocator); }
};
struct MockGameState : ILocalGameState
{
    unsigned getPlayerId() const override { return 0; }
    bool isHost() const override { return true; }
    std::string formatGFTime(unsigned) const override { return ""; }
    void systemChat(const std::string&) override {}
};
} // namespace
BOOST_GLOBAL_FIXTURE(Fixture);

BOOST_AUTO_TEST_CASE(WriteUpstreamSave)
{
    const char* out = std::getenv("UPSTREAM_SAVE_OUT");
    BOOST_TEST_REQUIRE(out);
    const char* gfText = std::getenv("UPSTREAM_SAVE_GF");
    const unsigned saveGF = gfText ? static_cast<unsigned>(std::strtoul(gfText, nullptr, 10)) : 3000u;

    Replay replay;
    BOOST_TEST_REQUIRE(replay.loadHeader(rttr::test::rttrBaseDir / "tests" / "testData" / "200kGFs.rpl"));
    MapInfo mapInfo;
    BOOST_TEST_REQUIRE(replay.loadGameData(mapInfo));
    BOOST_TEST_REQUIRE(static_cast<bool>(mapInfo.savegame));
    std::vector<PlayerInfo> players;
    for(unsigned i = 0; i < replay.getNumPlayers(); i++)
        players.emplace_back(replay.getPlayer(i));
    Game game(replay.ggs, /*startGF*/ 0, players);
    RANDOM.init(replay.getSeed());
    MockGameState gs;
    mapInfo.savegame->sgd.readSnapshot(game, gs);
    game.world_.setReplayCompatVersion(replay.getMinorVersion());
    game.world_.initAfterLoad();

    auto nextGF = replay.readGF();
    BOOST_TEST_REQUIRE(nextGF.has_value());
    while(game.em_->getCurrentGF() < saveGF)
    {
        const unsigned curGF = game.em_->getCurrentGF();
        AsyncChecksum checksum;
        if(nextGF && *nextGF == curGF)
            checksum = AsyncChecksum::create(game);
        while(nextGF && *nextGF == curGF)
        {
            const auto cmd = replay.readCommand();
            visit(composeVisitor([](const Replay::ChatCommand&) {},
                                 [&](const Replay::GameCommand& gcmd) {
                                     for(const gc::GameCommandPtr& gc : gcmd.cmds.gcs)
                                         gc->execute(game.world_, gcmd.player);
                                     BOOST_TEST_REQUIRE(
                                       (gcmd.cmds.checksum.randChecksum == 0 || checksum == gcmd.cmds.checksum));
                                 }),
                  cmd);
            nextGF = replay.readGF();
        }
        game.runGF();
    }

    // As GameClient::saveToFile/writePlayerInfo do it
    Savegame save;
    for(unsigned i = 0; i < replay.getNumPlayers(); i++)
        save.addPlayer(replay.getPlayer(i));
    save.ggs = game.ggs_;
    save.start_gf = game.em_->getCurrentGF();
    save.sgd.makeSnapshot(game);
    BOOST_TEST_REQUIRE(save.save(out, replay.getMapName()));

    Savegame reread;
    BOOST_TEST_REQUIRE(reread.load(out, SaveGameDataToLoad::All));
    std::cout << "Saved " << out << " version " << int(reread.getMajorVersion()) << '.' << int(reread.getMinorVersion())
              << " map '" << reread.getMapName() << "' GF " << reread.start_gf << " game data version "
              << reread.sgd.getGameDataVersion() << '\n';
    for(unsigned i = 0; i < reread.getNumPlayers(); i++)
    {
        const auto& p = reread.getPlayer(i);
        std::cout << "Player " << i << ": state " << int(p.ps) << " AI " << int(p.aiInfo.type) << " level "
                  << int(p.aiInfo.level) << " nation " << int(p.nation) << " team " << int(p.team) << " name '"
                  << p.name << "'\n";
    }
}
