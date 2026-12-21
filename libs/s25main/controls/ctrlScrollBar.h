// Copyright (C) 2005 - 2021 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "Window.h"
#include <optional>
struct MouseCoords;

class ctrlScrollBar final : public Window
{
public:
    ctrlScrollBar(Window* parent, unsigned id, const DrawPoint& pos, const Extent& size, unsigned short button_height,
                  TextureColor tc, unsigned short pagesize);
    void resize(const Extent& newSize) override;
    void setScrollPos(unsigned short scroll_pos);
    void setRange(unsigned short scroll_range);
    void setPageSize(unsigned short pagesize);

    unsigned short getPageSize() const { return pagesize; }
    unsigned short getScrollPos() const { return scroll_pos; }
    /// Scrolls by the given distance (less than 0 = up, else down)
    void scroll(int distance);

    bool msgLeftUp(const MouseCoords& mc) override;
    bool msgLeftDown(const MouseCoords& mc) override;
    bool msgMouseMove(const MouseCoords& mc) override;
    void msgButtonClick(unsigned ctrl_id) override;

    /// Fokusnavigation: senkrechte Werteachse, waagerecht wandert der Fokus weiter.
    bool CanFocus() const override { return isVisible() && scroll_range > pagesize; }
    std::optional<ValueRange> GetValueRange() const override
    {
        return ValueRange{scroll_pos, static_cast<unsigned>(scroll_range > pagesize ? scroll_range - pagesize : 0),
                          ValueAxis::Vertical};
    }
    /// Bewusst Scroll() und nicht setScrollPos(): letzteres meldet NICHT nach oben, die
    /// angehaengte Liste wuerde nicht mitkommen.
    bool SetValue(unsigned value) override
    {
        scroll(static_cast<int>(value) - static_cast<int>(scroll_pos));
        return true;
    }
    /// Senkrecht verbraucht, waagerecht nicht - dort wandert der Fokus weiter.
    bool CanStepValue(const Position& dir) const override { return dir.y != 0; }
    void DoStepValue(const Position& dir) override { scroll(dir.y); }

protected:
    void drawImpl() override;

private:
    void updatePosFromSlider();
    void updateSliderFromPos();
    void recalculateSizes();

    unsigned short button_height;
    TextureColor tc;
    /// (max) Number of elements/lines visible
    unsigned short pagesize;
    /// Total number of elements
    unsigned short scroll_range;
    /// Current element at top
    unsigned short scroll_pos;
    /// Height of the actual area in which we can move the slider
    unsigned short scroll_height;
    /// Size of the slider
    unsigned short sliderHeight;
    /// Position of the slider in the scroll area (in [0, scroll_height - sliderHeight] )
    unsigned short sliderPos;

    bool isMouseScrolling;
    int last_y;
};
