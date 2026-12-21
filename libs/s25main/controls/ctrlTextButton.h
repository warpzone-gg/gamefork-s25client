// Copyright (C) 2005 - 2021 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "controls/ctrlButton.h"
#include "ctrlBaseText.h"

/// Button mit Text
class ctrlTextButton : public ctrlButton, public ctrlBaseText
{
public:
    ctrlTextButton(Window* parent, unsigned id, const DrawPoint& pos, const Extent& size, TextureColor tc,
                   const std::string& text, const glFont* font, const std::string& tooltip);

    /// Changes width so at most this many chars can be shown
    void resizeForMaxChars(unsigned numChars);
    /// Uses `preferred`, or the first smaller font (normal, small) whose label fits the button's width with
    /// `padding` on each side; the smallest one when none fits. For small screens (640x480) and long translations.
    void FitFont(const glFont* preferred, unsigned padding = 2);

    /// Der Text, mit dem dieser Knopf im Kreismenue steht - WOERTLICH seine Beschriftung.
    /// Keine zweite Zeichenkette: was auf dem Knopf steht, steht im Sektor.
    std::string GetRingLabel() const override { return getText(); }

protected:
    /// Draw actual content (text here)
    void drawContent() const override;
};
