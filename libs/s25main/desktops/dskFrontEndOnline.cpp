// Copyright (C) 2026 s25coop contributors
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "dskFrontEndOnline.h"
#include "Settings.h"
#include "WindowManager.h"
#include "desktops/dskFrontEndConnect.h"
#include "desktops/dskFrontEndHost.h"
#include "desktops/dskFrontEndInternet.h"
#include "desktops/dskFrontEndLan.h"
#include "ingameWindows/iwMsgbox.h"
#include "mygettext/mygettext.h"

dskFrontEndOnline::dskFrontEndOnline() : dskFrontEndPage(_("Play online"))
{
    UseTiles(Extent(5, 2), Extent(340, 130));
    addItem(ID_Join, _("Join Game"));
    addItem(ID_Lan, _("Network/LAN"));
    addItem(ID_Internet, _("Internet Lobby"));
    addItem(ID_Host, _("Create Game"));
    Layout();
}

void dskFrontEndOnline::OnChoose(const unsigned id)
{
    switch(id)
    {
        case ID_Join:
            open([state = std::make_shared<dskFrontEndConnect::JoinState>()] {
                return std::make_unique<dskFrontEndConnect>(state);
            });
            break;
        case ID_Lan:
            open([state = std::make_shared<dskFrontEndLan::BrowseState>()] {
                return std::make_unique<dskFrontEndLan>(state);
            });
            break;
        case ID_Internet: open([] { return std::make_unique<dskFrontEndInternet>(); }); break;
        case ID_Host:
            if(SETTINGS.proxy.type != ProxyType::None)
                WINDOWMANAGER.show(std::make_unique<iwMsgbox>(
                  _("Sorry!"),
                  _("You can't create a game while a proxy server is active\nDisable the use of a proxy server first!"),
                  this, MsgboxButton::Ok, MsgboxIcon::ExclamationGreen, 1));
            else
                open([] { return std::make_unique<dskFrontEndHost>(ServerType::Direct); });
            break;
        default: break;
    }
}
