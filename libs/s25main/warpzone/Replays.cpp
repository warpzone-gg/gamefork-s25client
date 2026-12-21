// Copyright (C) 2026 s25coop contributors
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "Replays.h"
#include "Mods.h"
#include "AsyncChecksum.h"
#include "Game.h"
#include "GamePlayer.h"
#include "world/GameWorld.h"
#include "RTTR_Version.h"
#include "RttrConfig.h"
#include "files.h"
#include "network/PlayerGameCommands.h"
#include "s25util/Log.h"
#include "s25util/Serializer.h"
#include <boost/algorithm/string/predicate.hpp>
#include <boost/filesystem.hpp>
#include <boost/nowide/convert.hpp>
#include <boost/nowide/fstream.hpp>
#include <boost/property_tree/json_parser.hpp>
#include <boost/property_tree/ptree.hpp>
#include <sstream>
#include <array>
#include <chrono>
#include <cstdio>
#include <exception>
#include <map>
#include <stdexcept>
#include <thread>
#ifdef RTTR_WITH_WARPZONE
#    include <warpzone.h>
#endif

namespace bfs = boost::filesystem;

namespace warpzone::replays {
namespace {
    constexpr const char* magic = "S25WZR";
    /// Raise when StartState changes; a replay records the exact build anyway
    constexpr uint8_t formatVersion = 1;
    /// RttR's normal speed: 20 game frames per second
    constexpr unsigned tickRate = 20;
    /// Only the first keyframe: a later one would be RttR's whole world, i.e. the original map's data.
    /// The viewer seeks by starting over and running forward, which RttR does fast.
    constexpr const char* recordOptions = "{\"keyframe_ticks\":4000000000}";
    /// B11e: the same, read by a spectator feed as it is written
    constexpr const char* streamOptions = "{\"keyframe_ticks\":4000000000,\"stream\":true}";

    /// Data folders a map or script may live in, as the placeholder form that is stored
    constexpr std::array<const char*, 3> roots{"<RTTR_GAME>", "<RTTR_RTTR>", "<RTTR_USERDATA>"};
    /// Where a file known only by name ("?/<name>") is searched
    constexpr std::array<const char*, 11> searchFolders{
      s25::folders::mapsPlayed,   s25::folders::mapsOwn,          s25::folders::mapsRttr,
      s25::folders::mapsSea,      s25::folders::mapsOther,        s25::folders::mapsCampaign,
      s25::folders::mapsContinents, s25::folders::mapsNew,        s25::folders::mapsOld,
      s25::folders::campaignsBuiltin, s25::folders::campaignsUser};

    std::string jsonString(const std::string& s)
    {
        std::string out = "\"";
        for(const char c : s)
        {
            switch(c)
            {
                case '"': out += "\\\""; break;
                case '\\': out += "\\\\"; break;
                case '\n': out += "\\n"; break;
                case '\r': out += "\\r"; break;
                case '\t': out += "\\t"; break;
                default:
                    if(static_cast<unsigned char>(c) < 0x20)
                    {
                        char buf[8];
                        const auto code = static_cast<unsigned>(static_cast<unsigned char>(c));
                        std::snprintf(buf, sizeof(buf), "\\u%04x", code);
                        out += buf;
                    } else
                        out += c;
            }
        }
        return out + "\"";
    }

    bool isInside(const bfs::path& root, const bfs::path& file, bfs::path& relative)
    {
        boost::system::error_code ec;
        const bfs::path canonRoot = bfs::canonical(root, ec);
        if(ec)
            return false;
        const bfs::path canonFile = bfs::canonical(file, ec);
        if(ec)
            return false;
        auto itRoot = canonRoot.begin();
        auto itFile = canonFile.begin();
        for(; itRoot != canonRoot.end(); ++itRoot, ++itFile)
        {
            if(itFile == canonFile.end() || *itRoot != *itFile)
                return false;
        }
        relative.clear();
        for(; itFile != canonFile.end(); ++itFile)
            relative /= *itFile;
        return !relative.empty();
    }

