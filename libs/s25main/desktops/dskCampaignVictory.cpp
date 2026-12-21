// Copyright (C) 2024 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "dskCampaignVictory.h"
#include "Loader.h"
#include "Settings.h"
#include "WindowManager.h"
#include "frontend/MenuRoutes.h"

namespace {
constexpr unsigned ID_btContinue = 0;
}

dskCampaignVictory::dskCampaignVictory()
    : Desktop(LOADER.getImageN(ResourceId{SETTINGS.campaigns.getCompletedCampaign() ? "setup895" : "setup896"}, 0))
{
    // Chapters are indices, players count from 1
    if(!SETTINGS.campaigns.getCompletedCampaign())
        addText(10, DrawPoint{800 / 2, 600 - 50},
                _("You have successfully completed chapter") + std::string{" "}
                  + std::to_string(*SETTINGS.campaigns.getCompletedChapter() + 1) + ".",
                COLOR_YELLOW, FontStyle::CENTER, LargeFont);
    SETTINGS.campaigns.resetCompletionStatus();
    // A needs a focusable control; use the same exit route as mouse and keyboard input.
    addTextButton(ID_btContinue, DrawPoint(300, 575), Extent(200, 22), TextureColor::Green2, _("Continue"), NormalFont);
}

bool dskCampaignVictory::Msg_PadCommand(unsigned, const PadButton button)
{
    if(button == PadButton::B || button == PadButton::Start)
        return showMenu();
    return false;
}

void dskCampaignVictory::msgButtonClick(const unsigned ctrl_id)
{
    if(ctrl_id == ID_btContinue)
        showMenu();
}

bool dskCampaignVictory::msgLeftDown(const MouseCoords&)
{
    return showMenu();
}

bool dskCampaignVictory::msgKeyDown(const KeyEvent&)
{
    return showMenu();
}

bool dskCampaignVictory::showMenu()
{
    WINDOWMANAGER.switchTo(frontend::MainMenu());
    return true;
}
