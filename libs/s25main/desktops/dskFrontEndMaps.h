// Copyright (C) 2026 s25coop contributors
//
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "dskFrontEndPage.h"
#include "frontend/MapCatalog.h"
#include "frontend/ScenarioCatalog.h"
#include "gameTypes/ServerType.h"

/// Maps and explicitly registered single-mission campaigns; the existing mission page owns scenario starts.
class dskFrontEndMaps final : public dskFrontEndPage
{
public:
    struct BrowseState
    {
        unsigned category = 0;
        unsigned players = 0;
        boost::filesystem::path map;
        boost::filesystem::path scenario;
    };
    explicit dskFrontEndMaps(std::shared_ptr<BrowseState> state = std::make_shared<BrowseState>(),
                             ServerType type = ServerType::Local);
    static constexpr unsigned scenarioCategory = 10;
    /// Maps of the mods the Warpzone launcher switched on (also listed under "All maps")
    static constexpr unsigned modCategory = 11;
    enum ControlIds
    {
        ID_Category = ID_FIRST_FREE,
        ID_PlayerFilter,
        ID_Maps,
        ID_Continue,
        ID_Refresh,
        /// The Warpzone mod archive (dskFrontEndModArchive)
        ID_GetMore,
        ID_CategoryLabel,
        ID_PlayerLabel,
        ID_Status,
        ID_Preview,
        ID_MapName,
        ID_Author,
        ID_Info,
        ID_Script,
        ID_MapState,
    };

    Window* GetPadEntryCtrl(unsigned slot) override;
    bool Msg_PadCommand(unsigned slot, PadButton button) override;
    bool msgKeyDown(const KeyEvent& ke) override;
    void msgComboSelectItem(unsigned ctrl_id, unsigned selection) override;
    void msgTableSelectItem(unsigned ctrl_id, const std::optional<unsigned>& selection) override;
    void msgTableChooseItem(unsigned ctrl_id, unsigned selection) override;
    const frontend::MapCatalog& GetCatalog() const { return catalog_; }
    boost::filesystem::path GetSelectedPath() const;
    boost::filesystem::path GetSelectedScenarioFolder() const;

protected:
    void OnLayout() override;
    void OnChoose(unsigned ctrl_id) override;

private:
    ServerType type_;
    void refresh(const boost::filesystem::path& preferred);
    void UpdateStatus();
    void UpdateDetails();
    void StartSelected();
    frontend::MapCatalog catalog_;
    frontend::CampaignCatalog scenarios_;
    std::shared_ptr<BrowseState> state_;
    bool previewReady_ = false;
    bool layoutUnavailable_ = false;
};
