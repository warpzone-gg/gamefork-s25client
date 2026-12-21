// Copyright (C) 2026 s25coop contributors
//
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "BasePlayerInfo.h"
#include "GlobalGameSettings.h"
#include "network/PlayerGameCommands.h"
#include <boost/filesystem/path.hpp>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

class Game;

/// Warpzone replays (ROADMAP item 10, B11; docs/kit.md "Replays" of the platform): a game started from a map is
/// recorded into a .wzreplay file next to RttR's own .rpl. Unlike the .rpl it holds nothing of the original game:
/// its first (and only) keyframe is a StartState that names the map and script by id, and the viewer's own copy
/// supplies them. Inputs are the commands each player (= seat) executed in a game frame (= tick).
namespace warpzone::replays {

/// Everything needed to set the game up again, without the map's data and without names.
struct StartState
{
    std::string mapId; ///< "<RTTR_GAME>/DATA/MAPS/MISS200.WLD", or "?/<file name>" outside the known folders
    uint32_t mapChecksum = 0;
    std::string luaId; ///< empty: no script
    uint32_t luaChecksum = 0;
    unsigned seed = 0;
    GlobalGameSettings ggs;
    std::vector<BasePlayerInfo> players; ///< names left out

    std::vector<uint8_t> Encode() const;
    /// nullopt: not a start state of this build's format
    static std::optional<StartState> Decode(const uint8_t* data, size_t len);
};

/// The id of a file: its path from the data folder it lives in, else only its name (never a home folder).
std::string FileId(const boost::filesystem::path& file);
/// Where the viewer has the file with this id and checksum; `preferred` first when given. Empty: not here.
boost::filesystem::path ResolveFile(const std::string& id, uint32_t checksum,
                                    const boost::filesystem::path& preferred = {});
uint32_t ChecksumOf(const boost::filesystem::path& file);

/// The 64-bit state hash of the game (AsyncChecksum), the same on every platform.
uint64_t StateHash(const Game& game);

/// A player's slot state as far as the simulation reads it. It changes outside the commands (a player left and the
/// computer plays on, an in-game swap), so a seat's input carries it whenever it changed.
struct SeatState
{
    PlayerState ps;
    AI::Info ai;
    bool operator==(const SeatState& o) const { return ps == o.ps && ai.type == o.ai.type && ai.level == o.ai.level; }
    bool operator!=(const SeatState& o) const { return !(*this == o); }
};

/// One seat's input of one tick: a new slot state (applied first), then the player's game commands (no checksum).
struct SeatInput
{
    unsigned player = 0;
    std::optional<SeatState> state;
    PlayerGameCommands cmds;
};
std::vector<uint8_t> EncodeInput(const PlayerGameCommands& cmds, const std::optional<SeatState>& state = {});
/// Throws on damaged data.
SeatInput DecodeInput(unsigned player, const uint8_t* data, size_t len);

/// The header's game_version and build of this binary.
std::string GameVersion();
std::string BuildId();

/// What a viewer shows of a replay's header (JSON as written by Recorder)
struct HeaderInfo
{
    std::string gameVersion;
    std::string build;
    int64_t started = 0; ///< unix seconds
    /// Seat -> name of the people who played there (bots have none; several on one seat joined with " & ")
    std::map<unsigned, std::string> names;
    /// Server account ids of the participants (B11c: the uploader must be one of them)
    std::set<int64_t> accounts;
};
/// nullopt: not a header of this game
std::optional<HeaderInfo> ParseHeader(const std::string& json);
/// The first tick of a Desyncs() list, nullopt when there is none
std::optional<uint64_t> FirstDesyncTick(const std::string& desyncsJson);
/// The file of --warpzone-replay <file> (or --warpzone-replay=<file>) in the command line; empty: none
boost::filesystem::path LaunchFile(const std::vector<std::string>& args);
/// Extension of the Warpzone replay files
constexpr const char* fileExtension = ".wzreplay";

/// B11e: the writer of a streaming recording, shared with the spectator feed on the Warpzone bridge's thread
/// (libwarpzone's feed reads the writer when it pumps). Whoever touches `writer` holds `mutex`; the writer is null
/// until the first frame and again once the recording ended, so a feed reading a stale one never happens.
/// The writer and the feed are plain data in libwarpzone (no client, no thread-local state; checked in its source,
/// crates/capi/src/replays.rs), so using them from two threads one at a time is safe.
struct StreamSource
{
    std::recursive_mutex mutex;
    void* writer = nullptr; ///< wz_replay_writer*
    /// A feed reads the writer (set by the bridge); then Finish lets it send the held-back end first.
    bool feeding = false;
    /// Finish asks for the end without the delay; the bridge answers with `ended` once it sent it.
    bool ending = false;
    bool ended = false;
};

/// Records the game it is given into one .wzreplay. All calls on the game's thread. Without libwarpzone, Start
/// returns nullptr.
class Recorder
{
public:
    struct Seat
    {
        unsigned player;
        bool bot;
        std::string name; ///< in the header's participants only; empty for a bot
        /// Server account ids of the people playing this seat here (B11c; header only, several = archon)
        std::vector<int64_t> accounts = {};
        /// B11d: the seat's land, soldiers and buildings are charted (stats "p<seat+1>-land" ...). Start sets it
        /// for seats that own an HQ or land once the game runs (not splitscreen helper slots without a tribe).
        bool charted = false;
    };
    /// Game frames between two stat samples (10 s of game time)
    static constexpr unsigned statTicks = 200;
    /// The stat key of a seat: "p1-land" for seat 0 (players are numbered from 1 in the game)
    static std::string StatKey(unsigned seat, const char* what);
    /// The header JSON Start writes (exposed for tests); declares the stats of the charted seats
    static std::string HeaderJson(const StartState& start, const std::vector<Seat>& seats, int64_t started);
    /// Writes the start state as the first keyframe. Call before the game's first frame.
    /// stream (B11e): the recording is also offered to spectators (GetStream, Bridge::SetSpectatorStream).
    static std::unique_ptr<Recorder> start(const boost::filesystem::path& file, const Game& game, StartState start,
                                           const std::vector<Seat>& seats, bool stream = false);
    /// The writer for a spectator feed; null unless started with stream
    std::shared_ptr<StreamSource> GetStream() const;
    ~Recorder();

