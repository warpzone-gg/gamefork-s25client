// Copyright (C) 2005 - 2026 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "iwPadSystemMenu.h"
#include "Loader.h"
#include "controls/ctrlTextButton.h"
#include "desktops/PlayerView.h"
#include "desktops/dskGameInterface.h"
#include "frontend/ReplayResume.h"
#include "input/PlayerBrief.h"
#include "ogl/glFont.h"
#include "world/GameWorldView.h"
#include "gameData/const_gui_ids.h"

namespace {
/// Breite des Textknopfes. Bewusst grosszuegig: die Beschriftungen sind ganze Aussagesaetze
/// ("Bauhilfe: an"), und sie sollen aus drei Metern lesbar sein - das ist der ganze Zweck
/// dieses Fensters gegenueber der Symbolleiste.
constexpr Extent btnSize(232, 26);
constexpr int margin = 8;
constexpr int gap = 4;
constexpr unsigned numButtons = 8;
unsigned NumButtons(const dskGameInterface& dsk)
{
    return numButtons + (dsk.CanShowCoopViews() ? 1u : 0u) + (frontend::CanPlayOnFromReplay() ? 1u : 0u);
}
} // namespace

iwPadSystemMenu::iwPadSystemMenu(dskGameInterface& dsk, PlayerView& view, const DrawPoint& pos)
    : IngameWindow(CGI_PADMENU, pos,
                   Extent(btnSize.x + 2 * margin, NumButtons(dsk) * (btnSize.y + gap) - gap + 2 * margin), _("Menu"),
                   LOADER.getImageN("resource", 41)),
      dsk_(dsk), view_(view), lastShowBQ_(view.getView().GetBqMode()), lastShowNames_(view.getView().IsShowingNames()),
      lastShowProductivity_(view.getView().IsShowingProductivity()), lastWatchOnly_(view.IsWatchOnly()), lastHelp_(view.GetHelpLevel()), lastCoopViews_(dsk.IsShowingCoopViews())
{
    // Die Tooltips sind hier KEIN Mauskomfort, sondern der Klartext des Padspielers:
    // brief::ForControl liest den Tooltip des fokussierten Controls und schreibt ihn in den
    // Kasten unter DESSEN Viewport (PlayerBrief.cpp). Ein Padspieler bekommt den Satz also,
    // ohne je eine Maus zu bewegen - genau der Weg, den Phase 9 fuer die Gebaeude gebaut hat.
    DrawPoint p(margin, margin);
    addTextButton(ID_MINIMAP, p, btnSize, TextureColor::Green2, _("Outline map"), NormalFont,
                  _("Shows the whole map in small. Useful to see where your land ends."));
    p.y += btnSize.y + gap;
    addTextButton(ID_POST, p, btnSize, TextureColor::Green2, _("Post office"), NormalFont,
                  _("Your messages: why a mine stopped, where ore was found, who is attacking - and the diary of the "
                    "campaign."));
    p.y += btnSize.y + gap;
    addTextButton(ID_CONSTRUCTION_AID, p, btnSize, TextureColor::Green2, "", NormalFont,
                  // WELLE 14: der Satz nennt jetzt die DREI Stufen. Er ist der einzige Ort, an dem ein
                  // Anfaenger erfaehrt, dass es die mittlere ueberhaupt gibt - der Ringsektor traegt nur
                  // den Zustandsnamen, der Kasten darunter traegt die Erklaerung (brief::ForControl).
                  _("What fits on a spot - a flag, a hut, a house, a castle or a mine. Three steps: off, only under "
                    "your pointer, or on every spot of the map."));
    p.y += btnSize.y + gap;
    addTextButton(ID_NAMES, p, btnSize, TextureColor::Green2, "", NormalFont,
                  _("Writes the name of every building onto the map. Useful while you are still learning "
                    "which building is which."));
    p.y += btnSize.y + gap;
    addTextButton(ID_PRODUCTIVITY, p, btnSize, TextureColor::Green2, "", NormalFont,
                  _("Writes the output of every building onto the map: how busy it is, how many soldiers are "
                    "inside, how far a construction site has come."));
    p.y += btnSize.y + gap;
    addTextButton(ID_WATCH_ONLY, p, btnSize, TextureColor::Green2, "", NormalFont,
                  _("Hides every symbol and every text of this seat, so you can just look at your land. The "
                    "camera and the zoom keep working. B brings everything back."));
    p.y += btnSize.y + gap;
    addTextButton(ID_HELP, p, btnSize, TextureColor::Green2, "", NormalFont,
                  _("How much help this box shows: everything, only the buttons, or nothing. Options sets "
                    "the default."));
    p.y += btnSize.y + gap;
    addTextButton(ID_MAIN_SELECTION, p, btnSize, TextureColor::Green2, _("Main selection"), NormalFont,
                  _("Statistics, goods, tools, military - and saving, giving up and leaving the game."));
    if(dsk.CanShowCoopViews())
    {
        p.y += btnSize.y + gap;
        addTextButton(ID_COOP_VIEWS, p, btnSize, TextureColor::Green2, "", NormalFont,
                      _("Splits the screen: beside your own view, each co-player of your tribe on another computer "
                        "shows what they are looking at. Once more: only your own view."));
    }
    if(frontend::CanPlayOnFromReplay())
    {
        p.y += btnSize.y + gap;
        addTextButton(ID_PLAY_ON, p, btnSize, TextureColor::Green2, _("Play on from here"), NormalFont,
                      _("Leaves the replay and starts a new game from this moment: the recorded tribes, new players "
                        "and computer players take the seats, here or online."));
    }

    UpdateToggleLabels();
}

