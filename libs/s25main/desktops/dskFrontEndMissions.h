// Copyright (C) 2026 s25coop contributors
//
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "dskFrontEndPage.h"
#include "frontend/CampaignCatalog.h"
#include "gameTypes/ServerType.h"
#include <boost/signals2/connection.hpp>
#include <optional>

struct KeyEvent;

class dskFrontEndMissions : public dskFrontEndPage
{
public:
    explicit dskFrontEndMissions(boost::filesystem::path folder, ServerType type = ServerType::Local);
    boost::filesystem::path GetSelectedPath() const;
    /// The co-op variant of the selected mission's script (campaign folder/coop/<script>); empty: it has none
    boost::filesystem::path GetCoopScript() const;
    bool IsOwnTribes() const { return ownTribes_; }
    bool msgKeyDown(const KeyEvent& ke) override;
    enum ControlIds
    {
        ID_Missions = ID_FIRST_FREE,
        ID_Start,
        ID_Refresh,
        /// ROADMAP 13g: one tribe together or each player their own (only for missions with a co-op variant)
        ID_OwnTribes,
        ID_Description,
        ID_Preview,
        ID_Info,
        ID_State,
        /// The campaign's own selection map (World: the original continent map); absent without one.
        ID_ContinentMap
    };

protected:
    void OnChoose(unsigned id) override;
    void OnLayout() override;
    void msgTableSelectItem(unsigned id, const std::optional<unsigned>& selection) override;
    void msgTableChooseItem(unsigned id, unsigned selection) override;

private:
    ServerType type_;
    void refresh();
    void UpdateDetails();
    void StartSelected();
    void AddContinentMap();
    /// Puts the map marker on the table's mission (none on a locked one).
    void SyncContinentMap();
    std::optional<frontend::CampaignEntry> campaign_;
    boost::filesystem::path folder_;
    std::string failure_;
    bool previewReady_ = false;
    bool ownTribes_ = false;
    bool layoutUnavailable_ = false;
    boost::signals2::scoped_connection onErrorConnection_;
};
