// Copyright (C) 2005 - 2026 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "GameClient.h"
#include "world/CoopSlots.h"
#include "CreateServerInfo.h"
#include "EventManager.h"
#include "Game.h"
#include "GameEvent.h"
#include "GameLobby.h"
#include "GameManager.h"
#include "GameMessage_GameCommand.h"
#include "IngameMinimap.h"
#include "GameSetup.h"
#include "JoinPlayerInfo.h"
#include "Loader.h"
#include "NWFInfo.h"
#include "PlayerGameCommands.h"
#include "RTTR_Version.h"
#include "ReplayInfo.h"
#include "RttrConfig.h"
#include "Savegame.h"
#include "SerializedGameData.h"
#include "Settings.h"
#include "ai/AIPlayer.h"
#include "ai/random.h"
#include "drivers/VideoDriverWrapper.h"
#include "factories/AIFactory.h"
#include "files.h"
#include "frontend/MenuShell.h"
#include "frontend/SavePreview.h"
#include "helpers/containerUtils.h"
#include "helpers/format.hpp"
#include "helpers/mathFuncs.h"
#include "lua/LuaInterfaceBase.h"
#include "network/ClientInterface.h"
#include "network/GameMessages.h"
#include "network/GameServer.h"
#include "network/IGameLobbyController.h"
#include "network/LocalPlayerGCFactory.h"
#include "ogl/FontStyle.h"
#include "ogl/glArchivItem_Bitmap.h"
#include "ogl/glFont.h"
#include "random/Random.h"
#include "random/randomIO.h"
#include "Cheats.h"
#include "GameInterface.h"
#include "warpzone/Accounts.h"
#include "warpzone/Achievements.h"
#include "warpzone/Replays.h"
#include "warpzone/WarpzoneBridge.h"
#include "world/GameWorld.h"
#include "world/GameWorldView.h"
#include "world/GameWorldViewer.h"
#include "world/ViewportLayout.h"
#include "gameTypes/RoadBuildState.h"
#include "gameData/GameConsts.h"
#include "gameData/PortraitConsts.h"
#include "libsiedler2/ArchivItem_Map.h"
#include "libsiedler2/ArchivItem_Map_Header.h"
#include "libsiedler2/prototypen.h"
#include "s25util/SocketSet.h"
#include "s25util/StringConversion.h"
#include "s25util/System.h"
#include "s25util/fileFuncs.h"
#include "s25util/strFuncs.h"
#include "s25util/utf8.h"
#include <boost/filesystem.hpp>
#include <chrono>
#include <deque>
#include <helpers/chronoIO.h>
#include <memory>

namespace {
constexpr bool DEBUG_MODE =
#ifndef NDEBUG
  true;
#else
  false;
#endif
void copyFileIfPathDifferent(const boost::filesystem::path& src_path, const boost::filesystem::path& dstPath)
{
    if(src_path != dstPath)
    {
        boost::system::error_code ignoredEc;
        constexpr auto overwriteExisting =
#if BOOST_VERSION >= 107400
          boost::filesystem::copy_options::overwrite_existing;
#else
          boost::filesystem::copy_option::overwrite_if_exists;
#endif
        copy_file(src_path, dstPath, overwriteExisting, ignoredEc);
    }
}
} // namespace

void GameClient::ClientConfig::clear()
{
    server.clear();
    gameName.clear();
    password.clear();
    port = 0;
    isHost = false;
    coopMemberOf = 0xFF;
    autoCoopMember = false;
}

GameClient::GameClient() : skiptogf(0), mainPlayer(0), state(ClientState::Stopped), ci(nullptr), replayMode(false) {}

GameClient::~GameClient()
{
    stop();
}

/**
 *  Verbindet den Client mit einem Server
 *
 *  @param server    Hostname des Zielrechners
 *  @param password  Passwort des Spieles
 *  @param servertyp Servertyp des Spieles (Direct/LAN/usw)
 *  @param host      gibt an ob wir selbst der Host sind
 *
 *  @return true, wenn Client erfolgreich verbunden und gestartet
 */
bool GameClient::connect(const std::string& server, const std::string& password, ServerType servertyp,
                         unsigned short port, bool host, bool use_ipv6, uint8_t coopMemberOf)
{
    // Raeumt u.a. aiBattlePlayers_ und additionalLocalPlayers_ (siehe Ende von Stop()).
    stop();

    RTTR_Assert(aiBattlePlayers_.empty());
    // F5: Ein RTTR_Assert(additionalLocalPlayers_.empty()) stuende hier per Konstruktion immer
    // wahr da, weil Stop() den Vektor gerade geleert hat - also wirkungslos. Deshalb keins.

    // Name und Password kopieren
    clientconfig.server = server;
    clientconfig.password = password;

    clientconfig.servertyp = servertyp;
    clientconfig.port = port;
    clientconfig.isHost = host;
    clientconfig.coopMemberOf = host ? 0xFF : coopMemberOf;
    clientconfig.autoCoopMember = false;

    // Verbinden
    if(!mainPlayer.socket.connect(server, port, use_ipv6, SETTINGS.proxy))
    {
        LOG.write("GameClient::Connect: ERROR: Connect failed!\n");
        if(host)
            GAMESERVER.stop();
        return false;
    }

    state = ClientState::Connect;
    advanceState(ConnectState::Initiated);

    // Es wird kein Replay abgespielt, sondern dies ist ein richtiges Spiel
    replayMode = false;

    return true;
}

bool GameClient::hostGame(const CreateServerInfo& csi, const MapDescription& map)
{
    std::string hostPw = createRandString(20);
    hostedMap_ = map;
    // Copy the map and lua to the played map folders to avoid having to transmit it from the (local) server
    const auto playedMapPath = RTTRCONFIG.expandPath(s25::folders::mapsPlayed) / map.map_path.filename();
    copyFileIfPathDifferent(map.map_path, playedMapPath);
    if(map.lua_path)
    {
        const auto playedMapLuaPath = RTTRCONFIG.expandPath(s25::folders::mapsPlayed) / map.lua_path->filename();
        copyFileIfPathDifferent(*map.lua_path, playedMapLuaPath);
    }
    return GAMESERVER.start(csi, map, hostPw) && connect("localhost", hostPw, csi.type, csi.port, true, csi.ipv6);
}

/**
 *  Hauptschleife des Clients
 */
void GameClient::run()
{
    if(state == ClientState::Stopped)
        return;

    SocketSet set;

    // erstmal auf Daten überprüfen
    set.clear();

    // zum set hinzufügen
    set.add(mainPlayer.socket);
    if(set.select(0, 0) > 0)
    {
        // nachricht empfangen
        if(!mainPlayer.receiveMsgs())
        {
            LOG.write("Receiving Message from server failed\n");
            serverLost();
        }
    }

    // nun auf Fehler prüfen
    set.clear();

    // zum set hinzufügen
    set.add(mainPlayer.socket);

    // auf fehler prüfen
    if(set.select(0, 2) > 0)
    {
        if(set.inSet(mainPlayer.socket))
        {
            // Server ist weg
            LOG.write("Error on socket to server\n");
            serverLost();
        }
    }

    if(state == ClientState::Loaded)
    {
        // All players ready?
        if(nwfInfo->isReady())
            onGameStart();
    } else if(state == ClientState::Game)
        executeGameFrame();

    // maximal 10 Pakete verschicken
    mainPlayer.sendMsgs(10);

    mainPlayer.executeMsgs(*this);
}

/**
 *  Stoppt das Spiel
 */
void GameClient::stop()
{
    if(state == ClientState::Stopped)
        return;

    if(game)
        exitGame();
    else if(state == ClientState::Connect || state == ClientState::Config)
        gameLobby.reset();

    if(isHost())
        GAMESERVER.stop();
    // Leaving the game also leaves (or, as host, closes) its Warpzone room. A failed handshake (wrong password)
    // keeps the room, so the player can try again.
    // A replay has no room of its own: watching one keeps the room the player is in
    if(state != ClientState::Connect && !replayMode)
        warpzone::Bridge::get().Leave();

    framesinfo.clear();
    clientconfig.clear();
    mapinfo.clear();
    coopMembers_.clear();
    coopViews_.clear();
    coopMembersAllowed_ = false;
    coopSwitchPending_ = 0xFF;
    tookOverCoopPlayer_ = false;

    if(replayinfo)
    {
        if(replayinfo->replay.isRecording())
            replayinfo->replay.stopRecording();
        replayinfo->replay.close();
        replayinfo.reset();
    }
    EndWzReplayRecording();
    // B11e2: leaving the watched game leaves its room
    if(IsWzSpectating())
        warpzone::Bridge::get().Leave();
    // Stopped from inside libwarpzone's player (a failed start in the restore callback): it must outlive the call
    if(wzPlaybackBusy_)
        wzPlaybackStopped_ = std::move(wzPlayback_);
    else
        wzPlayback_.reset();
    // A stopped replay no longer has replay metadata for the visibility/settings queries.
    replayMode = false;

    mainPlayer.closeConnection();

    // clear jump target
    skiptogf = 0;

    // Consistency check: No game, no lobby remaining
    RTTR_Assert(!game);
    RTTR_Assert(!gameLobby);

    state = ClientState::Stopped;
    LOG.write("client state changed to stop\n");

    aiBattlePlayers_.clear();
    additionalLocalPlayers_.clear();
    sharedLocalViews_ = 0;
    hostingCampaign_ = false;
}

std::shared_ptr<GameLobby> GameClient::getGameLobby()
{
    RTTR_Assert(state != ClientState::Config || gameLobby);
    return gameLobby;
}

const AIPlayer* GameClient::getAIPlayer(unsigned id) const
{
    if(!game)
        return nullptr;
    return game->getAIPlayer(id);
}

/// Draw the moon as wait cursor. Only with a video driver: the s25coop network test harness runs a client without one
void GameClient::DrawWaitCursor()
{
    if(!VIDEODRIVER.isLoaded())
        return;
    Position moonPos = VIDEODRIVER.getMousePos();
    moonPos.y -= 40;
    LOADER.getImageN("resource", 33)->drawFull(moonPos);
    VIDEODRIVER.swapBuffers();
}

/**
 *  Startet ein Spiel oder Replay.
 *
 *  @param[in] random_init Initialwert des Zufallsgenerators.
 */
void GameClient::startGame(const unsigned random_init)
{
    RTTR_Assert(state == ClientState::Config || (state == ClientState::Stopped && replayMode));

    DrawWaitCursor();

    // Start in pause mode
    framesinfo.isPaused = true;

    // Je nach Geschwindigkeit GF-Länge einstellen
    framesinfo.gf_length = SPEED_GF_LENGTHS[gameLobby->getSettings().speed];
    framesinfo.gfLengthReq = framesinfo.gf_length;

    // The menu's living background has a world of its own; there is only one world at a time (GameObject)
    frontend::MenuShell::StopRunning();

    // Random-Generator initialisieren
    RANDOM.init(random_init);
    AI::getRandomGenerator().seed(random_init);

    if(!isReplayModeOn() && mapinfo.savegame && !mapinfo.savegame->load(mapinfo.filepath, SaveGameDataToLoad::All))
    {
        onError(ClientError::InvalidMap);
        return;
    }

    // If we have a savegame, start at its first GF, else at 0
    unsigned startGF = (mapinfo.type == MapType::Savegame) ? mapinfo.savegame->start_gf : 0;
    // Create the game
    game =
      std::make_shared<Game>(std::move(gameLobby->getSettings()), startGF,
                             std::vector<PlayerInfo>(gameLobby->getPlayers().begin(), gameLobby->getPlayers().end()));
    if(!isReplayModeOn())
    {
        for(unsigned id = 0; id < gameLobby->getNumPlayers(); id++)
        {
            if(gameLobby->getPlayer(id).isUsed())
                nwfInfo->addPlayer(id);
        }
    }
    // Release lobby
    gameLobby.reset();

    state = ClientState::Loading;

    // Lokal gesteuerte Spieler festlegen. Ab hier unveraenderlich bis exitGame().
    // MUSS vor ci->CI_GameLoading stehen: ein ClientInterface darf daraus reentrant
    // gameLoaded() aufrufen, und gameLoaded braucht die Menge bereits (KI-Skip + Priming).
    if(!SetupLocalPlayers())
    {
        // Sichtbarer Abbruch statt stiller Degradierung zum Einzelspieler: onError meldet ueber
        // ClientInterface::CI_Error und ruft Stop(). Der Spielstart bricht hier ab, bevor
        // irgendein Interface das halbfertige Spiel zu sehen bekommt.
        onError(ClientError::LocalPlayerSetup);
        return;
    }

    if(ci)
        ci->CI_GameLoading(game);

    // Get standard settings before they get overwritten.
    // Je Slot aus SEINEM Spielzustand: der "Standard"-Knopf im Fenster eines zusaetzlichen
    // lokalen Spielers muss dessen Werkseinstellungen einsetzen, nicht die des Hauptspielers.
    for(unsigned id = 0; id < getNumPlayers(); ++id)
        getPlayer(id).fillVisualSettings(defaultSettings_[id]);

    try
    {
        setupGameWorld(*game, mapinfo, *this, getReplay());
    } catch(const GameSetupError& error)
    {
        LOG.write("%1%\n") % error.what();
        onError(ClientError::InvalidMap);
        return;
    }

    // Update visual settings
    resetVisualSettings();

    if(!replayMode)
    {
        RTTR_Assert(!replayinfo);
        startReplayRecording(random_init);
        StartWzReplayRecording(random_init);
    }

    // Daten nach dem Schreiben des Replays ggf wieder löschen
    mapinfo.mapData.clear();
}

void GameClient::gameLoaded()
{
    RTTR_Assert(state == ClientState::Loading);

    state = ClientState::Loaded;

    if(replayMode)
        onGameStart();
    else
    {
        // Notify server that we are ready
        if(isHost())
        {
            for(unsigned id = 0; id < getNumPlayers(); id++)
            {
                if(getPlayer(id).ps != PlayerState::AI)
                    continue;
                // Lokal von einem Menschen gesteuerte Slots bekommen keine KI
                if(gameCommands_.IsLocalPlayer(static_cast<uint8_t>(id)))
                    continue;
                game->addAIPlayer(createAIPlayer(id, getPlayer(id).aiInfo));
                sendNothingNC(id);
            }
            if(isAIBattleModeOn())
                toggleHumanAIPlayer(aiBattlePlayers_[getPlayerId()]);

            // Startpaket fuer jeden zusaetzlichen lokalen Spieler. Ohne dieses Paket
            // wird NWFInfo::isReady() fuer den Slot nie wahr und die Partie steht lautlos.
            for(const uint8_t id : gameCommands_.GetPlayerIds())
            {
                if(id != getPlayerId())
                    sendNothingNC(id);
            }
        }
        sendNothingNC();
    }
}