    std::string fileName(const std::string& id)
    {
        const auto pos = id.find_last_of('/');
        return pos == std::string::npos ? id : id.substr(pos + 1);
    }
} // namespace

std::optional<HeaderInfo> ParseHeader(const std::string& json)
{
    namespace pt = boost::property_tree;
    try
    {
        pt::ptree tree;
        std::istringstream in(json);
        pt::read_json(in, tree);
        if(tree.get<std::string>("game", "") != "s25coop")
            return std::nullopt;
        HeaderInfo info;
        info.gameVersion = tree.get<std::string>("game_version", "");
        info.build = tree.get<std::string>("build", "");
        info.started = tree.get<int64_t>("started", 0);
        if(const auto participants = tree.get_child_optional("participants"))
        {
            for(const auto& entry : *participants)
            {
                const auto seat = entry.second.get_optional<unsigned>("seat");
                const auto name = entry.second.get_optional<std::string>("name");
                if(seat && name && !name->empty() && *name != "null")
                {
                    std::string& names = info.names[*seat];
                    names += (names.empty() ? "" : " & ") + *name;
                }
                if(const auto account = entry.second.get_optional<int64_t>("account"))
                    info.accounts.insert(*account);
            }
        }
        return info;
    } catch(const std::exception&)
    {
        return std::nullopt;
    }
}

std::optional<uint64_t> FirstDesyncTick(const std::string& desyncsJson)
{
    // [{"tick":123,...},...]: only the first entry matters
    const auto pos = desyncsJson.find("\"tick\"");
    if(pos == std::string::npos)
        return std::nullopt;
    const auto colon = desyncsJson.find(':', pos);
    if(colon == std::string::npos)
        return std::nullopt;
    try
    {
        return std::stoull(desyncsJson.substr(colon + 1));
    } catch(const std::exception&)
    {
        return std::nullopt;
    }
}

bfs::path LaunchFile(const std::vector<std::string>& args)
{
    constexpr const char* option = "--warpzone-replay";
    for(size_t i = 0; i < args.size(); ++i)
    {
        if(args[i] == option && i + 1 < args.size())
            return bfs::path(args[i + 1]);
        if(args[i].rfind(std::string(option) + "=", 0) == 0)
            return bfs::path(args[i].substr(std::string(option).size() + 1));
    }
    return {};
}

std::vector<uint8_t> StartState::Encode() const
{
    Serializer ser;
    ser.pushString(magic);
    ser.pushUnsignedChar(formatVersion);
    ser.pushLongString(mapId);
    ser.pushUnsignedInt(mapChecksum);
    ser.pushLongString(luaId);
    ser.pushUnsignedInt(luaChecksum);
    ser.pushUnsignedInt(seed);
    ggs.serialize(ser);
    ser.pushUnsignedInt(BasePlayerInfo::getCurrentVersion());
    ser.pushUnsignedInt(players.size());
    for(BasePlayerInfo player : players)
    {
        player.name.clear();
        player.serialize(ser, false);
    }
    return std::vector<uint8_t>(ser.getData(), ser.getData() + ser.getLength());
}

std::optional<StartState> StartState::Decode(const uint8_t* data, size_t len)
{
    try
    {
        Serializer ser(data, static_cast<unsigned>(len));
        if(ser.popString() != magic || ser.popUnsignedChar() != formatVersion)
            return std::nullopt;
        StartState state;
        state.mapId = ser.popLongString();
        state.mapChecksum = ser.popUnsignedInt();
        state.luaId = ser.popLongString();
        state.luaChecksum = ser.popUnsignedInt();
        state.seed = ser.popUnsignedInt();
        state.ggs.deserialize(ser);
        const int playerVersion = static_cast<int>(ser.popUnsignedInt());
        const unsigned numPlayers = ser.popUnsignedInt();
        if(numPlayers > 64)
            return std::nullopt;
        for(unsigned i = 0; i < numPlayers; ++i)
            state.players.emplace_back(ser, playerVersion, false);
        return state;
    } catch(const std::exception&)
    {
        return std::nullopt;
    }
}

std::string FileId(const bfs::path& file)
{
    for(const char* root : roots)
    {
        bfs::path relative;
        if(isInside(RTTRCONFIG.expandPath(root), file, relative))
            return std::string(root) + "/" + relative.generic_string();
    }
    return "?/" + file.filename().string();
}

uint32_t ChecksumOf(const bfs::path& file)
{
    // FNV-1a over the bytes; 0 = unreadable
    boost::nowide::ifstream in(file, std::ios::binary);
    if(!in)
        return 0;
    uint32_t hash = 2166136261u;
    std::array<char, 65536> buf;
    while(in)
    {
        in.read(buf.data(), buf.size());
        for(std::streamsize i = 0; i < in.gcount(); ++i)
        {
            hash ^= static_cast<uint8_t>(buf[i]);
            hash *= 16777619u;
        }
    }
    return hash ? hash : 1;
}

bfs::path ResolveFile(const std::string& id, uint32_t checksum, const bfs::path& preferred)
{
    boost::system::error_code ec;
    if(!preferred.empty() && bfs::is_regular_file(preferred, ec) && ChecksumOf(preferred) == checksum)
        return preferred;
    if(boost::starts_with(id, "<RTTR_"))
    {
        try
        {
            const bfs::path direct = RTTRCONFIG.expandPath(id);
            if(bfs::is_regular_file(direct, ec) && ChecksumOf(direct) == checksum)
                return direct;
        } catch(const std::exception&)
        {}
    }
    // Same name and content elsewhere: a map downloaded from a host, a moved data folder, an active mod ...
    const std::string name = fileName(id);
    std::vector<bfs::path> dirs;
    for(const char* folder : searchFolders)
        dirs.push_back(RTTRCONFIG.expandPath(folder));
    for(const auto& mod : mods::active().mods)
        dirs.push_back(mod.files);
    for(const bfs::path& dir : dirs)
    {
        if(!bfs::is_directory(dir, ec))
            continue;
        for(bfs::recursive_directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec))
        {
            if(it.depth() > 3)
                it.disable_recursion_pending();
            if(boost::iequals(it->path().filename().string(), name) && bfs::is_regular_file(it->path(), ec)
               && ChecksumOf(it->path()) == checksum)
                return it->path();
        }
    }
    return {};
}

