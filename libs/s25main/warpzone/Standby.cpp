// Copyright (C) 2026 s25coop contributors
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "Standby.h"
#include "GlobalVars.h"
#include "Settings.h"
#include "drivers/AudioDriverWrapper.h"
#include "drivers/VideoDriverWrapper.h"
#include "network/GameClient.h"
#include "warpzone/Warp.h"
#include "warpzone/WarpzoneBridge.h"
#include "s25util/Log.h"
#include <boost/property_tree/json_parser.hpp>
#include <boost/property_tree/ptree.hpp>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <mutex>
#include <sstream>
#include <thread>
#ifdef RTTR_WITH_WARPZONE
#    include "RTTR_Version.h"
#    include <warpzone.h>
#endif

namespace warpzone::standby {
namespace {
    using Clock = std::chrono::steady_clock;

    enum class Phase
    {
        Off,
        Waiting, ///< hidden, the warp start runs
        Ready,   ///< paused at the first frame, said ready
        Active   ///< took over; polled on while the other game saves
    };

#ifdef RTTR_WITH_WARPZONE
    wz_warp_standby* sb = nullptr;
    /// Every call on sb holds this: the heartbeat thread reports while the main loop may be busy for seconds
    /// (loading a map, a slow machine), so the other game does not take this one for dead.
    std::recursive_mutex sbMutex;
#endif
    Phase phase = Phase::Off;
    bool aborted = false;
    [[maybe_unused]] bool roomReported = false;
    std::string lastReport;
    std::string statusLine;
    Clock::time_point openedAt, lastMute;

    Clock::time_point lastReportAt;

    [[maybe_unused]] void report(const std::string& phaseName)
    {
#ifdef RTTR_WITH_WARPZONE
        // The same phase again once a second: the status file is the sign of life the other game watches.
        std::lock_guard<std::recursive_mutex> lock(sbMutex);
        const auto now = Clock::now();
        if(!sb || (phaseName == lastReport && now - lastReportAt < std::chrono::seconds(1)))
            return;
        lastReportAt = now;
        if(phaseName != lastReport)
            LOG.write("Warpzone standby: %1%\n") % phaseName;
        lastReport = phaseName;
        wz_warp_standby_report(sb, phaseName.c_str(), "", -1.f);
#else
        (void)phaseName;
#endif
    }

    [[maybe_unused]] void mute()
    {
        AUDIODRIVER.setMasterEffectVolume(0);
        AUDIODRIVER.setMusicVolume(0);
    }

    [[maybe_unused]] void quit()
    {
        GLOBALVARS.notdone = false;
    }

    [[maybe_unused]] void takeOver()
    {
        auto* driver = VIDEODRIVER.getDriver();
        if(driver)
            driver->SetWindowVisible(true);
        AUDIODRIVER.setMasterEffectVolume(SETTINGS.sound.effectsVolume);
        AUDIODRIVER.setMusicVolume(SETTINGS.sound.musicVolume);
        if(GAMECLIENT.isHost() && GAMECLIENT.isPaused())
            GAMECLIENT.setPause(false);
        LOG.write("Warpzone standby: took over\n");
    }

    [[maybe_unused]] std::string text(const boost::property_tree::ptree& tree, const char* key)
    {
        const std::string v = tree.get<std::string>(key, "");
        return v == "null" ? std::string() : v;
    }
} // namespace

void open(const std::vector<std::string>& args)
{
#ifdef RTTR_WITH_WARPZONE
    const char* off = getenv("S25COOP_NO_SEAMLESS");
    if(off && *off && std::string(off) != "0")
        return;
    // Only a game switch's hand-off can be a standby. Nothing of the library runs before the window exists
    // otherwise: with its threads alive, Xlib's exit after a failed GLX context hung instead of quitting.
    if(std::find_if(args.begin(), args.end(),
                    [](const std::string& a) { return a.rfind("--warpzone-handoff", 0) == 0; })
       == args.end())
        return;
    std::vector<const char*> argv;
    for(const auto& a : args)
        argv.push_back(a.c_str());
    sb = wz_warp_standby_open(static_cast<int>(argv.size()), argv.data(), "s25coop");
    if(!sb)
        return;
    phase = Phase::Waiting;
    openedAt = Clock::now();
    // Sign of life twice a second while waiting, even when a frame takes long (loading a map takes seconds).
    std::thread([] {
        for(;;)
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(500));
            std::lock_guard<std::recursive_mutex> lock(sbMutex);
            if(!sb || phase != Phase::Waiting)
                return;
            wz_warp_standby_report(sb, lastReport.empty() ? "starting" : lastReport.c_str(), "", -1.f);
        }
    }).detach();
    // The window is created hidden (VideoSDL2) and takes no input until the take-over; ConsumeHidden clears it.
#    ifdef _WIN32
    _putenv_s("S25COOP_START_HIDDEN", "1");
#    else
    setenv("S25COOP_START_HIDDEN", "1", 1);
#    endif
    LOG.write("Warpzone: started in standby for a seamless switch\n");
    report("starting");
#else
    (void)args;
#endif
}

void Declare()
{
#ifdef RTTR_WITH_WARPZONE
    const char* off = getenv("S25COOP_NO_SEAMLESS");
    if(off && *off && std::string(off) != "0")
        return;
    if(wz_warp_seamless_declare("s25coop", rttr::version::getVersion().c_str()) != 0)
    {
        const char* e = wz_last_error();
        LOG.write("Warpzone: seamless switching not declared: %1%\n") % (e ? e : "?");
    }
#endif
}

void ConsumeHidden()
{
    // Programs this game starts later (another game, a switch back) must not start hidden too.
#ifdef _WIN32
    _putenv_s("S25COOP_START_HIDDEN", "");
#else
    unsetenv("S25COOP_START_HIDDEN");
#endif
}

