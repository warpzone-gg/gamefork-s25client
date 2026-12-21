// Copyright (C) 2005 - 2026 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "Window.h"
#include "ctrlList.h"
#include <optional>
struct MouseCoords;
class glFont;

/// Aufklappmenue: ein Feld mit dem aktuellen Wert und einer Liste, die darunter aufklappt.
///
/// AUFKLAPPEN, BLAETTERN, BESTAETIGEN, VERWERFEN sind seit Phase 10 vier verschiedene Dinge -
/// vorher gab es nur "Wert setzen". Am Pad heisst das A / Steuerkreuz / A / B; mit der Maus
/// Klick aufs Feld / Zeiger bewegen / Klick auf den Eintrag / Klick daneben. Beide Wege enden
/// in denselben zwei Stellen (Activate bzw. msgListSelectItem) und melden dasselbe.
class ctrlComboBox final : public Window
{
public:
    ctrlComboBox(Window* parent, unsigned id, const DrawPoint& pos, const Extent& size, TextureColor tc,
                 const glFont* font, unsigned short max_list_height, bool readonly);
    ~ctrlComboBox() override;

    void resize(const Extent& newSize) override;

    bool isReadOnly() const { return readonly; }

    void addItem(const std::string& text);
    void deleteAllItems();
    /// Set selection to an item if within bounds. Does not trigger a notification.
    void setSelection(unsigned selection);
    const std::optional<unsigned>& getSelection() const { return getCtrl<ctrlList>(0)->getSelection(); };
    unsigned getNumItems() const { return getCtrl<ctrlList>(0)->getNumLines(); }
    const std::string& getText(unsigned item) const { return getCtrl<ctrlList>(0)->getItemText(item); }
    void setText(unsigned item, const std::string& text) { getCtrl<ctrlList>(0)->setItemText(item, text); }
    std::optional<std::string> getSelectedText() const;

    void msgPaintAfter() override;
    bool msgMouseMove(const MouseCoords& mc) override;
    bool msgLeftDown(const MouseCoords& mc) override;
    bool msgLeftUp(const MouseCoords& mc) override;
    bool msgRightDown(const MouseCoords& mc) override;
    bool msgWheelUp(const MouseCoords& mc) override;
    bool msgWheelDown(const MouseCoords& mc) override;

    void msgListSelectItem(unsigned ctrl_id, int selection) override;

    /// Steht die Liste gerade offen?
    bool IsListOpen() const { return getCtrl<ctrlList>(0)->isVisible(); }

    /// Solange die Liste offen ist, gehoert der Fokusrahmen um sie herum - sonst umrahmte er
    /// das geschlossene Feld, waehrend der Spieler in der Liste blaettert.
    Rect getBoundaryRect() const override;
    /// Eine offene Liste muss mit dem Control verschwinden. Ohne das bliebe sie sichtbar UND
    /// ihre Sperre liegen, wenn der Bildschirm sie nur wegblendet.
    void setVisible(bool visible) override;

    bool CanFocus() const override { return !readonly && isVisible(); }
    bool Activate() override;
    /// Dieselbe Vorbedingung, die Activate() prueft - siehe ctrlButton::CanActivate.
    bool CanActivate() const override { return !readonly && isVisible() && getParent(); }
    /// Dieselbe Vorbedingung, die CancelInput() prueft: verworfen wird nur eine OFFENE Liste.
    bool CanCancelInput() const override { return !readonly && IsListOpen(); }
    bool CancelInput() override;
    void OnFocusLost() override;
    /// Closed fields let directions move focus; open lists browse without committing.
    bool CanStepValue(const Position& dir) const override;
    void DoStepValue(const Position& dir) override;
    std::optional<ValueRange> GetValueRange() const override;

protected:
    void drawImpl() override;
    /// Show or hide the list.
    void showList(bool show);
    Rect getFullDrawRect(const ctrlList* list);

private:
    /// Die Auswahl von vor dem Aufklappen wiederherstellen und zuklappen - ohne eine einzige
    /// Meldung nach oben. Der Weg von B, von OnFocusLost und vom Wegblenden.
    void RestoreAndClose();
    /// Flaeche, die eine offene Liste sperrt: bis zur Wurzel (Bildschirm bzw. Ingamefenster).
    Rect GetLockRect() const;
    /// Wird dieses Control ueberhaupt gezeichnet - also es selbst und alle seine Eltern?
    bool IsEffectivelyVisible() const;

    TextureColor tc;
    const glFont* font;
    unsigned short max_list_height;
    bool readonly;
    bool suppressSelectEvent;
    /// Es wird gerade nur GEBLAETTERT: die Liste bleibt offen und das Elternfenster hoert
    /// nichts. Nur der Padpfad setzt das - der Mausklick auf einen Eintrag ist unveraendert
    /// sofort die Wahl.
    bool browsing_ = false;
    /// Auswahl im Moment des Aufklappens. Grundlage fuer "verwerfen" (zurueckstellen) und fuer
    /// "bestaetigen" (nur melden, wenn sich wirklich etwas geaendert hat).
    std::optional<unsigned> selectionOnOpen_;
};