uint64_t StateHash(const Game& game)
{
    const AsyncChecksum cs = AsyncChecksum::create(game);
    uint64_t hash = 14695981039346656037ull;
    for(const uint32_t v : {cs.randChecksum, cs.objCt, cs.objIdCt, cs.eventCt, cs.evInstanceCt})
    {
        for(int i = 0; i < 4; ++i)
        {
            hash ^= (v >> (8 * i)) & 0xFF;
            hash *= 1099511628211ull;
        }
    }
    return hash;
}

std::vector<uint8_t> EncodeInput(const PlayerGameCommands& cmds, const std::optional<SeatState>& state)
{
    Serializer ser;
    ser.pushUnsignedChar(static_cast<uint8_t>(gc::Deserializer::getCurrentVersion()));
    ser.pushUnsignedChar(state ? 1 : 0);
    if(state)
    {
        ser.pushUnsignedChar(static_cast<uint8_t>(state->ps));
        state->ai.serialize(ser);
    }
    ser.pushUnsignedInt(cmds.gcs.size());
    for(const gc::GameCommandPtr& gc : cmds.gcs)
        gc->serialize(ser);
    return std::vector<uint8_t>(ser.getData(), ser.getData() + ser.getLength());
}

SeatInput DecodeInput(unsigned player, const uint8_t* data, size_t len)
{
    Serializer raw(data, static_cast<unsigned>(len));
    const unsigned version = raw.popUnsignedChar();
    if(version > gc::Deserializer::getCurrentVersion())
        throw std::runtime_error("Replay input from a newer build");
    SeatInput input;
    input.player = player;
    const unsigned flags = raw.popUnsignedChar();
    if(flags & 1)
    {
        const unsigned ps = raw.popUnsignedChar();
        if(ps > static_cast<unsigned>(PlayerState::AI))
            throw std::runtime_error("Damaged replay input");
        input.state = SeatState{static_cast<PlayerState>(ps), AI::Info(raw)};
    }
    gc::Deserializer ser(raw, version);
    const unsigned num = ser.popUnsignedInt();
    if(num > ser.getBytesLeft())
        throw std::runtime_error("Damaged replay input");
    input.cmds.gcs.resize(num);
    for(gc::GameCommandPtr& gc : input.cmds.gcs)
        gc = gc::GameCommand::deserialize(ser);
    return input;
}