bool Active()
{
    return phase == Phase::Waiting || phase == Phase::Ready;
}

bool Aborted()
{
    return aborted;
}

bool MayLoad()
{
#ifdef RTTR_WITH_WARPZONE
    std::lock_guard<std::recursive_mutex> lock(sbMutex);
    if(!sb || phase != Phase::Waiting)
        return true;
    if(wz_warp_standby_previous_save_pending(sb) == 1)
    {
        report("waiting_for_save");
        return false;
    }
    if(lastReport == "starting" || lastReport == "waiting_for_save")
        report("loading");
#endif
    return true;
}

void Fail(const std::string& reason)
{
#ifdef RTTR_WITH_WARPZONE
    std::lock_guard<std::recursive_mutex> lock(sbMutex);
    if(!sb || !Active())
        return;
    LOG.write("Warpzone standby failed: %1%\n") % reason;
    wz_warp_standby_fail(sb, reason.c_str());
    wz_warp_standby_free(sb);
    sb = nullptr;
    phase = Phase::Off;
    aborted = true;
    quit();
#else
    (void)reason;
#endif
}

std::string StatusLine()
{
    return statusLine;
}

void Tick()
{
#ifdef RTTR_WITH_WARPZONE
    std::lock_guard<std::recursive_mutex> lock(sbMutex);
    if(!sb)
        return;
    const auto now = Clock::now();
    if(phase == Phase::Active)
    {
        // The game being left still saves: say so until it is done.
        const int r = wz_warp_standby_poll(sb);
        char buf[512];
        const size_t n = wz_warp_standby_status_line(sb, buf, sizeof(buf));
        statusLine = n > 0 && n < sizeof(buf) ? std::string(buf, n) : std::string();
        if(statusLine.empty() || r == 2)
        {
            statusLine.clear();
            wz_warp_standby_free(sb);
            sb = nullptr;
            phase = Phase::Off;
        }
        return;
    }
    // Silent while hidden (the options may set the volume again at any time).
    if(now - lastMute > std::chrono::milliseconds(500))
    {
        lastMute = now;
        mute();
    }
    const int order = wz_warp_standby_poll(sb);
    if(order == 2)
    {
        char buf[512];
        const size_t n = wz_warp_standby_abort_reason(sb, buf, sizeof(buf));
        LOG.write("Warpzone standby aborted: %1%\n") % (n > 0 && n < sizeof(buf) ? std::string(buf, n) : "");
        wz_warp_standby_free(sb);
        sb = nullptr;
        phase = Phase::Off;
        aborted = true;
        quit();
        return;
    }
    if(phase == Phase::Ready)
    {
        if(order == 1)
        {
            takeOver();
            wz_warp_standby_active(sb);
            phase = Phase::Active;
        }
        return;
    }
    // Waiting: help the warp start along and say where it is.
    if(now - openedAt > std::chrono::seconds(150))
    {
        Fail("not ready in time");
        return;
    }
    const auto role = warp::LaunchRole();
    const auto status = Bridge::get().GetStatus();
    // Online only: offline the room service does not matter (a failed sign-in must not call the switch off).
    if(role != warp::OnlineRole::None && status.state == State::Failed)
    {
        Fail(status.error.empty() ? "the Warpzone room failed" : status.error);
        return;
    }
    if(role == warp::OnlineRole::Host && wz_warp_standby_hosts_room(sb) == 1 && !roomReported
       && status.state == State::Hosting && !status.room.empty())
    {
        roomReported = true;
        wz_warp_standby_set_live_room(sb, status.room.c_str(), status.code.empty() ? nullptr : status.code.c_str(),
                                      status.invite.empty() ? nullptr : status.invite.c_str());
    }
    if(role == warp::OnlineRole::Join && warp::LaunchRoom().empty())
    {
        report("connecting");
        char buf[2048];
        const size_t n = wz_warp_standby_room_json(sb, buf, sizeof(buf));
        if(n > 0 && n < sizeof(buf))
        {
            try
            {
                boost::property_tree::ptree tree;
                std::istringstream in(std::string(buf, n));
                boost::property_tree::read_json(in, tree);
                std::string room = text(tree, "room");
                const std::string invite = text(tree, "invite");
                // An invite link carries the room's secret after '#' (unlisted rooms need it or the code).
                if(const auto hash = invite.find('#'); hash != std::string::npos && room.find('#') == std::string::npos)
                    room += invite.substr(hash);
                if(!room.empty())
                {
                    LOG.write("Warpzone standby: the room to join is %1%\n") % room.substr(0, room.find('#'));
                    warp::SetLaunchRoom(room, text(tree, "code"));
                }
            } catch(const boost::property_tree::ptree_error&)
            {}
        }
    }
    switch(GAMECLIENT.getState())
    {
        case ClientState::Connect:
        case ClientState::Config:
            report(role == warp::OnlineRole::Host ? "waiting_for_players" : "connecting");
            break;
        case ClientState::Loading:
        case ClientState::Loaded: report("loading"); break;
        case ClientState::Game:
            // Running: hold it at the first frame until the take-over (the host's pause holds every guest).
            if(GAMECLIENT.isHost() && !GAMECLIENT.isPaused())
                GAMECLIENT.setPause(true);
            if(!GAMECLIENT.isHost() || GAMECLIENT.isPaused())
            {
                wz_warp_standby_ready(sb);
                phase = Phase::Ready;
                LOG.write("Warpzone standby: ready\n");
            }
            break;
        case ClientState::Stopped: break;
    }
    // Whatever page the start is on: a sign of life at least once a second.
    if(phase == Phase::Waiting)
        report(lastReport.empty() ? "starting" : lastReport);
#endif
}

} // namespace warpzone::standby
