// Copyright (C) 2005 - 2026 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "ctrlComboBox.h"
#include "CollisionDetection.h"
#include "Loader.h"
#include "ctrlButton.h"
#include "ctrlList.h"
#include "driver/MouseCoords.h"
#include "ogl/FontStyle.h"
#include "ogl/SoundEffectItem.h"
#include "ogl/glFont.h"
#include <algorithm>

ctrlComboBox::ctrlComboBox(Window* parent, unsigned id, const DrawPoint& pos, const Extent& size, TextureColor tc,
                           const glFont* font, unsigned short max_list_height, bool readonly)
    : Window(parent, id, pos, size), tc(tc), font(font), max_list_height(max_list_height), readonly(readonly),
      suppressSelectEvent(false)
{
    addList(0, DrawPoint(0, size.y), Extent(size.x, 4), tc, font)->setVisible(false);

    if(!readonly)
        addImageButton(1, DrawPoint(size.x - size.y, 0), Extent(size.y, size.y), tc, LOADER.getImageN("io", 34));

    resize(size);
}

ctrlComboBox::~ctrlComboBox()
{
    // Die Sperre einer AUFGEKLAPPTEN Liste liegt beim ELTERNFENSTER, nicht hier. Ohne diese
    // Zeile bliebe sie nach dem Loeschen des Controls stehen, und mit ihr eine Flaeche, die
    // keinen Mausklick mehr annimmt.
    if(getParent() && IsListOpen())
        getParent()->freeRegion(this);
}

void ctrlComboBox::resize(const Extent& newSize)
{
    Window::resize(newSize);

    auto* button = getCtrl<ctrlButton>(1);
    if(button)
    {
        button->setPos(DrawPoint(newSize.x - newSize.y, 0));
        button->resize(Extent(newSize.y, newSize.y));
    }

    auto* list = getCtrl<ctrlList>(0);

    Extent listSize(newSize.x, 4);

    // Langsam die Höhe der maximalen annähern
    for(unsigned i = 0; i < list->getNumLines(); ++i)
    {
        // zu große geworden?
        listSize.y += font->getHeight();
        unsigned short scaledMaxHeight = scaleIf(Extent(0, max_list_height)).y;

        if(listSize.y > scaledMaxHeight)
        {
            // kann nicht mal ein Item aufnehmen, dann raus
            if(i == 0)
                return;

            // Höhe um eins erniedrigen, damits wieder kleiner ist als die maximale
            listSize.y -= font->getHeight();
            break;
        }
    }

    list->setPos(DrawPoint(0, newSize.y));
    list->resize(listSize);
}

std::optional<std::string> ctrlComboBox::getSelectedText() const
{
    const std::optional<unsigned>& selection = getSelection();
    if(selection)
        return getText(*selection);
    else
        return std::nullopt;
}

bool ctrlComboBox::msgMouseMove(const MouseCoords& mc)
{
    // Für Button und Liste weiterleiten
    return relayMouseMessage(&Window::msgMouseMove, mc);
}

bool ctrlComboBox::msgLeftDown(const MouseCoords& mc)
{
    auto* list = getCtrl<ctrlList>(0);

    // Irgendwo anders hingeklickt --> Liste ausblenden
    if(!readonly && !isPointInRect(mc.pos, getFullDrawRect(list)))
    {
        // Der Klick VERWIRFT: was der Spieler beim Blaettern markiert hatte, gilt nicht.
        // Ausgeloest wird dabei nichts mehr, was darunter liegt - dafuer sperrt eine offene
        // Liste seit Phase 10 den ganzen Bildschirm (showList).
        if(list->isVisible())
            RestoreAndClose();
        return false;
    }

    if(!readonly && isPointInRect(mc.pos, getDrawRect()))
    {
        // Liste wieder ein/ausblenden
        if(list->isVisible())
            RestoreAndClose();
        else
            showList(true);
        return true;
    }

    // Für Button und Liste weiterleiten
    const bool ret = relayMouseMessage(&Window::msgLeftDown, mc);

    // FEHLER: ein Klick auf den BEREITS AUSGEWAEHLTEN Eintrag aenderte nichts, also meldete
    // ctrlList::setSelection nichts, also lief das einzige showList(false) des Auswahlpfads
    // (msgListSelectItem) nie - die Liste blieb offen stehen, obwohl der Spieler gewaehlt
    // hatte. Activate commits a changed keyboard/pad preview too: closing alone left the
    // displayed value ahead of the parent's actual value after mixed input.
    if(!readonly && list->isVisible() && isPointInRect(mc.pos, list->getDrawRect()))
        Activate();
    return ret;
}

bool ctrlComboBox::msgLeftUp(const MouseCoords& mc)
{
    // Für Button und Liste weiterleiten
    return relayMouseMessage(&Window::msgLeftUp, mc);
}

