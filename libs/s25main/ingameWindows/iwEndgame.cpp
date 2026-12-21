// Copyright (C) 2005 - 2021 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "iwEndgame.h"
#include "GameManager.h"
#include "Loader.h"
#include "WindowManager.h"
#include "iwSave.h"
#include "gameData/const_gui_ids.h"

iwEndgame::iwEndgame()
    : IngameWindow(CGI_ENDGAME, IngameWindow::posLastOrCenter, Extent(240, 100), _("End game?"),
                   LOADER.getImageN("resource", 41))
{
    // Ok
    addImageButton(0, DrawPoint(16, 24), Extent(71, 57), TextureColor::Green2, LOADER.getImageN("io", 32)); //-V525
    // Abbrechen
    addImageButton(1, DrawPoint(88, 24), Extent(71, 57), TextureColor::Red1, LOADER.getImageN("io", 40));
    // Ok + Speichern
    addImageButton(2, DrawPoint(160, 24), Extent(65, 57), TextureColor::Grey, LOADER.getImageN("io", 47));

    // BEFUND A: die Fensterkennung ist (GUI_ID, Besitzer). Dieser Dialog aber kann aus ZWEI
    // Pfaden entstehen - ALT+Q laeuft ueber dskGameInterface::msgKeyDown und damit unter der
    // Klammer der Hauptansicht, der Knopf "End game" in iwVictory unter dem Besitzer von
    // iwVictory, und das entsteht in GI_Winner ohne jede Klammer. Ohne diese Zeile stuenden
    // beide Dialoge gleichzeitig auf dem Bildschirm.
    //
    // Die richtige Antwort ist nicht, dem Siegdialog einen Besitzer zu geben (dann koennte ihn
    // der zweite lokale Spieler nicht mehr bedienen), sondern festzuhalten, was hier ohnehin
    // gilt: das Spiel zu beenden betrifft den BILDSCHIRM und nicht einen Sitzplatz. Deshalb
    // gehoert dieser Dialog immer dem Bildschirm, aus welchem Pfad er auch stammt.
    setOwner(SHARED_WINDOW_OWNER);
}

void iwEndgame::msgButtonClick(const unsigned ctrl_id)
{
    switch(ctrl_id)
    {
        case 0: // OK
        {
            GAMEMANAGER.showMenu();
        }
        break;
        case 1: // Abbrechen
        {
            close();
        }
        break;
        case 2: // OK + Speichern
        {
            WINDOWMANAGER.toggleWindow(std::make_unique<iwSave>());
        }
        break;
    }
}