void GameClient::exitGame()
{
    RTTR_Assert(state == ClientState::Game || state == ClientState::Loaded || state == ClientState::Loading);
    EndWzReplayRecording(); // reads the game while it closes the file
    game.reset();
    nwfInfo.reset();
    // Clear remaining commands
    gameCommands_.clear();
    localGCFactories_.clear();
    explicitActingPlayerId_.reset();
    hasExplicitActingPlayer_ = false;
    windowOwnerPlayerId_.reset();
    additionalLocalPlayers_.clear();
    sharedLocalViews_ = 0;
}

unsigned GameClient::getGFNumber() const
{
    return game->em_->getCurrentGF();
}

/**
 *  Ping-Nachricht.
 */
bool GameClient::onGameMessage(const GameMessage_Ping& /*msg*/)
{
    mainPlayer.sendMsgAsync(new GameMessage_Pong());
    return true;
}

/**
 *  Player-ID-Nachricht.
 */
bool GameClient::onGameMessage(const GameMessage_Player_Id& msg)
{
    if(!verifyState(ConnectState::Initiated))
        return true;
    if(IsCoopMember())
    {
        // Whether or not we got a slot, we do not want it: ask to join the player instead
        mainPlayer.sendMsgAsync(new GameMessage_Coop_JoinMember(clientconfig.coopMemberOf));
        return true;
    }
    // haben wir eine ungültige ID erhalten? (aka Server-Voll)
    if(msg.player == GameMessageWithPlayer::NO_PLAYER_ID)
    {
        // s25coop: a full game that takes co-players (a campaign, a save) keeps the connection open for us; join the
        // host's tribe then. If it does not, its refusal follows right after this message and ends in "full".
        if(!clientconfig.isHost)
        {
            clientconfig.coopMemberOf = COOP_LEADER_HOST;
            clientconfig.autoCoopMember = true;
            mainPlayer.sendMsgAsync(new GameMessage_Coop_JoinMember(COOP_LEADER_HOST));
            return true;
        }
        onError(ClientError::ServerFull);
        return true;
    }

    mainPlayer.playerId = msg.player;

    // Server-Typ senden
    mainPlayer.sendMsgAsync(new GameMessage_Server_Type(clientconfig.servertyp, rttr::version::getRevision()));
    advanceState(ConnectState::VerifyServer);
    return true;
}

void GameClient::JoinCoopMember(uint8_t leader)
{
    // 0xFF means "none" here and in the answer
    if(state != ClientState::Config || isHost() || IsCoopMember() || coopSwitchPending_ != 0xFF
       || leader >= gameLobby->getNumPlayers())
        return;
    coopSwitchPending_ = leader;
    mainPlayer.sendMsgAsync(new GameMessage_Coop_JoinMember(leader));
}

bool GameClient::onGameMessage(const GameMessage_Coop_Members& msg)
{
    coopMembersAllowed_ = msg.allowed;
    coopMembers_ = msg.members;
    // A member that left takes its view along
    for(auto it = coopViews_.begin(); it != coopViews_.end();)
        it = IsCoopPartner(it->first) ? std::next(it) : coopViews_.erase(it);
    if(ci)
        ci->CI_CoopMembersChanged();
    return true;
}

bool GameClient::onGameMessage(const GameMessage_Coop_JoinMember& msg)
{
    if(state == ClientState::Config && coopSwitchPending_ != 0xFF)
    {
        // Answer to JoinCoopMember from the lobby: accepted for that leader, or refused (we stay the player we were)
        const uint8_t leader = coopSwitchPending_;
        coopSwitchPending_ = 0xFF;
        if(msg.player == leader)
        {
            clientconfig.coopMemberOf = leader;
            mainPlayer.playerId = leader;
            LOG.write("Client: now playing player %1% as a member\n") % unsigned(leader);
        } else
            LOG.write("Client: the server refused to let us play player %1% as a member\n") % unsigned(leader);
        if(ci)
            ci->CI_CoopMembersChanged();
        return true;
    }
    if(!verifyState(ConnectState::Initiated))
        return true;
    // Asked for the host's player, the answer says which one that is
    const bool anyLeader = clientconfig.coopMemberOf == COOP_LEADER_HOST;
    if(IsCoopMember() && msg.player == GameMessageWithPlayer::NO_PLAYER_ID)
    {
        onError(clientconfig.autoCoopMember ? ClientError::ServerFull : ClientError::CoopRefused);
        return true;
    }
    if(!IsCoopMember() || (msg.player != clientconfig.coopMemberOf && !anyLeader))
    {
        onError(ClientError::ServerFull);
        return true;
    }
    clientconfig.coopMemberOf = msg.player;
    // From now on we act for that player: what we see, what our orders are for
    mainPlayer.playerId = msg.player;
    mainPlayer.sendMsgAsync(new GameMessage_Server_Type(clientconfig.servertyp, rttr::version::getRevision()));
    advanceState(ConnectState::VerifyServer);
    return true;
}

/**
 *  Player-List-Nachricht.
 */
bool GameClient::onGameMessage(const GameMessage_Player_List& msg)
{
    if(state != ClientState::Config && !verifyState(ConnectState::QueryPlayerList))
        return true;
    RTTR_Assert(gameLobby);
    RTTR_Assert(gameLobby->getNumPlayers() == msg.playerInfos.size());
    if(gameLobby->getNumPlayers() != msg.playerInfos.size())
    {
        onError(ClientError::InvalidMessage);
        return true;
    }

    for(unsigned i = 0; i < gameLobby->getNumPlayers(); ++i)
        gameLobby->getPlayer(i) = msg.playerInfos[i];

    if(state == ClientState::Connect)
        advanceState(ConnectState::QuerySettings);
    return true;
}

bool GameClient::onGameMessage(const GameMessage_Player_Name& msg)
{
    if(state != ClientState::Config)
        return true;
    if(msg.player >= gameLobby->getNumPlayers())
        return true;
    gameLobby->getPlayer(msg.player).name = msg.playername;
    if(ci)
        ci->CI_PlayerDataChanged(msg.player);
    return true;
}

bool GameClient::onGameMessage(const GameMessage_Player_Portrait& msg)
{
    if(state != ClientState::Config)
        return true;
    if(msg.player >= gameLobby->getNumPlayers())
        return true;
    if(msg.playerPortraitIndex >= Portraits.size())
        return true;
    gameLobby->getPlayer(msg.player).portraitIndex = msg.playerPortraitIndex;
    if(ci)
        ci->CI_PlayerDataChanged(msg.player);
    return true;
}

///////////////////////////////////////////////////////////////////////////////
/// player joined
/// @param message  Nachricht, welche ausgeführt wird
bool GameClient::onGameMessage(const GameMessage_Player_New& msg)
{
    if(state != ClientState::Config)
        return true;

    if(msg.player >= gameLobby->getNumPlayers())
        return true;

    JoinPlayerInfo& playerInfo = gameLobby->getPlayer(msg.player);

    playerInfo.name = msg.name;
    playerInfo.ps = PlayerState::Occupied;
    playerInfo.ping = 0;

    if(ci)
        ci->CI_NewPlayer(msg.player);
    return true;
}

bool GameClient::onGameMessage(const GameMessage_Player_Ping& msg)
{
    if(state == ClientState::Config)
    {
        if(msg.player >= gameLobby->getNumPlayers())
            return true;
        gameLobby->getPlayer(msg.player).ping = msg.ping;
    } else if(state == ClientState::Loading || state == ClientState::Loaded || state == ClientState::Game)
    {
        if(msg.player >= getNumPlayers())
            return true;
        getPlayer(msg.player).ping = msg.ping;
    } else
    {
        RTTR_Assert(false);
        return true;
    }

    if(ci)
        ci->CI_PingChanged(msg.player, msg.ping);
    return true;
}

/**
 *  Player-Toggle-State-Nachricht.
 */
bool GameClient::onGameMessage(const GameMessage_Player_State& msg)
{
    if(state != ClientState::Config)
        return true;

    if(msg.player >= gameLobby->getNumPlayers())
        return true;

    JoinPlayerInfo& playerInfo = gameLobby->getPlayer(msg.player);
    bool wasUsed = playerInfo.isUsed();
    playerInfo.ps = msg.ps;
    playerInfo.aiInfo = msg.aiInfo;

    if(ci)
    {
        if(playerInfo.isUsed())
            ci->CI_NewPlayer(msg.player);
        else if(wasUsed)
            ci->CI_PlayerLeft(msg.player);
        else
            ci->CI_PlayerDataChanged(msg.player);
    }
    return true;
}

///////////////////////////////////////////////////////////////////////////////
/// nation button gedrückt
/// @param message  Nachricht, welche ausgeführt wird
bool GameClient::onGameMessage(const GameMessage_Player_Nation& msg)
{
    if(state != ClientState::Config)
        return true;

    if(msg.player >= gameLobby->getNumPlayers())
        return true;

    gameLobby->getPlayer(msg.player).nation = msg.nation;

    if(ci)
        ci->CI_PlayerDataChanged(msg.player);
    return true;
}

///////////////////////////////////////////////////////////////////////////////
/// team button gedrückt
/// @param message  Nachricht, welche ausgeführt wird
bool GameClient::onGameMessage(const GameMessage_Player_Team& msg)
{
    if(state != ClientState::Config)
        return true;

    if(msg.player >= gameLobby->getNumPlayers())
        return true;

    gameLobby->getPlayer(msg.player).team = msg.team;

    if(ci)
        ci->CI_PlayerDataChanged(msg.player);
    return true;
}

/// s25coop: a player's start goods changed
bool GameClient::onGameMessage(const GameMessage_Player_StartWares& msg)
{
    if(state != ClientState::Config)
        return true;

    if(msg.player >= gameLobby->getNumPlayers())
        return true;

    gameLobby->getPlayer(msg.player).startWares = msg.startWares;

    if(ci)
        ci->CI_PlayerDataChanged(msg.player);
    return true;
}

///////////////////////////////////////////////////////////////////////////////
/// color button gedrückt
/// @param message  Nachricht, welche ausgeführt wird
bool GameClient::onGameMessage(const GameMessage_Player_Color& msg)
{
    if(state != ClientState::Config)
        return true;

    if(msg.player >= gameLobby->getNumPlayers())
        return true;

    gameLobby->getPlayer(msg.player).color = msg.color;

    if(ci)
        ci->CI_PlayerDataChanged(msg.player);
    return true;
}

/**
 *  Ready-state eines Spielers hat sich geändert.
 *
 *  @param[in] message Nachricht, welche ausgeführt wird
 */
bool GameClient::onGameMessage(const GameMessage_Player_Ready& msg)
{
    if(state != ClientState::Config)
        return true;

    if(msg.player >= gameLobby->getNumPlayers())
        return true;

    gameLobby->getPlayer(msg.player).isReady = msg.ready;

    if(ci)
        ci->CI_ReadyChanged(msg.player, msg.ready);
    return true;
}

///////////////////////////////////////////////////////////////////////////////
/// player gekickt
/// @param message  Nachricht, welche ausgeführt wird
bool GameClient::onGameMessage(const GameMessage_Player_Kicked& msg)
{
    if(state == ClientState::Config)
    {
        if(msg.player >= gameLobby->getNumPlayers())
            return true;
        gameLobby->getPlayer(msg.player).ps = PlayerState::Free;
    } else if(state == ClientState::Loading || state == ClientState::Loaded || state == ClientState::Game)
    {
        // Im Spiel anzeigen, dass der Spieler das Spiel verlassen hat
        GamePlayer& player = getPlayer(msg.player);
        if(player.ps != PlayerState::AI)
        {
            player.ps = PlayerState::AI;
            player.aiInfo = AI::Info(AI::Type::Dummy);
            // Host has to handle it
            if(isHost())
            {
                game->addAIPlayer(createAIPlayer(msg.player, player.aiInfo));
                sendNothingNC(msg.player);
            }
        }
    } else
        return true;

    if(ci)
        ci->CI_PlayerLeft(msg.player);
    return true;
}

bool GameClient::onGameMessage(const GameMessage_Player_Swap& msg)
{
    LOG.writeToFile("<<< NMS_PLAYER_SWAP(%u, %u)\n") % unsigned(msg.player) % unsigned(msg.player2);

    if(state == ClientState::Config)
    {
        if(msg.player >= gameLobby->getNumPlayers() || msg.player2 >= gameLobby->getNumPlayers())
            return true;

        // During preparation just swap the players
        using std::swap;
        swap(gameLobby->getPlayer(msg.player), gameLobby->getPlayer(msg.player2));
        // Some things cannot be changed in savegames
        if(mapinfo.type == MapType::Savegame)
            gameLobby->getPlayer(msg.player).fixSwappedSaveSlot(gameLobby->getPlayer(msg.player2));

        // Evtl. sind wir betroffen?
        if(mainPlayer.playerId == msg.player)
            mainPlayer.playerId = msg.player2;
        else if(mainPlayer.playerId == msg.player2)
            mainPlayer.playerId = msg.player;

        // Die vorkonfigurierten zusaetzlichen lokalen Slots wandern mit, sonst zeigt der
        // beim Start validierte Index nach einem Tausch auf den falschen Slot.
        for(uint8_t& id : additionalLocalPlayers_)
        {
            if(id == msg.player)
                id = msg.player2;
            else if(id == msg.player2)
                id = msg.player;
        }

        if(ci)
            ci->CI_PlayersSwapped(msg.player, msg.player2);
    } else if(state == ClientState::Loading || state == ClientState::Loaded || state == ClientState::Game)
        changePlayerIngame(msg.player, msg.player2);
    else
        return true;
    mainPlayer.sendMsgAsync(new GameMessage_Player_SwapConfirm(msg.player, msg.player2));
    return true;
}

