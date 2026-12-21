// Copyright (C) 2026 s25coop contributors
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "iwPlayerLeft.h"
#include "Loader.h"
#include "WindowManager.h"
#include "controls/ctrlButton.h"
#include "controls/ctrlMultiline.h"
#include "helpers/format.hpp"
#include "gameData/const_gui_ids.h"
#include "s25util/colors.h"

namespace {
iwPlayerLeft* current = nullptr;
constexpr unsigned width = 380;
} // namespace

iwPlayerLeft::iwPlayerLeft(const std::string& playerNames, std::function<void()> onIdle, std::function<void()> onAI)
    : IngameWindow(CGI_PLAYERLEFT, IngameWindow::posCenter, Extent(width, 202), _("Player left"),
                   LOADER.getImageN("resource", 41), false, CloseBehavior::Custom),
      onIdle_(std::move(onIdle)), onAI_(std::move(onAI))
{
    // It concerns the whole screen, not one seat.
    setOwner(SHARED_WINDOW_OWNER);
    // Above the centre, so a controller-lost notice open at the same time stays visible below it.
    setPos(getPos() - DrawPoint(0, 110), false);
    current = this;
    addMultiline(0, DrawPoint(20, 30), Extent(width - 40, 80), TextureColor::Invisible, NormalFont);
    addTextButton(1, DrawPoint(20, 125), Extent(width - 40, 26), TextureColor::Grey, _("Their tribe waits idle"),
                  NormalFont);
    addTextButton(2, DrawPoint(20, 157), Extent(width - 40, 26), TextureColor::Grey,
                  _("The computer plays for them"), NormalFont);
    SetNames(playerNames);
}

iwPlayerLeft::~iwPlayerLeft()
{
    if(current == this)
        current = nullptr;
}

void iwPlayerLeft::SetNames(const std::string& playerNames)
{
    auto* text = getCtrl<ctrlMultiline>(0);
    text->clear();
    text->addString(
      helpers::format(_("%1% lost the connection. The game is paused until you choose what happens to their tribe."),
                      playerNames),
      COLOR_YELLOW);
}

iwPlayerLeft* iwPlayerLeft::Current()
{
    return current;
}

void iwPlayerLeft::msgButtonClick(const unsigned ctrl_id)
{
    if(ctrl_id == 1 && onIdle_)
        onIdle_();
    else if(ctrl_id == 2 && onAI_)
        onAI_();
    else
        return;
    close();
}
