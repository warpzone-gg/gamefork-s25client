// Copyright (C) 2024 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "Desktop.h"

struct MouseCoords;

class dskCampaignVictory : public Desktop
{
public:
    dskCampaignVictory();

    bool WantsPadInput() const override { return true; }
    bool Msg_PadCommand(unsigned slot, PadButton button) override;

private:
    void msgButtonClick(unsigned ctrl_id) override;
    bool msgLeftDown(const MouseCoords&) override;
    bool msgKeyDown(const KeyEvent&) override;

    bool showMenu();
};