/**
 *  Server-Typ-Nachricht.
 */
bool GameClient::onGameMessage(const GameMessage_Server_TypeOK& msg)
{
    if(!verifyState(ConnectState::VerifyServer))
        return true;

    using StatusCode = GameMessage_Server_TypeOK::StatusCode;
    switch(msg.err_code)
    {
        case StatusCode::Ok: break;

        default:
        case StatusCode::InvalidServerType:
        {
            onError(ClientError::InvalidServerType);
            return true;
        }
        break;

        case StatusCode::WrongVersion:
        {
            LOG.write(_("Version mismatch. Server version: %1%, your version %2%")) % msg.version
              % rttr::version::getRevision();
            onError(ClientError::WrongVersion);
            return true;
        }
        break;
    }

    mainPlayer.sendMsgAsync(new GameMessage_Server_Password(clientconfig.password));

    advanceState(ConnectState::QueryPw);
    return true;
}

/**
 *  Server-Passwort-Nachricht.
 */
bool GameClient::onGameMessage(const GameMessage_Server_Password& msg)
{
    if(!verifyState(ConnectState::QueryPw))
        return true;

    if(msg.password != "true")
    {
        onError(ClientError::WrongPassword);
        return true;
    }

    mainPlayer.sendMsgAsync(new GameMessage_Player_Name(0xFF, SETTINGS.lobby.name));
    mainPlayer.sendMsgAsync(new GameMessage_Player_Portrait(0xFF, SETTINGS.lobby.portraitIndex));
    mainPlayer.sendMsgAsync(new GameMessage_MapRequest(true));

    advanceState(ConnectState::QueryMapInfo);
    return true;
}

/**
 *  Server-Name-Nachricht.
 */
bool GameClient::onGameMessage(const GameMessage_Server_Name& msg)
{
    if(!verifyState(ConnectState::QueryServerName))
        return true;
    clientconfig.gameName = msg.name;

    advanceState(ConnectState::QueryPlayerList);
    return true;
}

/**
 *  Server-Start-Nachricht
 */
bool GameClient::onGameMessage(const GameMessage_Server_Start& msg)
{
    if(state != ClientState::Config)
        return true;

    nwfInfo = std::make_shared<NWFInfo>();
    nwfInfo->init(msg.firstNwf, msg.cmdDelay);
    nwfInfo->setUnboundedCmds(IsCoopMember());
    try
    {
        startGame(msg.random_init);
    } catch(const SerializedGameData::Error& error)
    {
        LOG.write("Error when loading game: %s\n") % error.what();
        stop();
        GAMEMANAGER.showMenu();
    }
    return true;
}

/**
 *  Server-Chat-Nachricht.
 */
bool GameClient::onGameMessage(const GameMessage_Chat& msg)
{
    if(msg.destination == ChatDestination::System)
    {
        systemChat(msg.text, (msg.player < game->world_.getNumPlayers()) ? msg.player : getPlayerId());
        return true;
    }
    if(state == ClientState::Game)
    {
        // Ingame message: Do some checking and logging
        if(msg.player >= game->world_.getNumPlayers())
            return true;

        /// Mit im Replay aufzeichnen
        if(replayinfo && replayinfo->replay.isRecording())
            replayinfo->replay.addChatCommand(getGFNumber(), msg.player, msg.destination, msg.text);

        const GamePlayer& player = game->world_.getPlayer(msg.player);

        // Besiegte dürfen nicht mehr heimlich mit Verbüdeten oder Feinden reden
        if(player.isDefeated() && msg.destination != ChatDestination::All)
            return true;

        const auto isValidRecipient = [&msg, &player](const unsigned playerId) {
            // Always send to self
            if(msg.player == playerId)
                return true;
            switch(msg.destination)
            {
                case ChatDestination::System:
                case ChatDestination::All: return true;
                case ChatDestination::Allies: return player.isAlly(playerId);
                case ChatDestination::Enemies: return !player.isAlly(playerId);
            }
            return true; // LCOV_EXCL_LINE
        };
        for(AIPlayer& ai : game->aiPlayers_)
        {
            if(isValidRecipient(ai.getPlayerId()))
                ai.onChatMessage(msg.player, msg.destination, msg.text);
        }

        if(!isValidRecipient(getPlayerId()))
            return true;
    } else if(state == ClientState::Config)
    {
        // GameLobby message: Just check for valid player
        if(msg.player >= gameLobby->getNumPlayers())
            return true;
    } else
        return true;

    if(ci)
        ci->CI_Chat(msg.player, msg.destination, msg.text);
    return true;
}

/**
 *  Server-Async-Nachricht.
 */
bool GameClient::onGameMessage(const GameMessage_Server_Async& msg)
{
    if(state != ClientState::Game)
        return true;

    // Liste mit Namen und Checksummen erzeugen
    std::stringstream checksumList;
    for(unsigned i = 0; i < msg.checksums.size(); ++i)
    {
        checksumList << getPlayer(i).name << ": " << msg.checksums[i];
        if(i + 1 < msg.checksums.size())
            checksumList << ", ";
    }

    // Fehler ausgeben (Konsole)!
    LOG.write(_("The Game is not in sync. Checksums of some players don't match."));
    LOG.write("\n%1%\n") % checksumList.str();

    // Messenger im Game
    if(ci)
        ci->CI_Async(checksumList.str());

    std::string fileName = s25util::Time::formatTime("async_%Y-%m-%d_%H-%i-%s");
    fileName += "_" + s25util::toStringClassic(getPlayerId()) + "_";
    fileName += getPlayer(getPlayerId()).name;

    const bfs::path filePathSave = RTTRCONFIG.expandPath(s25::folders::save) / makePortableFileName(fileName + ".sav");
    const bfs::path filePathLog =
      RTTRCONFIG.expandPath(s25::folders::logs) / makePortableFileName(fileName + "Player.log");
    saveRandomLog(filePathLog, RANDOM.getAsyncLog());
    saveToFile(filePathSave);
    LOG.write(_("Async log saved at %1%,\ngame saved at %2%\n")) % filePathLog % filePathSave;
    return true;
}

/**
 *  Server-Countdown-Nachricht.
 */
bool GameClient::onGameMessage(const GameMessage_Countdown& msg)
{
    if(state != ClientState::Config)
        return true;
    if(ci)
        ci->CI_Countdown(msg.countdown);
    return true;
}

/**
 *  Server-Cancel-Countdown-Nachricht.
 */
bool GameClient::onGameMessage(const GameMessage_CancelCountdown& msg)
{
    if(state != ClientState::Config)
        return true;
    if(ci)
        ci->CI_CancelCountdown(msg.error);
    return true;
}

/**
 *  verarbeitet die MapInfo-Nachricht, in der die gepackte Größe,
 *  die normale Größe und Teilanzahl der Karte übertragen wird.
 *
 *  @param message Nachricht, welche ausgeführt wird
 */
bool GameClient::onGameMessage(const GameMessage_Map_Info& msg)
{
    if(!verifyState(ConnectState::QueryMapInfo))
        return true;

    // For local savegame loads the filename comes from our own server and is already a valid
    // filesystem name — sanitizing it (spaces -> underscores) would create a renamed duplicate
    // alongside the original save file.
    const std::string portFilename = (clientconfig.servertyp == ServerType::Local && msg.mt == MapType::Savegame) ?
                                       msg.filename :
                                       makePortableFileName(msg.filename);
    if(portFilename.empty())
    {
        LOG.write("Invalid filename received!\n");
        onError(ClientError::InvalidMap);
        return true;
    }
    if(!MapInfo::verifySize(msg.mapLen, msg.luaLen, msg.mapCompressedLen, msg.luaCompressedLen))
    {
        onError(ClientError::InvalidMap);
        return true;
    }
    const auto targetPath =
      RTTRCONFIG.expandPath((msg.mt == MapType::Savegame) ? s25::folders::save : s25::folders::mapsPlayed);
    bfs::create_directories(targetPath);
    mapinfo.filepath = targetPath / portFilename;
    mapinfo.type = msg.mt;

    // lua script file path
    if(msg.luaLen > 0)
        mapinfo.luaFilepath = bfs::path(mapinfo.filepath).replace_extension("lua");
    else
        mapinfo.luaFilepath.clear();

    // We have the map locally already, so prepare and ask if this is the same as the one on the server
    if(bfs::exists(mapinfo.filepath) && (mapinfo.luaFilepath.empty() || bfs::exists(mapinfo.luaFilepath))
       && createLobby())
    {
        mapinfo.mapData.compressFromFile(mapinfo.filepath, &mapinfo.mapChecksum);
        if(mapinfo.mapData.data.size() == msg.mapCompressedLen && mapinfo.mapData.uncompressedLength == msg.mapLen)
        {
            bool ok = true;
            if(!mapinfo.luaFilepath.empty())
            {
                mapinfo.luaData.compressFromFile(mapinfo.luaFilepath, &mapinfo.luaChecksum);
                ok = (mapinfo.luaData.data.size() == msg.luaCompressedLen
                      && mapinfo.luaData.uncompressedLength == msg.luaLen);
            }

            if(ok)
            {
                mainPlayer.sendMsgAsync(new GameMessage_Map_Checksum(mapinfo.mapChecksum, mapinfo.luaChecksum));
                advanceState(ConnectState::VerifyMap);
                return true;
            }
        }
        gameLobby.reset();
    }
    mapinfo.mapData.uncompressedLength = msg.mapLen;
    mapinfo.luaData.uncompressedLength = msg.luaLen;
    mapinfo.mapData.data.resize(msg.mapCompressedLen);
    mapinfo.luaData.data.resize(msg.luaCompressedLen);
    mainPlayer.sendMsgAsync(new GameMessage_MapRequest(false));
    advanceState(ConnectState::ReceiveMap);
    return true;
}

///////////////////////////////////////////////////////////////////////////////
/// Kartendaten
/// @param message  Nachricht, welche ausgeführt wird
bool GameClient::onGameMessage(const GameMessage_Map_Data& msg)
{
    if(!verifyState(ConnectState::ReceiveMap))
        return true;

    LOG.writeToFile("<<< NMS_MAP_DATA(%u)\n") % msg.data.size();
    std::vector<char>& targetData = (msg.isMapData) ? mapinfo.mapData.data : mapinfo.luaData.data;
    if(msg.data.size() > targetData.size() || msg.offset > targetData.size() - msg.data.size())
    {
        onError(ClientError::MapTransmission);
        return true;
    }
    std::copy(msg.data.begin(), msg.data.end(), targetData.begin() + msg.offset);

    uint32_t totalSize = mapinfo.mapData.data.size();
    uint32_t receivedSize = msg.offset + msg.data.size();
    if(!mapinfo.luaFilepath.empty())
    {
        totalSize += mapinfo.luaData.data.size();
        // Assumes lua data comes after the map data
        if(!msg.isMapData)
            receivedSize += mapinfo.mapData.data.size();
    }
    if(ci)
        ci->CI_MapPartReceived(receivedSize, totalSize);

    if(receivedSize == totalSize)
    {
        if(!mapinfo.mapData.decompressToFile(mapinfo.filepath, &mapinfo.mapChecksum))
        {
            onError(ClientError::MapTransmission);
            return true;
        }
        if(!mapinfo.luaFilepath.empty() && !mapinfo.luaData.decompressToFile(mapinfo.luaFilepath, &mapinfo.luaChecksum))
        {
            onError(ClientError::MapTransmission);
            return true;
        }
        RTTR_Assert(!mapinfo.luaFilepath.empty() || mapinfo.luaChecksum == 0);

        if(!createLobby())
        {
            onError(ClientError::MapTransmission);
            return true;
        }

        mainPlayer.sendMsgAsync(new GameMessage_Map_Checksum(mapinfo.mapChecksum, mapinfo.luaChecksum));
        advanceState(ConnectState::VerifyMap);
    }
    return true;
}

bool GameClient::onGameMessage(const GameMessage_SkipToGF& msg)
{
    skiptogf = msg.targetGF;
    LOG.write("Jumping from GF %1% to GF %2%\n") % getGFNumber() % skiptogf;
    return true;
}

void GameClient::onError(ClientError error)
{
    if(ci)
        ci->CI_Error(error);
    stop();
}

void GameClient::advanceState(ConnectState newState)
{
    connectState = newState;
    if(ci)
        ci->CI_NextConnectState(connectState);
}

bool GameClient::verifyState(ConnectState expectedState)
{
    if(state != ClientState::Connect || connectState != expectedState)
    {
        onError(ClientError::InvalidMessage);
        return false;
    }
    return true;
}

bool GameClient::createLobby()
{
    RTTR_Assert(!gameLobby);

    unsigned numPlayers;
    coopTribeSlots_.clear();

    switch(mapinfo.type)
    {
        case MapType::OldMap:
        {
            libsiedler2::Archiv map;

            // Karteninformationen laden
            if(libsiedler2::loader::loadMAP(mapinfo.filepath, map, true) != 0)
            {
                LOG.write("GameClient::OnMapData: ERROR: Map %1%, couldn't load header!\n") % mapinfo.filepath;
                return false;
            }

            const libsiedler2::ArchivItem_Map_Header& header =
              checkedCast<const libsiedler2::ArchivItem_Map*>(map.get(0))->getHeader();
            numPlayers = coop::NumPlayersWithExtras(header.getNumPlayers(), mapinfo.luaFilepath);
            coopTribeSlots_ = coop::TribeSlots(header.getNumPlayers(), mapinfo.luaFilepath);
            mapinfo.title = s25util::ansiToUTF8(header.getName());
        }
        break;
        case MapType::Savegame:
            mapinfo.savegame = std::make_unique<Savegame>();
            if(!mapinfo.savegame->load(mapinfo.filepath, SaveGameDataToLoad::HeaderAndSettings))
                return false;

            numPlayers = mapinfo.savegame->getNumPlayers();
            mapinfo.title = mapinfo.savegame->getMapName();
            break;
        default: return false;
    }

    if(getPlayerId() >= numPlayers)
        return false;

    gameLobby = std::make_shared<GameLobby>(mapinfo.type == MapType::Savegame, isHost(), numPlayers);
    return true;
}

