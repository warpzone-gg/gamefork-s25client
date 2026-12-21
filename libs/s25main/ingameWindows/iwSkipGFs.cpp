// Copyright (C) 2005 - 2021 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "iwSkipGFs.h"
#include "Loader.h"
#include "controls/ctrlEdit.h"
#include "desktops/dskWzReplayStart.h"
#include "frontend/ReplayResume.h"
#include "helpers/Range.h"
#include "network/GameClient.h"
#include "gameData/const_gui_ids.h"
#include "s25util/StringConversion.h"
#include "s25util/colors.h"
#include <algorithm>

namespace {
enum
{
    ID_lblToGf,
    ID_edtToGf,
    ID_btToGf,
    ID_lblByGf,
    ID_edtByGf,
    ID_btByGf,
    ID_btPlayOn,                                   // Resume from a replay (ROADMAP 13c)
    ID_btJumpBackStart,                            // One per jump preset, backwards (Warpzone replays)
    ID_btJumpPresetStart = ID_btJumpBackStart + 4, // Must be last, one per jump preset
};
constexpr std::array jumpPresets = {
  100,
  1000,
  5000,
  10000,
};
static_assert(jumpPresets.size() == 4, "ID_btJumpPresetStart leaves room for 4 backward presets");
} // namespace

iwSkipGFs::iwSkipGFs(GameWorldView& gwv)
    : IngameWindow(CGI_SKIPGFS, IngameWindow::posLastOrCenter,
                   Extent(300, (GAMECLIENT.IsWzReplay() ? 145 : 120) + (frontend::CanPlayOnFromReplay() ? 25 : 0)),
                   _("Skip GameFrames"), LOADER.getImageN("resource", 41)),
      gwv(gwv)
{
    constexpr auto lblWidth = 135;
    const auto edtOffset = contentOffset.x + lblWidth;
    constexpr auto spacing = 5;
    constexpr Extent edtSize(100, 20);
    Extent btSize(getIwSize().x - edtOffset - edtSize.x - spacing, edtSize.y);

    DrawPoint curPos(edtOffset, 28);
    ctrlEdit* edit = addEdit(ID_edtToGf, curPos, edtSize, TextureColor::Grey, NormalFont);
    edit->setFocus();
    curPos.x -= spacing;
    addText(ID_lblToGf, curPos + DrawPoint(0, 4), _("to GameFrame:"), COLOR_YELLOW, FontStyle::RIGHT, NormalFont);
    curPos.x += edtSize.x + spacing * 2;
    addTextButton(ID_btToGf, curPos, btSize, TextureColor::Green2, "->|", NormalFont);

    curPos.x = edtOffset;
    curPos.y += edtSize.y + 5;

    addEdit(ID_edtByGf, curPos, edtSize, TextureColor::Grey, NormalFont);
    curPos.x -= spacing;
    addText(ID_lblByGf, curPos + DrawPoint(0, 4), _("by GameFrames:"), COLOR_YELLOW, FontStyle::RIGHT, NormalFont);
    curPos.x += edtSize.x + spacing * 2;
    addTextButton(ID_btByGf, curPos, btSize, TextureColor::Green2, "-->", NormalFont);

    curPos.x = contentOffset.x + spacing;
    curPos.y += edtSize.y + 5;
    const auto availWidth = getIwSize().x - spacing * 2;
    btSize.x = (availWidth - spacing * (jumpPresets.size() - 1)) / jumpPresets.size();
    for(auto i : jumpPresets)
    {
        addTextButton(ID_btJumpPresetStart + i, curPos, btSize, TextureColor::Green2, "+" + std::to_string(i),
                      NormalFont);
        curPos.x += btSize.x + spacing;
    }
    // s25coop (ROADMAP B11b): a Warpzone replay can also go back (it starts over and runs forward)
    if(GAMECLIENT.IsWzReplay())
    {
        curPos.x = contentOffset.x + spacing;
        curPos.y += edtSize.y + 5;
        for(unsigned idx = 0; idx < jumpPresets.size(); ++idx)
        {
            const auto i = jumpPresets[idx];
            addTextButton(ID_btJumpBackStart + idx, curPos, btSize, TextureColor::Red1, "-" + std::to_string(i),
                          NormalFont);
            curPos.x += btSize.x + spacing;
        }
    }
    if(frontend::CanPlayOnFromReplay())
    {
        curPos.x = contentOffset.x + spacing;
        curPos.y += edtSize.y + 5;
        addTextButton(ID_btPlayOn, curPos, Extent(availWidth, edtSize.y), TextureColor::Green1, _("Play on from here"),
                      NormalFont,
                      _("Leaves the replay and starts a new game from this moment: the recorded tribes, new players "
                        "and computer players take the seats, here or online."));
    }
}

void iwSkipGFs::skipGFs(const unsigned edtCtrlId)
{
    int targetGF = s25util::fromStringClassicDef(getCtrl<ctrlEdit>(edtCtrlId)->getText(), 0);
    if(edtCtrlId == ID_edtByGf)
        targetGF += GAMECLIENT.getGFNumber();
    JumpTo(std::max(targetGF, 0));
}

void iwSkipGFs::JumpTo(const unsigned targetGF)
{
    // Back in a Warpzone replay: play it again from the start up to there
    if(targetGF < GAMECLIENT.getGFNumber() && GAMECLIENT.IsWzReplay())
        dskWzReplayStart::Restart(targetGF);
    else
        GAMECLIENT.skipGF(targetGF, gwv);
}

void iwSkipGFs::msgButtonClick(const unsigned ctrlId)
{
    if(ctrlId == ID_btByGf || ctrlId == ID_btToGf)
        skipGFs((ctrlId == ID_btByGf) ? ID_edtByGf : ID_edtToGf);
    else if(ctrlId == ID_btPlayOn)
        frontend::PlayOnFromReplay(); // leaves the game: nothing of this window is touched afterwards
    else if(ctrlId < ID_btJumpPresetStart)
    {
        const unsigned back = jumpPresets.at(ctrlId - ID_btJumpBackStart);
        JumpTo(GAMECLIENT.getGFNumber() > back ? GAMECLIENT.getGFNumber() - back : 0u);
    } else
        JumpTo(GAMECLIENT.getGFNumber() + ctrlId - ID_btJumpPresetStart);
}

void iwSkipGFs::msgEditEnter(const unsigned ctrlId)
{
    skipGFs(ctrlId);
}