std::string GameVersion()
{
    return rttr::version::getVersion();
}

std::string BuildId()
{
    return rttr::version::getVersion() + "+" + rttr::version::getShortRevision();
}

// ---------------------------------------------------------------------------------------------------------------
std::string Recorder::HeaderJson(const StartState& start, const std::vector<Seat>& seats, const int64_t started)
{
    std::string header = "{\"game\":\"s25coop\",\"game_version\":" + jsonString(GameVersion())
                         + ",\"build\":" + jsonString(BuildId()) + ",\"seed\":" + std::to_string(start.seed)
                         + ",\"tick_rate\":" + std::to_string(tickRate) + ",\"started\":" + std::to_string(started)
                         + ",\"seats\":[";
    std::string participants;
    const auto addParticipant = [&participants](const std::string& row) {
        if(!participants.empty())
            participants += ',';
        participants += row;
    };
    for(const Seat& seat : seats)
    {
        if(header.back() != '[')
            header += ',';
        header += "{\"seat\":" + std::to_string(seat.player) + ",\"bot\":" + (seat.bot ? "true" : "false") + "}";
        const std::string seatField = "{\"seat\":" + std::to_string(seat.player);
        const std::string nameField =
          !seat.bot && !seat.name.empty() ? ",\"name\":" + jsonString(seat.name) : std::string();
        // One row per account (the server keeps several rows on a seat); the seat's name goes with the first only
        for(size_t i = 0; i < seat.accounts.size(); ++i)
            addParticipant(seatField + ",\"account\":" + std::to_string(seat.accounts[i]) + (i == 0 ? nameField : "")
                           + "}");
        if(seat.accounts.empty() && !nameField.empty())
            addParticipant(seatField + nameField + "}");
    }
    header += "],\"participants\":[" + participants + "],\"stats\":[";
    bool firstStat = true;
    for(const Seat& seat : seats)
    {
        if(!seat.charted)
            continue;
        for(const char* what : {"land", "soldiers", "buildings"})
        {
            header += std::string(firstStat ? "" : ",") + "{\"key\":\"" + StatKey(seat.player, what) + "\"}";
            firstStat = false;
        }
    }
    header += "]}";
    return header;
}

std::string Recorder::StatKey(const unsigned seat, const char* what)
{
    return "p" + std::to_string(seat + 1) + "-" + what;
}

#ifdef RTTR_WITH_WARPZONE

namespace {
    std::string takeString(char* s)
    {
        if(!s)
            return {};
        std::string out(s);
        wz_string_free(s);
        return out;
    }
    std::string lastError()
    {
        const char* e = wz_last_error();
        return e ? e : "?";
    }
    /// The library takes UTF-8 paths
    std::string utf8(const bfs::path& p)
    {
#    ifdef _WIN32
        return boost::nowide::narrow(p.wstring());
#    else
        return p.string();
#    endif
    }
} // namespace

struct Recorder::Impl
{
    std::vector<uint8_t> start;
    const Game* game = nullptr;
    wz_replay_game callbacks{};
    wz_replay_writer* writer = nullptr;
    bool failed = false;
    bfs::path file;
    StartState startState;
    std::vector<Seat> seats;
    int64_t started = 0;
    /// B11d: what the charts and the timeline were last told
    std::vector<bool> defeated;
    unsigned winners = 0;
    bool statsRefused = false;
    /// Slot states as the replay has them so far, and changes not written yet
    std::vector<SeatState> states;
    std::map<unsigned, SeatState> pending;
    bool begun = false;
    /// B11e: shared with the spectator feed; every writer call below happens under its mutex
    std::shared_ptr<StreamSource> source = std::make_shared<StreamSource>();
    bool stream = false;

