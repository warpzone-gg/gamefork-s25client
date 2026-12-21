// Copyright (C) 2026 s25coop contributors
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "Warp.h"
#include "RttrConfig.h"
#include "files.h"
#include "warpzone/Accounts.h"
#include "warpzone/Standby.h"
#include "s25util/Log.h"
#include <boost/filesystem.hpp>
#include <boost/property_tree/json_parser.hpp>
#include <boost/property_tree/ptree.hpp>
#include <algorithm>
#include <ctime>
#include <optional>
#include <sstream>
#include <string>
#ifdef RTTR_WITH_WARPZONE
#    include <warpzone.h>
#endif

namespace warpzone::warp {
namespace {
    namespace pt = boost::property_tree;
    namespace bfs = boost::filesystem;

    bool launchRequest = false;
    OnlineRole launchRole = OnlineRole::None;
    std::string launchRoom;
    bool launchRoomIsCode = false;
    std::string launchRoomCode;
    bool launchHandoff = false;
    std::vector<std::string> launchArgs;
    bool onlineWarp = false;
    bool autoHost = false;
    constexpr auto defaultMap = "<RTTR_RTTR>/MAPS/NEW/GreenPlains.SWD";
    std::time_t autoStartAt = 0; // 0 = none
    bool inWarpGame = false;
    bool warpReturn = false;
    std::vector<std::string> players{"primary"};
    std::vector<std::string> launchPlayers;

    std::string setKey()
    {
#ifdef RTTR_WITH_WARPZONE
        std::string csv;
        for(const auto& p : players)
            csv += (csv.empty() ? "" : ",") + p;
        char buf[256];
        const size_t n = wz_warp_player_set_key(csv.c_str(), buf, sizeof(buf));
        if(n > 0 && n < sizeof(buf))
            return std::string(buf, n);
#endif
        return "primary";
    }

    std::optional<pt::ptree> parse(const std::string& json)
    {
        if(json.empty() || json == "null")
            return pt::ptree();
        try
        {
            pt::ptree tree;
            std::istringstream in(json);
            pt::read_json(in, tree);
            return tree;
        } catch(const pt::ptree_error&)
        {
            return std::nullopt;
        }
    }