    /// At the start of every frame, before its commands run: notes slot states that changed since the last frame
    /// (the first call also opens the file, so its first checksum is the started game before frame 0)
    void BeginTick(const Game& game);
    /// The commands the player executes in the coming frame (before runGF); empty ones are skipped
    void Input(unsigned player, const PlayerGameCommands& cmds);
    /// After the frame ran
    void EndTick(const Game& game);
    /// Closes the file (also done by the destructor); returns the number of ticks recorded
    uint64_t Finish();
    const boost::filesystem::path& getPath() const { return path_; }

    struct Impl;

private:
    Recorder(std::unique_ptr<Impl> impl, boost::filesystem::path path);
    std::unique_ptr<Impl> impl_;
    boost::filesystem::path path_;
};

/// Plays a .wzreplay through callbacks of the caller's game. Without libwarpzone, Open returns nullptr.
class Player
{
public:
    struct Callbacks
    {
        /// Set the game up from the start state (again: also for a seek); false: cannot (map missing ...)
        std::function<bool(const StartState&)> restore;
        /// Apply these players' slot states and commands, then run one frame
        std::function<void(uint64_t tick, const std::vector<SeatInput>&)> step;
        std::function<uint64_t()> hash;
    };
    static std::unique_ptr<Player> open(const boost::filesystem::path& file, Callbacks callbacks);
    ~Player();

    std::string Header() const;
    /// The recording's last tick (exclusive end, = number of ticks) and whether the file was cut off
    struct Info
    {
        uint64_t endTick = 0;
        bool truncated = false;
    };
    Info GetInfo() const;
    /// Loads the first keyframe; false on error (LastError)
    bool start();
    /// One tick: 1, 0 at the end, -1 on error
    int Step();
    uint64_t Tick() const;
    /// Ticks where the game differed from the recording: [{"tick","expected","actual"}]
    std::string Desyncs() const;
    /// B11d, for the charts: [{"tick","key","value"}] and the timeline: [{"tick","kind","data"}]
    std::string Stats() const;
    std::string Events() const;
    const std::string& LastError() const { return error_; }

    struct Impl;

private:
    explicit Player(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> impl_;
    std::string error_;
};

/// B11e: a spectator's copy of a game someone hosts. The stream (the bytes of the host's .wzreplay, delayed) arrives
/// on Warpzone's spectator channel; Advance loads its keyframe through `restore` and then steps the game like a
/// replay, comparing the recorded checksums. Without libwarpzone, Create returns nullptr.
class Spectator
{
public:
    static std::unique_ptr<Spectator> create(Player::Callbacks callbacks);
    ~Spectator();
    /// Bytes of the stream as they arrived; false on damaged data (LastError)
    bool Receive(const uint8_t* data, size_t len);
    /// Run up to maxTicks ticks of what arrived: how many ran, -1 on error (LastError)
    int64_t Advance(uint64_t maxTicks);
    /// -1 until the keyframe is loaded
    int64_t Tick() const;
    /// As Player::Desyncs
    std::string Desyncs() const;
    const std::string& LastError() const { return error_; }

    struct Impl;

private:
    explicit Spectator(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> impl_;
    std::string error_;
};

} // namespace warpzone::replays
