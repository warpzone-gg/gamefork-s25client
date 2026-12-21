// Copyright (C) 2005 - 2026 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "GlobalGameSettings.h"
#include "HeadlessGame.h"
#include "QuickStartGame.h"
#include "RTTR_Version.h"
#include "Replay.h"
#include "RttrConfig.h"
#include "Settings.h"
#include "addons/Addon.h"
#include "addons/AddonBool.h"
#include "addons/AddonList.h"
#include "addons/const_addons.h"
#include "ai/random.h"
#include "files.h"
#include "lua/LuaInterfaceBase.h"
#include "random/Random.h"
#include "gameTypes/MapInfo.h"
#include "gameTypes/TeamTypes.h"
#include "s25util/Log.h"
#include "s25util/StringConversion.h"
#include "s25util/System.h"
#include "warpzone/WarpzoneBridge.h"

#include <boost/filesystem.hpp>
#include <boost/nowide/args.hpp>
#include <boost/nowide/filesystem.hpp>
#include <boost/nowide/iostream.hpp>
#include <boost/program_options.hpp>
#include <boost/property_tree/ini_parser.hpp>
#include <chrono>
#include <iomanip>
#include <sstream>
#include <thread>
#if BOOST_VERSION >= 109000
#    include <optional>
using std::optional;
#else
#    include <boost/optional.hpp>
using boost::optional;
#endif

namespace bnw = boost::nowide;
namespace bfs = boost::filesystem;
namespace po = boost::program_options;

static void loadAddonsFromIni(GlobalGameSettings& ggs, const bfs::path& iniPath)
{
    if(!bfs::exists(iniPath))
        throw std::runtime_error("Settings file not found: " + iniPath.string());

    boost::property_tree::ptree tree;
    boost::property_tree::read_ini(iniPath.string(), tree);

    if(tree.empty()) // empty file -> nothing to configure, that's fine
        return;

    // Anything else is intentional configuration, so surface mistakes as hard errors instead of
    // silently ignoring them (a mistyped section or key/value would otherwise go unnoticed).
    const auto addons = tree.get_child_optional("addons");
    if(!addons)
        throw std::runtime_error("No [addons] section in " + iniPath.string());

    unsigned loaded = 0;
    for(const auto& entry : *addons)
    {
        AddonId id{};
        unsigned value = 0;
        try
        {
            id = static_cast<AddonId>(s25util::fromStringClassic<unsigned>(entry.first));
            value = entry.second.get_value<unsigned>();
        } catch(const std::exception&)
        {
            throw std::runtime_error("Invalid addon entry '" + entry.first + "' in " + iniPath.string());
        }
        if(!ggs.getAddon(id)) // unknown/unsupported addon id
            throw std::runtime_error("Unknown addon id '" + entry.first + "' in " + iniPath.string());
        ggs.setSelection(id, value);
        ++loaded;
    }
    bnw::cout << "Loaded " << loaded << " addon settings from " << iniPath << '\n';
}