    /// The writer takes the first keyframe's checksum when it is created: that must be the started game (scripts'
    /// onStart ran), as a viewer has it after restore. So it is created at the first frame, not in Start.
    bool ensureWriter()
    {
        if(failed)
            return false;
        if(writer)
            return true;
        boost::system::error_code ec;
        bfs::create_directories(file.parent_path(), ec);
        // The game runs by now (HQs placed): chart the seats that hold a tribe
        if(game)
        {
            const GameWorld& world = game->world_;
            for(Seat& seat : seats)
            {
                if(seat.player >= world.getNumPlayers())
                    continue;
                const GamePlayer& player = world.getPlayer(seat.player);
                seat.charted = player.getHQPos().isValid()
                               || player.getStatisticCurrentValue(StatisticType::Country) > 0;
            }
        }
        const std::string header = HeaderJson(startState, seats, started);
        writer = wz_replay_writer_create(utf8(file).c_str(), header.c_str(), stream ? streamOptions : recordOptions,
                                         &callbacks, nullptr);
        if(writer && stream)
            source->writer = writer;
        if(!writer)
        {
            failed = true;
            LOG.write("Warpzone replay: cannot record %1% (%2%)\n") % file % lastError();
        }
        return writer != nullptr;
    }

    /// B11d, before the tick ends: a defeat or the victory as a timeline event, and the charted seats' land,
    /// soldiers and buildings every statTicks and at the victory. A refusal is logged and never stops the recording.
    void recordStatsAndEvents(const GameWorld& world)
    {
        const auto refused = [this](const char* what) {
            if(!statsRefused)
                LOG.write("Warpzone replay: %1% refused (%2%)\n") % what % lastError();
            statsRefused = true;
        };
        for(const Seat& seat : seats)
        {
            if(seat.player >= world.getNumPlayers() || seat.player >= defeated.size() || defeated[seat.player])
                continue;
            if(world.getPlayer(seat.player).isDefeated())
            {
                defeated[seat.player] = true;
                const std::string data = "{\"seat\":" + std::to_string(seat.player) + "}";
                if(wz_replay_writer_event(writer, "defeated", data.c_str()) != 0)
                    refused("event");
            }
        }
        bool sample = wz_replay_writer_tick(writer) % Recorder::statTicks == 0;
        if(!winners && world.GetWinners())
        {
            winners = world.GetWinners();
            std::string list;
            for(unsigned i = 0; i < 32; ++i)
            {
                if(winners & (1u << i))
                    list += (list.empty() ? "" : ",") + std::to_string(i);
            }
            const std::string data = "{\"seats\":[" + list + "]}";
            if(wz_replay_writer_event(writer, "victory", data.c_str()) != 0)
                refused("event");
            sample = true;
        }
        if(!sample)
            return;
        for(const Seat& seat : seats)
        {
            if(!seat.charted || seat.player >= world.getNumPlayers())
                continue;
            const GamePlayer& player = world.getPlayer(seat.player);
            const auto& people = player.getInventory().people;
            const unsigned soldiers = people[Job::Private] + people[Job::PrivateFirstClass] + people[Job::Sergeant]
                                      + people[Job::Officer] + people[Job::General];
            const std::array<std::pair<const char*, unsigned>, 3> values{
              {{"land", player.getStatisticCurrentValue(StatisticType::Country)},
               {"soldiers", soldiers},
               {"buildings", player.getStatisticCurrentValue(StatisticType::Buildings)}}};
            for(const auto& [what, value] : values)
            {
                if(wz_replay_writer_stat(writer, Recorder::StatKey(seat.player, what).c_str(), value) != 0)
                    refused("stat");
            }
        }
    }

    Impl()
    {
        callbacks.user = this;
        callbacks.snapshot = [](void* user, uint8_t* buf, size_t cap) -> size_t {
            const auto& self = *static_cast<Impl*>(user);
            if(buf && cap >= self.start.size())
                std::copy(self.start.begin(), self.start.end(), buf);
            return self.start.size();
        };
        callbacks.restore = [](void*, const uint8_t*, size_t) -> int { return -1; };
        callbacks.step = [](void*, uint64_t, const wz_replay_input*, size_t) {};
        callbacks.checksum = [](void* user) -> uint64_t {
            const auto& self = *static_cast<Impl*>(user);
            try
            {
                return self.game ? StateHash(*self.game) : 0;
            } catch(...)
            {
                return 0;
            }
        };
    }
};

