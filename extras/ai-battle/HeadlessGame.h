// Copyright (C) 2005 - 2026 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "AsyncChecksum.h"
#include "Game.h"
#include "HeadlessConsole.h"
#include "ILocalGameState.h"
#include "Replay.h"
#include "TestInput.h"
#include "ai/AIPlayer.h"
#include "warpzone/Replays.h"
#include "gameTypes/AIInfo.h"
#include "gameTypes/TeamTypes.h"
#include <boost/filesystem.hpp>
#include <chrono>
#include <limits>
#include <vector>

class GameWorld;
class GlobalGameSettings;
class EventManager;

/// Run an ai-only game without user-interface.
class HeadlessGame
{
public:
    /// teams: optional per-player team assignment (index -> Team). Players sharing a team get start
    /// pacts (ally + non-aggression), so only opposing teams fight. Defaults to no teams.
    /// closed[i]: slot i stays empty ("--ai none"), e.g. header slots a co-op mission does not use (ROADMAP 13g)
    HeadlessGame(const GlobalGameSettings& ggs, const boost::filesystem::path& map, const std::vector<AI::Info>& ais,
                 const boost::filesystem::path& luaPath = {}, const std::vector<Team>& teams = {},
                 const std::vector<bool>& closed = {});
    /// s25coop: the players as stored in a replay
    HeadlessGame(const GlobalGameSettings& ggs, const boost::filesystem::path& map,
                 const std::vector<PlayerInfo>& players, const boost::filesystem::path& luaPath);
    ~HeadlessGame();

    void run(unsigned maxGF = std::numeric_limits<unsigned>::max());
    void close();

    /// s25coop test mode: show the script's rttr:Log output
    void ShowLuaOutput();
    /// s25coop test mode: run a second script in the same Lua state as the map's script (--lua), e.g. to wrap
    /// a campaign mission's event handlers with checks and to add onTestEnd
    void LoadTestScript(const boost::filesystem::path& path);
    /// s25coop test mode: give the scripts the global `test` (see TestInput) and call their onTestFrame(gf) at
    /// every network frame, before the commands of that frame are collected
    void EnableTestInput();
    /// s25coop test mode: call the script's onTestEnd(), which asserts on the final game state.
    /// Throws LuaExecutionError on a failed assertion, std::runtime_error if there is no such function.
    void CheckTestEnd();

    /// s25coop test mode: the state checksum as used for async detection, to compare two runs
    AsyncChecksum getChecksum() const { return AsyncChecksum::create(game_); }
    /// One machine-readable line per player for the arena (tools/ai/arena.py): "Result: ..."
    void PrintResult() const;

    struct ReplayCheck
    {
        unsigned numChecked = 0; ///< Command sets that carried a checksum
        unsigned numAsync = 0;   ///< ... of which did not match the replayed game
        unsigned firstAsyncGF = 0;
        AsyncChecksum expected, actual; ///< at firstAsyncGF
        unsigned endGF = 0;        ///< Where the replayed game stopped; before the recorded end = it finished early
        bool commandsLeft = false; ///< Recorded commands the replayed game never reached
    };
    /// s25coop test mode: replay the commands of a replay loaded with loadGameData instead of running the AIs, up to
    /// its last GF, and compare every recorded checksum with the replayed game (as the client does when watching one)
    ReplayCheck PlayReplay(Replay& replay);

    void recordReplay(const boost::filesystem::path& path, unsigned random_init);
    /// s25coop (ROADMAP B11): also record a Warpzone replay (.wzreplay) of the game Run plays
    /// stream (B11e): spectators can be fed from it (GetWzStream)
    void RecordWzReplay(const boost::filesystem::path& path, unsigned random_init, bool stream = false);
    std::shared_ptr<warpzone::replays::StreamSource> GetWzStream() const
    {
        return wzReplay_ ? wzReplay_->GetStream() : nullptr;
    }
    /// Run no faster than one game frame per this long (B11e: a hosted game spectators watch in real time)
    void SetFrameDelay(std::chrono::milliseconds delay) { frameDelay_ = delay; }
    /// s25coop: play a Warpzone replay: no AIs (their commands are in the replay), start the game
    void StartPlayback();
    /// s25coop: one frame of a Warpzone replay: these players' commands, then the frame
    void PlaybackStep(const std::vector<warpzone::replays::SeatInput>& inputs);
    const Game& GetGame() const { return game_; }
    /// Slot states a Warpzone replay changed (players who left, swaps)
    unsigned GetNumSlotChanges() const { return numSlotChanges_; }
    void saveGame(const boost::filesystem::path& path) const;

private:
    void printState();
    void CallTestFrame();

    struct LocalState : ILocalGameState
    {
        // No local player: every player is an AI, and a campaign script's mission statement for player 0 would
        // otherwise open a window, which headless has no graphics for (crashed on MISS200)
        unsigned getPlayerId() const override { return 0xFFFFFFFF; }
        bool isHost() const override { return true; }
        std::string formatGFTime(unsigned) const override { return ""; }
        void systemChat(const std::string&) override {}
    };

    LocalState localState_;
    boost::filesystem::path map_;
    std::vector<PlayerInfo> playerInfos_;
    Game game_;
    GameWorld& world_;
    EventManager& em_;
    std::vector<std::unique_ptr<AIPlayer>> players_;

    std::unique_ptr<warpzone::replays::Recorder> wzReplay_;
    Replay replay_;
    boost::filesystem::path replayPath_;
    boost::filesystem::path luaPath_;
    std::unique_ptr<TestInput> testInput_;

    unsigned lastReportGf_ = 0;
    unsigned numSlotChanges_ = 0;
    std::chrono::steady_clock::time_point gameStartTime_;
    std::chrono::milliseconds frameDelay_{0};
    StatsTablePrinter statsPrinter_;
};