///////////////////////////////////////////////////////////////////////////////
/// map-checksum
/// @param message  Nachricht, welche ausgeführt wird
bool GameClient::onGameMessage(const GameMessage_Map_ChecksumOK& msg)
{
    if(!verifyState(ConnectState::VerifyMap))
        return true;
    LOG.writeToFile("<<< NMS_MAP_CHECKSUM(%d)\n") % (msg.correct ? 1 : 0);

    if(msg.correct)
        advanceState(ConnectState::QueryServerName);
    else
    {
        gameLobby.reset();
        if(msg.retryAllowed)
        {
            mainPlayer.sendMsgAsync(new GameMessage_MapRequest(false));
            advanceState(ConnectState::ReceiveMap);
        } else
            onError(ClientError::MapTransmission);
    }
    return true;
}

///////////////////////////////////////////////////////////////////////////////
/// server typ
/// @param message  Nachricht, welche ausgeführt wird
bool GameClient::onGameMessage(const GameMessage_GGSChange& msg)
{
    if(state != ClientState::Config && !verifyState(ConnectState::QuerySettings))
        return true;
    LOG.writeToFile("<<< NMS_GGS_CHANGE\n");

    gameLobby->getSettings() = msg.ggs;

    if(state == ClientState::Connect)
    {
        state = ClientState::Config;
        advanceState(ConnectState::Finished);
    } else if(ci)
        ci->CI_GGSChanged(msg.ggs);
    return true;
}

bool GameClient::onGameMessage(const GameMessage_RemoveLua&)
{
    if(state != ClientState::Connect && state != ClientState::Config)
        return true;
    mapinfo.luaFilepath.clear();
    mapinfo.luaData.clear();
    mapinfo.luaChecksum = 0;
    return true;
}

///////////////////////////////////////////////////////////////////////////////
/// NFC Antwort vom Server
/// @param message  Nachricht, welche ausgeführt wird
bool GameClient::onGameMessage(const GameMessage_GameCommand& msg)
{
    if(nwfInfo)
    {
        if(!nwfInfo->addPlayerCmds(msg.player, msg.cmds))
        {
            LOG.write("Could not add gamecommands for player %1%. He might be cheating!\n") % unsigned(msg.player);
            RTTR_Assert(false);
        }
    }
    return true;
}

void GameClient::increaseSpeed(const bool wraparound)
{
    const auto curSpeed = framesinfo.gfLengthReq;
    // Note: Higher speed = lower gf_length value
    // Go from debug speed directly back to min speed, else in fixed steps
    static_assert(MIN_SPEED_DEBUG > MIN_SPEED);
    if(framesinfo.gfLengthReq > MIN_SPEED)
        setNewSpeed(MIN_SPEED); // NOLINT(bugprone-branch-clone)
    else
        setNewSpeed((framesinfo.gfLengthReq - 1ms) / SPEED_STEP * SPEED_STEP);
    // If unchanged we capped at max speed, so wrap around if requested
    if(wraparound && framesinfo.gfLengthReq == curSpeed)
        setNewSpeed(MIN_SPEED);
}

void GameClient::decreaseSpeed()
{
    if((DEBUG_MODE || replayMode) && framesinfo.gfLengthReq >= MIN_SPEED)
        setNewSpeed(MIN_SPEED_DEBUG);
    else
        setNewSpeed(framesinfo.gfLengthReq / SPEED_STEP * SPEED_STEP + SPEED_STEP);
}

void GameClient::setNewSpeed(std::chrono::milliseconds gfLength)
{
    static_assert(MIN_SPEED >= SPEED_GF_LENGTHS[GameSpeed::VeryFast], "Not all speeds reachable");
    static_assert(MAX_SPEED <= SPEED_GF_LENGTHS[GameSpeed::VerySlow], "Not all speeds reachable");
    const auto minSpeed = (replayMode || DEBUG_MODE) ? MIN_SPEED_DEBUG : MIN_SPEED;
    const auto maxSpeed = (replayMode || DEBUG_MODE) ? MAX_SPEED_DEBUG : MAX_SPEED;
    const auto oldSpeed = framesinfo.gfLengthReq;
    framesinfo.gfLengthReq = helpers::clamp<decltype(gfLength)>(gfLength, maxSpeed, minSpeed);
    if(replayMode)
        framesinfo.gf_length = framesinfo.gfLengthReq;
    else if(framesinfo.gfLengthReq != oldSpeed)
        mainPlayer.sendMsgAsync(new GameMessage_Speed(framesinfo.gfLengthReq));
}

///////////////////////////////////////////////////////////////////////////////
/// NFC Done vom Server
/// @param message  Nachricht, welche ausgeführt wird
bool GameClient::onGameMessage(const GameMessage_Server_NWFDone& msg)
{
    if(!nwfInfo)
        return true;

    if(!nwfInfo->addServerInfo(NWFServerInfo(msg.gf, std::chrono::milliseconds(msg.gf_length), msg.nextNWF)))
    {
        RTTR_Assert(false);
        LOG.write("Failed to add server info. Invalid server?\n");
    }

    return true;
}

bool GameClient::onGameMessage(const GameMessage_Pause& msg)
{
    // Ignore recorded pause messages in replay mode
    if(state != ClientState::Game || replayMode)
        return true;
    if(framesinfo.isPaused == msg.paused)
        return true;
    framesinfo.isPaused = msg.paused;

    LOG.writeToFile("<<< NMS_NFC_PAUSE(%1%)\n") % msg.paused;

    if(msg.paused)
        ci->CI_GamePaused();
    else
        ci->CI_GameResumed();
    return true;
}

/**
 *  NFC GetAsyncLog von Server
 *
 *  @param[in] message Nachricht, welche ausgeführt wird
 */
bool GameClient::onGameMessage(const GameMessage_GetAsyncLog& /*msg*/)
{
    if(state != ClientState::Game)
        return true;
    std::string systemInfo = System::getCompilerName() + " @ " + System::getOSName();
    mainPlayer.sendMsgAsync(new GameMessage_AsyncLog(systemInfo));

    // AsyncLog an den Server senden

    std::vector<RandomEntry> async_log = RANDOM.getAsyncLog();

    // stückeln...
    std::vector<RandomEntry> part;
    for(auto& it : async_log)
    {
        part.push_back(it);

        if(part.size() == 10)
        {
            mainPlayer.sendMsgAsync(new GameMessage_AsyncLog(part, false));
            part.clear();
        }
    }

    mainPlayer.sendMsgAsync(new GameMessage_AsyncLog(part, true));
    return true;
}

///////////////////////////////////////////////////////////////////////////////
/// testet ob ein Netwerkframe abgelaufen ist und führt dann ggf die Befehle aus
void GameClient::executeGameFrame()
{
    if(framesinfo.isPaused)
        return; // Pause

    FramesInfo::UsedClock::time_point currentTime = FramesInfo::UsedClock::now();

    if(framesinfo.forcePauseLen.count())
    {
        if(currentTime - framesinfo.forcePauseStart > framesinfo.forcePauseLen)
            framesinfo.forcePauseLen = framesinfo.forcePauseLen.zero();
        else
            return; // Pause
    }

    const unsigned curGF = getGFNumber();
    // A member (s25coop) that fell behind the players plays as fast as it can until it caught up: nobody waits for it
    const bool isCatchingUp = !replayMode && (IsCoopMember() || tookOverCoopPlayer_)
                              && nwfInfo->getNumPendingNWFs() > nwfInfo->getCmdDelay();
    const bool isSkipping = skiptogf > curGF || isCatchingUp;
    // Is it time for the next GF? If we are skipping, it is always time for the next GF
    if(isSkipping || (currentTime - framesinfo.lastTime) >= framesinfo.gf_length)
    {
        try
        {
            if(isSkipping)
            {
                // We are always in realtime
                framesinfo.lastTime = currentTime;
            } else
            {
                // Advance simulation time (lastTime) by 1 GF
                framesinfo.lastTime += framesinfo.gf_length;
            }
            if(replayMode)
            {
                // In replay mode we have all commands in the file -> Execute them
                executeGameFrameReplay();
            } else
            {
                RTTR_Assert(curGF <= nwfInfo->getNextNWF());
                bool isNWF = (curGF == nwfInfo->getNextNWF());
                // Is it time for a NWF, handle that first
                if(isNWF)
                {
                    // If a player is lagging (we did not got his commands) "pause" the game by skipping the rest of
                    // this function
                    // -> Don't execute GF, don't autosave etc.
                    if(!nwfInfo->isReady())
                    {
                        // If a player is a few GFs behind, he will never catch up and always lag
                        // Hence, pause up to 4 GFs randomly before trying again to execute this NWF
                        // Do not reset frameTime or lastTime as this will mess up interpolation for drawing
                        framesinfo.forcePauseStart = currentTime;
                        framesinfo.forcePauseLen = (framesinfo.gf_length * 4 * rand()) / RAND_MAX;
                        return;
                    }

                    RTTR_Assert(nwfInfo->getServerInfo().gf == curGF);

                    BeginWzReplayTick();
                    executeNWF();

                    const auto oldGFLen = framesinfo.gf_length;
                    nwfInfo->execute(framesinfo);
                    if(oldGFLen != framesinfo.gf_length)
                    {
                        LOG.write("Client: Speed changed at %1% from %2% to %3% (NWF: %4%)\n") % curGF
                          % helpers::withUnit(oldGFLen) % helpers::withUnit(framesinfo.gf_length)
                          % framesinfo.nwf_length;
                    }
                }

                BeginWzReplayTick();
                nextGF(isNWF);
                if(wzReplay_)
                    wzReplay_->EndTick(*game);
                RTTR_Assert(curGF <= nwfInfo->getNextNWF());
                handleAutosave();

                // GF-Ende im Replay aktualisieren
                if(replayinfo && replayinfo->replay.isRecording())
                    replayinfo->replay.updateLastGF(curGF);
            }

        } catch(const LuaExecutionError& e)
        {
            systemChat((boost::format(_("Error during execution of lua script: %1%\nGame stopped!")) % e.what()).str());
            onError(ClientError::InvalidMap);
        }
        if(skiptogf == getGFNumber())
            skiptogf = 0;
    }
    framesinfo.frameTime =
      std::chrono::duration_cast<decltype(framesinfo.frameTime)>(currentTime - framesinfo.lastTime);
    // Check remaining time until next GF
    if(framesinfo.frameTime >= framesinfo.gf_length)
    {
        // This can happen, if we don't call this method in intervals less than gf_length or gf_length has changed
        // TODO: Run multiple GFs per call.
        // For now just make sure it is less than gf_length by skipping some simulation time,
        // until we are only a bit less than 1 GF behind
        // However we allow the simulation to lack behind for a few frames, so if there was a single spike we can still
        // catch up in the next visual frames
        using DurationType = decltype(framesinfo.gf_length);
        constexpr auto maxLackFrames = 5;

        RTTR_Assert(framesinfo.gf_length > DurationType::zero());
        const auto maxFrameTime = framesinfo.gf_length - DurationType(1);

        if(framesinfo.frameTime > maxLackFrames * framesinfo.gf_length)
            framesinfo.lastTime += framesinfo.frameTime - maxFrameTime; // Skip simulation time until caught up
        framesinfo.frameTime = maxFrameTime;
    }
    // This is assumed by drawing code for interpolation
    RTTR_Assert(framesinfo.frameTime < framesinfo.gf_length);
}

void GameClient::handleAutosave()
{
    // If inactive or during replay -> no autosave
    if(!SETTINGS.interface.autosaveInterval || replayMode)
        return;

    // Alle .... GF
    if(getGFNumber() % SETTINGS.interface.autosaveInterval == 0)
    {
        std::string filename;
        if(mapinfo.title.empty())
            filename = std::string(_("Auto-Save")) + ".sav";
        else
            filename = mapinfo.title + " (" + _("Auto-Save") + ").sav";

        saveToFile(RTTRCONFIG.expandPath(s25::folders::save) / filename);
    }
}

/// Führt notwendige Dinge für nächsten GF aus
void GameClient::nextGF(bool wasNWF)
{
    for(AIPlayer& ai : game->aiPlayers_)
        ai.runGF(getGFNumber(), wasNWF);
    game->runGF();
}

void GameClient::executeAllGCs(uint8_t playerId, const PlayerGameCommands& gcs)
{
    for(const gc::GameCommandPtr& gc : gcs.gcs)
        gc->execute(game->world_, playerId);
}

void GameClient::sendNothingNC(uint8_t player)
{
    mainPlayer.sendMsgAsync(
      new GameMessage_GameCommand(player, AsyncChecksum::create(*game), std::vector<gc::GameCommandPtr>()));
}

void GameClient::writePlayerInfo(SavedFile& file)
{
    RTTR_Assert(state == ClientState::Loading || state == ClientState::Loaded || state == ClientState::Game);
    // Spielerdaten
    for(unsigned i = 0; i < getNumPlayers(); ++i)
        file.addPlayer(getPlayer(i));
}

void GameClient::onGameStart()
{
    if(state == ClientState::Loaded)
    {
        GAMEMANAGER.resetAverageGFPS();
        framesinfo.lastTime = FramesInfo::UsedClock::now();
        state = ClientState::Game;
        if(ci)
            ci->CI_GameStarted();
    } else if(state == ClientState::Game && !game->isStarted())
    {
        framesinfo.isPaused = replayMode && !IsWzSpectating(); // a watched game runs on live (B11e2)
        game->start(!!mapinfo.savegame);
    }
}

void GameClient::startReplayRecording(const unsigned random_init)
{
    replayinfo = std::make_unique<ReplayInfo>();
    replayinfo->filename = s25util::Time::formatTime("%Y-%m-%d_%H-%i-%s") + ".rpl";

    writePlayerInfo(replayinfo->replay);
    replayinfo->replay.ggs = game->ggs_;

    if(!replayinfo->replay.startRecording(RTTRCONFIG.expandPath(s25::folders::replays) / replayinfo->filename, mapinfo,
                                          random_init))
    {
        LOG.write(_("Replayfile couldn't be opened. No replay will be recorded\n"));
        replayinfo.reset();
    }
}

void GameClient::BeginWzReplayTick()
{
    if(!wzReplay_)
        return;
    // Cheats change the world outside the commands: the replay ends where they were switched on
    GameInterface* gi = game->world_.getGameInterface();
    if(gi && gi->GI_GetCheats().isCheatModeOn())
    {
        LOG.write("Warpzone replay: cheats on, recording ends at GF %1%\n") % getGFNumber();
        EndWzReplayRecording();
        return;
    }
    wzReplay_->BeginTick(*game);
}