std::unique_ptr<Recorder> Recorder::start(const bfs::path& file, const Game& game, StartState start,
                                          const std::vector<Seat>& seats, const bool stream)
{
    auto impl = std::make_unique<Impl>();
    impl->stream = stream;
    const auto started =
      std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    for(const BasePlayerInfo& player : start.players)
        impl->states.push_back(SeatState{player.ps, player.aiInfo});
    impl->start = start.Encode();
    impl->game = &game;
    impl->file = file;
    impl->seats = seats;
    impl->started = started;
    impl->defeated.assign(start.players.size(), false);
    impl->startState = std::move(start);
    return std::unique_ptr<Recorder>(new Recorder(std::move(impl), file));
}

Recorder::Recorder(std::unique_ptr<Impl> impl, bfs::path path) : impl_(std::move(impl)), path_(std::move(path)) {}

Recorder::~Recorder()
{
    Finish();
}

std::shared_ptr<StreamSource> Recorder::GetStream() const
{
    return impl_->stream ? impl_->source : nullptr;
}

void Recorder::BeginTick(const Game& game)
{
    std::lock_guard<std::recursive_mutex> lock(impl_->source->mutex);
    impl_->game = &game;
    if(impl_->begun || !impl_->ensureWriter())
        return;
    impl_->begun = true;
    const GameWorld& world = game.world_;
    for(unsigned i = 0; i < world.getNumPlayers() && i < impl_->states.size(); ++i)
    {
        const GamePlayer& player = world.getPlayer(i);
        const SeatState now{player.ps, player.aiInfo};
        if(now != impl_->states[i])
        {
            impl_->states[i] = now;
            impl_->pending[i] = now;
        }
    }
}

void Recorder::Input(unsigned player, const PlayerGameCommands& cmds)
{
    std::lock_guard<std::recursive_mutex> lock(impl_->source->mutex);
    if(impl_->game && !impl_->begun)
        BeginTick(*impl_->game);
    if(!impl_->ensureWriter())
        return;
    std::optional<SeatState> state;
    const auto it = impl_->pending.find(player);
    if(it != impl_->pending.end())
    {
        state = it->second;
        impl_->pending.erase(it);
    }
    if(cmds.gcs.empty() && !state)
        return;
    const std::vector<uint8_t> data = EncodeInput(cmds, state);
    if(wz_replay_writer_input(impl_->writer, player, data.data(), data.size()) != 0)
    {
        impl_->failed = true;
        LOG.write("Warpzone replay: recording stopped (%1%)\n") % lastError();
    }
}

void Recorder::EndTick(const Game& game)
{
    std::lock_guard<std::recursive_mutex> lock(impl_->source->mutex);
    if(!impl_->begun)
        BeginTick(game);
    impl_->game = &game;
    // Slot changes of players without commands in this frame
    while(!impl_->pending.empty() && !impl_->failed)
        Input(impl_->pending.begin()->first, PlayerGameCommands());
    impl_->begun = false;
    if(!impl_->ensureWriter())
        return;
    impl_->recordStatsAndEvents(game.world_);
    if(wz_replay_writer_end_tick(impl_->writer, &impl_->callbacks, nullptr) != 0)
    {
        impl_->failed = true;
        LOG.write("Warpzone replay: recording stopped (%1%)\n") % lastError();
    }
}