void iwPadSystemMenu::UpdateToggleLabels()
{
    lastShowBQ_ = view_.getView().GetBqMode();
    lastShowNames_ = view_.getView().IsShowingNames();
    lastShowProductivity_ = view_.getView().IsShowingProductivity();
    lastWatchOnly_ = view_.IsWatchOnly();
    lastHelp_ = view_.GetHelpLevel();
    // Die Beschriftungen sind KURZ, weil sie im Kreismenue in einem Sektorbogen stehen (rund
    // 115 Punkte bei acht Sektoren). Der erklaerende Satz steht weiterhin im Klartextkasten
    // darunter - er kommt ueber den Tooltip dieses Knopfes dorthin (brief::ForControl) und ist
    // damit dieselbe Zeichenkette wie die des Mauspfades.
    // DREI Beschriftungen und nicht zwei (Welle 14). Sie nennen den ZUSTAND, weil der Spieler
    // sonst raten muss, wo im Umlauf er gerade steht - bei zwei Stufen genuegte "an/aus", bei
    // drei nicht mehr.
    //
    // BEFUND K4 DER WELLE 14, gemessen: "Construction aid: here" ist 264 Punkte breit,
    // "Bauhilfe: am Zeiger" 228 und "Bauhilfe: ueberall" 204. Bei 1280x720 im Fernsehmodus mit
    // VIER Ansichten ist neben dem Ring Platz fuer 184 - zwei deutsche Tuerschilder brachen dort
    // um. Die Nachbarschilder desselben Menues heissen "Names: on" und "Output: off", also EIN
    // kurzes Hauptwort; die Bauhilfe war der Ausreisser. Sie heisst deshalb jetzt genauso kurz.
    // Gemessen passen alle drei damit in EINE Zeile, an allen vier Sitzplaetzen, auf beiden
    // Fernsehgroessen und in sieben Sprachen (testPadRing:
    // NoRingLabelBreaksOnAnyTelevisionSizeAtFourSeats).
    getCtrl<ctrlTextButton>(ID_CONSTRUCTION_AID)
      ->setText(lastShowBQ_ == BqMode::Off ?
                  _("Build aid: off") :
                  lastShowBQ_ == BqMode::Cursor ? _("Build aid: here") : _("Build aid: all"));
    getCtrl<ctrlTextButton>(ID_NAMES)->setText(lastShowNames_ ? _("Names: on") : _("Names: off"));
    getCtrl<ctrlTextButton>(ID_PRODUCTIVITY)->setText(lastShowProductivity_ ? _("Output: on") : _("Output: off"));
    getCtrl<ctrlTextButton>(ID_WATCH_ONLY)->setText(_("Just watch"));
    getCtrl<ctrlTextButton>(ID_HELP)->setText(brief::HelpLevelLabel(lastHelp_));
    lastCoopViews_ = dsk_.IsShowingCoopViews();
    if(auto* btn = getCtrl<ctrlTextButton>(ID_COOP_VIEWS))
        btn->setText(lastCoopViews_ ? _("Co-players: on") : _("Co-players: off"));
}

