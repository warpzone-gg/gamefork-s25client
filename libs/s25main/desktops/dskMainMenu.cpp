// Copyright (C) 2005 - 2026 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "dskMainMenu.h"
#include "CollisionDetection.h"
#include "GlobalVars.h"
#include "Loader.h"
#include "Settings.h"
#include "WindowManager.h"
#include "controls/ctrlButton.h"
#include "controls/ctrlTimer.h"
#include "coop/Changelog.h"
#include "desktops/dskCredits.h"
#include "desktops/dskHome.h"
#include "desktops/dskIntro.h"
#include "desktops/dskMultiPlayer.h"
#include "desktops/dskOptions.h"
#include "desktops/dskSinglePlayer.h"
#include "desktops/dskTest.h"
#include "frontend/MenuRoutes.h"
#include "ingameWindows/iwChangelog.h"
#include "ingameWindows/iwMsgbox.h"
#include "ingameWindows/iwTextfile.h"

enum
{
    ID_btSingleplayer = dskMenuBase::ID_FIRST_FREE,
    ID_btMultiplayer,
    ID_btOptions,
    ID_btIntro,
    ID_btReadme,
    ID_btCredits,
    ID_btChangelog,
    ID_btQuit,
    ID_logo,
    ID_tmrDebugData,
    ID_btNewMenus
};

dskMainMenu::dskMainMenu()
{
    RTTR_Assert(dskMenuBase::ID_FIRST_FREE <= 3);

    addTextButton(ID_btSingleplayer, DrawPoint(115, 180), Extent(220, 22), TextureColor::Green2, _("Singleplayer"),
                  NormalFont);
    addTextButton(ID_btMultiplayer, DrawPoint(115, 210), Extent(220, 22), TextureColor::Green2, _("Multiplayer"),
                  NormalFont);
    addTextButton(ID_btOptions, DrawPoint(115, 250), Extent(220, 22), TextureColor::Green2, _("Options"), NormalFont);
    addTextButton(ID_btIntro, DrawPoint(115, 280), Extent(220, 22), TextureColor::Green2, _("Intro"), NormalFont)
      ->setEnabled(dskIntro::isAvailable());
    addTextButton(ID_btReadme, DrawPoint(115, 310), Extent(220, 22), TextureColor::Green2, _("Readme"), NormalFont);
    addTextButton(ID_btChangelog, DrawPoint(115, 340), Extent(220, 22), TextureColor::Green2, _("What's new"),
                  NormalFont);
    addTextButton(ID_btCredits, DrawPoint(115, 370), Extent(220, 22), TextureColor::Green2, _("Credits"), NormalFont);
    addTextButton(ID_btQuit, DrawPoint(115, 410), Extent(220, 22), TextureColor::Red1, _("Quit program"), NormalFont);
    // s25coop: the way back to the new front end's home page (doc/coop/FrontEnd.md)
    addTextButton(ID_btNewMenus, DrawPoint(115, 450), Extent(220, 22), TextureColor::Grey, _("New menus"), NormalFont);

    addImage(ID_logo, DrawPoint(20, 20), LOADER.getImageN("logo", 0));

    using namespace std::chrono_literals;
    if(SETTINGS.global.submitDebugData == SubmitDebugData::AskAtStart)
        addTimer(ID_tmrDebugData, 250ms);

    // Returning to the main menu later finds nothing new, because showing it marks the version as seen
    pendingChangelog_ = coop::changelog::newSince(coop::changelog::loadInstalled(), SETTINGS.global.coopChangelogSeen,
                                                  coop::changelog::runningVersion());

    /*addText(20, DrawPoint(50, 450), _("Font Test"), COLOR_YELLOW, FontStyle::LEFT, SmallFont);
    addText(21, DrawPoint(50, 470), _("Font Test"), COLOR_YELLOW, FontStyle::LEFT, NormalFont);
    addText(22, DrawPoint(50, 490), _("Font Test"), COLOR_YELLOW, FontStyle::LEFT, LargeFont);*/
    //  !\"#$%&'()*+,-./0123456789:;<=>?@abcdefghijklmnopqrstuvwxyz\\_ABCDEFGHIJKLMNOPQRSTUVWXYZÇüéâäàåçêëèïîì©ÄÅôöòûùÖÜáíóúñ
}

