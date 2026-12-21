// Copyright (C) 2026 s25coop contributors
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "ctrlConnectionProgress.h"
#include "Loader.h"
#include "RttrLobbyClient.hpp"
#include "WindowManager.h"
#include "controls/ctrlPercent.h"
#include "controls/ctrlText.h"
#include "desktops/dskGameLobby.h"
#include "desktops/dskParty.h"
#include "frontend/PageLayout.h"
#include "mygettext/mygettext.h"
#include "network/GameClient.h"
#include "liblobby/LobbyClient.h"
#include "s25util/colors.h"
#include <algorithm>

ctrlConnectionProgress::ctrlConnectionProgress(Window* parent, const unsigned id,
                                               std::function<void(ClientError)> onError)
    : ctrlGroup(parent, id), onError_(std::move(onError))
{
    addText(ID_Status, DrawPoint(0, 0), "", COLOR_YELLOW, FontStyle{}, NormalFont);
    addPercent(ID_Progress, DrawPoint(0, 0), Extent(1, 1), TextureColor::Grey, COLOR_YELLOW, NormalFont, &progress_);
    addTextButton(ID_Abort, DrawPoint(0, 0), Extent(1, 1), TextureColor::Red1, _("Abort"), NormalFont);
    setVisible(false);
}

ctrlConnectionProgress::~ctrlConnectionProgress()
{
    if(connecting_)
    {
        GAMECLIENT.stop();
        WINDOWMANAGER.setCursor();
    }
    GAMECLIENT.removeInterface(this);
}

void ctrlConnectionProgress::start(const ServerType type)
{
    type_ = type;
    lobbyClient_.reset();
    if(type == ServerType::Lobby)
        lobbyClient_ = std::make_unique<RttrLobbyClient>(LOBBYCLIENT);
    progress_ = 0;
    connecting_ = true;
    getCtrl<Window>(ID_Progress)->setVisible(false);
    setStatus(_("Waiting for Reply..."));
    setVisible(true);
    GAMECLIENT.setInterface(this);
    WINDOWMANAGER.setCursor(Cursor::Moon);
}

void ctrlConnectionProgress::resize(const Extent& size)
{
    ctrlGroup::resize(size);
    const auto rows = frontend::LayoutList(Rect(DrawPoint(0, 0), size), 3, 48, 680);
    for(unsigned id = ID_Status; id <= ID_Abort; ++id)
    {
        auto* control = getCtrl<Window>(id);
        control->setPos(rows[id].getOrigin());
        control->resize(rows[id].getSize());
    }
    getCtrl<ctrlText>(ID_Status)->setMaxWidth(rows[0].getSize().x);
}

void ctrlConnectionProgress::Abort()
{
    if(!connecting_)
        return;
    GAMECLIENT.stop();
    CI_Error(ClientError::ConnectionLost);
}

void ctrlConnectionProgress::msgButtonClick(const unsigned id)
{
    if(id == ID_Abort)
        Abort();
}

void ctrlConnectionProgress::CI_Error(const ClientError error)
{
    if(!connecting_)
        return;
    connecting_ = false;
    setVisible(false);
    GAMECLIENT.removeInterface(this);
    WINDOWMANAGER.setCursor();
    onError_(error);
}

void ctrlConnectionProgress::setStatus(const std::string& text)
{
    getCtrl<ctrlText>(ID_Status)->setText(text);
}

void ctrlConnectionProgress::CI_NextConnectState(const ConnectState state)
{
    getCtrl<Window>(ID_Progress)->setVisible(false);
    switch(state)
    {
        case ConnectState::Initiated: setStatus(_("Waiting for Reply...")); break;
        case ConnectState::VerifyServer: setStatus(_("Verifying server info...")); break;
        case ConnectState::QueryPw: setStatus(_("Checking Password...")); break;
        case ConnectState::QueryMapInfo: setStatus(_("Checking Map...")); break;
        case ConnectState::ReceiveMap:
            setStatus(_("Receiving Map..."));
            getCtrl<Window>(ID_Progress)->setVisible(true);
            break;
        case ConnectState::VerifyMap: setStatus(_("Checking Map...")); break;
        case ConnectState::QueryServerName: setStatus(_("Waiting for server info...")); break;
        case ConnectState::QueryPlayerList: setStatus(_("Waiting for Playerinfo...")); break;
        case ConnectState::QuerySettings: setStatus(_("Waiting for server info...")); break;
        case ConnectState::Finished:
            connecting_ = false;
            setVisible(false);
            WINDOWMANAGER.setCursor();
            GAMECLIENT.removeInterface(this);
            if(dskParty::IsFor(type_))
                WINDOWMANAGER.switchTo(std::make_unique<dskParty>(GAMECLIENT.getGameLobby(), GAMECLIENT.getPlayerId(),
                                                                type_, std::move(lobbyClient_)));
            else
                WINDOWMANAGER.switchTo(std::make_unique<dskGameLobby>(type_, GAMECLIENT.getGameLobby(),
                                                                    GAMECLIENT.getPlayerId(), std::move(lobbyClient_)));
            break;
    }
}

void ctrlConnectionProgress::CI_MapPartReceived(const uint32_t received, const uint32_t total)
{
    if(total)
        progress_ = static_cast<unsigned short>(std::min<uint64_t>(100, static_cast<uint64_t>(received) * 100 / total));
}