void GameClient::EndWzReplayRecording()
{
    if(!wzReplay_)
        return;
    const boost::filesystem::path path = wzReplay_->getPath();
    if(wzReplay_->GetStream())
        warpzone::Bridge::get().SetSpectatorStream(nullptr);
    const uint64_t ticks = wzReplay_->Finish();
    wzReplay_.reset();
    // Short games (a misclick, a test start) stay on this machine
    if(ticks >= warpzone::accounts::minUploadTicks)
        warpzone::accounts::QueueReplayUpload(path);
}

void GameClient::StartWzReplayRecording(const unsigned random_init)
{
    if(wzReplay_ && wzReplay_->GetStream())
        warpzone::Bridge::get().SetSpectatorStream(nullptr);
    wzReplay_.reset();
    // A game loaded from a save would need the save as its first keyframe, and that holds the original map: only
    // games started from a map are recorded (the viewer takes the map from its own installation)
    if(mapinfo.savegame || mapinfo.type != MapType::OldMap || mapinfo.filepath.empty())
        return;
    warpzone::replays::StartState start;
    start.mapId = warpzone::replays::FileId(mapinfo.filepath);
    start.mapChecksum = warpzone::replays::ChecksumOf(mapinfo.filepath);
    if(!mapinfo.luaFilepath.empty())
    {
        start.luaId = warpzone::replays::FileId(mapinfo.luaFilepath);
        start.luaChecksum = warpzone::replays::ChecksumOf(mapinfo.luaFilepath);
    }
    start.seed = random_init;
    start.ggs = game->ggs_;
    // Who plays here, by server account (B11c: an upload needs the uploader among the participants): the party
    // page's seats, else the save account on our tribe; the save account (= the uploader) always
    auto seatAccounts = warpzone::achievements::SeatAccounts();
    const std::string uploader = warpzone::accounts::SaveAccount().empty() ? std::string("primary") :
                                                                               warpzone::accounts::SaveAccount();
    if(std::none_of(seatAccounts.begin(), seatAccounts.end(), [&](const auto& s) { return s.second == uploader; }))
        seatAccounts.emplace_back(getPlayerId(), uploader);
    std::vector<warpzone::replays::Recorder::Seat> seats;
    for(unsigned i = 0; i < getNumPlayers(); ++i)
    {
        const GamePlayer& player = getPlayer(i);
        start.players.push_back(player);
        if(!player.isUsed())
            continue;
        warpzone::replays::Recorder::Seat seat{i, player.ps == PlayerState::AI,
                                               player.ps == PlayerState::AI ? "" : player.name};
        for(const auto& [playerId, local] : seatAccounts)
        {
            if(playerId != i)
                continue;
            const auto serverId = warpzone::accounts::ServerAccountId(local);
            if(serverId && std::find(seat.accounts.begin(), seat.accounts.end(), *serverId) == seat.accounts.end())
                seat.accounts.push_back(*serverId);
        }
        seats.push_back(std::move(seat));
    }
    const std::string stem = replayinfo ? boost::filesystem::path(replayinfo->filename).stem().string() :
                                          s25util::Time::formatTime("%Y-%m-%d_%H-%i-%s");
    // B11e: the machine that hosts the Warpzone room streams its recording to the room's spectators
    const bool stream = warpzone::Bridge::get().GetStatus().state == warpzone::State::Hosting;
    wzReplay_ = warpzone::replays::Recorder::start(RTTRCONFIG.expandPath(s25::folders::replays) / (stem + ".wzreplay"),
                                                   *game, std::move(start), seats, stream);
    if(wzReplay_ && stream)
        warpzone::Bridge::get().SetSpectatorStream(wzReplay_->GetStream());
}

bool GameClient::startReplay(const boost::filesystem::path& path)
{
    RTTR_Assert(state == ClientState::Stopped);
    mapinfo.clear();
    replayinfo = std::make_unique<ReplayInfo>();

    if(!replayinfo->replay.loadHeader(path) || !replayinfo->replay.loadGameData(mapinfo)) //-V807
    {
        LOG.write(_("Invalid Replay %1%! Reason: %2%\n")) % path
          % (replayinfo->replay.getLastErrorMsg().empty() ? _("Unknown") : replayinfo->replay.getLastErrorMsg());
        onError(ClientError::InvalidMap);
        replayinfo.reset();
        return false;
    }
    replayinfo->filename = path.filename();
    // s25coop: the loading screen and a save made from the replay (ROADMAP 13c) name the map
    mapinfo.title = replayinfo->replay.getMapName();

    gameLobby = std::make_shared<GameLobby>(true, true, replayinfo->replay.getNumPlayers());

    for(unsigned i = 0; i < replayinfo->replay.getNumPlayers(); ++i)
        gameLobby->getPlayer(i) = JoinPlayerInfo(replayinfo->replay.getPlayer(i));

    bool playerFound = false;
    // Find a player to spectate from
    // First find a human player
    for(unsigned char i = 0; i < gameLobby->getNumPlayers(); ++i)
    {
        if(gameLobby->getPlayer(i).ps == PlayerState::Occupied)
        {
            mainPlayer.playerId = i;
            playerFound = true;
            break;
        }
    }
    if(!playerFound)
    {
        // If no human found, take the first AI
        for(unsigned char i = 0; i < gameLobby->getNumPlayers(); ++i)
        {
            if(gameLobby->getPlayer(i).ps == PlayerState::AI)
            {
                mainPlayer.playerId = i;
                break;
            }
        }
    }

    // GGS-Daten
    gameLobby->getSettings() = replayinfo->replay.ggs;

    switch(mapinfo.type)
    {
        default: break;
        case MapType::OldMap:
        {
            // Richtigen Pfad zur Map erstellen
            bfs::path mapFilePath = RTTRCONFIG.expandPath(s25::folders::mapsPlayed) / mapinfo.filepath.filename();
            mapinfo.filepath = mapFilePath;
            if(!mapinfo.mapData.decompressToFile(mapinfo.filepath))
            {
                LOG.write(_("Error decompressing map file"));
                onError(ClientError::MapTransmission);
                return false;
            }
            if(mapinfo.luaData.uncompressedLength)
            {
                mapinfo.luaFilepath = mapFilePath.replace_extension("lua");
                if(!mapinfo.luaData.decompressToFile(mapinfo.luaFilepath))
                {
                    LOG.write(_("Error decompressing lua file"));
                    onError(ClientError::MapTransmission);
                    return false;
                }
            }
        }
        break;
        case MapType::Savegame: break;
    }

    replayMode = true;

    try
    {
        startGame(replayinfo->replay.getSeed());
    } catch(const SerializedGameData::Error& error)
    {
        LOG.write(_("Error when loading game from replay: %s\n")) % error.what();
        onError(ClientError::InvalidMap);
        return false;
    }

    replayinfo->nextGF = replayinfo->replay.readGF();

    return true;
}

struct GameClient::WzPlayback
{
    boost::filesystem::path path;
    std::unique_ptr<warpzone::replays::Player> player;
    /// B11e2: watching a room instead (no file, no player): its stream, what arrived and is not in it yet, and when
    /// it last had nothing to play (for catching up)
    std::unique_ptr<warpzone::replays::Spectator> spectator;
    std::deque<std::vector<uint8_t>> backlog;
    std::chrono::steady_clock::time_point lastStall;
    warpzone::replays::HeaderInfo header;
    uint64_t endTick = 0;
    unsigned seekGF = 0;
    bool versionShown = false;
    bool desyncShown = false;
    bool ended = false;
};

boost::filesystem::path GameClient::GetWzReplayPath() const
{
    return wzPlayback_ ? wzPlayback_->path : boost::filesystem::path();
}

unsigned GameClient::TakeWzReplaySeek()
{
    if(!wzPlayback_ || state != ClientState::Game || !game || !game->isStarted())
        return 0;
    return std::exchange(wzPlayback_->seekGF, 0u);
}

bool GameClient::StartWzReplay(const boost::filesystem::path& path, unsigned seekGF)
{
    RTTR_Assert(state == ClientState::Stopped);
    wzReplayError_.clear();
    mapinfo.clear();
    wzPlayback_ = std::make_unique<WzPlayback>();
    wzPlayback_->path = path;
    wzPlayback_->seekGF = seekGF;

    warpzone::replays::Player::Callbacks callbacks;
    callbacks.restore = [this](const warpzone::replays::StartState& start) { return SetupWzReplayGame(start); };
    callbacks.step = [this](uint64_t tick, const std::vector<warpzone::replays::SeatInput>& inputs) {
        StepWzReplay(tick, inputs);
    };
    callbacks.hash = [this]() { return game ? warpzone::replays::StateHash(*game) : 0; };
    wzPlayback_->player = warpzone::replays::Player::open(path, std::move(callbacks));

    const auto fail = [this, &path](const std::string& reason) {
        LOG.write(_("Invalid Replay %1%! Reason: %2%\n")) % path % reason;
        if(wzReplayError_.empty())
            wzReplayError_ = reason;
        // A game that was already set up goes again, as with any other failed start
        if(game)
            stop();
        wzPlayback_.reset();
        replayinfo.reset();
        replayMode = false;
        mapinfo.clear();
        return false;
    };
    if(!wzPlayback_->player)
        return fail(_("The file cannot be read."));
    const auto header = warpzone::replays::ParseHeader(wzPlayback_->player->Header());
    if(!header)
        return fail(_("This is not a replay of this game."));
    wzPlayback_->header = *header;
    wzPlayback_->endTick = wzPlayback_->player->GetInfo().endTick;

    bool started;
    std::string startError;
    try
    {
        wzPlaybackBusy_ = true;
        started = wzPlayback_->player->start();
        if(!started)
            startError = wzPlayback_ ? wzPlayback_->player->LastError() : std::string();
        wzPlaybackBusy_ = false;
    } catch(const std::exception& e)
    {
        wzPlaybackBusy_ = false;
        wzPlaybackStopped_.reset();
        return fail(e.what());
    }
    wzPlaybackStopped_.reset();
    if(!wzPlayback_)
        return fail(_("The game could not be started."));
    if(!started)
        return fail(wzReplayError_.empty() ? startError : wzReplayError_);
    if(state != ClientState::Loading)
        return fail(_("The game could not be started."));
    return true;
}

bool GameClient::IsWzSpectating() const
{
    return wzPlayback_ && wzPlayback_->spectator;
}

bool GameClient::StartWzSpectate()
{
    RTTR_Assert(state == ClientState::Stopped);
    wzReplayError_.clear();
    mapinfo.clear();
    wzPlayback_ = std::make_unique<WzPlayback>();
    warpzone::replays::Player::Callbacks callbacks;
    callbacks.restore = [this](const warpzone::replays::StartState& start) { return SetupWzReplayGame(start); };
    callbacks.step = [this](uint64_t tick, const std::vector<warpzone::replays::SeatInput>& inputs) {
        StepWzReplay(tick, inputs);
    };
    callbacks.hash = [this]() { return game ? warpzone::replays::StateHash(*game) : 0; };
    wzPlayback_->spectator = warpzone::replays::Spectator::create(std::move(callbacks));
    wzPlayback_->lastStall = std::chrono::steady_clock::now();
    if(!wzPlayback_->spectator)
    {
        wzReplayError_ = _("Watching needs Warpzone.");
        wzPlayback_.reset();
        return false;
    }
    return true;
}

void GameClient::StopWzSpectate()
{
    if(!IsWzSpectating())
        return;
    if(state != ClientState::Stopped)
    {
        stop();
        return;
    }
    warpzone::Bridge::get().Leave();
    if(wzPlaybackBusy_)
        wzPlaybackStopped_ = std::move(wzPlayback_);
    else
        wzPlayback_.reset();
    replayinfo.reset();
    replayMode = false;
}

bool GameClient::FeedWzSpectator(const bool keyframeOnly)
{
    WzPlayback& playback = *wzPlayback_;
    for(auto& chunk : warpzone::Bridge::get().TakeSpectatorData())
        playback.backlog.push_back(std::move(chunk));
    while(!playback.backlog.empty())
    {
        // Before the game runs, the stream gets its messages one at a time up to the keyframe: a frame must not run
        // while the game is still loading
        if(keyframeOnly && playback.spectator->Tick() >= 0)
            return true;
        const auto chunk = std::move(playback.backlog.front());
        playback.backlog.pop_front();
        if(!playback.spectator->Receive(chunk.data(), chunk.size()))
        {
            wzReplayError_ = playback.spectator->LastError();
            return false;
        }
        if(!keyframeOnly)
            continue;
        int64_t result;
        try
        {
            wzPlaybackBusy_ = true;
            result = playback.spectator->Advance(1);
            wzPlaybackBusy_ = false;
        } catch(const std::exception& e)
        {
            wzPlaybackBusy_ = false;
            if(wzReplayError_.empty())
                wzReplayError_ = e.what();
            result = -1;
        }
        wzPlaybackStopped_.reset();
        if(!wzPlayback_)
            return false;
        if(result < 0)
        {
            if(wzReplayError_.empty())
                wzReplayError_ = playback.spectator->LastError();
            return false;
        }
    }
    return true;
}

bool GameClient::PollWzSpectate()
{
    if(!IsWzSpectating())
        return false;
    // Set up already: the game loads, then plays the rest
    if(game)
        return true;
    if(FeedWzSpectator(true))
        return true;
    LOG.write("Warpzone spectator: %1%\n") % wzReplayError_;
    if(wzReplayError_.empty())
        wzReplayError_ = _("The game could not be started.");
    if(game)
        stop();
    wzPlayback_.reset();
    replayinfo.reset();
    replayMode = false;
    return false;
}