    /// A save name is a file of the save folder, nothing else.
    bool safeName(const std::string& name)
    {
        return !name.empty() && name.find_first_of("/\\:") == std::string::npos && name[0] != '.'
               && bfs::path(name).extension() == ".sav";
    }
} // namespace

std::string SaveOf(const std::string& stateJson, const std::string& key)
{
    const auto tree = parse(stateJson);
    if(!tree)
        return {};
    const auto child = tree->get_child_optional(pt::ptree::path_type(key, '\0'));
    if(!child)
        return {};
    const std::string save = child->get<std::string>("save", "");
    return safeName(save) ? save : std::string();
}

std::string WithSave(const std::string& stateJson, const std::string& key, const std::string& save,
                     const long long updatedAt)
{
    pt::ptree tree = parse(stateJson).value_or(pt::ptree());
    const pt::ptree::path_type path(key, '\0');
    pt::ptree entry;
    if(const auto existing = tree.get_child_optional(path))
        entry = *existing;
    entry.put("save", save);
    entry.put("updated_at", updatedAt);
    tree.put_child(path, entry);
    std::ostringstream out;
    pt::write_json(out, tree, false);
    std::string json = out.str();
    while(!json.empty() && json.back() == '\n')
        json.pop_back();
    return json;
}

NewGame NewGameOf(const std::string& stateJson, const std::string& key)
{
    NewGame game;
    const auto tree = parse(stateJson);
    if(!tree)
        return game;
    const auto child = tree->get_child_optional(pt::ptree::path_type(key, '\0'));
    if(!child)
        return game;
    game.map = child->get<std::string>("map", "");
    game.lua = child->get<std::string>("lua", "");
    game.aiLevel = std::min(child->get<unsigned>("ai", 0u), 4u); // 4: no computer players
    return game;
}

std::string WithNewGame(const std::string& stateJson, const std::string& key, const NewGame& game,
                        const long long updatedAt)
{
    pt::ptree tree = parse(stateJson).value_or(pt::ptree());
    const pt::ptree::path_type path(key, '\0');
    pt::ptree entry;
    if(const auto existing = tree.get_child_optional(path))
        entry = *existing;
    entry.put("map", game.map);
    entry.put("lua", game.lua);
    entry.put("ai", game.aiLevel);
    // A new match replaces the old one: warp continues it, not an older save.
    entry.erase("save");
    entry.put("updated_at", updatedAt);
    tree.put_child(path, entry);
    std::ostringstream out;
    pt::write_json(out, tree, false);
    std::string json = out.str();
    while(!json.empty() && json.back() == '\n')
        json.pop_back();
    return json;
}

NewGame NewGameSettings()
{
    NewGame game;
    if(const auto state = accounts::SyncGet("_wz.warp"))
        game = NewGameOf(*state, setKey());
    if(game.map.empty() || !bfs::exists(RTTRCONFIG.expandPath(game.map)))
    {
        game.map = defaultMap;
        game.lua.clear();
        game.aiLevel = 0;
    }
    if(!game.lua.empty() && !bfs::exists(RTTRCONFIG.expandPath(game.lua)))
        game.lua.clear();
    if(!bfs::exists(RTTRCONFIG.expandPath(game.map)))
        game.map.clear();
    return game;
}

void RememberNewGame(const std::string& map, const std::string& lua, const unsigned aiLevel)
{
    // Kept portable where possible: the maps that come with the game (and the original's) are found on every device.
    const auto portable = [](const std::string& path) {
        for(const char* folder : {"<RTTR_RTTR>", "<RTTR_GAME>", "<RTTR_USERDATA>"})
        {
            const std::string expanded = RTTRCONFIG.expandPath(folder).string();
            if(!expanded.empty() && path.rfind(expanded, 0) == 0)
                return std::string(folder) + path.substr(expanded.size());
        }
        return path;
    };
    const auto state = accounts::SyncGet("_wz.warp");
    if(!state || map.empty())
        return;
    accounts::SyncSetQueued("_wz.warp",
                            WithNewGame(*state, setKey(),
                                        NewGame{portable(map), lua.empty() ? "" : portable(lua), std::min(aiLevel, 4u)},
                                        static_cast<long long>(std::time(nullptr))));
}

OnlineRole LaunchRole()
{
    return launchRole;
}

std::string LaunchRoom()
{
    return launchRoom;
}

bool LaunchRoomIsCode()
{
    return launchRoomIsCode;
}

std::string LaunchRoomCode()
{
    return launchRoomCode;
}

void SetLaunchRoom(const std::string& room, const std::string& code)
{
    launchRoom = room;
    launchRoomCode = code;
    launchRoomIsCode = false;
}

bool LaunchIsHandoff()
{
    return launchHandoff;
}

const std::vector<std::string>& LaunchArgs()
{
    return launchArgs;
}

void SetOnlineWarp(const bool on)
{
    onlineWarp = on;
}

bool OnlineWarp()
{
    return onlineWarp;
}

void RequestAutoHost()
{
    autoHost = true;
}

bool TakeAutoHost()
{
    const bool r = autoHost;
    autoHost = false;
    return r;
}

std::string WarpRoomVisibility()
{
    // A seamless switch hands the guests the room's code and invite; otherwise (the launcher's Host button, a
    // classic hand-off) the room is listed so the others find it.
    return standby::Active() ? "unlisted" : "public";
}

void ReadLaunch(const std::vector<std::string>& args)
{
    launchArgs = args;
    launchRole = OnlineRole::None;
    launchRoom.clear();
    launchRoomCode.clear();
    launchRoomIsCode = launchHandoff = false;
#ifdef RTTR_WITH_WARPZONE
    std::vector<const char*> argv;
    for(const auto& a : args)
        argv.push_back(a.c_str());
    std::vector<char> buf(8192);
    const size_t n = wz_warp_launch_json(static_cast<int>(argv.size()), argv.data(), buf.data(), buf.size());
    if(n == 0 || n >= buf.size())
        return;
    const auto tree = parse(std::string(buf.data(), n));
    if(!tree)
        return;
    // Online warp: the launcher's Join/Host buttons with --warpzone-warp, or a game switch's hand-off room.
    const auto str = [&tree](const char* key) {
        const std::string v = tree->get<std::string>(key, "");
        return v == "null" ? std::string() : v;
    };
    launchHandoff = !str("handoff_path").empty();
    const auto room = tree->get_child_optional("handoff.room");
    const bool handoffHost = room && room->get<bool>("host", false);
    const bool handoffJoin = room && !room->empty() && !handoffHost;
    if(tree->get<bool>("host", false) || handoffHost)
        launchRole = OnlineRole::Host;
    else if(!str("join").empty() || !str("code").empty() || handoffJoin)
    {
        launchRole = OnlineRole::Join;
        launchRoomIsCode = str("join").empty() && !str("code").empty();
        launchRoom = launchRoomIsCode ? str("code") : str("join");
    }
    launchRequest = tree->get<bool>("warp", false);
    if(const auto list = tree->get_child_optional("players"))
    {
        std::vector<std::string> ids;
        for(const auto& [_, id] : *list)
        {
            if(!id.data().empty())
                ids.push_back(id.data());
        }
        if(!ids.empty())
            players = launchPlayers = ids;
    }
    if(launchRequest)
        LOG.write("Warpzone: warp mode for %1% player(s)%2%\n") % players.size()
          % (launchRole == OnlineRole::Host ? ", hosting" : launchRole == OnlineRole::Join ? ", joining" : "");
#else
    (void)args;
#endif
}

bool TakeLaunchRequest()
{
    const bool r = launchRequest;
    launchRequest = false;
    return r;
}

const std::vector<std::string>& Players()
{
    return players;
}

const std::vector<std::string>& LaunchPlayers()
{
    return launchPlayers;
}

bfs::path ResumeTarget(const bool stateOnly)
{
    const bfs::path folder = RTTRCONFIG.expandPath(s25::folders::save);
    if(const auto state = accounts::SyncGet("_wz.warp"))
    {
        const std::string save = SaveOf(*state, setKey());
        if(!save.empty() && bfs::exists(folder / save))
            return folder / save;
        // Saved on another device: the account's copy (B4).
        if(!save.empty())
        {
            if(const auto cloud = accounts::CloudSaves())
            {
                for(const auto& c : *cloud)
                {
                    if(c.title + ".sav" == save)
                        return bfs::path("cloud:" + c.name);
                }
            }
        }
    }
    if(stateOnly)
        return {};
    // Not known (or not here): the newest save, as Home's "Resume last game".
    bfs::path newest;
    std::time_t newestTime = 0;
    boost::system::error_code ec;
    for(bfs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec))
    {
        boost::system::error_code timeError;
        const std::time_t time = bfs::last_write_time(it->path(), timeError);
        if(it->path().extension() == ".sav" && !timeError && time >= newestTime)
        {
            newestTime = time;
            newest = it->path();
        }
    }
    return newest;
}

