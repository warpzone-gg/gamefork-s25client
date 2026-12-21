// Copyright (C) 2026 s25coop contributors
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "dskFrontEndExtras.h"
#include "WindowManager.h"
#include "controls/ctrlButton.h"
#include "desktops/dskIntro.h"
#include "ingameWindows/iwPlayReplay.h"
#include "ingameWindows/iwTextfile.h"
#include "mygettext/mygettext.h"

dskFrontEndExtras::dskFrontEndExtras() : dskFrontEndPage(_("Extras"))
{
    UseTiles(Extent(5, 2), Extent(340, 130));
    addItem(ID_Replay, _("Play Replay"));
    // Needs the original intro video; disabled like in the old main menu when it is missing.
    addItem(ID_Intro, _("Intro"))->setEnabled(dskIntro::isAvailable());
    addItem(ID_Readme, _("Readme"));
    Layout();
}

void dskFrontEndExtras::OnChoose(const unsigned id)
{
    switch(id)
    {
        // Windows on top of the page, as in the old menus; a started replay switches to the loader itself.
        case ID_Replay: WINDOWMANAGER.toggleWindow(std::make_unique<iwPlayReplay>()); break;
        case ID_Readme: WINDOWMANAGER.toggleWindow(std::make_unique<iwTextfile>("readme.txt", _("Readme!"))); break;
        // The intro returns through frontend::MainMenu() to Home, focused on the Extras tile.
        case ID_Intro: WINDOWMANAGER.switchTo(std::make_unique<dskIntro>()); break;
        default: break;
    }
}