bool ctrlComboBox::msgRightDown(const MouseCoords& mc)
{
    auto* list = getCtrl<ctrlList>(0);

    // Für Button und Liste weiterleiten (und danach erst schließen)
    bool ret = relayMouseMessage(&Window::msgRightDown, mc);

    // A changed row already notified and closed the list in msgListSelectItem.
    // The still-open case is an unchanged highlight; commit its staged value once.
    if(!readonly && list->isVisible() && isPointInRect(mc.pos, list->getDrawRect()))
        Activate();

    return ret;
}

bool ctrlComboBox::msgWheelUp(const MouseCoords& mc)
{
    if(readonly)
        return false;

    auto* list = getCtrl<ctrlList>(0);
    if(list->isVisible() && isPointInRect(mc.pos, list->getDrawRect()))
        return relayMouseMessage(&Window::msgWheelUp, mc);

    if(isPointInRect(mc.pos, getDrawRect()))
    {
        // Don't scroll too far down
        if(list->getSelection().value_or(0u) > 0u)
            list->setSelection(*list->getSelection() - 1u);
        return true;
    }

    return false;
}

bool ctrlComboBox::msgWheelDown(const MouseCoords& mc)
{
    if(readonly)
        return false;

    auto* list = getCtrl<ctrlList>(0);

    if(list->isVisible() && isPointInRect(mc.pos, list->getDrawRect()))
    {
        // Scrolled in opened list ->
        return relayMouseMessage(&Window::msgWheelDown, mc);
    }

    if(isPointInRect(mc.pos, getDrawRect()))
    {
        // Will be ignored by the list if to high
        list->setSelection(list->getSelection() ? *list->getSelection() + 1u : 0u);
        return true;
    }

    return false;
}

Rect ctrlComboBox::getFullDrawRect(const ctrlList* list)
{
    Rect myRect = getDrawRect();
    myRect.bottom = list->getDrawRect().bottom;
    return myRect;
}

void ctrlComboBox::msgListSelectItem(unsigned, const int selection)
{
    // BLAETTERN ist noch keine Wahl: die Liste bleibt offen und das Elternfenster hoert nichts.
    // Nur der Padpfad kommt so herein (StepValue bei offener Liste); der Mausklick auf einen
    // Eintrag ist unveraendert sofort die Wahl.
    if(browsing_)
        return;

    // Liste wieder ausblenden
    showList(false);

    // ist in der Liste überhaupt was drin?
    if(selection >= 0 && !suppressSelectEvent)
    {
        // Nachricht an übergeordnetes Fenster verschicken
        getParent()->msgComboSelectItem(getID(), selection);
    }
}

bool ctrlComboBox::Activate()
{
    if(!CanActivate())
        return false;
    auto* list = getCtrl<ctrlList>(0);
    if(!list->isVisible())
    {
        // Aufklappen - exakt der Rumpf von msgLeftDown beim Klick auf das Feld. Es aendert
        // sich dabei KEIN Wert.
        showList(true);
        return true;
    }
    // Bestaetigen. Gemeldet wird nur, wenn sich seit dem Aufklappen wirklich etwas geaendert
    // hat - genau das tut der Mausklick auf einen Listeneintrag auch, weil
    // ctrlList::setSelection bei unveraenderter Auswahl nichts meldet.
    const std::optional<unsigned> chosen = list->getSelection();
    showList(false);
    if(chosen && chosen != selectionOnOpen_)
        getParent()->msgComboSelectItem(getID(), *chosen);
    return true;
}

bool ctrlComboBox::CancelInput()
{
    if(!CanCancelInput())
        return false;
    RestoreAndClose();
    return true;
}

void ctrlComboBox::OnFocusLost()
{
    // Der Fokus wandert weiter, waehrend die Liste noch offen steht - dieselbe Wirkung wie B.
    // Ohne das bliebe eine Liste sichtbar, die niemand mehr bedient, samt ihrer Sperre.
    if(IsListOpen())
        RestoreAndClose();
}

void ctrlComboBox::RestoreAndClose()
{
    auto* list = getCtrl<ctrlList>(0);
    // browsing_ haelt msgListSelectItem still: das Zuruecksetzen ist keine Wahl.
    browsing_ = true;
    list->setSelection(selectionOnOpen_);
    browsing_ = false;
    list->ScrollToSelection();
    showList(false);
}

Rect ctrlComboBox::getBoundaryRect() const
{
    Rect result = getDrawRect();
    const auto* list = getCtrl<ctrlList>(0);
    if(list->isVisible())
        result.bottom = list->getDrawRect().bottom;
    return result;
}

void ctrlComboBox::setVisible(const bool visible)
{
    if(!visible && IsListOpen())
        RestoreAndClose();
    Window::setVisible(visible);
}

bool ctrlComboBox::IsEffectivelyVisible() const
{
    for(const Window* wnd = this; wnd; wnd = wnd->getParent())
    {
        if(!wnd->isVisible())
            return false;
    }
    return true;
}

