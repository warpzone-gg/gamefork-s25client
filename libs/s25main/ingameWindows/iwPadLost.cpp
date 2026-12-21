// Copyright (C) 2026 s25coop contributors
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "iwPadLost.h"
#include "Loader.h"
#include "WindowManager.h"
#include "controls/ctrlButton.h"
#include "controls/ctrlMultiline.h"
#include "helpers/format.hpp"
#include "gameData/const_gui_ids.h"
#include "s25util/colors.h"

namespace {
iwPadLost* current = nullptr;
constexpr unsigned width = 380;
} // namespace

iwPadLost::iwPadLost(const std::string& playerNames, const bool host, std::function<void()> onContinue,
                     std::function<void()> onAI)
    : IngameWindow(CGI_PADLOST, IngameWindow::posCenter, Extent(width, 202), _("Controller lost"),
                   LOADER.getImageN("resource", 41), false, CloseBehavior::Custom),
      onContinue_(std::move(onContinue)), onAI_(std::move(onAI)), host_(host)
{
    // It concerns the whole screen, not one seat.
    setOwner(SHARED_WINDOW_OWNER);
    current = this;
    addMultiline(0, DrawPoint(20, 30), Extent(width - 40, 80), TextureColor::Invisible, NormalFont);
    addTextButton(1, DrawPoint(20, 125), Extent(width - 40, 26), TextureColor::Grey, _("Continue without it"),
                  NormalFont);
    addTextButton(2, DrawPoint(20, 157), Extent(width - 40, 26), TextureColor::Grey,
                  _("The computer plays for them"), NormalFont);
    SetNames(playerNames);
}

iwPadLost::~iwPadLost()
{
    if(current == this)
        current = nullptr;
}

void iwPadLost::SetNames(const std::string& playerNames, const bool aiPossible)
{
    const bool showAI = aiPossible && onAI_;
    getCtrl<ctrlButton>(2)->setVisible(showAI);
    const unsigned newHeight = showAI ? 202 : 170;
    if(getSize().y != newHeight)
    {
        // Keep it centred where it was.
        const int shift = (static_cast<int>(getSize().y) - static_cast<int>(newHeight)) / 2;
        resize(Extent(width, newHeight));
        setPos(getPos() + DrawPoint(0, shift), false);
    }
    auto* text = getCtrl<ctrlMultiline>(0);
    text->clear();
    text->addString(helpers::format(host_ ? _("The controller of %1% is gone. The game waits: plug it in again, or "
                                              "press a button on another controller to take over.") :
                                            _("The controller of %1% is gone. Plug it in again, or press a button on "
                                              "another controller to take over."),
                                    playerNames),
                    COLOR_YELLOW);
}

iwPadLost* iwPadLost::Current()
{
    return current;
}

void iwPadLost::msgButtonClick(const unsigned ctrl_id)
{
    if(ctrl_id == 1 && onContinue_)
        onContinue_();
    else if(ctrl_id == 2 && onAI_)
        onAI_();
    else
        return;
    close();
}