bool GameClient::SetupWzReplayGame(const warpzone::replays::StartState& start)
{
    // Only the first keyframe: going back starts the whole replay over (see TakeWzReplaySeek)
    if(game || state != ClientState::Stopped)
    {
        wzReplayError_ = "seeking back needs a restart";
        return false;
    }
    const boost::filesystem::path map = warpzone::replays::ResolveFile(start.mapId, start.mapChecksum);
    if(map.empty())
    {
        wzReplayError_ =
          helpers::format(_("The map of this replay (%1%) is not installed or differs from the recorded one."),
                          start.mapId.substr(start.mapId.find('/') + 1));
        return false;
    }
    boost::filesystem::path lua;
    if(!start.luaId.empty())
    {
        lua = warpzone::replays::ResolveFile(start.luaId, start.luaChecksum, boost::filesystem::path(map).replace_extension("lua"));
        if(lua.empty())
        {
            wzReplayError_ =
              helpers::format(_("The script of this replay (%1%) is not installed or differs from the recorded one."),
                              start.luaId.substr(start.luaId.find('/') + 1));
            return false;
        }
    }
    if(start.players.empty())
    {
        wzReplayError_ = _("The replay has no players.");
        return false;
    }

    mapinfo.clear();
    mapinfo.type = MapType::OldMap;
    mapinfo.filepath = map;
    mapinfo.luaFilepath = lua;
    {
        // The loading screen and a save made from the replay (ROADMAP 13c) name the map
        libsiedler2::Archiv mapArchiv;
        if(libsiedler2::loader::loadMAP(map, mapArchiv, true) == 0)
            mapinfo.title = s25util::ansiToUTF8(
              checkedCast<const libsiedler2::ArchivItem_Map*>(mapArchiv.get(0))->getHeader().getName());
        if(mapinfo.title.empty())
            mapinfo.title = map.stem().string();
    }

    replayinfo = std::make_unique<ReplayInfo>();
    replayinfo->filename = wzPlayback_->spectator ? boost::filesystem::path(_("Watching")) : wzPlayback_->path.filename();
    replayinfo->allVisible = false;

    gameLobby = std::make_shared<GameLobby>(true, true, start.players.size());
    for(unsigned i = 0; i < start.players.size(); ++i)
    {
        JoinPlayerInfo player(start.players[i]);
        // Names are not in the start state, only in the header (people) - bots get the usual computer name
        const auto name = wzPlayback_->header.names.find(i);
        if(name != wzPlayback_->header.names.end())
            player.name = name->second;
        else if(player.ps == PlayerState::AI)
            player.name = helpers::format(_("Computer %u"), i + 1);
        else if(player.isUsed())
            player.name = helpers::format(_("Player %1%"), i + 1);
        gameLobby->getPlayer(i) = player;
    }
    // Watch from the first person, else the first computer
    mainPlayer.playerId = 0;
    bool playerFound = false;
    for(const PlayerState wanted : {PlayerState::Occupied, PlayerState::AI})
    {
        for(unsigned char i = 0; !playerFound && i < gameLobby->getNumPlayers(); ++i)
        {
            if(gameLobby->getPlayer(i).ps == wanted)
            {
                mainPlayer.playerId = i;
                playerFound = true;
            }
        }
    }
    gameLobby->getSettings() = start.ggs;

    replayMode = true;
    startGame(start.seed);
    if(state != ClientState::Loading || !game)
    {
        if(wzReplayError_.empty())
            wzReplayError_ = _("The game could not be started.");
        return false;
    }
    return true;
}

void GameClient::StepWzReplay(uint64_t tick, const std::vector<warpzone::replays::SeatInput>& inputs)
{
    // A watched game's stream could hand over a frame together with its keyframe: never run one while loading
    if(state != ClientState::Game)
        throw std::runtime_error("A replay frame before the game runs");
    if(tick != getGFNumber())
        throw std::runtime_error(helpers::format("Replay tick %1% at game frame %2%", tick, getGFNumber()));
    for(const auto& input : inputs)
    {
        if(input.player >= game->world_.getNumPlayers())
            throw std::runtime_error("Replay input for a player the map does not have");
        // A player left, was swapped or handed to the computer before this frame
        if(input.state)
        {
            GamePlayer& player = game->world_.getPlayer(input.player);
            player.ps = input.state->ps;
            player.aiInfo = input.state->ai;
        }
        executeAllGCs(static_cast<uint8_t>(input.player), input.cmds);
    }
    nextGF(!inputs.empty());
}

/// s25coop (ROADMAP B11b): one game frame of a Warpzone replay. libwarpzone's player runs it (StepWzReplay) and
/// compares the game with the recording's checksums; the first difference is shown and pauses, as in an RttR replay.
/// s25coop (ROADMAP B11e2): one game frame of a watched game, if the stream has it. A tick per frame keeps the
/// spectator at the host's delay; after joining (the stream starts at the game's start) or a hiccup, it runs as many
/// as fit in a short time until the stream has nothing more. When the room is gone and nothing is left, it ends.
void GameClient::ExecuteGameFrame_WzSpectate()
{
    WzPlayback& playback = *wzPlayback_;
    if(playback.ended)
    {
        framesinfo.isPaused = true;
        return;
    }
    // Read before taking the data: what arrived before the room closed is all in the bridge's queue by then
    const bool roomGone = warpzone::Bridge::get().GetStatus().state != warpzone::State::Watching;
    if(!FeedWzSpectator(false))
    {
        playback.ended = true;
        LOG.write("Warpzone spectator stopped at GF %1%: %2%\n") % getGFNumber() % wzReplayError_;
        if(ci)
            ci->CI_ReplayAsync(helpers::format(_("The game cannot be watched on from GF %u."), getGFNumber()));
        return;
    }
    const auto now = std::chrono::steady_clock::now();
    const bool catchUp = now - playback.lastStall > std::chrono::seconds(2);
    int64_t ran = 0, total = 0;
    std::string error;
    try
    {
        wzPlaybackBusy_ = true;
        do
        {
            ran = playback.spectator->Advance(1);
            total += std::max<int64_t>(ran, 0);
        } while(ran == 1 && wzPlayback_ && catchUp && std::chrono::steady_clock::now() - now < std::chrono::milliseconds(25));
        if(ran < 0)
            error = playback.spectator->LastError();
        wzPlaybackBusy_ = false;
    } catch(const LuaExecutionError&)
    {
        wzPlaybackBusy_ = false;
        throw; // shown and stopped by executeGameFrame
    } catch(const std::exception& e)
    {
        wzPlaybackBusy_ = false;
        ran = -1;
        error = e.what();
    }
    if(!wzPlayback_)
    {
        wzPlaybackStopped_.reset();
        return;
    }
    if(ran == 0)
        playback.lastStall = now;

    if(!playback.desyncShown)
    {
        if(const auto tick = warpzone::replays::FirstDesyncTick(playback.spectator->Desyncs()))
        {
            playback.desyncShown = true;
            LOG.write("Warpzone spectator: out of sync at tick %1%\n") % *tick;
            if(ci)
                ci->CI_ReplayAsync(
                  helpers::format(_("Warning: The watched game is not in sync with the original match. (GF: %u)"), *tick));
        }
    }
    if(ran < 0)
    {
        playback.ended = true;
        LOG.write("Warpzone spectator stopped at GF %1%: %2%\n") % getGFNumber() % error;
        if(ci)
            ci->CI_ReplayAsync(helpers::format(_("The game cannot be watched on from GF %u."), getGFNumber()));
        return;
    }
    // Nothing to play, nothing coming: the host closed the room (the game ended, or the host left)
    if(total == 0 && playback.backlog.empty() && roomGone)
    {
        playback.ended = true;
        framesinfo.isPaused = true;
        if(ci)
            ci->CI_ReplayEndReached(helpers::format(_("Notice: The game you watched has ended or its host left. (GF: %u, %s)"),
                                                    getGFNumber(), formatGFTime(getGFNumber())));
    }
}

void GameClient::ExecuteGameFrame_WzReplay()
{
    if(wzPlayback_->spectator)
    {
        ExecuteGameFrame_WzSpectate();
        return;
    }
    WzPlayback& playback = *wzPlayback_;
    if(playback.ended)
    {
        framesinfo.isPaused = true;
        skiptogf = 0;
        return;
    }
    // Another build may simulate differently: say so once (the checksums tell whether it really does)
    if(!playback.versionShown)
    {
        playback.versionShown = true;
        if(ci && playback.header.build != warpzone::replays::BuildId())
        {
            ci->CI_ReplayEndReached(
              helpers::format(_("Note: This replay was recorded with another version of the game (%s)."),
                              playback.header.gameVersion.empty() ? playback.header.build :
                                                                    playback.header.gameVersion));
        }
    }
    int result;
    std::string error;
    try
    {
        wzPlaybackBusy_ = true;
        result = playback.player->Step();
        if(result < 0)
            error = playback.player->LastError();
        wzPlaybackBusy_ = false;
    } catch(const LuaExecutionError&)
    {
        wzPlaybackBusy_ = false;
        throw; // shown and stopped by executeGameFrame
    } catch(const std::exception& e)
    {
        wzPlaybackBusy_ = false;
        result = -1;
        error = e.what();
    }
    // Stopped while it ran (an error stops the client): nothing left to show
    if(!wzPlayback_)
    {
        wzPlaybackStopped_.reset();
        return;
    }

    if(!playback.desyncShown)
    {
        if(const auto tick = warpzone::replays::FirstDesyncTick(playback.player->Desyncs()))
        {
            playback.desyncShown = true;
            LOG.write("Warpzone replay %1%: out of sync at tick %2%\n") % playback.path % *tick;
            if(ci)
            {
                ci->CI_ReplayAsync(helpers::format(
                  _("Warning: The played replay is not in sync with the original match. (GF: %u)"), *tick));
            }
            framesinfo.isPaused = true;
            skiptogf = 0;
        }
    }

    if(result > 0)
        return;
    playback.ended = true;
    framesinfo.isPaused = true;
    if(skiptogf)
        skiptogf = getGFNumber();
    if(result < 0)
    {
        LOG.write("Warpzone replay %1% stopped at GF %2%: %3%\n") % playback.path % getGFNumber() % error;
        if(ci)
            ci->CI_ReplayAsync(helpers::format(_("The replay cannot be played on from GF %u."), getGFNumber()));
        return;
    }
    if(ci)
    {
        ci->CI_ReplayEndReached(helpers::format(_("Notice: The played replay has ended. (GF: %u, %s)"),
                                                getGFNumber(), formatGFTime(getGFNumber())));
        if(playback.player->GetInfo().truncated)
            ci->CI_ReplayEndReached(_("The recording was cut off: the game went on after this point."));
    }
}

void GameClient::setAIBattlePlayers(std::vector<AI::Info> aiInfos)
{
    aiBattlePlayers_ = std::move(aiInfos);
}

unsigned GameClient::getGlobalAnimation(const unsigned short max, const unsigned char factor_numerator,
                                        const unsigned char factor_denumerator, const unsigned offset)
{
    // Unit for animations is 630ms (dividable by 2, 3, 5, 6, 7, 10, 15, ...)
    // But this also means: If framerate drops below approx. 15Hz, you won't see
    // every frame of an 8-part animation anymore.
    // An animation runs fully in (factor_numerator / factor_denumerator) multiples of 630ms
    const unsigned unit = 630 /*ms*/ * factor_numerator / factor_denumerator;
    const FramesInfo& clock = DrawClock();
    const auto currenttime = static_cast<unsigned>((clock.lastTime + clock.frameTime).time_since_epoch() / 1ms);
    return ((currenttime % unit) * max / unit + offset) % max;
}

template<typename T>
T GameClient::doInterpolate(const T x1, const T x2, const GameEvent& ev) const
{
    // TODO: Move to some animation system that is part of game
    std::chrono::milliseconds elapsedTime{};
    if(state == ClientState::Game)
        elapsedTime = (getGFNumber() - ev.startGF) * framesinfo.gf_length + framesinfo.frameTime;
    else if(UsesShellClock())
        elapsedTime = (shellEm_->getCurrentGF() - ev.startGF) * shellFrames_->gf_length + shellFrames_->frameTime;
    const auto duration = ev.length * DrawClock().gf_length;
    return helpers::interpolate(x1, x2, elapsedTime, duration);
}

void GameClient::SetShellClock(const FramesInfo* frames, const EventManager* em)
{
    shellFrames_ = (frames && em) ? frames : nullptr;
    shellEm_ = shellFrames_ ? em : nullptr;
}

bool GameClient::UsesShellClock() const
{
    return shellFrames_ && state != ClientState::Game;
}

const FramesInfo& GameClient::DrawClock() const
{
    return UsesShellClock() ? *shellFrames_ : framesinfo;
}

unsigned GameClient::interpolate(const unsigned maxVal, const GameEvent* ev) const
{
    return doInterpolate(0u, maxVal, assertNonNull(ev));
}

int GameClient::interpolate(const int x1, const int x2, const GameEvent* ev) const
{
    return doInterpolate(x1, x2, assertNonNull(ev));
}

bool GameClient::onGameMessage(const GameMessage_Coop_Removed& msg)
{
    if(!IsCoopMember())
        return true;
    switch(msg.reason)
    {
        case CoopRemovedReason::KickedByHost: onError(ClientError::CoopKicked); break;
        case CoopRemovedReason::LeaderLeft: onError(ClientError::CoopLeaderLeft); break;
        case CoopRemovedReason::OutOfSync: onError(ClientError::CoopOutOfSync); break;
        case CoopRemovedReason::TooFarBehind: onError(ClientError::CoopTooFarBehind); break;
    }
    return true;
}

bool GameClient::onGameMessage(const GameMessage_Coop_TakeOver& msg)
{
    std::string oldName;
    if(state == ClientState::Config)
    {
        if(msg.player >= gameLobby->getNumPlayers())
            return true;
        JoinPlayerInfo& player = gameLobby->getPlayer(msg.player);
        oldName = player.name;
        player.name = msg.name;
        player.isReady = false;
        player.ping = 0;
    } else if(game && msg.player < getNumPlayers())
    {
        GamePlayer& player = getPlayer(msg.player);
        oldName = player.name;
        player.name = msg.name;
    } else
        return true;
    if(msg.isYou && IsCoopMember() && mainPlayer.playerId == msg.player)
    {
        // From now on we are that player: our command sets are its own, nobody merges them any more
        clientconfig.coopMemberOf = 0xFF;
        clientconfig.autoCoopMember = false;
        tookOverCoopPlayer_ = true;
        LOG.write("Client: our player's client left, we play player %1% now\n") % unsigned(msg.player);
    }
    // Whoever left, its view went with it; the one who took over sends again when it moves
    if(msg.player == getPlayerId())
        coopViews_.erase(0);
    if(state != ClientState::Config)
        systemChat(helpers::format(_("%1% has left. %2% plays the tribe on."), oldName, msg.name));
    if(ci)
    {
        ci->CI_PlayerDataChanged(msg.player);
        if(state == ClientState::Config)
            ci->CI_ReadyChanged(msg.player, false);
        ci->CI_CoopMembersChanged();
    }
    return true;
}