void RequestAutoStart()
{
    autoStartAt = std::time(nullptr);
}

bool TakeAutoStart()
{
    const bool r = autoStartAt != 0 && std::time(nullptr) - autoStartAt <= 30;
    autoStartAt = 0;
    return r;
}

void ClearAutoStart()
{
    autoStartAt = 0;
}

bool RememberState(const long long sessionStart)
{
    const bfs::path folder = RTTRCONFIG.expandPath(s25::folders::save);
    bfs::path newest;
    std::time_t newestTime = static_cast<std::time_t>(sessionStart);
    boost::system::error_code ec;
    for(bfs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec))
    {
        boost::system::error_code timeError;
        const std::time_t time = bfs::last_write_time(it->path(), timeError);
        if(it->path().extension() == ".sav" && !timeError && time >= newestTime)
        {
            newestTime = time;
            newest = it->path();
        }
    }
    if(newest.empty())
        return false; // nothing saved in this run: the state stays
    const auto state = accounts::SyncGet("_wz.warp");
    if(!state)
        return false;
    return accounts::SyncSetQueued(
      "_wz.warp", WithSave(*state, setKey(), newest.filename().string(), static_cast<long long>(newestTime)));
}

void SetInWarpGame(const bool on)
{
    inWarpGame = on;
}

