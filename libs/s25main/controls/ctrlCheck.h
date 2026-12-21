// Copyright (C) 2005 - 2025 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "Window.h"
#include "ctrlBaseTooltip.h"
#include <string>
struct MouseCoords;
class glFont;

class ctrlCheck : public Window, public ctrlBaseTooltip
{
public:
    ctrlCheck(Window* parent, unsigned id, const DrawPoint& pos, const Extent& size, TextureColor tc, std::string text,
              const glFont* font, bool readonly);

    ctrlCheck* setChecked(bool checked)
    {
        this->check = checked;
        return this;
    }
    bool isChecked() const { return check; }
    ctrlCheck* setReadOnly(bool readonly)
    {
        this->readonly = readonly;
        return this;
    }
    bool isReadOnly() const { return readonly; }

    bool msgLeftDown(const MouseCoords& mc) override;
    bool msgMouseMove(const MouseCoords& mc) override;

    bool CanFocus() const override { return !readonly && isVisible(); }
    bool Activate() override;
    /// Dieselbe Vorbedingung, die Activate() prueft - siehe ctrlButton::CanActivate.
    bool CanActivate() const override { return !readonly && isVisible() && getParent(); }

protected:
    void drawImpl() override;

private:
    TextureColor tc;
    std::string text;
    const glFont* font;
    bool check;
    bool readonly;
};
