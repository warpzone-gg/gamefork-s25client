// Copyright (C) 2026 s25coop contributors
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "dskFrontEndWatch.h"
#include "Settings.h"
#include "WindowManager.h"
#include "controls/ctrlText.h"
#include "controls/ctrlTimer.h"
#include "ogl/glFont.h"
#include "Loader.h"
#include "desktops/dskGameLoader.h"
#include "network/GameClient.h"
#include "warpzone/WarpzoneBridge.h"
#include "gameData/const_gui_ids.h"
#include "mygettext/mygettext.h"
#include "s25util/colors.h"
#include <helpers/format.hpp>

dskFrontEndWatch::dskFrontEndWatch(std::string room) : dskFrontEndPage(_("Watch game")), room_(std::move(room))
{
    addText(ID_Status, DrawPoint(0, 0), _("Connecting to the room..."), COLOR_YELLOW, FontStyle{}, NormalFont);
    addTimer(ID_Timer, std::chrono::milliseconds(50));
}

void dskFrontEndWatch::setActive(const bool activate)
{
    dskFrontEndPage::setActive(activate);
    // Started once the page before is gone (it may have been another watch page, which stops its watch)
    if(!activate || started_ || failed_)
        return;
    GAMECLIENT.setInterface(this);
    warpzone::Bridge::get().Watch(room_, SETTINGS.lobby.name);
    since_ = std::chrono::steady_clock::now();
    started_ = GAMECLIENT.StartWzSpectate();
    if(!started_)
        Fail(GAMECLIENT.GetWzReplayError());
}

dskFrontEndWatch::~dskFrontEndWatch()
{
    GAMECLIENT.removeInterface(this);
    // Left some other way before the game was set up: nothing of the watch may stay behind
    if(started_ && !loading_)
        GAMECLIENT.StopWzSpectate();
}

void dskFrontEndWatch::OnLayout()
{
    const auto& area = GetFrame().content;
    auto* status = getCtrl<ctrlText>(ID_Status);
    status->setPos(area.getOrigin());
    status->setMaxWidth(area.getSize().x);
}

void dskFrontEndWatch::Fail(const std::string& reason)
{
    failed_ = true;
    getCtrl<ctrlTimer>(ID_Timer)->stop();
    auto* status = getCtrl<ctrlText>(ID_Status);
    status->setText(reason.empty() ? _("The game cannot be watched.") : reason);
    status->setTextColor(COLOR_RED);
    if(started_)
        GAMECLIENT.StopWzSpectate();
    started_ = false;
    warpzone::Bridge::get().Leave();
}

void dskFrontEndWatch::msgTimer(const unsigned id)
{
    if(id != ID_Timer || !started_ || loading_)
        return;
    // State first, then the data: what arrived before the room closed still counts
    const auto bridge = warpzone::Bridge::get().GetStatus();
    // The first keyframe sets the game up: CI_GameLoading switches to the loader
    if(!GAMECLIENT.PollWzSpectate())
    {
        Fail(GAMECLIENT.GetWzReplayError());
        return;
    }
    if(loading_)
        return;
    const auto waited = std::chrono::steady_clock::now() - since_;
    if(bridge.state == warpzone::State::Failed || bridge.state == warpzone::State::Unavailable
       || (bridge.state != warpzone::State::Watching && waited > std::chrono::seconds(30)))
    {
        Fail(bridge.error.empty() ? _("Warpzone is not reachable.") : _(bridge.error));
        return;
    }
    if(bridge.state == warpzone::State::Watching)
    {
        getCtrl<ctrlText>(ID_Status)->setText(
          waited > std::chrono::seconds(30) ?
            _("Still waiting: the host has not started the game yet, or it was loaded from a save and cannot be "
              "watched.") :
            helpers::format(_("Waiting for the game. Spectators see it %1% seconds later than the players."),
                            warpzone::Bridge::spectatorDelaySeconds));
    }
}

void dskFrontEndWatch::CI_GameLoading(std::shared_ptr<Game> game)
{
    loading_ = true;
    WINDOWMANAGER.switchTo(std::make_unique<dskGameLoader>(std::move(game)));
}

bool dskFrontEndWatch::goBack()
{
    // The loader is on its way: the game's own menu leaves it from there
    if(loading_)
        return true;
    if(started_)
        GAMECLIENT.StopWzSpectate();
    started_ = false;
    warpzone::Bridge::get().Leave();
    return dskFrontEndPage::goBack();
}
