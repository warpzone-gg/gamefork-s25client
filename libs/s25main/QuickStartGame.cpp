// Copyright (C) 2005 - 2021 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "QuickStartGame.h"
#include "Loader.h"
#include "MusicPlayer.h"
#include "RttrConfig.h"
#include "Settings.h"
#include "WindowManager.h"
#include "desktops/dskGameLoader.h"
#include "desktops/dskSelectMap.h"
#include "ingameWindows/iwConnecting.h"
#include "ingameWindows/iwMsgbox.h"
#include "ingameWindows/iwMusicPlayer.h"
#include "frontend/MenuRoutes.h"
#include "warpzone/Replays.h"
#include "network/ClientInterface.h"
#include "network/CreateServerInfo.h"
#include "network/GameClient.h"
#include "gameData/ApplicationLoader.h"
#include "s25util/Log.h"
#include "s25util/strAlgos.h"
#include <boost/filesystem.hpp>
#include <cstdint>
#include <vector>

class SwitchOnStart : public ClientInterface
{
public:
    SwitchOnStart() { GAMECLIENT.setInterface(this); }
    ~SwitchOnStart() override { GAMECLIENT.removeInterface(this); }

    void CI_GameLoading(std::shared_ptr<Game> game) override
    {
        WINDOWMANAGER.switchTo(std::make_unique<dskGameLoader>(std::move(game)));
    }
};

std::vector<AI::Info> parseAIOptions(const std::vector<std::string>& aiOptions)
{
    std::vector<AI::Info> aiInfos;

    for(const std::string& aiOption : aiOptions)
    {
        // "aijh" (hard), or with a level: "aijh:easy|medium|hard|strong" (s25coop arena, doc/ai/arena.md)
        const auto aiOptionLower = s25util::toLower(aiOption);
        const auto colon = aiOptionLower.find(':');
        const std::string name = aiOptionLower.substr(0, colon);
        AI::Type type = AI::Type::Dummy;
        if(name == "aijh")
            type = AI::Type::Default;
        else if(name != "dummy")
            throw std::invalid_argument("Invalid AI player name: " + aiOptionLower);

        AI::Level level = AI::Level::Hard;
        if(colon != std::string::npos)
        {
            const std::string levelName = aiOptionLower.substr(colon + 1);
            if(levelName == "easy")
                level = AI::Level::Easy;
            else if(levelName == "medium")
                level = AI::Level::Medium;
            else if(levelName == "hard")
                level = AI::Level::Hard;
            else if(levelName == "strong")
                level = AI::Level::Strong;
            else
                throw std::invalid_argument("Invalid AI level: " + aiOptionLower);
        }
        aiInfos.push_back({type, level});
    }

    return aiInfos;
}

bool quickStartGame(const boost::filesystem::path& mapOrReplayPath, const std::vector<std::string>& ais,
                    const unsigned numLocalPlayers, const bool sharePlayer)
{
    if(!exists(mapOrReplayPath))
    {
        LOG.write(_("Given map or replay (%1%) does not exist!")) % mapOrReplayPath;
        return false;
    }

    ApplicationLoader loader(RTTRCONFIG, LOADER, LOG, SETTINGS.sound.playlist);
    if(!loader.load())
        return false;
    if(loader.getPlaylist())
        MUSICPLAYER.setPlaylist(std::move(*loader.getPlaylist()));
    if(SETTINGS.sound.musicEnabled)
        MUSICPLAYER.play();

    // An AI-battle and a splitscreen game are single-player (i.e. purely local) games.
    const bool isSinglePlayer = !ais.empty() || numLocalPlayers > 1;
    std::vector<AI::Info> aiInfos;
    try
    {
        aiInfos = parseAIOptions(ais);
    } catch(const std::invalid_argument& e)
    {
        LOG.write(e.what());
        return false;
    }

    const CreateServerInfo csi(isSinglePlayer ? ServerType::Local : ServerType::Direct, SETTINGS.server.localPort,
                               _("Unlimited Play"));

    LOG.write(_("Loading game...\n"));
    const std::string extension = s25util::toLower(mapOrReplayPath.extension().string());

    WINDOWMANAGER.switchTo(std::make_unique<dskSelectMap>(csi));

    if((extension == ".sav" && GAMECLIENT.hostGame(csi, {mapOrReplayPath, MapType::Savegame}))
       || ((extension == ".swd" || extension == ".wld")
           && GAMECLIENT.hostGame(csi, {mapOrReplayPath, MapType::OldMap})))
    {
        GAMECLIENT.setAIBattlePlayers(std::move(aiInfos));
        if(numLocalPlayers > 1 && sharePlayer)
            GAMECLIENT.SetSharedLocalViews(numLocalPlayers - 1);
        else if(numLocalPlayers > 1)
        {
            std::vector<uint8_t> additionalLocalPlayers;
            for(unsigned i = 1; i < numLocalPlayers; i++)
                additionalLocalPlayers.push_back(static_cast<uint8_t>(i));
            GAMECLIENT.SetAdditionalLocalPlayers(std::move(additionalLocalPlayers));
        }
        WINDOWMANAGER.showAfterSwitch(std::make_unique<iwConnecting>(csi.type, nullptr));
        return true;
    } else if(extension == warpzone::replays::fileExtension)
    {
        SwitchOnStart switchOnStart;
        if(GAMECLIENT.StartWzReplay(mapOrReplayPath))
            return true;
        // Show why instead of quitting: the launcher started us for this replay
        WINDOWMANAGER.switchTo(frontend::MainMenu());
        WINDOWMANAGER.showAfterSwitch(std::make_unique<iwMsgbox>(_("Error while playing replay!"),
                                                                 GAMECLIENT.GetWzReplayError(), nullptr,
                                                                 MsgboxButton::Ok, MsgboxIcon::ExclamationRed));
        return true;
    } else
    {
        SwitchOnStart switchOnStart;
        return GAMECLIENT.startReplay(mapOrReplayPath);
    }
}