brief::Brief iwPadSystemMenu::GetPadBrief(const Window* const focused) const
{
    // DER TITEL IST DIE ANTWORT AUF EINE WORTLUECKE, nicht auf eine Weglueck: der Auftraggeber
    // sucht "die Symbole", und auf dem Schirm stand "Bauhilfe" und "Namen und Auslastung".
    // Keiner der beiden Begriffe enthaelt das Wort, mit dem er denkt. Der Ring nennt sich
    // deshalb nach dem, wonach gesucht wird.
    brief::Brief b = brief::ForControl(focused);
    b.title = _("What you see on the map");
    return b;
}

void iwPadSystemMenu::msgPaintBefore()
{
    IngameWindow::msgPaintBefore();
    // Die beiden Schalter lassen sich auch ANDERSWO umlegen (Leertaste des Mausspielers, Reiter
    // "Anzeigeoptionen" im Aktionsfenster, erzwungene Bauhilfe beim Oeffnen des Baumenues).
    // Stuende die Beschriftung nur beim Bau fest, behauptete das Menue danach das Gegenteil
    // dessen, was der Spieler sieht.
    if(lastShowBQ_ != view_.getView().GetBqMode() || lastShowNames_ != view_.getView().IsShowingNames()
       || lastShowProductivity_ != view_.getView().IsShowingProductivity() || lastWatchOnly_ != view_.IsWatchOnly()
       || lastHelp_ != view_.GetHelpLevel() || lastCoopViews_ != dsk_.IsShowingCoopViews())
        UpdateToggleLabels();
}

void iwPadSystemMenu::msgButtonClick(const unsigned ctrl_id)
{
    // KEINE eigene Regel: jeder Fall ruft genau die Methode, die auch der Mausknopf der
    // Knopfleiste ruft (dskGameInterface::msgButtonClick). Der Unterschied ist allein die
    // ANSICHT, auf die sie wirkt - dort primary(), hier der Sitzplatz, dem dieses Fenster
    // gehoert.
    switch(ctrl_id)
    {
        // Die drei fensteroeffnenden Punkte SCHLIESSEN das Menue und geben den Fokus in das
        // neue Fenster (PadMenuLeaveTo). Ab hier lebt dieses Objekt nur noch bis zum naechsten
        // WindowManager::Draw - es wird deshalb danach nichts mehr angefasst.
        case ID_MINIMAP: dsk_.PadMenuLeaveTo(view_, dsk_.OpenMinimapFor(view_)); break;
        case ID_POST: dsk_.PadMenuLeaveTo(view_, dsk_.OpenPostOfficeFor(view_)); break;
        case ID_MAIN_SELECTION: dsk_.PadMenuLeaveTo(view_, dsk_.OpenMainMenuFor(view_)); break;
        // Die beiden ANZEIGESCHALTER lassen das Menue stehen: der Spieler soll die
        // Beschriftung umspringen sehen (das ist die Rueckmeldung, dass etwas passiert ist -
        // die Symbole selbst liegen unter dem Menue) und gleich noch den zweiten legen koennen.
        // DREISTUFIG, nicht zweistufig (Welle 14): aus -> nur am Zeiger -> alles -> aus.
        // Woertlich der Wunsch des Auftraggebers. Der MAUSknopf bleibt zweistufig; die
        // Begruendung steht an dskGameInterface::CycleConstructionAidFor.
        case ID_CONSTRUCTION_AID:
            dsk_.CycleConstructionAidFor(view_);
            UpdateToggleLabels();
            break;
        case ID_NAMES:
            dsk_.ToggleNamesFor(view_);
            UpdateToggleLabels();
            break;
        case ID_PRODUCTIVITY:
            dsk_.ToggleProductivityFor(view_);
            UpdateToggleLabels();
            break;
        // "Nur zuschauen" SCHLIESST das Menue - anders als die drei Umschalter darueber, und
        // aus genau demselben Grund, aus dem jene stehenbleiben: was der Spieler danach sehen
        // will, ist die WELT. Ein Menue davor waere das Gegenteil der Bitte.
        case ID_WATCH_ONLY: dsk_.EnterWatchOnly(view_); break;
        // Stays open like the display toggles: the label and the box below show the new level.
        case ID_HELP:
            dsk_.CycleHelpFor(view_);
            UpdateToggleLabels();
            break;
        // Stays open too: the label says which way it is now, the split itself is behind the menu
        case ID_COOP_VIEWS:
            dsk_.ToggleCoopViews();
            UpdateToggleLabels();
            break;
        // Leaves the game: nothing of this window is touched afterwards
        case ID_PLAY_ON: frontend::PlayOnFromReplay(); break;
    }
}
