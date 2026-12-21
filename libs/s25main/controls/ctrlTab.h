// Copyright (C) 2005 - 2021 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "Window.h"
#include <array>

class ctrlGroup;
struct MouseCoords;
class glArchivItem_Bitmap;

class ctrlTab : public Window
{
public:
    ctrlTab(Window* parent, unsigned id, const DrawPoint& pos, unsigned short width);

    /// fügt eine Tab hinzu.
    ctrlGroup* addTab(glArchivItem_Bitmap* image, const std::string& tooltip, unsigned id);
    /// löscht alle Tabs.
    void deleteAllTabs();
    /// aktiviert eine bestimmte Tabseite.
    void setSelection(unsigned short nr, bool notify = false);
    /// Gibt ID des aktuell gewählten Tabs zurück
    unsigned getCurrentTab() const { return tabs[tab_selection]; }
    /// Gibt Tab-Group zurück, über die die Steuerelemente der Tab angesprochen werden können
    ctrlGroup* getGroup(unsigned tabId);
    /// Dasselbe lesend. Gebraucht vom Padpfad: iwAction::GetPadBrief ist const und muss einen
    /// fokussierten Knopf seinem Reiter zuordnen koennen.
    const ctrlGroup* getGroup(unsigned tabId) const;
    /// Gibt aktuell ausgewählte Tab-Gruppe zürck
    ctrlGroup* getCurrentGroup() { return getGroup(getCurrentTab()); }

    /// Zahl der angelegten Reiter.
    ///
    /// Neu fuer den Padpfad: die Reiterkoepfe sind Fokusstationen (es sind ctrlButton mit den
    /// IDs 0..n-1), und der Klartextkasten muss zu einem fokussierten Kopf sagen koennen, WELCHER
    /// Reiter das ist. Ohne diese beiden Auskuenfte bliebe nur die ID des Knopfes, und die ist
    /// die Position und nicht die Reiterkennung - die Zuordnung liegt allein in `tabs`.
    /// Reine Lesezugriffe; am Verhalten fuer Maus und Tastatur aendert sich nichts.
    unsigned short GetNumTabs() const { return tab_count; }
    /// Die Kennung des Reiters an Position `nr` - dieselbe, die addTab bekommen hat und mit der
    /// getGroup arbeitet.
    unsigned GetTabIdAt(unsigned short nr) const { return tabs[nr]; }

    void msgGroupButtonClick(unsigned group_id, unsigned ctrl_id) override;
    void msgGroupEditEnter(unsigned group_id, unsigned ctrl_id) override;
    void msgGroupEditChange(unsigned group_id, unsigned ctrl_id) override;
    void msgGroupTabChange(unsigned group_id, unsigned ctrl_id, unsigned short tabId) override;
    void msgGroupListSelectItem(unsigned group_id, unsigned ctrl_id, int selection) override;
    void msgGroupComboSelectItem(unsigned group_id, unsigned ctrl_id, unsigned selection) override;
    void msgGroupCheckboxChange(unsigned group_id, unsigned ctrl_id, bool checked) override;
    void msgGroupProgressChange(unsigned group_id, unsigned ctrl_id, unsigned short position) override;
    void msgGroupScrollShow(unsigned group_id, unsigned ctrl_id, bool visible) override;
    void msgGroupOptionGroupChange(unsigned group_id, unsigned ctrl_id, unsigned selection) override;
    void msgGroupTimer(unsigned group_id, unsigned ctrl_id) override;
    void msgGroupTableSelectItem(unsigned group_id, unsigned ctrl_id,
                                 const std::optional<unsigned>& selection) override;
    void msgGroupTableRightButton(unsigned group_id, unsigned ctrl_id,
                                  const std::optional<unsigned>& selection) override;
    void msgGroupTableLeftButton(unsigned group_id, unsigned ctrl_id,
                                 const std::optional<unsigned>& selection) override;
    void msgButtonClick(unsigned ctrl_id) override;
    /// BEFUND P3: ein Klick auf den SCHON GEWAEHLTEN Reiterkopf laesst alles, wie es ist.
    ///
    /// setSelection setzt fuer nr == tab_selection Schritt fuer Schritt dieselben Werte noch
    /// einmal: erst Red1, dann Green1 auf denselben Knopf; erst unsichtbar, dann sichtbar auf
    /// dieselbe Gruppe; tab_selection bekommt seinen eigenen Wert. Nach aussen bleibt allein die
    /// Meldung msgTabChange, und die traegt die Kennung des Reiters, der ohnehin schon offen
    /// ist. GEMESSEN an den beiden einzigen Traegern eines ctrlTab im ganzen Baum: iwAction
    /// rechnet daraus eine Fensterhoehe, also dieselbe wie vorher; iwDistribution ueberschreibt
    /// msgTabChange gar nicht erst.
    ///
    /// Die Antwort gilt nur fuer die REITERKOEPFE. Es sind die Kinder mit den Kennungen
    /// 0..tab_count-1 (addTab: addImageButton(tab_count, ...)); die Reitergruppen tragen die
    /// Kennung tabs.size() + 1 + id und sind keine Knoepfe, ihre eigenen Knoepfe haben die
    /// GRUPPE zum Elternteil und nicht diesen Reiter.
    ///
    /// WAS DAS FUER DEN MAUSSPIELER AENDERT: nichts. Der Mausklick laeuft ueber
    /// ctrlButton::msgLeftUp und nicht ueber Activate(); diese Frage wird auf seinem Weg
    /// nirgends gestellt.
    bool WouldChildClickDoAnything(unsigned ctrlId) const override
    {
        return ctrlId < static_cast<unsigned>(tab_count) && ctrlId != static_cast<unsigned>(tab_selection);
    }
    bool msgLeftDown(const MouseCoords& mc) override;
    bool msgLeftUp(const MouseCoords& mc) override;
    bool msgWheelUp(const MouseCoords& mc) override;
    bool msgWheelDown(const MouseCoords& mc) override;
    bool msgMouseMove(const MouseCoords& mc) override;

protected:
    void drawImpl() override;

private:
    unsigned short tab_count;
    unsigned short tab_selection;

    std::array<unsigned, 20> tabs; //-V730_NOINIT
};
