// Copyright (C) 2026 s25coop contributors
//
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "coop/Changelog.h"
#include "desktops/dskFrontEndPage.h"
#include <boost/filesystem/path.hpp>
#include <memory>
#include <vector>

/// The front end's home page (doc/coop/FrontEnd.md, F3): the first screen after the splash.
///
/// Every entry is a tile. Entries whose new page does not exist yet open upstream's desktop for it, and
/// those come back here (frontend::MainMenu). The old main menu is only under Options -> Classic menus (F12).
class dskHome : public dskFrontEndPage
{
public:
    dskHome();
    /// A home page that knows its own factory, so pages opened from it can come back.
    static std::unique_ptr<Desktop> create();

    void setActive(bool activate = true) override;
    void msgTimer(unsigned ctrl_id) override;
    void msgMsgBoxResult(unsigned msgbox_id, MsgboxResult mbr) override;

    enum ControlIds
    {
        ID_Continue = dskFrontEndPage::ID_FIRST_FREE,
        ID_Warp,
        ID_Campaigns,
        ID_Maps,
        ID_Load,
        ID_Online,
        ID_Options,
        ID_WhatsNew,
        ID_Credits,
        ID_Extras,
        ID_Quit,
        ID_tmrDebugData,
        ID_tmrArrival
    };

    /// The tile chosen last, focused again when an upstream desktop opened from here returns.
    static unsigned GetLastChoice() { return lastChoice_; }
    static void ForgetLastChoice() { lastChoice_ = 0; }

    /// Where the warp menu sends the players: Home opens that page as soon as it is shown (once, within a minute).
    enum class Arrival
    {
        None,
        /// "Change mode": the campaigns (campaign = true) or the maps and scenarios.
        ChangeMode,
        /// "Players": the party page of the save just written, where players join and leave.
        Players
    };
    static void OpenOnArrival(Arrival arrival, bool campaign = false, const boost::filesystem::path& save = {});

    /// B on Home leads to the title page, where more controllers can join.
    bool HasBackAction() const override { return true; }

protected:
    void OnChoose(unsigned ctrl_id) override;
    bool OnBackAtRoot() override;

private:
    std::vector<coop::changelog::Section> pendingChangelog_;
    /// The newest save at construction: enables the tile and is what it resumes (one header scan per visit).
    boost::filesystem::path newestSave_;
    static unsigned lastChoice_;
    struct PendingArrival
    {
        Arrival arrival = Arrival::None;
        bool campaign = false;
        boost::filesystem::path save;
        long long at = 0;
    };
    static PendingArrival arrival_;
    void TakeArrival();
};
