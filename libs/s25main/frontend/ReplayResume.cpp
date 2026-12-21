// Copyright (C) 2026 s25coop contributors
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "ReplayResume.h"
#include "GameManager.h"
#include "RttrConfig.h"
#include "desktops/dskHome.h"
#include "files.h"
#include "frontend/MenuRoutes.h"
#include "network/GameClient.h"
#include "warpzone/Accounts.h"
#include "s25util/Log.h"
#include <boost/filesystem.hpp>
#include <algorithm>

namespace frontend {

bool CanPlayOnFromReplay()
{
    return GAMECLIENT.isReplayModeOn() && !GAMECLIENT.IsWzSpectating() && GAMECLIENT.getState() == ClientState::Game
           && GAMECLIENT.IsGameStarted(); // else the save would lack the start (onStart never runs on a load)
}

boost::filesystem::path ReplayResumeSavePath()
{
    // Game time without ':' (not in Windows file names): "12.34" or "1.02.03"
    std::string time = GAMECLIENT.formatGFTime(GAMECLIENT.getGFNumber());
    std::replace(time.begin(), time.end(), ':', '.');
    std::string title = warpzone::accounts::SafeSaveTitle(GAMECLIENT.getMapTitle() + " (replay " + time + ")");
    if(title.empty())
        title = warpzone::accounts::SafeSaveTitle("Replay " + time);
    return RTTRCONFIG.expandPath(s25::folders::save) / (title + ".sav");
}

bool SaveReplayToPlayOn(const boost::filesystem::path& filepath)
{
    if(!CanPlayOnFromReplay())
        return false;
    boost::system::error_code ec;
    boost::filesystem::create_directories(filepath.parent_path(), ec);
    if(!GAMECLIENT.saveToFile(filepath))
    {
        LOG.write("Replay: could not save %1% to play on from it\n") % filepath;
        return false;
    }
    LOG.write("Replay: playing on from GF %1% through %2%\n") % GAMECLIENT.getGFNumber() % filepath;
    return true;
}

bool PlayOnFromReplay()
{
    if(!CanPlayOnFromReplay())
        return false;
    const boost::filesystem::path save = ReplayResumeSavePath();
    if(!SaveReplayToPlayOn(save))
        return false;
    // Only the new menus' Home knows the way to the save's party page
    SetMenuStyle(MenuStyle::FrontEnd);
    dskHome::OpenOnArrival(dskHome::Arrival::Players, false, save);
    GAMEMANAGER.showMenu();
    return true;
}

} // namespace frontend