bool GameClient::IsCoopPartner(const uint32_t source) const
{
    if(source == 0)
        return IsCoopMember();
    const uint8_t ourPlayer = getPlayerId();
    return helpers::containsIf(coopMembers_, [source, ourPlayer](const CoopMemberInfo& member) {
        return member.id == source && member.leader == ourPlayer;
    });
}

bool GameClient::HasRemoteCoopPartners() const
{
    if(state != ClientState::Game || replayMode)
        return false;
    if(IsCoopMember())
        return true;
    const uint8_t ourPlayer = getPlayerId();
    return helpers::containsIf(coopMembers_,
                                [ourPlayer](const CoopMemberInfo& member) { return member.leader == ourPlayer; });
}

std::vector<GameClient::CoopView> GameClient::GetCoopViews() const
{
    std::vector<CoopView> result;
    if(!HasRemoteCoopPartners() || !game)
        return result;
    for(const auto& [source, pt] : coopViews_)
    {
        if(!IsCoopPartner(source))
            continue;
        CoopView view{source, {}, pt};
        if(source == 0)
            view.name = game->world_.getPlayer(getPlayerId()).name;
        else
        {
            for(const CoopMemberInfo& member : coopMembers_)
            {
                if(member.id == source)
                    view.name = member.name;
            }
        }
        result.push_back(std::move(view));
    }
    return result;
}

void GameClient::SendCoopView(const MapPoint pt)
{
    if(!HasRemoteCoopPartners() || !mainPlayer.socket.isValid())
        return;
    mainPlayer.sendMsgAsync(new GameMessage_Coop_View(0, pt.x, pt.y));
}

bool GameClient::onGameMessage(const GameMessage_Coop_View& msg)
{
    // Only the server relays these, and only from our own tribe; a stale one (left, taken over) is dropped
    if(state != ClientState::Game || !game || !IsCoopPartner(msg.source))
        return true;
    const MapExtent size = game->world_.getSize();
    if(msg.x >= size.x || msg.y >= size.y)
        return true;
    coopViews_[msg.source] = MapPoint(msg.x, msg.y);
    return true;
}

void GameClient::serverLost()
{
    // Run() may see the loss twice (failed read, then socket error); once stopped, the first error stands
    if(state == ClientState::Stopped)
        return;
    // A removed member gets the reason right before the server closes the connection, often in the same read that
    // saw the connection end: run what arrived first, so it is told why rather than "connection lost"
    if(IsCoopMember())
    {
        mainPlayer.executeMsgs(*this);
        if(state == ClientState::Stopped)
            return;
    }
    onError(ClientError::ConnectionLost);
    // Stop game
    framesinfo.isPaused = true;
}

/**
 *  überspringt eine bestimmte Anzahl von Gameframes.
 *
 *  @param[in] dest_gf Zielgameframe
 */
void GameClient::skipGF(unsigned gf, GameWorldView& gwv)
{
    if(gf <= getGFNumber())
        return;
    // A Warpzone replay ends where its recording does: there is nothing behind it to run to
    if(wzPlayback_ && wzPlayback_->ended)
        return;
    // A watched game runs as its stream arrives; it catches up by itself
    if(IsWzSpectating())
        return;

    unsigned startTicks = VIDEODRIVER.getTickCount();

    if(!replayMode)
    {
        // unpause before skipping
        setPause(false);
        mainPlayer.sendMsgAsync(new GameMessage_SkipToGF(gf));
        return;
    }

    setPause(false);
    if(getGFNumber() < getLastReplayGF())
        gf = std::min(gf, getLastReplayGF() + 1u);
    skiptogf = gf;

    // GFs überspringen
    for(unsigned i = getGFNumber(); i < skiptogf; ++i)
    {
        if(i % 1000 == 0)
        {
            RoadBuildState road;
            road.mode = RoadBuildMode::Disabled;

            // spiel aktualisieren
            gwv.draw(road, MapPoint::invalid(), false);

            // text oben noch hinschreiben
            boost::format nwfString(_("current GF: %u - still fast forwarding: %d GFs left (%d %%)"));
            nwfString % getGFNumber() % (gf - i) % (i * 100 / gf);
            LargeFont->draw(DrawPoint(VIDEODRIVER.getRenderSize() / 2u), nwfString.str(), FontStyle::CENTER,
                            COLOR_YELLOW);

            VIDEODRIVER.swapBuffers();
        }
        executeGameFrame();
    }
    // Either we force-stopped skipping (skiptogf set to 0) or we reached the target gf
    RTTR_Assert(skiptogf == 0u || getGFNumber() == gf);

    // Spiel pausieren & text ausgabe wie lang das jetzt gedauert hat
    unsigned ticks = VIDEODRIVER.getTickCount() - startTicks;
    boost::format text(_("Jump finished (%1$.3g seconds)."));
    text % (ticks / 1000.0);
    systemChat(text.str());
    setPause(true);
}

void GameClient::systemChat(const std::string& text)
{
    systemChat(text, getPlayerId());
}

void GameClient::systemChat(const std::string& text, unsigned char fromPlayerIdx)
{
    if(ci)
        ci->CI_Chat(fromPlayerIdx, ChatDestination::System, text);
}

bool GameClient::IsGameStarted() const
{
    return game && game->isStarted();
}

bool GameClient::saveToFile(const boost::filesystem::path& filepath)
{
    mainPlayer.sendMsg(GameMessage_Chat(getPlayerId(), ChatDestination::System, _("Saving game...")));

    DrawWaitCursor();

    Savegame save;

    writePlayerInfo(save);

    // GGS-Daten
    save.ggs = game->ggs_;

    save.start_gf = getGFNumber();

    // Enable/Disable debugging of savegames
    save.sgd.debugMode = SETTINGS.global.debugMode;

    try
    {
        // Spiel serialisieren
        save.sgd.makeSnapshot(*game);
        // Und alles speichern
        if(!save.save(filepath, mapinfo.title))
            return false;
    } catch(const std::exception& e)
    {
        systemChat(std::string(_("Error during saving: ")) + e.what());
        return false;
    }
    try
    {
        // Capture the same world's local visibility, without a desktop, framebuffer or game-loop advance.
        const GameWorldViewer viewer(getPlayerId(), game->world_);
        const auto pixels =
          IngameMinimap::CapturePreview(viewer, Extent(frontend::savePreviewWidth, frontend::savePreviewHeight));
        if(!frontend::AppendSavePreview(filepath, pixels))
            LOG.write("Saved game without its optional preview: %1%\n") % filepath;
    } catch(const std::exception& e)
    {
        LOG.write("Saved game without its optional preview: %1%\n") % e.what();
    }
    return true;
}

void GameClient::resetVisualSettings()
{
    // Jeder Slot bekommt SEINE eigenen Anzeigewerte. Frueher stand hier nur der Hauptspieler;
    // die Fenster der zusaetzlichen lokalen Spieler lasen dann dessen Werte und schrieben sie
    // beim naechsten Regler beim Senden in den eigenen Spielzustand zurueck.
    for(unsigned id = 0; id < getNumPlayers(); ++id)
        getPlayer(id).fillVisualSettings(visualSettings_[id]);
}

VisualSettings& GameClient::GetVisualSettings(const unsigned playerId)
{
    RTTR_Assert(playerId < MAX_PLAYERS);
    return visualSettings_[playerId];
}

const VisualSettings& GameClient::GetVisualSettings(const unsigned playerId) const
{
    RTTR_Assert(playerId < MAX_PLAYERS);
    return visualSettings_[playerId];
}

const VisualSettings& GameClient::GetDefaultSettings(const unsigned playerId) const
{
    RTTR_Assert(playerId < MAX_PLAYERS);
    return defaultSettings_[playerId];
}

void GameClient::setPause(bool pause)
{
    if(state == ClientState::Stopped)
    {
        // We can never continue from pause if stopped as the reason for stopping might be that the game was finished
        // However we allow to pause even when stopped so we can pause after we received the stop notification
        if(!pause)
            return;
        framesinfo.isPaused = true;
        framesinfo.frameTime = 0ms;
    } else if(replayMode)
    {
        // Pause instantly
        framesinfo.isPaused = pause;
        framesinfo.frameTime = 0ms;
    } else if(isHost())
    {
        auto* msg = new GameMessage_Pause(pause);
        if(pause)
            onGameMessage(*msg);
        mainPlayer.sendMsgAsync(msg);
    }
}

void GameClient::setReplayFOW(const bool hideFOW)
{
    if(replayinfo)
        replayinfo->allVisible = hideFOW;
}

bool GameClient::isReplayFOWDisabled() const
{
    return replayMode && replayinfo && replayinfo->allVisible;
}

unsigned GameClient::getLastReplayGF() const
{
    if(wzPlayback_)
        return wzPlayback_->endTick ? static_cast<unsigned>(wzPlayback_->endTick - 1) : 0u;
    return replayinfo ? replayinfo->replay.getLastGF() : 0u;
}

bool GameClient::addGC(gc::GameCommandPtr gc)
{
    // GameClient IST die GameCommandFactory, die alle Ingame-Fenster hereingereicht bekommen.
    // Ein Fensterknopf nennt beim Ausloesen keinen Spieler, also muss der Eingabepfad sagen,
    // wer gerade handelt (ScopedActingPlayer). Sagt niemand etwas - Mauspfad, Tastatur,
    // Einzelspieler, Netzwerkpartie -, ist es wie bisher der Hauptspieler.
    return AddPlayerGC(static_cast<uint8_t>(GetActingPlayer().value_or(static_cast<uint8_t>(getPlayerId()))),
                       std::move(gc));
}

bool GameClient::AddPlayerGC(const uint8_t playerId, gc::GameCommandPtr gc)
{
    // Nicht in der Pause und nicht im Replay
    if(framesinfo.isPaused || isReplayModeOn())
        return false;
    // Nur fuer Slots, die dieser Client steuert
    if(!gameCommands_.IsLocalPlayer(playerId))
        return false;
    // Nicht, wenn DIESER Spieler besiegt wurde
    if(getPlayer(playerId).isDefeated())
        return false;

    gameCommands_.add(playerId, std::move(gc));
    return true;
}

GameCommandFactory* GameClient::GetGCFactory(const uint8_t playerId)
{
    const auto it = localGCFactories_.find(playerId);
    return (it == localGCFactories_.end()) ? nullptr : it->second.get();
}

void GameClient::SetAdditionalLocalPlayers(std::vector<uint8_t> playerIds)
{
    additionalLocalPlayers_ = std::move(playerIds);
}

std::string GameClient::ValidateAdditionalLocalPlayers(const GameLobby& lobby, const unsigned mainPlayerId,
                                                       const std::vector<uint8_t>& playerIds, const bool isAIBattle)
{
    if(playerIds.empty())
        return "";
    // F3: --local-players und --ai schliessen sich aus. Bisher gewann --ai stillschweigend.
    if(isAIBattle)
        return _("Additional local players cannot be combined with an AI battle");
    if(!lobby.isHost())
        return _("Additional local players require hosting the game");
    // Befund 3: je lokalem Spieler eine Ansicht - mehr als MAX_VIEWPORTS kann der Bildschirm
    // nicht aufteilen. Ohne diese Schranke haette SetupLocalPlayers alle Slots registriert,
    // waehrend CreateViews die ueberzaehligen verworfen haette: lokal gesteuert, aber ohne
    // Ansicht, ohne Eingabegeraet und ohne KI. Der Hauptspieler zaehlt mit, deshalb "+ 1".
    if(playerIds.size() + 1 > MAX_VIEWPORTS)
        return helpers::format(_("At most %1% local players are supported, %2% were requested"),
                               unsigned(MAX_VIEWPORTS), unsigned(playerIds.size() + 1));

    const unsigned numPlayers = lobby.getNumPlayers();
    std::vector<uint8_t> seen;
    for(const uint8_t id : playerIds)
    {
        if(id >= numPlayers)
            return helpers::format(_("Slot %1% does not exist, the map has %2% slots"), unsigned(id), numPlayers);
        if(id == mainPlayerId)
            return helpers::format(_("Slot %1% is already the main local player"), unsigned(id));
        if(helpers::contains(seen, id))
            return helpers::format(_("Slot %1% was requested twice"), unsigned(id));
        // Occupied heisst: eine echte Netzwerkverbindung sitzt dort (GameServer.cpp:1234)
        if(lobby.getPlayer(id).ps == PlayerState::Occupied)
            return helpers::format(_("Slot %1% is occupied by a remote player"), unsigned(id));
        // PlayerState::Locked heisst: der Slot ist geschlossen. Bei einem Savegame kann ihn auch
        // der Host nicht mehr oeffnen, weil der Spieler auf der Karte gar nicht existiert:
        // GameServer::onGameMessage(GameMessage_Player_State) laesst Locked-Slots eines Savegames
        // unveraendert (GameServer.cpp:979-987). ApplyAdditionalLocalPlayers bliebe dort also
        // wirkungslos und SetupLocalPlayers wuerde den Slot beim Spielstart verwerfen. Deshalb
        // hier ein sichtbarer Fehler statt einer stillen Degradierung.
        if(lobby.getPlayer(id).ps == PlayerState::Locked && lobby.isSavegame())
            return helpers::format(_("Slot %1% is closed and cannot be opened in a savegame"), unsigned(id));
        seen.push_back(id);
    }
    return "";
}

void GameClient::ApplyAdditionalLocalPlayers(IGameLobbyController& lobbyController,
                                             const std::vector<uint8_t>& playerIds)
{
    for(const uint8_t id : playerIds)
    {
        // Dummy statt Default: sollte die Registrierung beim Spielstart doch scheitern, idlet der
        // Slot, statt dass eine echte KI den Platz des Menschen uebernimmt.
        // Reihenfolge zaehlt: dieser Aufruf muss NACH der Standardbelegung in
        // dskGameLobby.cpp laufen, damit er die dortige Default-KI ueberschreibt.
        lobbyController.setPlayerState(id, PlayerState::AI, AI::Info(AI::Type::Dummy));
        // Name NACH dem State setzen - der Server ueberschreibt ihn sonst per setAIName
        // (GameServer.cpp:1002-1006).
        lobbyController.setName(id, helpers::format(_("Local player %1%"), unsigned(id) + 1));
    }
}