/// Replays a replay without AIs and compares the checksums recorded with its commands against the replayed game.
/// Coop and network games rely on every machine computing the same game from the same commands; a replay that does
/// not replay in sync means that is broken. Exit codes: 0 in sync, 3 async, 1 unusable replay, 2 Lua error.
static int checkReplay(const bfs::path& path, optional<unsigned> seedOverride)
{
    Replay replay;
    MapInfo mapInfo;
    if(!replay.loadHeader(path) || !replay.loadGameData(mapInfo))
    {
        bnw::cerr << "Invalid replay " << path << ": " << replay.getLastErrorMsg() << std::endl;
        return 1;
    }
    if(mapInfo.type != MapType::OldMap)
    {
        bnw::cerr << "Only replays that start from a map can be checked, not from a savegame" << std::endl;
        return 1;
    }

    // The map and its script travel inside the replay, as they do for a network game
    struct TmpDir
    {
        bfs::path path = bfs::temp_directory_path() / bfs::unique_path("s25coop-replay-%%%%-%%%%-%%%%");
        TmpDir() { bfs::create_directories(path); }
        ~TmpDir()
        {
            boost::system::error_code ec;
            bfs::remove_all(path, ec);
        }
    } tmpDir;
    const bfs::path mapPath = tmpDir.path / mapInfo.filepath.filename();
    if(!mapInfo.mapData.decompressToFile(mapPath))
    {
        bnw::cerr << "Could not unpack the map from the replay" << std::endl;
        return 1;
    }
    bfs::path luaPath;
    if(mapInfo.luaData.uncompressedLength)
    {
        luaPath = bfs::path(mapPath).replace_extension("lua");
        if(!mapInfo.luaData.decompressToFile(luaPath))
        {
            bnw::cerr << "Could not unpack the Lua script from the replay" << std::endl;
            return 1;
        }
    }

    std::vector<PlayerInfo> players;
    for(unsigned i = 0; i < replay.getNumPlayers(); ++i)
        players.emplace_back(replay.getPlayer(i));

    const unsigned seed = seedOverride ? *seedOverride : replay.getSeed();
    RANDOM.init(seed);
    bnw::cout << "Checking replay " << path << " (" << replay.getNumPlayers() << " players, " << replay.getLastGF()
              << " GF, seed " << seed << ")" << std::endl;

    HeadlessGame game(replay.ggs, mapPath, std::move(players), luaPath);
    const HeadlessGame::ReplayCheck result = game.PlayReplay(replay);
    bnw::cout << "Final state: " << game.getChecksum() << std::endl;
    game.close();

    if(result.numAsync > 0)
    {
        bnw::cout << "Replay ASYNC at GF " << result.firstAsyncGF << ": recorded " << result.expected << ", replayed "
                  << result.actual << " (" << result.numAsync << " of " << result.numChecked << " checksums differ)"
                  << std::endl;
        return 3;
    }
    // The recording stops where its game ended, so a replayed game that ends sooner went a different way
    if(result.endGF != replay.getLastGF() || result.commandsLeft)
    {
        bnw::cout << "Replay ASYNC at GF " << result.endGF << ": the replayed game ended before the recording did (GF "
                  << replay.getLastGF() << (result.commandsLeft ? ", commands left" : "") << ")" << std::endl;
        return 3;
    }
    if(result.numChecked == 0)
    {
        bnw::cerr << "The replay holds no checksums, so nothing was checked" << std::endl;
        return 1;
    }
    bnw::cout << "Replay in sync: " << result.numChecked << " checksums" << std::endl;
    return 0;
}

/// s25coop (ROADMAP B11): play a Warpzone replay through libwarpzone's player, which compares every recorded
/// checksum with the replayed game
static int checkWzReplay(const bfs::path& path, const bfs::path& mapOverride, const bfs::path& luaOverride,
                         optional<unsigned> seedOverride)
{
    std::unique_ptr<HeadlessGame> game;
    std::string problem;
    warpzone::replays::Player::Callbacks callbacks;
    callbacks.restore = [&](const warpzone::replays::StartState& start) {
        game.reset(); // one world at a time
        const bfs::path map = warpzone::replays::ResolveFile(start.mapId, start.mapChecksum, mapOverride);
        if(map.empty())
        {
            problem = "map " + start.mapId + " is not in this installation";
            return false;
        }
        bfs::path lua;
        if(!start.luaId.empty())
        {
            lua = warpzone::replays::ResolveFile(start.luaId, start.luaChecksum, luaOverride);
            if(lua.empty())
            {
                problem = "script " + start.luaId + " is not in this installation";
                return false;
            }
        }
        std::vector<PlayerInfo> players;
        for(const BasePlayerInfo& player : start.players)
            players.emplace_back(player);
        RANDOM.init(seedOverride ? *seedOverride : start.seed);
        game = std::make_unique<HeadlessGame>(start.ggs, map, std::move(players), lua);
        game->StartPlayback();
        return true;
    };
    callbacks.step = [&](uint64_t, const std::vector<warpzone::replays::SeatInput>& inputs) {
        game->PlaybackStep(inputs);
    };
    callbacks.hash = [&]() { return game ? warpzone::replays::StateHash(game->GetGame()) : 0; };

    auto player = warpzone::replays::Player::open(path, std::move(callbacks));
    if(!player)
    {
        bnw::cerr << "Cannot open Warpzone replay " << path << " (built without libwarpzone?)" << std::endl;
        return 1;
    }
    bnw::cout << "Checking Warpzone replay " << path << ": " << player->Header() << std::endl;
    if(!player->start())
    {
        bnw::cerr << "Cannot start the replay: " << (problem.empty() ? player->LastError() : problem) << std::endl;
        return 1;
    }
    int result;
    while((result = player->Step()) > 0) {}
    if(result < 0)
    {
        bnw::cerr << "Replay failed at tick " << player->Tick() << ": " << player->LastError() << std::endl;
        return 1;
    }
    bnw::cout << "Final state: " << game->getChecksum() << std::endl;
    bnw::cout << "Slot changes: " << game->GetNumSlotChanges() << std::endl;
    bnw::cout << "Replay stats: " << player->Stats() << std::endl;
    bnw::cout << "Replay events: " << player->Events() << std::endl;
    const std::string desyncs = player->Desyncs();
    if(desyncs != "[]")
    {
        bnw::cout << "Replay ASYNC: " << desyncs.substr(0, 400) << std::endl;
        return 3;
    }
    bnw::cout << "Replay in sync: " << player->Tick() << " ticks" << std::endl;
    return 0;
}