uint64_t Recorder::Finish()
{
    StreamSource& source = *impl_->source;
    {
        std::lock_guard<std::recursive_mutex> lock(source.mutex);
        source.ending = source.feeding && source.writer && !impl_->failed;
    }
    // The game is over: there is nothing left to hold back from spectators. The bridge's next round sends what the
    // delay kept (a few hundred ms at most; nothing waits when nobody feeds from this recording)
    for(unsigned i = 0; i < 50; ++i)
    {
        {
            std::lock_guard<std::recursive_mutex> lock(source.mutex);
            if(!source.ending || source.ended)
                break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    std::lock_guard<std::recursive_mutex> lock(source.mutex);
    // The feed lets go of it at its next pump
    source.writer = nullptr;
    if(!impl_->writer || impl_->failed)
    {
        if(impl_->writer)
            takeString(wz_replay_writer_finish(impl_->writer));
        impl_->writer = nullptr;
        return 0;
    }
    uint64_t ticks = wz_replay_writer_tick(impl_->writer);
    // A file the library could not finish is cut off: it stays here, never uploaded (0 ticks)
    char* finished = wz_replay_writer_finish(impl_->writer);
    if(!finished)
    {
        LOG.write("Warpzone replay: the recording could not be finished: %1%\n") % lastError();
        ticks = 0;
    }
    takeString(finished);
    impl_->writer = nullptr;
    impl_->game = nullptr;
    return ticks;
}

namespace {
/// The game callbacks of a replay or a spectator stream; exceptions are kept and rethrown after the library call
struct GameCallbacks
{
    Player::Callbacks cb;
    wz_replay_game callbacks{};
    /// A callback threw: rethrown once the library call returned (exceptions must not cross it)
    std::exception_ptr pending;
    std::string restoreError;

    GameCallbacks()
    {
        callbacks.user = this;
        callbacks.snapshot = [](void*, uint8_t*, size_t) -> size_t { return 0; };
        callbacks.restore = [](void* user, const uint8_t* data, size_t len) -> int {
            auto& self = *static_cast<GameCallbacks*>(user);
            try
            {
                const auto state = StartState::Decode(data, len);
                if(!state)
                {
                    self.restoreError = "not a replay of this game's format";
                    return -1;
                }
                return self.cb.restore(*state) ? 0 : -1;
            } catch(...)
            {
                self.pending = std::current_exception();
                return -1;
            }
        };
        callbacks.step = [](void* user, uint64_t tick, const wz_replay_input* inputs, size_t n) {
            auto& self = *static_cast<GameCallbacks*>(user);
            if(self.pending)
                return;
            try
            {
                std::vector<SeatInput> cmds;
                for(size_t i = 0; i < n; ++i)
                    cmds.push_back(DecodeInput(inputs[i].seat, inputs[i].data, inputs[i].len));
                self.cb.step(tick, cmds);
            } catch(...)
            {
                self.pending = std::current_exception();
            }
        };
        callbacks.checksum = [](void* user) -> uint64_t {
            auto& self = *static_cast<GameCallbacks*>(user);
            if(self.pending)
                return 0;
            try
            {
                return self.cb.hash();
            } catch(...)
            {
                self.pending = std::current_exception();
                return 0;
            }
        };
    }
    void rethrow()
    {
        if(pending)
            std::rethrow_exception(std::exchange(pending, nullptr));
    }
};
} // namespace

struct Player::Impl : GameCallbacks
{
    wz_replay* replay = nullptr;
    ~Impl()
    {
        if(replay)
            wz_replay_close(replay);
    }
};

std::unique_ptr<Player> Player::open(const bfs::path& file, Callbacks callbacks)
{
    auto impl = std::make_unique<Impl>();
    impl->cb = std::move(callbacks);
    impl->replay = wz_replay_open(utf8(file).c_str());
    if(!impl->replay)
    {
        LOG.write("Warpzone replay: cannot open %1% (%2%)\n") % file % lastError();
        return nullptr;
    }
    return std::unique_ptr<Player>(new Player(std::move(impl)));
}

Player::Player(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
Player::~Player() = default;

std::string Player::Header() const
{
    return takeString(wz_replay_header(impl_->replay));
}

Player::Info Player::GetInfo() const
{
    Info info;
    namespace pt = boost::property_tree;
    try
    {
        pt::ptree tree;
        std::istringstream in(takeString(wz_replay_info(impl_->replay)));
        pt::read_json(in, tree);
        info.endTick = tree.get<uint64_t>("end_tick", 0);
        info.truncated = tree.get<bool>("truncated", false);
    } catch(const std::exception&)
    {}
    return info;
}

bool Player::start()
{
    impl_->restoreError.clear();
    const int result = wz_replay_start(impl_->replay, &impl_->callbacks);
    impl_->rethrow();
    if(result != 0)
        error_ = impl_->restoreError.empty() ? lastError() : impl_->restoreError;
    return result == 0;
}

int Player::Step()
{
    const int result = wz_replay_step(impl_->replay, &impl_->callbacks);
    impl_->rethrow();
    if(result < 0)
        error_ = lastError();
    return result;
}

uint64_t Player::Tick() const
{
    return wz_replay_tick(impl_->replay);
}

std::string Player::Desyncs() const
{
    return takeString(wz_replay_desyncs(impl_->replay));
}

std::string Player::Stats() const
{
    return takeString(wz_replay_stats(impl_->replay));
}

std::string Player::Events() const
{
    return takeString(wz_replay_events(impl_->replay));
}

struct Spectator::Impl : GameCallbacks
{
    wz_spectator_receiver* receiver = nullptr;
    ~Impl()
    {
        if(receiver)
            wz_spectator_receiver_free(receiver);
    }
};

std::unique_ptr<Spectator> Spectator::create(Player::Callbacks callbacks)
{
    auto impl = std::make_unique<Impl>();
    impl->cb = std::move(callbacks);
    impl->receiver = wz_spectator_receiver_new();
    if(!impl->receiver)
    {
        LOG.write("Warpzone spectator: no receiver (%1%)\n") % lastError();
        return nullptr;
    }
    return std::unique_ptr<Spectator>(new Spectator(std::move(impl)));
}

Spectator::Spectator(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
Spectator::~Spectator() = default;

bool Spectator::Receive(const uint8_t* data, size_t len)
{
    if(wz_spectator_receive(impl_->receiver, data, len) >= 0)
        return true;
    error_ = lastError();
    return false;
}

int64_t Spectator::Advance(uint64_t maxTicks)
{
    impl_->restoreError.clear();
    const int64_t result = wz_spectator_advance(impl_->receiver, &impl_->callbacks, maxTicks);
    impl_->rethrow();
    if(result < 0)
        error_ = impl_->restoreError.empty() ? lastError() : impl_->restoreError;
    return result;
}

int64_t Spectator::Tick() const
{
    return wz_spectator_tick(impl_->receiver);
}

std::string Spectator::Desyncs() const
{
    return takeString(wz_spectator_desyncs(impl_->receiver));
}

#else // without libwarpzone: nothing is recorded or played

struct Recorder::Impl
{};
std::unique_ptr<Recorder> Recorder::start(const bfs::path&, const Game&, StartState, const std::vector<Seat>&, bool)
{
    return nullptr;
}
std::shared_ptr<StreamSource> Recorder::GetStream() const
{
    return nullptr;
}
Recorder::Recorder(std::unique_ptr<Impl> impl, bfs::path path) : impl_(std::move(impl)), path_(std::move(path)) {}
Recorder::~Recorder() = default;
void Recorder::BeginTick(const Game&) {}
void Recorder::Input(unsigned, const PlayerGameCommands&) {}
void Recorder::EndTick(const Game&) {}
uint64_t Recorder::Finish()
{
    return 0;
}

struct Player::Impl
{};
std::unique_ptr<Player> Player::open(const bfs::path&, Callbacks)
{
    return nullptr;
}
Player::Player(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
Player::~Player() = default;
std::string Player::Header() const
{
    return {};
}
Player::Info Player::GetInfo() const
{
    return {};
}
bool Player::start()
{
    return false;
}
int Player::Step()
{
    return -1;
}
uint64_t Player::Tick() const
{
    return 0;
}
std::string Player::Desyncs() const
{
    return "[]";
}
std::string Player::Stats() const
{
    return "[]";
}
std::string Player::Events() const
{
    return "[]";
}

struct Spectator::Impl
{};
std::unique_ptr<Spectator> Spectator::create(Player::Callbacks)
{
    return nullptr;
}
Spectator::Spectator(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
Spectator::~Spectator() = default;
bool Spectator::Receive(const uint8_t*, size_t)
{
    return false;
}
int64_t Spectator::Advance(uint64_t)
{
    return -1;
}
int64_t Spectator::Tick() const
{
    return -1;
}
std::string Spectator::Desyncs() const
{
    return "[]";
}

#endif

} // namespace warpzone::replays
