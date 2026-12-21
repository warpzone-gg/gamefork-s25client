// Copyright (C) 2005 - 2026 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "HeadlessGame.h"
#include <thread>
#include "EventManager.h"
#include "GamePlayer.h"
#include "GameSetup.h"
#include "GlobalGameSettings.h"
#include "HeadlessConsole.h"
#include "Loader.h"
#include "PlayerInfo.h"
#include "Savegame.h"
#include "factories/AIFactory.h"
#include "lua/LuaInterfaceGame.h"
#include "network/PlayerGameCommands.h"
#include "variant.h"
#include "world/GameWorld.h"
#include "gameTypes/MapInfo.h"
#include "gameData/GameConsts.h"
#include "s25util/colors.h"
#include <boost/nowide/iostream.hpp>
#include <chrono>
#include <optional>

std::vector<PlayerInfo> generatePlayerInfo(const std::vector<AI::Info>& ais, const std::vector<Team>& teams,
                                           const std::vector<bool>& closed);

namespace bfs = boost::filesystem;
namespace bnw = boost::nowide;

using bfs::canonical;

HeadlessGame::HeadlessGame(const GlobalGameSettings& ggs, const bfs::path& map, const std::vector<AI::Info>& ais,
                           const bfs::path& luaPath, const std::vector<Team>& teams, const std::vector<bool>& closed)
    : HeadlessGame(ggs, map, generatePlayerInfo(ais, teams, closed), luaPath)
{}

HeadlessGame::HeadlessGame(const GlobalGameSettings& ggs, const bfs::path& map, const std::vector<PlayerInfo>& players,
                           const bfs::path& luaPath)
    : map_(map), playerInfos_(players), game_(ggs, std::make_unique<EventManager>(0), players), world_(game_.world_),
      em_(*static_cast<EventManager*>(game_.em_.get()))
{
    MapInfo mapInfo;
    mapInfo.type = MapType::OldMap;
    mapInfo.filepath = map;
    mapInfo.luaFilepath = luaPath;
    // Mission scripts check static objects (e.g. the Roman arc) against the map graphics, which a headless run
    // never loads: give it the same placeholder images the GUI tests use instead of a null archive
    if(!luaPath.empty())
        LOADER.loadDummyMapFiles();
    setupGameWorld(game_, mapInfo, localState_, nullptr);

    if(world_.hasLua())
    {
        world_.getLua().setSuppressStdout(true);
        luaPath_ = luaPath;
        bnw::cout << "Lua script loaded: " << luaPath << '\n';
    }

    for(unsigned playerId = 0; playerId < world_.getNumPlayers(); ++playerId)
        players_.push_back(AIFactory::create(world_.getPlayer(playerId).aiInfo, playerId, world_));
}

HeadlessGame::~HeadlessGame()
{
    close();
}

void HeadlessGame::run(unsigned maxGF)
{
    AsyncChecksum checksum;
    gameStartTime_ = std::chrono::steady_clock::now();
    auto nextReport = gameStartTime_ + std::chrono::seconds(1);

    game_.start(false);

    while(em_.getCurrentGF() < maxGF && !game_.isGameFinished() && !(testInput_ && testInput_->IsFinished()))
    {
        if(wzReplay_)
            wzReplay_->BeginTick(game_);
        // In the actual game, the network frame intervall is based on ping (highestPing < NFW-length < 20*gf_length).
        bool isnfw = em_.getCurrentGF() % 20 == 0;

        if(isnfw)
        {
            if(replay_.isRecording())
                checksum = AsyncChecksum::create(game_);
            if(testInput_)
                CallTestFrame();
            for(unsigned playerId = 0; playerId < world_.getNumPlayers(); ++playerId)
            {
                world_.getPlayer(playerId);
                AIPlayer* player = players_[playerId].get();
                PlayerGameCommands cmds;
                cmds.gcs = player->fetchGameCommands();
                if(testInput_)
                {
                    for(gc::GameCommandPtr& gc : testInput_->fetchGameCommands(playerId))
                        cmds.gcs.push_back(std::move(gc));
                }

                if(wzReplay_)
                    wzReplay_->Input(playerId, cmds);
                if(replay_.isRecording() && !cmds.gcs.empty())
                {
                    cmds.checksum = checksum;
                    replay_.addGameCommand(em_.getCurrentGF(), playerId, cmds);
                }

                for(const gc::GameCommandPtr& gc : cmds.gcs)
                    gc->execute(world_, player->getPlayerId());
            }
        }

        for(auto& player : players_)
            player->runGF(em_.getCurrentGF(), isnfw);

        game_.runGF();

        if(wzReplay_)
            wzReplay_->EndTick(game_);
        if(replay_.isRecording())
            replay_.updateLastGF(em_.getCurrentGF());

        if(std::chrono::steady_clock::now() > nextReport)
        {
            nextReport += std::chrono::seconds(1);
            printState();
        }
        if(frameDelay_.count() > 0)
            std::this_thread::sleep_for(frameDelay_);
    }
    printState();
}