namespace {
template<class T>
bool waitUntil(const T& ready, std::chrono::seconds timeout)
{
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while(!ready())
    {
        if(std::chrono::steady_clock::now() > deadline)
            return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    return true;
}
} // namespace

/// s25coop (ROADMAP B11e): watch a Warpzone room as a spectator: the host's game arrives delayed and is simulated
/// here headless; libwarpzone compares every recorded checksum. Stops after `ticks` ticks.
static int watchWzRoom(const std::string& room, const std::string& home, uint64_t ticks, const bfs::path& mapOverride,
                       const bfs::path& luaOverride, optional<unsigned> seedOverride, std::chrono::seconds timeout)
{
    std::unique_ptr<HeadlessGame> game;
    std::string problem;
    warpzone::replays::Player::Callbacks callbacks;
    callbacks.restore = [&](const warpzone::replays::StartState& start) {
        game.reset();
        const bfs::path map = warpzone::replays::ResolveFile(start.mapId, start.mapChecksum, mapOverride);
        bfs::path lua;
        if(!start.luaId.empty())
            lua = warpzone::replays::ResolveFile(start.luaId, start.luaChecksum, luaOverride);
        if(map.empty() || (!start.luaId.empty() && lua.empty()))
        {
            problem = "map or script " + start.mapId + " is not in this installation";
            return false;
        }
        std::vector<PlayerInfo> players;
        for(const BasePlayerInfo& player : start.players)
            players.emplace_back(player);
        RANDOM.init(seedOverride ? *seedOverride : start.seed);
        game = std::make_unique<HeadlessGame>(start.ggs, map, std::move(players), lua);
        game->StartPlayback();
        bnw::cout << "Spectator: keyframe loaded (" << start.mapId << ")" << std::endl;
        return true;
    };
    callbacks.step = [&](uint64_t, const std::vector<warpzone::replays::SeatInput>& inputs) {
        game->PlaybackStep(inputs);
    };
    callbacks.hash = [&]() { return game ? warpzone::replays::StateHash(game->GetGame()) : 0; };
    auto spectator = warpzone::replays::Spectator::create(std::move(callbacks));
    if(!spectator)
    {
        bnw::cerr << "No spectator receiver (built without libwarpzone?)" << std::endl;
        return 1;
    }
    warpzone::Bridge bridge;
    const auto began = std::chrono::steady_clock::now();
    bridge.start(rttr::version::getVersion(), {}, home);
    bridge.Watch(room, "");
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    int result = 0;
    bool watching = false;
    while(true)
    {
        const auto status = bridge.GetStatus();
        if(status.state == warpzone::State::Failed)
        {
            bnw::cerr << "Cannot watch the room: " << status.error << std::endl;
            result = 1;
            break;
        }
        if(!watching && status.state == warpzone::State::Watching)
        {
            watching = true;
            bnw::cout << "Spectator: watching room " << room << std::endl;
        }
        for(const auto& chunk : bridge.TakeSpectatorData())
        {
            if(!spectator->Receive(chunk.data(), chunk.size()))
            {
                bnw::cerr << "Damaged stream: " << spectator->LastError() << std::endl;
                result = 1;
            }
        }
        if(result)
            break;
        const int64_t now = spectator->Tick();
        if(now >= 0 && static_cast<uint64_t>(now) >= ticks)
        {
            bnw::cout << "Spectator: tick " << now << " after "
                      << std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - began)
                           .count()
                      << " ms" << std::endl;
            break;
        }
        const uint64_t room_left = now < 0 ? ticks : ticks - static_cast<uint64_t>(now);
        if(spectator->Advance(std::min<uint64_t>(room_left, 500)) < 0)
        {
            bnw::cerr << "Spectator failed at tick " << spectator->Tick() << ": "
                      << (problem.empty() ? spectator->LastError() : problem) << std::endl;
            result = 1;
            break;
        }
        if(std::chrono::steady_clock::now() > deadline)
        {
            bnw::cerr << "Timeout: the spectator reached tick " << spectator->Tick() << " of " << ticks << std::endl;
            result = 1;
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    bridge.Leave();
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    bridge.stop();
    if(result)
        return result;
    if(game)
        bnw::cout << "Final state: " << game->getChecksum() << std::endl;
    const std::string desyncs = spectator->Desyncs();
    if(desyncs != "[]")
    {
        bnw::cout << "Spectator ASYNC: " << desyncs.substr(0, 400) << std::endl;
        return 3;
    }
    bnw::cout << "Spectator in sync: " << spectator->Tick() << " ticks" << std::endl;
    return 0;
}

int main(int argc, char** argv)
{
    bnw::nowide_filesystem();
    bnw::args _(argc, argv);

    po::options_description desc("Allowed options");
    struct
    {
        std::string map;
        std::vector<std::string> ais;
        optional<std::string> teams;
        std::string objective, wares;
        optional<std::string> replayPath;
        optional<std::string> savegamePath;
        optional<std::string> lua_path;
        optional<std::string> settingsPath;
        optional<std::string> test_script_path;
        optional<std::string> check_replay_path;
        optional<std::string> wz_replay_path;
        optional<std::string> check_wz_replay_path;
        optional<std::string> wz_host_home, wz_watch_room;
        std::string wz_home;
        unsigned wz_watch_ticks = 0, wz_timeout = 120, gf_ms = 0;
        bool testMode = false;
        bool seedGiven = false;
        unsigned random_init =
          static_cast<unsigned>(std::chrono::high_resolution_clock::now().time_since_epoch().count());
        unsigned randomAiInit = random_init;
        unsigned maxGF = std::numeric_limits<unsigned>::max();
    } opts;
    // clang-format off
    desc.add_options()
        ("help,h", "Show help")
        ("map,m", po::value(&opts.map),"Map to load (required unless --check-replay)")
        ("ai", po::value(&opts.ais),"AI player(s) to add (aijh | dummy) (required unless --check-replay)")
        ("teams", po::value(&opts.teams),"Team assignment, e.g. \"0,1;2,3\" for a 2v2 (groups separated by ';', player indices by ','). Allied players get start pacts.")
        ("objective", po::value(&opts.objective)->default_value("domination"),"domination(default) | conquer | none (campaign missions: the script decides)")
        ("wares", po::value(&opts.wares)->default_value("normal"),"Starting wares: vlow | low | normal (default) | alot")
        ("settings", po::value(&opts.settingsPath),"INI file with an [addons] section to configure addon settings (optional)")
        ("replay", po::value(&opts.replayPath),"Filename to write replay to (optional)")
        ("save", po::value(&opts.savegamePath),"Filename to write savegame to (optional)")
        ("lua", po::value(&opts.lua_path),"Lua script to execute during the game (optional)")
        ("random_init", po::value(&opts.random_init),"Seed value for the random number generator (optional)")
        ("random_ai_init", po::value(&opts.randomAiInit),"Seed value for the AI random number generator (optional)")
        ("maxGF", po::value(&opts.maxGF),"Maximum number of game frames to run (optional)")
        ("test", "Test mode: needs --lua; the script's onTestEnd(gf) asserts on the final state, onTestFrame(gf) may issue commands through the global test. Exit code 2 on any Lua error or failed assertion")
        ("test-script", po::value(&opts.test_script_path),"Test mode: a second script run in the map script's Lua state, e.g. checks around a campaign mission (optional)")
        ("check-replay", po::value(&opts.check_replay_path),"Test mode: replay this replay headless and check that it stays in sync with the recorded game. Exit code 3 if not. --random_init overrides the recorded seed (to prove the check can fail)")
        ("wz-replay", po::value(&opts.wz_replay_path),"Also record a Warpzone replay (.wzreplay) to this file (optional)")
        ("check-wz-replay", po::value(&opts.check_wz_replay_path),"Test mode: play this Warpzone replay headless (map and script from this installation; --map/--lua point at them if they are elsewhere) and check every recorded checksum. Exit code 3 on a desync. --random_init overrides the recorded seed")
        ("wz-host", po::value(&opts.wz_host_home),"B11e test: host a Warpzone room as the identity in this Warpzone home and stream the game (needs --wz-replay) to its spectators; prints the room id, waits for the spectators to leave at the end")
        ("wz-watch", po::value(&opts.wz_watch_room),"B11e test: watch this Warpzone room as a spectator (identity from --wz-home) headless up to --wz-watch-ticks; exit code 3 on a desync. --random_init overrides the streamed seed")
        ("wz-home", po::value(&opts.wz_home),"Warpzone home of the spectator's identity")
        ("wz-watch-ticks", po::value(&opts.wz_watch_ticks),"Ticks to watch")
        ("wz-timeout", po::value(&opts.wz_timeout),"Seconds the Warpzone test modes wait at most (default 120)")
        ("gf-ms", po::value(&opts.gf_ms),"Run no faster than one game frame per this many milliseconds")
        ("version", "Show version information and exit")
        ;
    // clang-format on

    const auto printHelp = [&](std::ostream& os) {
        os << desc
           << "\nNote: path arguments support the <RTTR_USERDATA> placeholder "
              "(game data folder: SAVES, REPLAYS, MAPS, PRESETS)."
           << std::endl;
    };

    if(argc == 1)
    {
        printHelp(bnw::cerr);
        return 1;
    }

    try
    {
        po::variables_map options;
        po::store(po::command_line_parser(argc, argv).options(desc).run(), options);

        if(options.count("help"))
        {
            printHelp(bnw::cout);
            return 0;
        }
        if(options.count("version"))
        {
            bnw::cout << rttr::version::getTitle() << " v" << rttr::version::getVersion() << "-"
                      << rttr::version::getRevision() << std::endl
                      << "Compiled with " << System::getCompilerName() << " for " << System::getOSName() << std::endl;
            return 0;
        }

        po::notify(options);
        opts.testMode = options.count("test") > 0;
        opts.seedGiven = options.count("random_init") > 0;
        if(!opts.check_replay_path && !opts.check_wz_replay_path && !opts.wz_watch_room
           && (!options.count("map") || !options.count("ai")))
            throw std::runtime_error("--map and --ai are required");
    } catch(const std::exception& e)
    {
        bnw::cerr << "Error: " << e.what() << std::endl;
        printHelp(bnw::cerr);
        return 1;
    }

    try
    {
        // We print arguments and seed in order to be able to reproduce crashes.
        for(int i = 0; i < argc; ++i)
            bnw::cout << argv[i] << " ";
        bnw::cout << std::endl;
        bnw::cout << "random_init: " << opts.random_init << std::endl;
        bnw::cout << "random_ai_init: " << opts.randomAiInit << std::endl;
        bnw::cout << std::endl;

        RTTRCONFIG.init();
        // Lua errors and the AI log to file; without this that is ./logs, and a missing folder there turned
        // every Lua error into "Could not open logs/... for writing"
        const bfs::path logDir = RTTRCONFIG.expandPath(s25::folders::logs);
        bfs::create_directories(logDir);
        LOG.setLogFilepath(logDir);
        RANDOM.init(opts.random_init);
        AI::getRandomGenerator().seed(opts.randomAiInit);

        if(opts.check_replay_path)
            return checkReplay(RTTRCONFIG.expandPath(*opts.check_replay_path),
                               opts.seedGiven ? optional<unsigned>(opts.random_init) : optional<unsigned>());

        if(opts.check_wz_replay_path)
            return checkWzReplay(RTTRCONFIG.expandPath(*opts.check_wz_replay_path),
                                 opts.map.empty() ? bfs::path() : RTTRCONFIG.expandPath(opts.map),
                                 opts.lua_path ? RTTRCONFIG.expandPath(*opts.lua_path) : bfs::path(),
                                 opts.seedGiven ? optional<unsigned>(opts.random_init) : optional<unsigned>());

        if(opts.wz_watch_room)
            return watchWzRoom(*opts.wz_watch_room, opts.wz_home, opts.wz_watch_ticks,
                               opts.map.empty() ? bfs::path() : RTTRCONFIG.expandPath(opts.map),
                               opts.lua_path ? RTTRCONFIG.expandPath(*opts.lua_path) : bfs::path(),
                               opts.seedGiven ? optional<unsigned>(opts.random_init) : optional<unsigned>(),
                               std::chrono::seconds(opts.wz_timeout));

        const bfs::path mapPath = RTTRCONFIG.expandPath(opts.map);
        // "--ai none": an empty slot (header slots a co-op mission script does not use, ROADMAP 13g)
        std::vector<bool> closed;
        std::vector<std::string> aiNames = opts.ais;
        for(auto& name : aiNames)
        {
            closed.push_back(name == "none");
            if(closed.back())
                name = "dummy";
        }
        const std::vector<AI::Info> ais = parseAIOptions(aiNames);

        GlobalGameSettings ggs;
        if(opts.objective == "domination")
            ggs.objective = GameObjective::TotalDomination;
        else if(opts.objective == "conquer")
            ggs.objective = GameObjective::Conquer3_4;
        else if(opts.objective == "none")
            ggs.objective = GameObjective::None;
        else
        {
            bnw::cerr << "unknown objective: " << opts.objective << std::endl;
            return 1;
        }

        if(opts.wares == "vlow")
            ggs.startWares = StartWares::VLow;
        else if(opts.wares == "low")
            ggs.startWares = StartWares::Low;
        else if(opts.wares == "normal")
            ggs.startWares = StartWares::Normal;
        else if(opts.wares == "alot")
            ggs.startWares = StartWares::ALot;
        else
        {
            bnw::cerr << "Unknown wares value: " << opts.wares << std::endl;
            return 1;
        }

        if(opts.settingsPath)
        {
            loadAddonsFromIni(ggs, RTTRCONFIG.expandPath(*opts.settingsPath));

            bnw::cout << "settings: " << RTTRCONFIG.expandPath(*opts.settingsPath) << std::endl;
            bnw::cout << "addon selections (non-default only):" << std::endl;
            for(unsigned i = 0; i < ggs.getNumAddons(); ++i)
            {
                unsigned status = 0;
                const Addon* addon = ggs.getAddon(i, status);
                if(addon && status != addon->getDefaultStatus())
                {
                    bnw::cout << "  [0x" << std::hex << std::setw(8) << std::setfill('0')
                              << static_cast<unsigned>(addon->getId()) << std::dec << "] " << addon->getName() << " = ";
                    if(const auto* listAddon = dynamic_cast<const AddonList*>(addon))
                        bnw::cout << listAddon->getOptionName(status);
                    else if(dynamic_cast<const AddonBool*>(addon))
                        bnw::cout << (status ? "True" : "False");
                    else
                        bnw::cout << status;
                    bnw::cout << std::endl;
                }
            }
        }

        // Team assignment, e.g. "0,1;2,3". Player index -> Team (Team1, Team2, ...).
        std::vector<Team> teams;
        if(opts.teams)
        {
            std::stringstream groups(*opts.teams);
            std::string group;
            unsigned teamIdx = 0;
            while(std::getline(groups, group, ';'))
            {
                const Team team = static_cast<Team>(static_cast<uint8_t>(Team::Team1) + teamIdx);
                std::stringstream members(group);
                std::string idx;
                while(std::getline(members, idx, ','))
                {
                    if(idx.empty())
                        continue;
                    const auto p = static_cast<unsigned>(std::stoul(idx));
                    if(p >= teams.size())
                        teams.resize(p + 1, Team::None);
                    teams[p] = team;
                }
                ++teamIdx;
            }
        }

        HeadlessGame game(ggs, mapPath, ais, opts.lua_path ? RTTRCONFIG.expandPath(*opts.lua_path) : bfs::path{},
                          teams, closed);
        if(opts.replayPath)
            game.recordReplay(RTTRCONFIG.expandPath(*opts.replayPath), opts.random_init);
        // B11e: a room whose spectators get the game as it is recorded
        std::unique_ptr<warpzone::Bridge> host;
        if(opts.wz_host_home)
        {
            if(!opts.wz_replay_path)
                throw std::runtime_error("--wz-host needs --wz-replay");
            host = std::make_unique<warpzone::Bridge>();
            host->start(rttr::version::getVersion(), {}, *opts.wz_host_home);
            host->SetSpectatorsAllowed(true);
            host->Host(0, 2, "ai-battle spectator test", false, "");
            if(!waitUntil([&] { return host->GetStatus().state == warpzone::State::Hosting
                                       || host->GetStatus().state == warpzone::State::Failed; },
                          std::chrono::seconds(opts.wz_timeout))
               || host->GetStatus().state != warpzone::State::Hosting)
            {
                bnw::cerr << "Cannot host a Warpzone room: " << host->GetStatus().error << std::endl;
                return 1;
            }
            bnw::cout << "Warpzone room: " << host->GetStatus().room << std::endl;
        }
        if(opts.wz_replay_path)
            game.RecordWzReplay(RTTRCONFIG.expandPath(*opts.wz_replay_path), opts.random_init, host != nullptr);
        if(host)
            host->SetSpectatorStream(game.GetWzStream());
        if(opts.gf_ms)
            game.SetFrameDelay(std::chrono::milliseconds(opts.gf_ms));

        const bool testMode = opts.testMode;
        if(testMode)
        {
            if(!opts.lua_path)
            {
                bnw::cerr << "--test needs --lua" << std::endl;
                return 1;
            }
            game.ShowLuaOutput();
            game.EnableTestInput();
            if(opts.test_script_path)
                game.LoadTestScript(RTTRCONFIG.expandPath(*opts.test_script_path));
        }

        game.run(opts.maxGF);
        if(!testMode)
            game.PrintResult();
        if(testMode)
        {
            game.CheckTestEnd();
            // Same map, seeds and GF must give the same line: tests/coop/checkDeterminism.cmake compares two runs
            bnw::cout << "Final state: " << game.getChecksum() << std::endl;
            // What the mission scripts recorded as campaign progress (tests/coop: CoopCampaign_*)
            for(const auto& progress : SETTINGS.campaigns.createSaveData())
                bnw::cout << "Campaign progress: " << progress.first << "=" << progress.second << std::endl;
            bnw::cout << "TEST PASSED" << std::endl;
        }
        game.close();
        if(host)
        {
            // The recording is finished, its end sent without the delay. Keep the room until the spectators have
            // seen what they wanted and left
            waitUntil([&] { return host->GetStatus().spectators > 0; }, std::chrono::seconds(5));
            bnw::cout << "Spectators at the end: " << host->GetStatus().spectators << std::endl;
            waitUntil([&] { return host->GetStatus().spectators == 0; }, std::chrono::seconds(opts.wz_timeout));
            host->SetSpectatorStream(nullptr);
            host->Leave();
            std::this_thread::sleep_for(std::chrono::milliseconds(300));
            host->stop();
        }
        if(opts.savegamePath)
            game.saveGame(RTTRCONFIG.expandPath(*opts.savegamePath));
    } catch(const LuaExecutionError& e)
    {
        // Also while the script starts (onStart, onSettingsReady ...): a test must never pass on that
        bnw::cerr << "Lua error: " << e.what() << std::endl;
        return 2;
    } catch(const std::exception& e)
    {
        bnw::cerr << e.what() << std::endl;
        return 1;
    }

    return 0;
}
