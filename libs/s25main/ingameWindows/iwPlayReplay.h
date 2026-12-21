// Copyright (C) 2005 - 2021 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "IngameWindow.h"
#include "warpzone/Accounts.h"
#include <string>
#include <vector>

/// Klasse des Replay-Listen-Fensters.
class iwPlayReplay : public IngameWindow
{
public:
    iwPlayReplay();

    void msgButtonClick(unsigned ctrl_id) override;
    void msgMsgBoxResult(unsigned msgbox_id, MsgboxResult mbr) override;
    void msgTableChooseItem(unsigned ctrl_id, unsigned selection) override;
    void msgPaintBefore() override;

private:
    void populateTable();
    /// A local file (.rpl or .wzreplay)
    void StartReplayFile(const std::string& path);

    /// s25coop (B11c): the account's replays that are not on this machine, listed as "(account)"
    std::vector<warpzone::accounts::CloudReplay> cloudReplays_;
    bool listStarted_ = false, listDone_ = false;
    /// The replay being downloaded to be played (empty: none)
    std::string downloading_;

    /// Startet das Replay (aktuell ausgewählter Eintrag)
    void startReplay();
};