HeadlessGame::ReplayCheck HeadlessGame::PlayReplay(Replay& replay)
{
    // Every command of every player is in the replay, AI ones included; running the AIs would issue them twice
    players_.clear();
    ReplayCheck result;
    gameStartTime_ = std::chrono::steady_clock::now();
    auto nextReport = gameStartTime_ + std::chrono::seconds(1);

    game_.start(false);

    std::optional<unsigned> nextGF = replay.readGF();
    while(em_.getCurrentGF() < replay.getLastGF() && !game_.isGameFinished())
    {
        const unsigned curGF = em_.getCurrentGF();
        // Recorded before the first command of the frame was executed (see Run), so compare against the same point
        const AsyncChecksum checksum = AsyncChecksum::create(game_);
        while(nextGF && *nextGF == curGF)
        {
            const auto cmd = replay.readCommand();
            if(const auto* gameCmd = boost::variant2::get_if<Replay::GameCommand>(&cmd))
            {
                for(const gc::GameCommandPtr& gc : gameCmd->cmds.gcs)
                    gc->execute(world_, gameCmd->player);
                const AsyncChecksum& recorded = gameCmd->cmds.checksum;
                if(recorded.randChecksum != 0)
                {
                    ++result.numChecked;
                    if(recorded != checksum && result.numAsync++ == 0)
                    {
                        result.firstAsyncGF = curGF;
                        result.expected = recorded;
                        result.actual = checksum;
                    }
                }
            }
            nextGF = replay.readGF();
        }
        if(nextGF && *nextGF < curGF)
            throw std::runtime_error("Replay commands out of order at GF " + std::to_string(*nextGF));

        game_.runGF();

        if(std::chrono::steady_clock::now() > nextReport)
        {
            nextReport += std::chrono::seconds(1);
            printState();
        }
    }
    printState();
    result.endGF = em_.getCurrentGF();
    result.commandsLeft = nextGF.has_value();
    return result;
}

void HeadlessGame::close()
{
    bnw::cout << '\n';

    if(replay_.isRecording())
    {
        replay_.stopRecording();
        bnw::cout << "Replay written to " << canonical(replayPath_) << '\n';
    }

    replay_.close();

    if(wzReplay_)
    {
        const uint64_t ticks = wzReplay_->Finish();
        bnw::cout << "Warpzone replay written to " << wzReplay_->getPath() << " (" << ticks << " ticks)\n";
        wzReplay_.reset();
    }
}

void HeadlessGame::RecordWzReplay(const bfs::path& path, unsigned random_init, const bool stream)
{
    bfs::remove(path);
    warpzone::replays::StartState start;
    start.mapId = warpzone::replays::FileId(map_);
    start.mapChecksum = warpzone::replays::ChecksumOf(map_);
    if(!luaPath_.empty())
    {
        start.luaId = warpzone::replays::FileId(luaPath_);
        start.luaChecksum = warpzone::replays::ChecksumOf(luaPath_);
    }
    start.seed = random_init;
    start.ggs = game_.ggs_;
    std::vector<warpzone::replays::Recorder::Seat> seats;
    for(unsigned i = 0; i < playerInfos_.size(); ++i)
    {
        start.players.push_back(playerInfos_[i]);
        if(playerInfos_[i].isUsed())
            seats.push_back({i, playerInfos_[i].ps == PlayerState::AI, playerInfos_[i].name});
    }
    wzReplay_ = warpzone::replays::Recorder::start(path, game_, std::move(start), seats, stream);
    if(!wzReplay_)
        throw std::runtime_error("Warpzone replay could not be recorded (built without libwarpzone?)");
}

void HeadlessGame::StartPlayback()
{
    players_.clear();
    game_.start(false);
}

void HeadlessGame::PlaybackStep(const std::vector<warpzone::replays::SeatInput>& inputs)
{
    for(const auto& input : inputs)
    {
        if(input.player >= world_.getNumPlayers())
            throw std::runtime_error("Replay input for a player the map does not have");
        // A player left, was swapped or handed to the computer before this frame
        if(input.state)
        {
            GamePlayer& player = world_.getPlayer(input.player);
            player.ps = input.state->ps;
            player.aiInfo = input.state->ai;
            ++numSlotChanges_;
        }
        for(const gc::GameCommandPtr& gc : input.cmds.gcs)
            gc->execute(world_, static_cast<uint8_t>(input.player));
    }
    game_.runGF();
}

void HeadlessGame::ShowLuaOutput()
{
    if(world_.hasLua())
        world_.getLua().setSuppressStdout(false);
}

void HeadlessGame::LoadTestScript(const bfs::path& path)
{
    if(!world_.hasLua())
        throw std::runtime_error("--test-script needs --lua");
    if(!world_.getLua().getState().dofile(path.string()))
        throw std::runtime_error("Failed to load test script: " + path.string());
    bnw::cout << "Test script loaded: " << path << '\n';
}

