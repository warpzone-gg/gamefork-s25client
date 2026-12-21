// Copyright (C) 2026 s25coop contributors
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "iwChangelog.h"
#include "Loader.h"
#include "controls/ctrlMultiline.h"
#include "ogl/glFont.h"
#include "gameData/const_gui_ids.h"
#include <mygettext/mygettext.h>

iwChangelog::iwChangelog(const std::vector<coop::changelog::Section>& sections)
    : IngameWindow(CGI_CHANGELOG, IngameWindow::posCenter, Extent(560, 400), _("What's new"),
                   LOADER.getImageN("resource", 41))
{
    ctrlMultiline* text =
      addMultiline(0, DrawPoint(10, 20), Extent(getSize().x - 20, 370), TextureColor::Green1, NormalFont);
    const auto shown = sections.empty() ? coop::changelog::loadInstalled() : sections;
    if(shown.empty())
    {
        text->addString(_("The file was not found!"), COLOR_RED, false);
        return;
    }
    // Only what the game's font can draw: no boxes for an emoji in the notes (the launcher shows those).
    const auto hasGlyph = [](char32_t c) { return NormalFont->charExist(c); };
    for(const auto& section : shown)
    {
        text->addString("Version " + section.version, COLOR_YELLOW, false);
        for(const std::string& entry : section.entries)
            text->addString("- " + coop::changelog::withoutMissingGlyphs(entry, hasGlyph), COLOR_WHITE, false);
        text->addString("", COLOR_WHITE, false);
    }
}
