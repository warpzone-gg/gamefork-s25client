// Copyright (C) 2005 - 2026 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "Window.h"
#include "controls/ctrlBaseTooltip.h"
#include <optional>
#include <string>
#include <vector>

struct MouseCoords;
class glFont;

class ctrlList : public Window
{
public:
    ctrlList(Window* parent, unsigned id, const DrawPoint& pos, const Extent& size, TextureColor tc,
             const glFont* font);
    ~ctrlList() override;

    /// Change size
    void resize(const Extent& newSize) override;

    /// Add item to listbox.
    void addItem(const std::string& text);
    /// Change text of an item.
    void setItemText(unsigned id, const std::string& text);
    void deleteAllItems();
    const std::string& getItemText(unsigned line) const;
    /// Get the value of the currently selected item
    const std::string& getSelItemText() const;
    /// Exchange the text of 2 items
    void swap(unsigned first, unsigned second);
    /// Deletes an item. If the deleted item is selected then the selection is cleared.
    void remove(unsigned index);

    unsigned getNumLines() const { return static_cast<unsigned>(lines.size()); }
    const std::optional<unsigned>& getSelection() const { return selection_; };
    void setSelection(const std::optional<unsigned>& selection);
    /// Scrollt so, dass die aktuelle Auswahl sichtbar ist. Ohne Auswahl passiert nichts.
    /// Meldet NICHTS nach oben - es aendert sich nur, welcher Ausschnitt gezeichnet wird.
    void ScrollToSelection();

    bool msgMouseMove(const MouseCoords& mc) override;
    bool msgLeftDown(const MouseCoords& mc) override;
    bool msgRightDown(const MouseCoords& mc) override;
    bool msgLeftUp(const MouseCoords& mc) override;
    bool msgWheelUp(const MouseCoords& mc) override;
    bool msgWheelDown(const MouseCoords& mc) override;

    /// Fokusnavigation: Zeilenauswahl ist der Rasterschritt auf der Y-Achse (CanStepValue/
    /// DoStepValue), Bestaetigen ist Activate.
    /// Dieselbe Trennung, die es beim Mauspfad zwischen Klick (msgListSelectItem) und
    /// Doppelklick (msgListChooseItem) schon gibt.
    bool CanFocus() const override { return !lines.empty() && isVisible(); }
    bool Activate() override;
    /// Dieselbe Vorbedingung, die Activate() prueft - siehe ctrlButton::CanActivate.
    bool CanActivate() const override { return !lines.empty() && isVisible() && getParent() && selection_; }
    bool CanStepValue(const Position& dir) const override;
    void DoStepValue(const Position& dir) override;
    std::optional<ValueRange> GetValueRange() const override;

protected:
    void drawImpl() override;

private:
    std::optional<unsigned> getItemFromPos(const Position& pos) const;
    Rect getFullDrawArea() const;
    Rect getListDrawArea() const;

    TextureColor tc;
    const glFont* font;
    ctrlBaseTooltip tooltip_;

    std::vector<std::string> lines;

    std::optional<unsigned> selection_;
    std::optional<unsigned> mouseover_;
    unsigned pagesize;
};