Rect ctrlComboBox::GetLockRect() const
{
    // Bis zur Wurzel hoch: bei einem Desktop ist das der ganze Bildschirm, bei einem
    // Ingamefenster das Fenster. Die Liste kann unten darueber hinausragen, deshalb die
    // Vereinigung.
    const Window* top = this;
    while(top->getParent())
        top = top->getParent();
    Rect result = top->getDrawRect();
    const Rect listRect = getCtrl<ctrlList>(0)->getDrawRect();
    result.left = std::min(result.left, listRect.left);
    result.top = std::min(result.top, listRect.top);
    result.right = std::max(result.right, listRect.right);
    result.bottom = std::max(result.bottom, listRect.bottom);
    return result;
}

std::optional<Window::ValueRange> ctrlComboBox::GetValueRange() const
{
    const auto* list = getCtrl<ctrlList>(0);
    if(list->getNumLines() == 0)
        return std::nullopt;
    return ValueRange{list->getSelection().value_or(0u), list->getNumLines() - 1u, ValueAxis::Vertical};
}

bool ctrlComboBox::CanStepValue(const Position&) const
{
    // A closed dropdown belongs to focus navigation. Only A opens a browsing session;
    // consuming directions here would immediately change settings while moving past it.
    // An open list also consumes horizontal input so focus cannot slip behind it.
    return !readonly && IsListOpen();
}

void ctrlComboBox::DoStepValue(const Position& dir)
{
    if(dir.y != 0)
    {
        browsing_ = true;
        getCtrl<ctrlList>(0)->StepValue(dir);
        browsing_ = false;
    }
}

void ctrlComboBox::addItem(const std::string& text)
{
    getCtrl<ctrlList>(0)->addItem(text);
    resize(getSize());
}

void ctrlComboBox::deleteAllItems()
{
    getCtrl<ctrlList>(0)->deleteAllItems();
    resize(getSize());
}

void ctrlComboBox::setSelection(unsigned selection)
{
    // Avoid sending the change method when this is invoked intentionally
    suppressSelectEvent = true;
    getCtrl<ctrlList>(0)->setSelection(selection);
    suppressSelectEvent = false;
}

void ctrlComboBox::drawImpl()
{
    auto* liste = getCtrl<ctrlList>(0);

    draw3D(Rect(getDrawPos(), getSize()), tc, false);

    // Show selected item in the box
    if(liste->getNumLines() > 0)
    {
        font->draw(getDrawPos() + DrawPoint(2, getSize().y / 2), liste->getSelItemText(), FontStyle::VCENTER,
                   COLOR_YELLOW, getSize().x - 2 - getSize().y, "");
    }

    // Draw button manually as we can't use DrawControls which would draw the list we do in msgPaintAfter
    auto* button = getCtrl<ctrlButton>(1);
    if(button)
        button->draw();
}

void ctrlComboBox::msgPaintAfter()
{
    // msgPaintAfter laeuft auch fuer Controls, die gerade NICHT gezeichnet werden: die
    // Schleife in Window::msgPaintAfter prueft keine Sichtbarkeit. Ein Reiterwechsel in
    // dskOptions blendet die ganze Gruppe weg (msgOptionGroupChange -> ctrlGroup::setVisible),
    // ohne dass die Combobox darin davon erfaehrt - ihre offene Liste wuerde also weiter ueber
    // allem gezeichnet und ihre Sperre bliebe liegen. Das ist die eine Stelle, die es je Frame
    // zuverlaessig bemerkt.
    if(IsListOpen() && !IsEffectivelyVisible())
        RestoreAndClose();
    else
    {
        // Draw list now so it is on top of everything
        getCtrl<ctrlList>(0)->draw();
    }
    Window::msgPaintAfter();
}

void ctrlComboBox::showList(bool show)
{
    auto* list = getCtrl<ctrlList>(0);
    if(list->isVisible() == show)
        return;

    // list field
    list->setVisible(show);
    // Arrow button
    if(auto* button = getCtrl<ctrlButton>(1))
        button->setChecked(show);

    if(show)
    {
        // Womit ist der Spieler hineingegangen? Nur so kann "verwerfen" den alten Wert
        // zurueckstellen und "bestaetigen" wissen, ob es ueberhaupt etwas zu melden gibt.
        selectionOnOpen_ = list->getSelection();
        // FEHLER: die Liste klappte immer bei Scrollposition 0 auf. Bei den knapp 30 Sprachen
        // in dskOptions sah der Spieler seine EINGESTELLTE Sprache beim Aufklappen also gar
        // nicht und wusste nicht, wo er steht.
        list->ScrollToSelection();
    }

    // Lock/unlock region of extended list
    if(getParent())
    {
        if(show)
        {
            // Ein offenes Aufklappmenue ist MODAL. Bisher sperrte es nur seine eigene Flaeche;
            // ein Klick DANEBEN schloss zwar die Liste, drueckte aber gleichzeitig den Knopf
            // darunter, weil Window::relayMouseMessage nicht beim ersten Treffer abbricht.
            getParent()->lockRegion(this, GetLockRect());
        } else
            getParent()->freeRegion(this);
    }

    LOADER.getSoundN("sound", 113)->play(255, false);
}