bool InWarpGame()
{
    return inWarpGame;
}

void SetWarpReturn(const bool on)
{
    warpReturn = on;
}

bool WarpReturn()
{
    return warpReturn;
}

std::vector<MenuBinding> ParseMenuBindings(const std::string& json)
{
    std::vector<MenuBinding> result;
    const auto tree = parse(json);
    if(!tree)
        return result;
    if(const auto list = tree->get_child_optional("bindings"))
    {
        for(const auto& [_, item] : *list)
        {
            MenuBinding b;
            b.action = item.get<std::string>("action", "");
            b.label = item.get<std::string>("label", "");
            b.button = item.get<std::string>("button", "");
            b.key = item.get<std::string>("key", "");
            b.hold = item.get<bool>("hold", false);
            if(!b.action.empty() && !b.label.empty())
                result.push_back(b);
        }
    }
    return result;
}

std::vector<MenuBinding> MenuBindings()
{
#ifdef RTTR_WITH_WARPZONE
    std::vector<char> buf(8192);
    const size_t n = wz_warp_menu_bindings_json(buf.data(), buf.size());
    if(n > 0 && n < buf.size())
        return ParseMenuBindings(std::string(buf.data(), n));
#endif
    return {};
}

std::vector<SwitchTarget> ParseSwitchable(const std::string& json)
{
    std::vector<SwitchTarget> result;
    const auto tree = parse(json);
    if(!tree)
        return result;
    for(const auto& [_, item] : *tree)
    {
        SwitchTarget t;
        t.id = item.get<std::string>("id", "");
        t.name = item.get<std::string>("name", t.id);
        t.installed = item.get<bool>("installed", false);
        if(!t.id.empty() && t.id != "s25coop")
            result.push_back(t);
    }
    return result;
}

std::vector<SwitchTarget> SwitchableGames(const std::string& remoteJson)
{
#ifdef RTTR_WITH_WARPZONE
    std::vector<char> buf(65536);
    const size_t n =
      wz_warp_switchable_json("s25coop", remoteJson.empty() ? nullptr : remoteJson.c_str(), buf.data(), buf.size());
    if(n > 0 && n < buf.size())
        return ParseSwitchable(std::string(buf.data(), n));
#else
    (void)remoteJson;
#endif
    return {};
}

std::string HandoffPlayersJson()
{
    // Written by hand: property_tree writes a list at the top level as an object, which the library refuses.
    const auto quote = [](const std::string& v) {
        std::string out = "\"";
        for(const char c : v)
        {
            if(c == '"' || c == '\\')
                out += '\\';
            if(static_cast<unsigned char>(c) >= 0x20)
                out += c;
        }
        return out + "\"";
    };
    std::string json = "[";
    for(unsigned seat = 0; seat < players.size(); ++seat)
    {
        json += seat ? "," : "";
        json += "{\"account\":" + quote(players[seat])
                + ",\"device\":" + quote(seat == 0 ? "keyboard" : "pad:#" + std::to_string(seat - 1))
                + ",\"seat\":" + std::to_string(seat) + "}";
    }
    return json + "]";
}

bool SwitchTo(const std::string& gameId, std::string* error, const std::string& roomJson)
{
#ifdef RTTR_WITH_WARPZONE
    const std::string json = HandoffPlayersJson();
    if(wz_warp_switch("s25coop", gameId.c_str(), json.c_str(), roomJson.empty() ? "null" : roomJson.c_str()) == 0)
        return true;
    if(error)
    {
        const char* e = wz_last_error();
        *error = e ? e : "";
    }
    return false;
#else
    (void)gameId;
    (void)roomJson;
    if(error)
        *error = "no Warpzone";
    return false;
#endif
}

} // namespace warpzone::warp
