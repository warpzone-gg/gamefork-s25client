// Copyright (C) 2005 - 2021 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "Game.h"
#include "GameMessage_Chat.h"
#include "GameMessage_GameCommand.h"
#include "NWFInfo.h"
#include "ReplayInfo.h"
#include "ai/AIPlayer.h"
#include "network/GameClient.h"
#include "warpzone/Replays.h"

void GameClient::executeNWF()
{
    // Geschickte Network Commands der Spieler ausführen und ggf. im Replay aufzeichnen

    AsyncChecksum checksum = AsyncChecksum::create(*game);
    const unsigned curGF = getGFNumber();

    for(const NWFPlayerInfo& player : nwfInfo->getPlayerInfos())
    {
        const PlayerGameCommands& currentGCs = player.commands.front();

        // Command im Replay aufzeichnen (wenn nicht gerade eins schon läuft xD)
        // Nur Commands reinschreiben, KEINE PLATZHALTER (nc_count = 0)
        if(!currentGCs.gcs.empty() && replayinfo && replayinfo->replay.isRecording())
        {
            // Set the current checksum as the GF checksum. The checksum from the command is from the last NWF!
            PlayerGameCommands replayCmds(checksum, currentGCs.gcs);
            replayinfo->replay.addGameCommand(curGF, player.id, replayCmds);
        }

        if(wzReplay_)
            wzReplay_->Input(player.id, currentGCs);

        // Das ganze Zeug soll die andere Funktion ausführen
        executeAllGCs(player.id, currentGCs);
    }

    // Send GC message for this NWF
    // First for all potential AIs as we need to combine the AI cmds of a locally controlled
    // player with his own ones
    for(AIPlayer& ai : game->aiPlayers_)
    {
        const std::vector<gc::GameCommandPtr> aiGCs = ai.fetchGameCommands();
        /// Cmds from an AI running on a locally controlled slot get added to that player's gcs
        if(gameCommands_.IsLocalPlayer(static_cast<uint8_t>(ai.getPlayerId())))
            gameCommands_.Append(static_cast<uint8_t>(ai.getPlayerId()), aiGCs);
        else
            mainPlayer.sendMsgAsync(new GameMessage_GameCommand(ai.getPlayerId(), checksum, aiGCs));
        for(auto& msg : ai.getAIInterface().fetchChatMessages())
            mainPlayer.sendMsgAsync(msg.release());
    }
    // Own player: keep the NO_PLAYER_ID placeholder so single player and network multiplayer
    // produce the exact same message as before
    mainPlayer.sendMsgAsync(
      new GameMessage_GameCommand(0xFF, checksum, gameCommands_.Fetch(static_cast<uint8_t>(getPlayerId()))));
    // Additional local players: explicit id, exactly like the AI players above.
    // Exactly one message per registered slot per NWF - empty ones are the required placeholders.
    for(const uint8_t id : gameCommands_.GetPlayerIds())
    {
        if(id == getPlayerId())
            continue;
        mainPlayer.sendMsgAsync(new GameMessage_GameCommand(id, checksum, gameCommands_.Fetch(id)));
    }
}
