// Copyright (C) 2026 s25coop contributors
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "dskHome.h"
#include "GlobalVars.h"
#include "RTTR_Version.h"
#include "Settings.h"
#include "WindowManager.h"
#include "controls/ctrlButton.h"
#include "controls/ctrlTimer.h"
#include "desktops/dskCredits.h"
#include "desktops/dskFrontEndCampaigns.h"
#include "desktops/dskFrontEndExtras.h"
#include "desktops/dskFrontEndLoad.h"
#include "desktops/dskFrontEndMaps.h"
#include "desktops/dskFrontEndOnline.h"
#include "desktops/dskFrontEndOptions.h"
#include "desktops/dskSinglePlayer.h"
#include "desktops/dskTitle.h"
#include "frontend/MenuRoutes.h"
#include "ingameWindows/iwChangelog.h"
#include "ingameWindows/iwMsgbox.h"
#include "mygettext/mygettext.h"
#include "warpzone/Accounts.h"
#include "warpzone/Warp.h"
#include <chrono>
#include <ctime>

unsigned dskHome::lastChoice_ = 0;
dskHome::PendingArrival dskHome::arrival_;

namespace {
constexpr unsigned debugDataMsgbox = 100;
constexpr unsigned uploadMsgbox = 101;
} // namespace

void dskHome::OpenOnArrival(const Arrival arrival, const bool campaign, const boost::filesystem::path& save)
{
    arrival_ = PendingArrival{arrival, campaign, save, static_cast<long long>(std::time(nullptr))};
}

dskHome::dskHome() : dskFrontEndPage(rttr::version::getTitle())
{
    ShowLivingBackground();
    // Wide tiles: they carry one or two words until F4/F11 give them artwork.
    UseTiles(Extent(5, 2), Extent(300, 120));
    newestSave_ = dskSinglePlayer::FindNewestSave();
    addItem(ID_Continue, _("Resume last game"))->setEnabled(!newestSave_.empty());
    // Warp: straight back into this group's last game (B5); only with a Warpzone account and a save.
    if(warpzone::accounts::Active())
        addItem(ID_Warp, _("Warp"))->setEnabled(!warpzone::warp::ResumeTarget().empty());
    addItem(ID_Campaigns, _("Campaigns"));
    addItem(ID_Maps, _("Maps & scenarios"));
    addItem(ID_Load, _("Load game"));
    addItem(ID_Online, _("Play online"));
    addItem(ID_Options, _("Options"));
    addItem(ID_WhatsNew, _("What's new"));
    addItem(ID_Credits, _("Credits"));
    addItem(ID_Extras, _("Extras"));
    addItem(ID_Quit, _("Quit program"), TextureColor::Red1);
    if(lastChoice_)
        SetEntryFocus(lastChoice_);

    using namespace std::chrono_literals;
    if(SETTINGS.global.submitDebugData == SubmitDebugData::AskAtStart)
        addTimer(ID_tmrDebugData, 250ms);
    // The same rule as dskMainMenu: shown once per new version, marked seen only when really shown.
    pendingChangelog_ = coop::changelog::newSince(coop::changelog::loadInstalled(), SETTINGS.global.coopChangelogSeen,
                                                  coop::changelog::runningVersion());
}

std::unique_ptr<Desktop> dskHome::create()
{
    return dskFrontEndPage::create([] { return std::make_unique<dskHome>(); });
}

void dskHome::setActive(bool activate)
{
    if(activate)
    {
        warpzone::warp::ClearAutoStart(); // back in the menus: no warp start pending any more
        warpzone::warp::SetInWarpGame(false);
        warpzone::warp::SetOnlineWarp(false);
        const bool fresh = arrival_.arrival != Arrival::None && std::time(nullptr) - arrival_.at <= 60;
        if(!fresh)
            arrival_ = PendingArrival{};
        // The warp menu sent the players here to choose: the game they start next is a warp game again.
        warpzone::warp::SetWarpReturn(fresh);
        // After the switch to this page is complete (a timer), not in the middle of it.
        if(fresh && WINDOWMANAGER.getCurrentDesktop() == this && !getCtrl<ctrlTimer>(ID_tmrArrival))
        {
            using namespace std::chrono_literals;
            addTimer(ID_tmrArrival, 1ms);
        }
    }
    dskFrontEndPage::setActive(activate);
    // On activation, not construction: a page that is built but replaced before it is shown must not
    // change where the upstream desktops return to.
    if(activate && WINDOWMANAGER.getCurrentDesktop() == this)
        frontend::SetMenuStyle(frontend::MenuStyle::FrontEnd);
    // After the desktop switch, not in the constructor: the switch closes every window (see dskMainMenu).
    // Not when this Home only passes the players on (warp menu): the next page would close it unseen. The next
    // Home they really see shows it, as it is not marked seen.
    if(!activate || pendingChangelog_.empty() || WINDOWMANAGER.getCurrentDesktop() != this
       || arrival_.arrival != Arrival::None)
        return;
    const auto sections = std::move(pendingChangelog_);
    pendingChangelog_.clear();
    WINDOWMANAGER.show(std::make_unique<iwChangelog>(sections));
    SETTINGS.global.coopChangelogSeen = coop::changelog::runningVersion();
    SETTINGS.save();
}