void dskMainMenu::setActive(bool activate)
{
    dskMenuBase::setActive(activate);
    // Everything that returns to "the main menu" returns here while it is the one shown
    // (frontend/MenuRoutes.h). On activation, so a menu built but never shown changes nothing.
    if(activate && WINDOWMANAGER.getCurrentDesktop() == this)
        frontend::SetMenuStyle(frontend::MenuStyle::Classic);
    // Shown on the first activation after the desktop switch, not in the constructor: the switch closes every
    // window, and one queued for it would land on whatever desktop replaced this one if the switch changed.
    if(!activate || pendingChangelog_.empty() || WINDOWMANAGER.getCurrentDesktop() != this)
        return;
    const auto sections = std::move(pendingChangelog_);
    pendingChangelog_.clear();
    WINDOWMANAGER.show(std::make_unique<iwChangelog>(sections));
    // Only once it was really shown: a missing file or a quit before must not swallow the news.
    // newSince() never returns anything for a downgrade, so this only ever moves forward.
    SETTINGS.global.coopChangelogSeen = coop::changelog::runningVersion();
    SETTINGS.save();
}

void dskMainMenu::msgTimer(const unsigned ctrl_id)
{
    getCtrl<ctrlTimer>(ctrl_id)->stop();
    WINDOWMANAGER.show(std::make_unique<iwMsgbox>(
      _("Submit debug data?"),
      _("RttR now supports sending debug data. Would you like to help us improving this game by sending debug data?"),
      this, MsgboxButton::YesNo, MsgboxIcon::QuestionRed, 100));
}

void dskMainMenu::msgMsgBoxResult(const unsigned msgbox_id, const MsgboxResult mbr)
{
    if(msgbox_id == 100)
    {
        if(mbr == MsgboxResult::Yes)
            SETTINGS.global.submitDebugData = SubmitDebugData::Yes;
        else
            SETTINGS.global.submitDebugData = SubmitDebugData::AlwaysAsk;

        SETTINGS.save();
    }
}

bool dskMainMenu::msgLeftUp(const MouseCoords& mc)
{
    auto* txtVersion = getCtrl<Window>(dskMenuBase::ID_txtVersion);
    if(mc.dbl_click && isPointInRect(mc.pos, txtVersion->getBoundaryRect()))
    {
        WINDOWMANAGER.switchTo(std::make_unique<dskTest>());
        return true;
    }
    return false;
}

void dskMainMenu::msgButtonClick(const unsigned ctrl_id)
{
    switch(ctrl_id)
    {
        case ID_btSingleplayer: // "Single Player"
            WINDOWMANAGER.switchTo(std::make_unique<dskSinglePlayer>());
            break;
        case ID_btMultiplayer: // "Multiplayer"
            WINDOWMANAGER.switchTo(std::make_unique<dskMultiPlayer>());
            break;
        case ID_btOptions: // "Options"
            WINDOWMANAGER.switchTo(std::make_unique<dskOptions>());
            break;
        case ID_btIntro: // "Intro"
            WINDOWMANAGER.switchTo(std::make_unique<dskIntro>());
            break;
        case ID_btCredits: // "Credits"
            WINDOWMANAGER.switchTo(std::make_unique<dskCredits>());
            break;
        case ID_btQuit: // "Quit"
            GLOBALVARS.notdone = false;
            break;
        case ID_btChangelog: WINDOWMANAGER.toggleWindow(std::make_unique<iwChangelog>()); break;
        case ID_btNewMenus: WINDOWMANAGER.switchTo(dskHome::create()); break;
        case ID_btReadme: // "Readme"
            WINDOWMANAGER.toggleWindow(std::make_unique<iwTextfile>("readme.txt", _("Readme!")));
            break;
    }
}
