// Copyright (C) 2026 s25coop contributors
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "dskWzReplayStart.h"
#include "Loader.h"
#include "WindowManager.h"
#include "controls/ctrlTimer.h"
#include "desktops/dskGameLoader.h"
#include "frontend/MenuRoutes.h"
#include "ingameWindows/iwMsgbox.h"
#include "network/GameClient.h"
#include "mygettext/mygettext.h"

using namespace std::chrono_literals;

dskWzReplayStart::dskWzReplayStart(boost::filesystem::path file, unsigned seekGF)
    : Desktop(LOADER.getImageN("menu", 0)), file_(std::move(file)), seekGF_(seekGF)
{}

dskWzReplayStart::~dskWzReplayStart()
{
    GAMECLIENT.removeInterface(this);
}

void dskWzReplayStart::setActive(bool activate)
{
    Desktop::setActive(activate);
    // Start one frame later: by then the previous desktop (and its game) is gone
    if(activate && !started_ && !getCtrl<ctrlTimer>(0))
        addTimer(0, 1ms);
}

void dskWzReplayStart::msgTimer(const unsigned ctrl_id)
{
    getCtrl<ctrlTimer>(ctrl_id)->stop();
    if(started_)
        return;
    started_ = true;
    GAMECLIENT.setInterface(this);
    if(GAMECLIENT.StartWzReplay(file_, seekGF_))
        return;
    GAMECLIENT.removeInterface(this);
    WINDOWMANAGER.switchTo(frontend::MainMenu());
    WINDOWMANAGER.showAfterSwitch(std::make_unique<iwMsgbox>(_("Error while playing replay!"),
                                                             GAMECLIENT.GetWzReplayError(), nullptr, MsgboxButton::Ok,
                                                             MsgboxIcon::ExclamationRed));
}

void dskWzReplayStart::CI_GameLoading(std::shared_ptr<Game> game)
{
    WINDOWMANAGER.switchTo(std::make_unique<dskGameLoader>(std::move(game)));
}

void dskWzReplayStart::Restart(unsigned seekGF)
{
    const boost::filesystem::path file = GAMECLIENT.GetWzReplayPath();
    if(file.empty())
        return;
    GAMECLIENT.stop();
    WINDOWMANAGER.switchTo(std::make_unique<dskWzReplayStart>(file, seekGF));
}
