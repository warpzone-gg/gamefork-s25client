// Copyright (C) 2026 s25coop contributors
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "ctrlLobbyPlayerCard.h"
#include "Loader.h"
#include "driver/MouseCoords.h"
#include "helpers/EnumArray.h"
#include "ogl/glFont.h"
#include "gameData/NationConsts.h"
#include "s25util/colors.h"
#include <array>
#include <mygettext/mygettext.h>
#include <utility>

ctrlLobbyPlayerCard::ctrlLobbyPlayerCard(Window* parent, const unsigned id, const DrawPoint pos, const Extent& size,
                                         const glFont* font, LobbyPlayerCardModel model, const bool readOnly)
    : ctrlTextButton(parent, id, pos, size, TextureColor::Green2, "", font, ""), model_(std::move(model)),
      readOnly_(readOnly)
{}

bool ctrlLobbyPlayerCard::msgLeftDown(const MouseCoords& mc)
{
    return (!readOnly_ || activatable_) && ctrlTextButton::msgLeftDown(mc);
}

bool ctrlLobbyPlayerCard::msgLeftUp(const MouseCoords& mc)
{
    if(readOnly_ && !activatable_)
        return false;
    // A click on a row selects it first, so the owner's click handler changes the row the mouse pointed at.
    SelectRowAt(mc);
    return ctrlTextButton::msgLeftUp(mc);
}

bool ctrlLobbyPlayerCard::msgRightUp(const MouseCoords& mc)
{
    if(!onRightClick_ || !SelectRowAt(mc))
        return false;
    onRightClick_();
    return true;
}

bool ctrlLobbyPlayerCard::SelectRowAt(const MouseCoords& mc)
{
    if(readOnly_ || !joined_ || !isMouseOver(mc))
        return false;
    const int y = mc.pos.y - getDrawPos().y - 22;
    if(y < 0 || y >= static_cast<int>(NumRows()) * 16)
        return false;
    model_.SelectRow(static_cast<LobbyPlayerCardModel::Row>(y / 16));
    return true;
}

unsigned ctrlLobbyPlayerCard::NumRows() const
{
    return model_.GetSnapshot().hasProfileRow ? 5u : 4u;
}

void ctrlLobbyPlayerCard::drawContent() const
{
    const auto origin = getDrawPos();
    const auto width = static_cast<unsigned short>(getSize().x - 8u);
    const unsigned short titleWidth = cursorColor_ ? width - 70u : width;
    // Four cards side by side on a 640x480 screen leave too little room for a long title ("Player 2: press A to
    // join", "Player 1: host" in German). A free seat has the whole card for it: the title wraps over its rows.
    // A joined seat needs the rows, so its title steps down to the small font before it would be cut off.
    if(!joined_ && font->getWidth(getText()) > titleWidth)
    {
        const auto lines = font->getWrapInfo(getText(), titleWidth, titleWidth).createSingleStrings(getText());
        // Only as many lines as the card holds; the last one is cut by Draw like a single-line title.
        for(unsigned i = 0; i < lines.size() && 3 + (i + 1) * 16 <= getSize().y; ++i)
            font->draw(origin + DrawPoint(4, 3 + static_cast<int>(i * 16)), lines[i], FontStyle::LEFT, COLOR_YELLOW,
                       titleWidth);
    } else
    {
        const glFont* titleFont = font;
        if(SmallFont && font->getWidth(getText()) > titleWidth)
            titleFont = SmallFont;
        titleFont->draw(origin + DrawPoint(4, 3), getText(), FontStyle::LEFT, COLOR_YELLOW, titleWidth);
    }
    if(cursorColor_)
    {
        font->draw(origin + DrawPoint(getSize().x - 70, 3), _("Cursor"), FontStyle::LEFT, COLOR_WHITE, 48);
        drawRectangle(Rect(origin + DrawPoint(getSize().x - 18, 5), Extent(10, 10)), *cursorColor_);
    }
    if(!joined_)
        return;
    const auto& values = model_.GetSnapshot().values;
    constexpr helpers::EnumArray<const char*, Team> teams = {"-", "?", "1", "2", "3", "4", "1-2", "1-3", "1-4"};
    const std::array labels = {std::string(_("Color")), std::string(_("Race")) + ": " + _(NationNames[values.nation]),
                               std::string(_("Team")) + ": " + teams[values.team],
                               std::string(_("Tribe")) + ": " + (values.sharedTribe ? _("Together") : _("Own")),
                               std::string(_("Profile")) + ": " + model_.GetSnapshot().profileLabel};
    for(unsigned row = 0; row < NumRows(); ++row)
    {
        const DrawPoint pos = origin + DrawPoint(4, 22 + (static_cast<int>(row) * 16));
        const bool selected = !readOnly_ && static_cast<unsigned>(model_.GetRow()) == row;
        if(selected)
            drawRectangle(Rect(pos, Extent(getSize().x - 8u, 16)), 0xFF304860);
        font->draw(pos, labels[row], FontStyle::LEFT,
                   model_.GetSnapshot().lockReasons[row].empty() ? COLOR_WHITE : 0xFFBBBBBB, row == 0 ? 65 : width);
        if(row == 0)
        {
            constexpr unsigned swatchWidth = 6;
            for(unsigned i = 0; i < PLAYER_COLORS.size(); ++i)
            {
                const DrawPoint swatch = pos + DrawPoint(68 + static_cast<int>(i * swatchWidth), 2);
                if(PLAYER_COLORS[i] == values.color)
                    drawRectangle(Rect(swatch - DrawPoint(1, 1), Extent(swatchWidth, 13)), COLOR_WHITE);
                drawRectangle(Rect(swatch, Extent(swatchWidth - 2u, 11)), PLAYER_COLORS[i]);
            }
        }
    }
    const auto& reason = model_.GetLockReason();
    std::string hint = reason;
    if(hint.empty())
        hint = model_.GetRow() == LobbyPlayerCardModel::Row::Profile ? _("D-pad: choose; A: name it") :
                                                                       _("D-pad: edit; B: back");
    font->draw(origin + DrawPoint(4, 24 + static_cast<int>(NumRows()) * 16), hint, FontStyle::LEFT, COLOR_YELLOW,
               width);
}