void GameClient::RefreshAdditionalLocalPlayers()
{
    // Einzige Wahrheit ist gameCommands_; der Getter ist nur eine Sicht darauf (F2).
    additionalLocalPlayers_ = gameCommands_.GetPlayerIds();
    helpers::eraseIf(additionalLocalPlayers_,
                      [mainId = static_cast<uint8_t>(getPlayerId())](const uint8_t id) { return id == mainId; });
}

bool GameClient::SetupLocalPlayers()
{
    gameCommands_.clear();
    localGCFactories_.clear();
    explicitActingPlayerId_.reset();
    hasExplicitActingPlayer_ = false;
    windowOwnerPlayerId_.reset();

    // Im Replay steuert niemand einen Spieler: es koennen keine Kommandos entstehen
    // (AddPlayerGC lehnt im Replaymodus ab) und executeNWF laeuft nicht. Ohne diesen
    // Sonderfall wuerde IsLocalHumanPlayer(getPlayerId()) beim Zuschauen wahr - der
    // beobachtete Slot ist im Replay aber oft eine KI.
    if(isReplayModeOn())
    {
        if(!additionalLocalPlayers_.empty() || sharedLocalViews_ > 0)
            LOG.write("Ignoring additional local players: replay mode\n");
        additionalLocalPlayers_.clear();
        sharedLocalViews_ = 0;
        return true;
    }

    gameCommands_.addPlayer(static_cast<uint8_t>(getPlayerId()));

    // Zusatzspieler nur in einer rein lokalen Partie: dort gibt es per Definition genau eine
    // Verbindung, also keine fremde Kommandoquelle und keinen fremdinitiierten Spielerwechsel.
    // (isHost() allein reicht nicht - eine selbst gehostete Netzwerkpartie ist auch Host.)
    if(!additionalLocalPlayers_.empty()
       && (!isHost() || clientconfig.servertyp != ServerType::Local || isAIBattleModeOn()))
    {
        LOG.write("Rejecting additional local players: not a purely local hosted game\n");
        additionalLocalPlayers_.clear();
        return false;
    }

    // F6: Filtern und Registrieren als getrennte Schritte - keine Seiteneffekte im Praedikat.
    // Restposten Phase 1: ein angeforderter, aber nicht registrierbarer Slot war bisher nur eine
    // Logzeile - die Partie startete dann still als Einzelspieler. Haeufigste Ursache war ein
    // Locked-Slot in einem Savegame, den der Server nicht oeffnet (GameServer.cpp:979-987);
    // ValidateAdditionalLocalPlayers faengt das inzwischen schon in der Lobby ab. Bleibt hier
    // trotzdem etwas uebrig, ist das ein Fehler und kein Grund, klammheimlich weiterzuspielen.
    bool allRegistered = true;
    for(const uint8_t id : additionalLocalPlayers_)
    {
        const bool ok = id < getNumPlayers() && id != getPlayerId() && !gameCommands_.IsLocalPlayer(id)
                        && getPlayer(id).ps == PlayerState::AI;
        if(ok)
            gameCommands_.addPlayer(id);
        else
        {
            LOG.write("Dropping invalid additional local player %1%\n") % unsigned(id);
            allRegistered = false;
        }
    }

    for(const uint8_t id : gameCommands_.GetPlayerIds())
        localGCFactories_[id] = std::make_unique<LocalPlayerGCFactory>(*this, id);

    // F4: Ergebnis der Registrierung melden und den Getter darauf nachfuehren (F2).
    RefreshAdditionalLocalPlayers();
    LOG.write("Local players: main slot %1%, %2% additional local slot(s), %3% shared view(s)\n")
      % unsigned(getPlayerId()) % additionalLocalPlayers_.size() % sharedLocalViews_;
    return allRegistered;
}

void GameClient::OnPlayerSlotsSwappedIngame(const uint8_t playerId1, const uint8_t playerId2)
{
    if(isReplayModeOn())
        return;

    const bool wasLocal1 = gameCommands_.IsLocalPlayer(playerId1);
    const bool wasLocal2 = gameCommands_.IsLocalPlayer(playerId2);

    // Beide Slots werden von diesem Client gesteuert. Bisher stand hier nur
    //   RTTR_Assert_Msg(!(wasLocal1 && wasLocal2), ...)
    // und darunter lief der wasLocal1-Zweig. Mit NDEBUG ist das Assert wirkungslos
    // (RTTR_Assert.h:11-15), und der wasLocal1-Zweig ist fuer diesen Fall falsch: sein
    // gameCommands_.addPlayer(playerId2) ist idempotent (LocalPlayerCommands.cpp:9-13) und
    // LAESST DEN ALTEN PUFFER VON playerId2 STEHEN. Die dort gesammelten Kommandos stammen aber
    // von einem anderen Menschen und wuerden nach dem Tausch dem umgezogenen Hauptspieler
    // zugerechnet. Das ist im Releasebuild eine stille Fehlzuordnung von Kommandos.
    //
    // Wirksame Absicherung, in jedem Build: playerId1 wird bewusst und protokolliert aufgegeben,
    // playerId2 bekommt einen LEEREN Puffer. Aufgeben ist hier die einzige richtige Wahl - die
    // Weltaenderung darueber hat playerId1 auf PlayerState::AI gesetzt und beim Host bereits
    // einen Dummy-KI-Spieler dafuer angelegt (GameClientCommands.cpp:107-111). Wuerden wir
    // playerId1 zusaetzlich lokal steuern, haette dieser Slot zwei Kommandoquellen.
    if(wasLocal1 && wasLocal2)
    {
        LOG.write("Swap between two locally controlled slots %1% and %2%: giving up local control "
                  "of %1% and dropping the pending commands of both\n")
          % unsigned(playerId1) % unsigned(playerId2);
        gameCommands_.RemovePlayer(playerId1);
        localGCFactories_.erase(playerId1);
        gameCommands_.RemovePlayer(playerId2); // verwirft den Puffer des anderen Menschen
        gameCommands_.addPlayer(playerId2);    // und legt ihn leer neu an
        localGCFactories_[playerId2] = std::make_unique<LocalPlayerGCFactory>(*this, playerId2);
        RefreshAdditionalLocalPlayers();
        return;
    }

    if(wasLocal1)
    {
        // Der lokale Slot zieht um. Die bis hier gesammelten Kommandos des alten Slots sind
        // ungueltig - sie wuerden den alten, jetzt KI-gesteuerten Spieler veraendern.
        // Die Puffer der uebrigen lokalen Spieler bleiben unangetastet.
        gameCommands_.RemovePlayer(playerId1);
        localGCFactories_.erase(playerId1);
        gameCommands_.addPlayer(playerId2);
        localGCFactories_[playerId2] = std::make_unique<LocalPlayerGCFactory>(*this, playerId2);
    } else if(wasLocal2)
    {
        // P3: Ein Mensch, den wir NICHT steuern, ist auf einen von uns gesteuerten Slot gezogen.
        //
        // Das ist ueber das Netz ausloesbar und keineswegs unmoeglich: changePlayerIngame
        // verlangt playerId1 == Occupied und playerId2 == AI (GameClientCommands.cpp:87-92), und
        // unsere zusaetzlichen lokalen Slots SIND in der Welt AI (nur der Kommandopfad ist
        // lokal). Ein fremder Client, der per GameMessage_Player_Swap auf so einen Slot zieht,
        // landet exakt hier. Hier stand bis Phase 3 ein RTTR_Assert_Msg(false, ...) - im
        // Debugbuild also ein ueber das Netz ausloesbarer Programmabbruch an einer Stelle, an der
        // der alte Code gar nichts tat. Das ist ersatzlos entfernt.
        //
        // Die wirksame Behandlung ist das Aufgeben des Slots und NICHT etwa die Spiegelung des
        // wasLocal1-Zweigs: playerId1 gehoert einem fremden Menschen und ist nach dem Tausch
        // PlayerState::AI, wofuer der Host bereits einen Dummy angelegt hat
        // (GameClientCommands.cpp:106-111). Wuerden wir playerId1 uebernehmen, haette dieser Slot
        // zwei Kommandoquellen. Der Puffer von playerId2 wird verworfen - die dort gesammelten
        // Kommandos stammen von unserem Menschen und wuerden sonst dem Fremden zugerechnet.
        LOG.write("Giving up local control of player %1%: slot was taken over by a swap to player %2%\n")
          % unsigned(playerId2) % unsigned(playerId1);
        gameCommands_.RemovePlayer(playerId2);
        localGCFactories_.erase(playerId2);
    }

    // F2, Ingame-Zweig: Getter nachfuehren.
    RefreshAdditionalLocalPlayers();
}

unsigned GameClient::getNumPlayers() const
{
    RTTR_Assert(state == ClientState::Loading || state == ClientState::Loaded || state == ClientState::Game);
    return game->world_.getNumPlayers();
}

GamePlayer& GameClient::getPlayer(const unsigned id)
{
    RTTR_Assert(state == ClientState::Loading || state == ClientState::Loaded || state == ClientState::Game);
    RTTR_Assert(id < getNumPlayers());
    return game->world_.getPlayer(id);
}

std::unique_ptr<AIPlayer> GameClient::createAIPlayer(unsigned playerId, const AI::Info& aiInfo)
{
    return AIFactory::create(aiInfo, playerId, game->world_);
}

/// Wandelt eine GF-Angabe in eine Zeitangabe um (HH:MM:SS oder MM:SS wenn Stunden = 0)
std::string GameClient::formatGFTime(const unsigned gf) const
{
    using seconds = std::chrono::duration<uint32_t, std::chrono::seconds::period>;
    using hours = std::chrono::duration<uint32_t, std::chrono::hours::period>;
    using minutes = std::chrono::duration<uint32_t, std::chrono::minutes::period>;
    using std::chrono::duration_cast;

    seconds numSeconds = duration_cast<seconds>(gfsToDuration(gf));

    hours numHours = duration_cast<hours>(numSeconds);
    numSeconds -= numHours;
    minutes numMinutes = duration_cast<minutes>(numSeconds);
    numSeconds -= numMinutes;

    // Use hour format only if we have hours
    if(numHours.count())
        return helpers::format("%u:%02u:%02u", numHours.count(), numMinutes.count(), numSeconds.count());
    else
        return helpers::format("%02u:%02u", numMinutes.count(), numSeconds.count());
}

const boost::filesystem::path& GameClient::getReplayFilename() const
{
    static boost::filesystem::path emptyString;
    return replayinfo ? replayinfo->filename : emptyString;
}

Replay* GameClient::getReplay()
{
    // A Warpzone replay has no RttR replay file
    return replayinfo && !wzPlayback_ ? &replayinfo->replay : nullptr;
}

std::shared_ptr<const NWFInfo> GameClient::getNWFInfo() const
{
    return nwfInfo;
}

/// Is tournament mode activated (0 if not)? Returns the durations of the tournament mode in gf otherwise
unsigned GameClient::getTournamentModeDuration() const
{
    using namespace std::chrono;
    if(game && rttr::enumCast(game->ggs_.objective) >= rttr::enumCast(GameObjective::Tournament1)
       && static_cast<unsigned>(rttr::enumCast(game->ggs_.objective))
            < rttr::enumCast(GameObjective::Tournament1) + NUM_TOURNAMENT_MODES)
    {
        const auto turnamentMode = rttr::enumCast(game->ggs_.objective) - rttr::enumCast(GameObjective::Tournament1);
        return durationToGfs(TOURNAMENT_MODES_DURATION[turnamentMode]);
    } else
        return 0;
}

void GameClient::toggleHumanAIPlayer(const AI::Info& aiInfo)
{
    RTTR_Assert(!isReplayModeOn());
    auto it = helpers::findIf(game->aiPlayers_,
                              [id = this->getPlayerId()](const auto& player) { return player.getPlayerId() == id; });
    if(it != game->aiPlayers_.end())
    {
        game->aiPlayers_.erase(it);
        systemChat(_("Disabled AI for current player"));
    } else
    {
        game->addAIPlayer(createAIPlayer(getPlayerId(), aiInfo));
        systemChat(_("Enabled AI for current player"));
    }
}

bool GameClient::IsLeftPlayerIdle(const unsigned playerId) const
{
    if(state != ClientState::Game || replayMode || !game || playerId >= game->world_.getNumPlayers())
        return false;
    const GamePlayer& player = game->world_.getPlayer(playerId);
    return player.ps == PlayerState::AI && player.aiInfo.type == AI::Type::Dummy && !player.isDefeated()
           && !gameCommands_.IsLocalPlayer(static_cast<uint8_t>(playerId));
}

bool GameClient::HandLeftPlayerToAI(const unsigned playerId, const AI::Info& aiInfo)
{
    if(!isHost() || !IsLeftPlayerIdle(playerId) || aiInfo.type == AI::Type::Dummy)
        return false;
    // Swap the idle stand-in for the real AI: still exactly one command source (and one command message per NWF)
    // for this tribe. Its commands reach everybody like any AI's, so the clients stay in sync.
    game->aiPlayers_.erase_if([playerId](const auto& ai) { return ai.getPlayerId() == playerId; });
    game->addAIPlayer(createAIPlayer(playerId, aiInfo));
    // In the host's saves (the clients keep Dummy here; only the host runs AIs), so a continued game keeps it.
    game->world_.getPlayer(playerId).aiInfo = aiInfo;
    return true;
}

void GameClient::requestSwapToPlayer(const unsigned char newId)
{
    if(state != ClientState::Game)
        return;
    // Auf einen lokal gesteuerten Slot darf nicht gewechselt werden - das wuerde
    // zwei Kommandoquellen fuer denselben Slot erzeugen.
    if(gameCommands_.IsLocalPlayer(newId))
        return;
    GamePlayer& player = getPlayer(newId);
    if(player.ps == PlayerState::AI && player.aiInfo.type == AI::Type::Dummy)
        mainPlayer.sendMsgAsync(new GameMessage_Player_Swap(0xFF, newId));
}