void dskHome::msgTimer(const unsigned ctrl_id)
{
    getCtrl<ctrlTimer>(ctrl_id)->stop();
    if(ctrl_id == ID_tmrArrival)
    {
        TakeArrival();
        return;
    }
    WINDOWMANAGER.show(std::make_unique<iwMsgbox>(
      _("Submit debug data?"),
      _("RttR now supports sending debug data. Would you like to help us improving this game by sending debug data?"),
      this, MsgboxButton::YesNo, MsgboxIcon::QuestionRed, debugDataMsgbox));
}

void dskHome::msgMsgBoxResult(const unsigned msgbox_id, const MsgboxResult mbr)
{
    if(msgbox_id == uploadMsgbox)
    {
        using warpzone::accounts::UploadAnswer;
        warpzone::accounts::AnswerProgressUpload(
          mbr == MsgboxResult::Yes ? UploadAnswer::Upload :
                                     mbr == MsgboxResult::No ? UploadAnswer::Always : UploadAnswer::NotNow);
        GLOBALVARS.notdone = false;
        return;
    }
    if(msgbox_id != debugDataMsgbox)
        return;
    SETTINGS.global.submitDebugData = mbr == MsgboxResult::Yes ? SubmitDebugData::Yes : SubmitDebugData::AlwaysAsk;
    SETTINGS.save();
}

void dskHome::TakeArrival()
{
    const PendingArrival arrival = arrival_;
    arrival_ = PendingArrival{};
    switch(arrival.arrival)
    {
        case Arrival::None: break;
        case Arrival::ChangeMode: OnChoose(arrival.campaign ? ID_Campaigns : ID_Maps); break;
        case Arrival::Players:
            // The party page of that save, without starting by itself: players join or leave, then Start.
            if(!arrival.save.empty())
                open([save = arrival.save] { return std::make_unique<dskFrontEndLoad>(save); });
            break;
    }
}

bool dskHome::OnBackAtRoot()
{
    WINDOWMANAGER.switchTo(dskTitle::create());
    return true;
}

void dskHome::OnChoose(const unsigned ctrl_id)
{
    // Only tiles that leave Home; What's new is a window on top and Quit leaves nothing to come back to.
    if(ctrl_id != ID_WhatsNew && ctrl_id != ID_Quit)
        lastChoice_ = ctrl_id;
    switch(ctrl_id)
    {
        case ID_Continue:
            // Selection is re-read by the browser, so an obsolete Continue target cannot start a deleted save.
            if(!newestSave_.empty())
                open([save = newestSave_] { return std::make_unique<dskFrontEndLoad>(save); });
            break;
        case ID_Campaigns:
            open([selection = std::make_shared<boost::filesystem::path>()] {
                return std::make_unique<dskFrontEndCampaigns>(selection);
            });
            break;
        case ID_Maps:
            open([state = std::make_shared<dskFrontEndMaps::BrowseState>()] {
                return std::make_unique<dskFrontEndMaps>(state);
            });
            break;
        case ID_Warp:
            if(const auto target = warpzone::warp::ResumeTarget(); !target.empty())
            {
                warpzone::warp::RequestAutoStart();
                open([target] { return std::make_unique<dskFrontEndLoad>(target); });
            }
            break;
        case ID_Load: open([] { return std::make_unique<dskFrontEndLoad>(); }); break;
        case ID_Online: open([] { return std::make_unique<dskFrontEndOnline>(); }); break;
        case ID_Options: open([] { return std::make_unique<dskFrontEndOptions>(); }); break;
        case ID_WhatsNew: WINDOWMANAGER.toggleWindow(std::make_unique<iwChangelog>()); break;
        case ID_Credits: WINDOWMANAGER.switchTo(std::make_unique<dskCredits>()); break;
        case ID_Extras: open([] { return std::make_unique<dskFrontEndExtras>(); }); break;
        case ID_Quit:
            // Progress goes to the Warpzone account only when the player agrees (or said "always" once).
            if(warpzone::accounts::ProgressUploadQuestion())
            {
                auto box = std::make_unique<iwMsgbox>(
                  _("Your Warpzone account"),
                  _("Upload your campaign progress and the games you saved, so you can continue on your other "
                    "devices?"),
                  this, MsgboxButton::YesNoCancel, MsgboxIcon::QuestionGreen, uploadMsgbox);
                box->SetButtonText(0, _("Upload"));
                box->SetButtonText(1, _("Always"));
                box->SetButtonText(2, _("Not now"));
                box->SetDefaultButton(2);
                WINDOWMANAGER.show(std::move(box));
            } else
                GLOBALVARS.notdone = false;
            break;
        default: break;
    }
}