void HeadlessGame::EnableTestInput()
{
    if(!world_.hasLua())
        throw std::runtime_error("Test input needs a Lua script (--lua)");
    kaguya::State& state = world_.getLua().getState();
    TestInput::Register(state);
    testInput_ = std::make_unique<TestInput>(world_);
    state["test"] = testInput_.get();
}

void HeadlessGame::CallTestFrame()
{
    kaguya::LuaRef onTestFrame = world_.getLua().getState()["onTestFrame"];
    if(onTestFrame.type() == LUA_TFUNCTION)
        onTestFrame.call<void>(em_.getCurrentGF());
}

void HeadlessGame::CheckTestEnd()
{
    if(!world_.hasLua())
        throw std::runtime_error("Test mode needs a Lua script (--lua)");
    kaguya::LuaRef onTestEnd = world_.getLua().getState()["onTestEnd"];
    if(onTestEnd.type() != LUA_TFUNCTION)
        throw std::runtime_error("Test script has no onTestEnd() function");
    onTestEnd.call<void>(em_.getCurrentGF());
}

void HeadlessGame::recordReplay(const bfs::path& path, unsigned random_init)
{
    // Remove old replay
    bfs::remove(path);

    replayPath_ = path;

    MapInfo mapInfo;
    mapInfo.filepath = map_;
    mapInfo.mapData.compressFromFile(mapInfo.filepath, &mapInfo.mapChecksum);
    mapInfo.type = MapType::OldMap;

    if(!luaPath_.empty() && bfs::exists(luaPath_))
    {
        mapInfo.luaFilepath = luaPath_;
        mapInfo.luaData.compressFromFile(luaPath_, &mapInfo.luaChecksum);
    }

    for(auto& player : world_.getPlayers())
        replay_.addPlayer(player);
    replay_.ggs = game_.ggs_;
    if(!replay_.startRecording(path, mapInfo, random_init))
        throw std::runtime_error("Replayfile could not be opened!");
}

void HeadlessGame::saveGame(const bfs::path& path) const
{
    // Remove old savegame
    bfs::remove(path);

    Savegame save;
    for(auto& player : world_.getPlayers())
        save.addPlayer(player);
    save.ggs = game_.ggs_;
    save.ggs.exploration = Exploration::Disabled; // no FOW
    save.start_gf = em_.getCurrentGF();
    save.sgd.makeSnapshot(game_);
    save.save(path, "AI Battle");

    bnw::cout << "Savegame written to " << canonical(path) << '\n';
}

void HeadlessGame::printState()
{
    HeadlessStats stats;
    stats.currentGF = em_.getCurrentGF();
    stats.gameTime =
      std::chrono::duration_cast<std::chrono::milliseconds>(SPEED_GF_LENGTHS[GameSpeed::Normal] * em_.getCurrentGF());
    stats.wallTime =
      std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - gameStartTime_);
    stats.gfPerSecond = em_.getCurrentGF() - lastReportGf_;
    statsPrinter_.print(stats, world_);
    lastReportGf_ = em_.getCurrentGF();
}

void HeadlessGame::PrintResult() const
{
    bnw::cout << "Result: gf=" << em_.getCurrentGF() << " finished=" << (game_.isGameFinished() ? 1 : 0) << std::endl;
    unsigned idx = 0;
    for(const auto& player : world_.getPlayers())
    {
        bnw::cout << "Result: player=" << idx++ << " level=" << static_cast<unsigned>(player.aiInfo.level)
                  << " defeated=" << (player.isDefeated() ? 1 : 0)
                  << " country=" << player.getStatisticCurrentValue(StatisticType::Country)
                  << " buildings=" << player.getStatisticCurrentValue(StatisticType::Buildings)
                  << " military=" << player.getStatisticCurrentValue(StatisticType::Military)
                  << " gold=" << player.getStatisticCurrentValue(StatisticType::Gold) << std::endl;
    }
}

std::vector<PlayerInfo> generatePlayerInfo(const std::vector<AI::Info>& ais, const std::vector<Team>& teams,
                                           const std::vector<bool>& closed)
{
    std::vector<PlayerInfo> ret;
    for(const AI::Info& ai : ais)
    {
        PlayerInfo pi;
        pi.ps = PlayerState::AI;
        pi.aiInfo = ai;
        switch(ai.type)
        {
            case AI::Type::Default: pi.name = "AIJH " + std::to_string(ret.size()); break;
            case AI::Type::Dummy:
            default: pi.name = "Dummy " + std::to_string(ret.size()); break;
        }
        pi.nation = Nation::Romans;
        pi.team = (ret.size() < teams.size()) ? teams[ret.size()] : Team::None;
        pi.color = PLAYER_COLORS[ret.size() % PLAYER_COLORS.size()];
        if(ret.size() < closed.size() && closed[ret.size()])
        {
            pi.ps = PlayerState::Locked;
            pi.name.clear();
        }
        ret.push_back(pi);
    }
    return ret;
}
