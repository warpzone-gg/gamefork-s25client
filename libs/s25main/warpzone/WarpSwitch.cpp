// Copyright (C) 2026 s25coop contributors
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "WarpSwitch.h"
#include "GlobalVars.h"
#include "RttrConfig.h"
#include "drivers/AudioDriverWrapper.h"
#include "drivers/VideoDriverWrapper.h"
#include "files.h"
#include "network/GameClient.h"
#include "warpzone/Accounts.h"
#include "warpzone/Warp.h"
#include "warpzone/WarpzoneBridge.h"
#include "s25util/Log.h"
#include <boost/property_tree/json_parser.hpp>
#include <boost/property_tree/ptree.hpp>
#include <chrono>
#include <cstdlib>
#include <functional>
#include <map>
#include <optional>
#include <memory>
#include <mutex>
#include <sstream>
#include <thread>
#include <vector>
#ifdef RTTR_WITH_WARPZONE
#    include <warpzone.h>
#endif

namespace warpzone::switching {
namespace {
    namespace pt = boost::property_tree;
    using Clock = std::chrono::steady_clock;

    std::optional<pt::ptree> parse(const std::string& json)
    {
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

    std::string text(const pt::ptree& tree, const char* key)
    {
        const std::string v = tree.get<std::string>(key, "");
        return v == "null" ? std::string() : v;
    }

    /// A JSON string literal for ids and reasons (no control characters expected; quotes and backslashes escaped).
    [[maybe_unused]] std::string quote(const std::string& s)
    {
        std::string out = "\"";
        for(const char c : s)
        {
            if(c == '"' || c == '\\')
                out += '\\';
            if(static_cast<unsigned char>(c) >= 0x20)
                out += c;
        }
        return out + "\"";
    }

#ifdef RTTR_WITH_WARPZONE
    wz_warp_out* out = nullptr;
    wz_warp_group* group = nullptr;
#endif
    std::string switchId;
    std::string target;
    bool hostSide = false;
    bool localReady = false;
    bool readySent = false;
    bool roomSent = false;
    bool tookOver = false;
    /// Host: "go" went out; peers leaving now are taking over, not failing.
    bool goSent = false;
    /// A guest whose target cannot start in standby switches the classic way on "go".
    std::string classicTo;
    std::string classicRoom;
    std::string statusLine;
    std::string errorLine;
    Clock::time_point errorSince;
    /// Host: the guests' playable lists.
    std::map<std::string, std::string> remoteLists;
    /// Guest: our list went to the host (per room).
    std::string playableSentFor;
    struct PlayableScan
    {
        std::mutex mutex;
        bool done = false;
        std::string games;
    };
    std::shared_ptr<PlayableScan> playableScan;

    [[maybe_unused]] bool seamlessOff()
    {
        const char* off = getenv("S25COOP_NO_SEAMLESS");
        return off && *off && std::string(off) != "0";
    }

    [[maybe_unused]] void quit()
    {
        GLOBALVARS.notdone = false;
    }

    [[maybe_unused]] void setError(const std::string& e)
    {
        LOG.write("Warp switch: %1%\n") % e;
        errorLine = e;
        errorSince = Clock::now();
    }

    [[maybe_unused]] void reset()
    {
#ifdef RTTR_WITH_WARPZONE
        if(group)
            wz_warp_group_free(group);
        group = nullptr;
        out = nullptr; // freed by wz_warp_out_done
#endif
        switchId.clear();
        target.clear();
        hostSide = localReady = readySent = roomSent = tookOver = goSent = false;
        classicTo.clear();
        classicRoom.clear();
        statusLine.clear();
    }

    [[maybe_unused]] bool saveGame()
    {
        std::string title = accounts::SafeSaveTitle(GAMECLIENT.getMapTitle() + " (Warp)");
        if(title.empty())
            title = "Warp";
        return GAMECLIENT.saveToFile(RTTRCONFIG.expandPath(s25::folders::save) / (title + ".sav"));
    }

#ifdef RTTR_WITH_WARPZONE
    std::string bufString(const std::function<size_t(char*, size_t)>& f)
    {
        std::vector<char> buf(8192);
        const size_t n = f(buf.data(), buf.size());
        return n > 0 && n < buf.size() ? std::string(buf.data(), n) : std::string();
    }

    void hostGo()
    {
        goSent = true;
        const std::string go = bufString([](char* b, size_t c) { return wz_warp_group_go_json(group, b, c); });
        if(!go.empty())
            Bridge::get().SendWarp(go);
        if(out)
            wz_warp_out_take_over(out);
    }

    void hostAbort(const std::string& reason)
    {
        if(group)
        {
            const std::string abort = bufString(
              [&reason](char* b, size_t c) { return wz_warp_group_abort_json(group, reason.c_str(), b, c); });
            if(!abort.empty())
                Bridge::get().SendWarp(abort);
        }
        if(out)
            wz_warp_out_abort(out, reason.c_str());
    }

    void onGroupResult(const int r)
    {
        if(goSent)
            return;
        if(r == 1)
            hostGo();
        else if(r == 2)
            hostAbort("a player could not switch");
    }

    /// A guest that can only switch the classic way would join the target's room after "go", but our target
    /// waits for everybody before it is ready: call it off instead of waiting for nothing.
    void abortForClassicPeers()
    {
        if(!group || goSent)
            return;
        std::string peers = Bridge::get().PeersCsv();
        for(size_t start = 0; start <= peers.size();)
        {
            const size_t comma = std::min(peers.find(',', start), peers.size());
            const std::string peer = peers.substr(start, comma - start);
            if(!peer.empty() && wz_warp_group_is_classic(group, peer.c_str()) == 1)
            {
                hostAbort("a player's game cannot switch without a break");
                return;
            }
            start = comma + 1;
        }
    }

    /// The switch failed or was called off: play on.
    void finishFailed()
    {
        const std::string e = bufString([](char* b, size_t c) { return wz_warp_out_error(out, b, c); });
        setError(e.empty() ? "the switch was called off" : e);
        if(hostSide && group)
        {
            const std::string abort = bufString(
              [&e](char* b, size_t c) { return wz_warp_group_abort_json(group, e.c_str(), b, c); });
            if(!abort.empty())
                Bridge::get().SendWarp(abort);
        } else if(!hostSide && !switchId.empty())
        {
            // A guest's switch failed: the host must not wait for it ("anyone" may abort).
            Bridge::get().SendWarp("{\"type\":\"abort\",\"switch\":" + quote(switchId) + ",\"reason\":"
                                   + quote(e.empty() ? "a player could not switch" : e) + "}");
        }
        wz_warp_out_done(out);
        reset();
    }

    /// The other game took over: leave quietly, saving where we were.
    void finishTakenOver()
    {
        if(auto* driver = VIDEODRIVER.getDriver())
            driver->SetWindowVisible(false);
        AUDIODRIVER.setMasterEffectVolume(0);
        AUDIODRIVER.setMusicVolume(0);
        wz_warp_out_saving(out, "", -1.f);
        if(GAMECLIENT.getState() == ClientState::Game && !saveGame())
            LOG.write("Warp switch: could not save after the switch\n");
        wz_warp_out_done(out);
        out = nullptr;
        LOG.write("Warp switch: %1% took over\n") % target;
        reset();
        quit();
    }

    void guestMessage(const std::string& data)
    {
        const auto msg = parse(data);
        if(!msg)
            return;
        const std::string type = text(*msg, "type");
        if(type == "prepare")
        {
            if(out || !classicTo.empty())
                return;
            switchId = text(*msg, "switch");
            target = text(*msg, "to");
            if(target.empty() || switchId.empty())
                return;
            LOG.write("Warp switch: the host switches to %1%\n") % target;
            if(!seamlessOff() && wz_warp_seamless_supported(target.c_str()) == 1)
            {
                out = wz_warp_out_begin("s25coop", target.c_str(), warp::HandoffPlayersJson().c_str(),
                                        "{\"id\":\"\",\"host\":false}", switchId.c_str());
                if(out)
                {
                    if(!text(*msg, "room").empty())
                        wz_warp_out_room_message(out, reinterpret_cast<const uint8_t*>(data.data()), data.size());
                    return;
                }
                const char* e = wz_last_error();
                LOG.write("Warp switch: no standby (%1%), switching the classic way\n") % (e ? e : "?");
            }
            // The classic way: say so at once and switch on "go".
            classicTo = target;
            classicRoom = text(*msg, "room");
            const std::string ready =
              bufString([](char* b, size_t c) { return wz_warp_ready_json(switchId.c_str(), 0, b, c); });
            if(!ready.empty())
                Bridge::get().SendWarp(ready);
        } else if(type == "room")
        {
            if(text(*msg, "switch") != switchId)
                return;
            if(out)
                wz_warp_out_room_message(out, reinterpret_cast<const uint8_t*>(data.data()), data.size());
            else
            {
                std::string room = text(*msg, "room");
                const std::string invite = text(*msg, "invite");
                if(const auto hash = invite.find('#'); hash != std::string::npos && room.find('#') == std::string::npos)
                    room += invite.substr(hash);
                classicRoom = room;
            }
        } else if(type == "go")
        {
            if(text(*msg, "switch") != switchId)
                return;
            if(out)
                wz_warp_out_take_over(out);
            else if(!classicTo.empty())
            {
                saveGame();
                std::string error;
                const std::string room = "{\"id\":" + quote(classicRoom) + ",\"host\":false}";
                if(warp::SwitchTo(classicTo, &error, room))
                    quit();
                else
                    setError(error);
                reset();
            }
        } else if(type == "abort")
        {
            if(!switchId.empty() && text(*msg, "switch") != switchId)
                return;
            if(out)
                wz_warp_out_abort(out, text(*msg, "reason").c_str());
            else
                reset();
        } else if(type == "warp")
        {
            // Older games: the host already hosts the target's room; join it the classic way.
            const std::string to = text(*msg, "to");
            if(to.empty() || out)
                return;
            saveGame();
            std::string error;
            const std::string room = "{\"id\":" + quote(text(*msg, "room")) + ",\"host\":false}";
            if(warp::SwitchTo(to, &error, room))
                quit();
            else
                setError(error);
        }
    }

    void hostMessage(const WarpMessage& m)
    {
        if(m.left)
        {
            remoteLists.erase(m.peer);
            if(group)
                onGroupResult(wz_warp_group_peer_left(group, m.peer.c_str()));
            return;
        }
        const auto msg = parse(m.data);
        if(msg && text(*msg, "type") == "playable")
        {
            std::string list = "[";
            if(const auto games = msg->get_child_optional("games"))
            {
                for(const auto& [_, g] : *games)
                    list += (list.size() > 1 ? "," : "") + quote(g.data());
            }
            remoteLists[m.peer] = list + "]";
            return;
        }
        if(group)
        {
            onGroupResult(wz_warp_group_message(group, m.peer.c_str(), reinterpret_cast<const uint8_t*>(m.data.data()),
                                                m.data.size()));
            abortForClassicPeers();
        }
    }

    void sendPlayable(const Status& status)
    {
        // Once per room, from a thread: finding the games' data takes a moment.
        const std::string key = std::to_string(status.localPort);
        if(playableSentFor == key && !playableScan)
            return;
        if(!playableScan)
        {
            playableSentFor = key;
            playableScan = std::make_shared<PlayableScan>();
            std::thread([scan = playableScan] {
                std::vector<char> buf(16384);
                const size_t n = wz_warp_playable_json(buf.data(), buf.size());
                std::lock_guard<std::mutex> lock(scan->mutex);
                scan->games = n > 0 && n < buf.size() ? std::string(buf.data(), n) : "[]";
                scan->done = true;
            }).detach();
            return;
        }
        std::lock_guard<std::mutex> lock(playableScan->mutex);
        if(!playableScan->done)
            return;
        Bridge::get().SendWarp("{\"type\":\"playable\",\"games\":" + playableScan->games + "}");
        playableScan.reset();
    }
#endif
} // namespace

std::string MessageType(const std::string& json)
{
    const auto msg = parse(json);
    return msg ? text(*msg, "type") : std::string();
}

bool Online()
{
    const auto state = Bridge::get().GetStatus().state;
    return (state == State::Hosting || state == State::Joined) && GAMECLIENT.getState() != ClientState::Stopped;
}

bool IsGuest()
{
    return Bridge::get().GetStatus().state == State::Joined;
}

void Cancel(const std::string& reason)
{
#ifdef RTTR_WITH_WARPZONE
    if(!out)
    {
        classicTo.clear();
        return;
    }
    if(hostSide)
        hostAbort(reason);
    else
        wz_warp_out_abort(out, reason.c_str());
    // The abort reaches the other game through the files; this side is done with it.
    wz_warp_out_done(out);
    out = nullptr;
    reset();
#else
    (void)reason;
#endif
}

bool Busy()
{
#ifdef RTTR_WITH_WARPZONE
    return out != nullptr || !classicTo.empty();
#else
    return false;
#endif
}

std::string StatusLine()
{
    if(!statusLine.empty())
        return statusLine;
    if(!errorLine.empty() && Clock::now() - errorSince < std::chrono::seconds(8))
        return errorLine;
    return {};
}

std::string RemotePlayable()
{
    if(remoteLists.empty())
        return {};
    std::string json = "[";
    for(const auto& [_, list] : remoteLists)
        json += (json.size() > 1 ? "," : "") + list;
    return json + "]";
}

bool Begin(const std::string& to, std::string* error)
{
#ifdef RTTR_WITH_WARPZONE
    const auto fail = [error](const std::string& e) {
        if(error)
            *error = e;
        return false;
    };
    if(Busy())
        return fail("a switch is already under way");
    const bool online = Online();
    if(online && IsGuest())
        return fail("only the host switches games");
    errorLine.clear();
    if(!seamlessOff() && wz_warp_seamless_supported(to.c_str()) == 1)
    {
        std::string room = "null";
        std::string prepare;
        if(online)
        {
            std::vector<char> buf(4096);
            group = wz_warp_group_new(to.c_str(), "", Bridge::get().PeersCsv().c_str(), buf.data(), buf.size());
            if(!group)
            {
                const char* e = wz_last_error();
                return fail(e ? e : "no warp group");
            }
            prepare = buf.data();
            switchId = bufString([](char* b, size_t c) { return wz_warp_group_id(group, b, c); });
            // The target's room is hosted by our own copy of the target (a room closes with its client).
            room = "{\"id\":\"\",\"host\":true}";
        }
        out = wz_warp_out_begin("s25coop", to.c_str(), warp::HandoffPlayersJson().c_str(), room.c_str(),
                                online ? switchId.c_str() : nullptr);
        if(!out)
        {
            const char* e = wz_last_error();
            const std::string msg = e ? e : "the game could not be started";
            reset();
            return fail(msg);
        }
        target = to;
        hostSide = online;
        if(online)
            Bridge::get().SendWarp(prepare);
        LOG.write("Warp switch: %1% starts in standby%2%\n") % to % (online ? " (online)" : "");
        return true;
    }
    if(online)
        return fail("this game cannot take over an online match without a break");
    // The classic way: the target starts, this game quits now (the warp menu saved already).
    if(!warp::SwitchTo(to, error))
        return false;
    quit();
    return true;
#else
    (void)to;
    if(error)
        *error = "no Warpzone";
    return false;
#endif
}

void Tick()
{
#ifdef RTTR_WITH_WARPZONE
    auto& bridge = Bridge::get();
    const auto status = bridge.GetStatus();
    const bool hosting = status.state == State::Hosting;
    const bool joined = status.state == State::Joined;
    if(hosting || joined)
    {
        for(const auto& m : bridge.TakeWarpMessages())
        {
            if(hosting)
                hostMessage(m);
            else if(!m.left)
                guestMessage(m.data);
        }
        if(joined && warp::InWarpGame() && GAMECLIENT.getState() == ClientState::Game)
            sendPlayable(status);
    } else
        remoteLists.clear();
    if(!out)
        return;
    const int p = wz_warp_out_poll(out);
    statusLine = bufString([](char* b, size_t c) { return wz_warp_out_status_line(out, b, c); });
    if(hostSide && !roomSent)
    {
        const std::string roomJson = bufString([](char* b, size_t c) { return wz_warp_out_room_json(out, b, c); });
        if(const auto room = roomJson.empty() ? std::nullopt : parse(roomJson); room && !text(*room, "room").empty())
        {
            roomSent = true;
            const std::string code = text(*room, "code"), invite = text(*room, "invite");
            const std::string msg = bufString([&](char* b, size_t c) {
                return wz_warp_group_send_room(group, text(*room, "room").c_str(), code.empty() ? nullptr : code.c_str(),
                                               invite.empty() ? nullptr : invite.c_str(), b, c);
            });
            if(!msg.empty())
                bridge.SendWarp(msg);
        }
    }
    switch(p)
    {
        case 0: break;
        case 1:
            if(hostSide)
            {
                if(!localReady)
                {
                    localReady = true;
                    onGroupResult(wz_warp_group_local_ready(group));
                }
            } else if(!switchId.empty())
            {
                if(!readySent)
                {
                    readySent = true;
                    const std::string ready =
                      bufString([](char* b, size_t c) { return wz_warp_ready_json(switchId.c_str(), 1, b, c); });
                    if(!ready.empty())
                        bridge.SendWarp(ready);
                }
            } else if(!tookOver)
            {
                tookOver = true;
                wz_warp_out_take_over(out);
            }
            break;
        case 2: finishTakenOver(); break;
        default: finishFailed(); break;
    }
#endif
}

} // namespace warpzone::switching
