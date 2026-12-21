// Copyright (C) 2026 s25coop contributors
//
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "dskFrontEndPage.h"
#include "gameTypes/ServerType.h"
#include "warpzone/ModArchive.h"
#include <boost/filesystem/path.hpp>
#include <memory>

/// "Get more" (ROADMAP 13e M2b): maps, scenarios and campaigns from the Warpzone mod archive. Install puts a mod into
/// the launcher's active set (download, checksum and unpacking by libwarpzone); Play opens it in the Maps or Campaigns
/// page at once. Online, joiners without the map get it through RttR's own map transfer.
class dskFrontEndModArchive final : public dskFrontEndPage
{
public:
    /// category: "map", "scenario", "campaign" or "" (all) — the filter it opens with
    explicit dskFrontEndModArchive(const std::string& category = "", ServerType type = ServerType::Local);
    enum ControlIds
    {
        ID_Category = ID_FIRST_FREE,
        ID_Mods,
        ID_Install,
        ID_Play,
        ID_Refresh,
        ID_CategoryLabel,
        ID_Status,
        ID_Title,
        ID_Author,
        ID_Version,
        ID_Description,
        ID_Timer,
    };

    Window* GetPadEntryCtrl(unsigned slot) override;
    bool Msg_PadCommand(unsigned slot, PadButton button) override;
    bool msgKeyDown(const KeyEvent& ke) override;
    void msgComboSelectItem(unsigned ctrl_id, unsigned selection) override;
    void msgTableSelectItem(unsigned ctrl_id, const std::optional<unsigned>& selection) override;
    void msgTableChooseItem(unsigned ctrl_id, unsigned selection) override;
    void msgTimer(unsigned ctrl_id) override;

    /// Picks up a finished request (the timer calls it; tests too)
    void Poll();
    /// A request is running (its result is picked up by the next Poll)
    bool Busy() const { return archive_.Running(); }
    const std::vector<warpzone::mods::ArchiveEntry>& GetEntries() const { return entries_; }
    /// The selected mod; null = none
    const warpzone::mods::ArchiveEntry* GetSelected() const;
    static bool IsActive(const std::string& name);
    /// Where Play goes for an installed mod: a map file, or a campaign/scenario folder (empty: nothing playable)
    static boost::filesystem::path PlayTarget(const std::string& name);

protected:
    void OnLayout() override;
    void OnChoose(unsigned ctrl_id) override;

private:
    void RequestList();
    void FillTable(const std::string& preferred);
    void UpdateDetails();
    void Play();
    std::string Category() const;

    ServerType type_;
    warpzone::mods::Archive archive_;
    std::vector<warpzone::mods::ArchiveEntry> entries_;
    std::string status_;
    /// The category changed while a request ran: list again once it is done
    bool listPending_ = false;
    bool layoutUnavailable_ = false;
};
