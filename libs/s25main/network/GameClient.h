// Copyright (C) 2005 - 2021 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "ClientError.h"
#include "CoopMemberInfo.h"
#include "FramesInfo.h"
#include "GameCommand.h"
#include "GameMessageInterface.h"
#include "ILocalGameState.h"
#include "NetworkPlayer.h"
#include "factories/GameCommandFactory.h"
#include "network/LocalPlayerCommands.h"
#include "gameTypes/AIInfo.h"
#include "gameTypes/ChatDestination.h"
#include "gameTypes/GameSettingTypes.h"
#include "gameTypes/MapDescription.h"
#include "gameTypes/MapInfo.h"
#include "gameTypes/Nation.h"
#include "gameTypes/ServerType.h"
#include "gameTypes/TeamTypes.h"
#include "gameTypes/VisualSettings.h"
#include "gameData/MaxPlayers.h"
#include "s25util/Singleton.h"
#include <array>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <vector>

namespace AI {
struct Info;
}

class EventManager;
class AIPlayer;
class ClientInterface;
class Game;
class GameEvent;
class GameLobby;
class GamePlayer;
class GameWorldView;
class IGameLobbyController;
class LocalPlayerGCFactory;
class NWFInfo;
class Replay;
class SavedFile;
enum class ConnectState;
struct CreateServerInfo;
struct PlayerGameCommands;
struct ReplayInfo;
namespace warpzone::replays {
class Recorder;
struct StartState;
struct SeatInput;
} // namespace warpzone::replays

enum class ClientState
{
    Stopped,
    Connect,
    Config,
    Loading,
    Loaded,
    Game
};

class GameClient final :
    public Singleton<GameClient, SingletonPolicies::WithLongevity>,
    public GameMessageInterface,
    public GameCommandFactory,
    public ILocalGameState
{
public:
    static constexpr unsigned Longevity = 5;

    GameClient();
    ~GameClient();

    void setInterface(ClientInterface* ci) { this->ci = ci; }
    /// Removes the given interface (if it is not yet overwritten by another one)
    void removeInterface(ClientInterface* ci)
    {
        if(this->ci == ci)
            this->ci = nullptr;
    }
    bool isHost() const override { return clientconfig.isHost; }
    /// Manually set the host status. Normally done in connect call
    void setIsHost(bool isHost) { clientconfig.isHost = isHost; }
    std::string getGameName() const { return clientconfig.gameName; }
    /// s25coop: the port of the server we are connected to (the hosted game's port for the host)
    unsigned short GetServerPort() const { return clientconfig.port; }

    unsigned getPlayerId() const override { return mainPlayer.playerId; }

    /// coopMemberOf: join as a member of this (human) player instead of taking a slot (s25coop)
    bool connect(const std::string& server, const std::string& password, ServerType servertyp, unsigned short port,
                 bool host, bool use_ipv6, uint8_t coopMemberOf = 0xFF);
    /// A member controls the player getPlayerId() together with that player's own client (s25coop)
    bool IsCoopMember() const { return clientconfig.coopMemberOf != 0xFF; }
    /// In the lobby: stop being a player and play leader together with its client instead. The answer arrives as
    /// CI_CoopMembersChanged (and CI_PlayerLeft for our old slot); refused, we stay the player we were
    void JoinCoopMember(uint8_t leader);
    bool IsCoopSwitchPending() const { return coopSwitchPending_ != 0xFF; }
    /// Who plays which player together with it, as the server last told us
    const std::vector<CoopMemberInfo>& GetCoopMembers() const { return coopMembers_; }
    /// Whether the host lets clients join a player as members
    bool AreCoopMembersAllowed() const { return coopMembersAllowed_; }

    /// View toggle (ROADMAP 13d): a co-player of our tribe on another machine and where it looks
    struct CoopView
    {
        /// 0: our player's own client (we are a member), else the member's CoopMemberInfo::id
        uint32_t source = 0;
        std::string name;
        MapPoint pt;
    };
    /// In a running game: does anybody on another machine play our tribe together with us?
    bool HasRemoteCoopPartners() const;
    /// Those co-players that told us where they look, in a stable order (our player's client first, then by member id)
    std::vector<CoopView> GetCoopViews() const;
    /// Tell our co-players where we look (the centre of our main view). Nothing without remote co-players
    void SendCoopView(MapPoint pt);

    /// Start the server and connect to it
    bool hostGame(const CreateServerInfo& csi, const MapDescription& map);
    void run();
    void stop();

    /// Gibt Map-Titel zurück
    const std::string& getMapTitle() const { return mapinfo.title; }
    /// Gibt Pfad zu der Map zurück
    const boost::filesystem::path& getMapPath() const { return mapinfo.filepath; }
    /// The map as the host chose it (not the played-maps copy), if this client hosts.
    const std::optional<MapDescription>& GetHostedMap() const { return hostedMap_; }
    /// Gibt Map-Typ zurück
    MapType getMapType() const { return mapinfo.type; }
    const boost::filesystem::path& getLuaFilePath() const { return mapinfo.luaFilepath; }

    // Initialisiert und startet das Spiel
    void startGame(unsigned random_init);
    /// Called when the game is loaded
    void gameLoaded();

    /// Beendet das Spiel, zerstört die Spielstrukturen
    void exitGame();

    ClientState getState() const { return state; }
    Replay* getReplay();
    std::shared_ptr<const NWFInfo> getNWFInfo() const;
    std::shared_ptr<GameLobby> getGameLobby();
    const AIPlayer* getAIPlayer(unsigned id) const;

    unsigned getGFNumber() const;
    std::chrono::milliseconds getGFLength() const { return DrawClock().gf_length; }
    unsigned getNWFLength() const { return framesinfo.nwf_length; }
    std::chrono::milliseconds getFrameTime() const { return DrawClock().frameTime; }
    /// The living menu background (frontend/MenuShell) runs a world of its own while no game is on and lends the
    /// drawing code (interpolation, animations) its clock and GF. Only used while the client is not in a game;
    /// nullptr ends it. The pointers must stay valid until they are reset.
    void SetShellClock(const FramesInfo* frames, const EventManager* em);
    unsigned getGlobalAnimation(unsigned short max, unsigned char factor_numerator, unsigned char factor_denumerator,
                                unsigned offset);
    unsigned interpolate(unsigned maxVal, const GameEvent* ev) const;
    int interpolate(int x1, int x2, const GameEvent* ev) const;

    void commandChat(const std::string& text, ChatDestination cd);
    void commandSetNation(Nation newNation);
    void commandSetPortrait(unsigned portraitIndex);
    void commandSetTeam(Team newTeam);
    void Command_SetStartWares(std::optional<StartWares> startWares);
    void commandSetColor(unsigned newColor);
    void commandSetReady(bool isReady);

    /// Called internally when the game is ready to start (loaded and all players ready)
    /// And a 2nd time when the GUI is ready which actually starty the game
    void onGameStart();

    void increaseSpeed(bool wraparound = false);
    void decreaseSpeed();
    void setNewSpeed(std::chrono::milliseconds gfLength);
    // Used by tests (stinks, but what to do?)
    std::chrono::milliseconds getGFLengthReq() { return framesinfo.gfLengthReq; }

    /// Lädt ein Replay und startet dementsprechend das Spiel
    bool startReplay(const boost::filesystem::path& path);
    /// s25coop (ROADMAP B11b): plays a Warpzone replay (.wzreplay) in RttR's replay mode, with the map and script of
    /// this installation. seekGF > 0: jump there once the game runs (TakeWzReplaySeek). false: see GetWzReplayError
    bool StartWzReplay(const boost::filesystem::path& path, unsigned seekGF = 0);
    /// Is the replay being played a Warpzone replay?
    bool IsWzReplay() const { return wzPlayback_ != nullptr; }
    /// Its file (empty when none is played)
    boost::filesystem::path GetWzReplayPath() const;
    /// Why the last StartWzReplay failed, for the player
    const std::string& GetWzReplayError() const { return wzReplayError_; }
    /// The GF to jump to after a restart (seeking backwards starts the replay over); 0 = none. Once, and only when
    /// the game runs.
    unsigned TakeWzReplaySeek();
    /// s25coop (ROADMAP B11e2): watch the room warpzone::Bridge watches (Bridge::Watch first). The host's stream is
    /// fed in by PollWzSpectate until its keyframe sets the game up (ClientInterface::CI_GameLoading), then it plays
    /// in replay mode as it arrives. false: see GetWzReplayError
    bool StartWzSpectate();
    /// Before the game runs: hand what arrived to the stream; false when it cannot be followed (GetWzReplayError)
    bool PollWzSpectate();
    bool IsWzSpectating() const;
    /// Stop watching (also before the game was set up; then Stop() alone does nothing)
    void StopWzSpectate();

    /// When a non-empty vector is given then an AI battle with the given AIs is started
    void setAIBattlePlayers(std::vector<AI::Info> aiInfos);
    const std::vector<AI::Info>& getAIBattlePlayers() const { return aiBattlePlayers_; }
    bool isAIBattleModeOn() const { return !aiBattlePlayers_.empty(); }

    /// Fuegt ein GameCommand fuer einen lokal gesteuerten Spieler hinzu.
    /// false, wenn abgelehnt: Pause, Replaymodus, Spieler nicht lokal gesteuert, Spieler besiegt.
    bool AddPlayerGC(uint8_t playerId, gc::GameCommandPtr gc);
    /// Ist dieser Slot von diesem Client aus lokal gesteuert (Mensch)?
    bool IsLocalHumanPlayer(uint8_t playerId) const { return gameCommands_.IsLocalPlayer(playerId); }
    /// GameCommandFactory fuer einen lokal gesteuerten Spieler.
    /// nullptr, wenn der Slot nicht lokal gesteuert wird. Gueltig bis exitGame().
    GameCommandFactory* GetGCFactory(uint8_t playerId);

    /// "Wer handelt gerade?" - waehrend der Verarbeitung EINER Eingabe.
    ///
    /// GameClient ist selbst eine GameCommandFactory, und die Ingame-Fenster bekommen sie in
    /// genau dieser Gestalt herein (dskGameInterface uebergibt GAMECLIENT). Ein Fensterknopf
    /// nennt beim Ausloesen keinen Spieler - ctrlButton::Activate ruft msgButtonClick, und die
    /// rund 30 Fensterklassen, die GameCommands erzeugen, kennen nur ihre Fabrik. Solange
    /// addGC() unbedingt auf getPlayerId() (den Hauptspieler) leitet, handelt JEDER lokale
    /// Spieler an einem Fenster als Spieler 0.
    ///
    /// Diese Klammer setzt den Spieler, fuer den addGC() waehrend ihrer Lebensdauer bucht.
    /// Sie wird vom Eingabepfad gesetzt, der als einziger weiss, WER gerade drueckt
    /// (dskGameInterface::OnPadButton/OnPadMove). Ohne sie ist das Verhalten unveraendert:
    /// addGC() bucht dann wie bisher auf den Hauptspieler.
    ///
    /// Bewusst nicht kopierbar und nur auf dem Stack verwendbar - der Ueberschreibung darf
    /// niemals ein GameCommand entkommen, der spaeter erzeugt wird.
    ///
    /// Der Spieler ist bewusst optional: ein Aufrufer, der eine ZEITVERSETZT entstehende
    /// Kommandoerzeugung klammert (TransmitSettingsIgwAdapter), hat sich den Spieler beim
    /// ausloesenden Ereignis gemerkt - und dort kann "niemand hat etwas gesagt" (Maus,
    /// Tastatur, Einzelspieler) das richtige Ergebnis sein. nullopt bedeutet dann ausdruecklich
    /// "Hauptspieler", statt eine zufaellig offene fremde Klammer durchschlagen zu lassen.
    class ScopedActingPlayer
    {
    public:
        ScopedActingPlayer(GameClient& client, std::optional<uint8_t> playerId)
            : client_(client), previous_(client.explicitActingPlayerId_), hadPrevious_(client.hasExplicitActingPlayer_)
        {
            client_.explicitActingPlayerId_ = playerId;
            client_.hasExplicitActingPlayer_ = true;
        }
        ~ScopedActingPlayer()
        {
            client_.explicitActingPlayerId_ = previous_;
            client_.hasExplicitActingPlayer_ = hadPrevious_;
        }
        ScopedActingPlayer(const ScopedActingPlayer&) = delete;
        ScopedActingPlayer& operator=(const ScopedActingPlayer&) = delete;

    private:
        GameClient& client_;
        std::optional<uint8_t> previous_;
        bool hadPrevious_;
    };
    /// Fuer wen bucht addGC() gerade? nullopt = fuer den Hauptspieler (Normalfall).
    ///
    /// Zwei Quellen, mit festem Vorrang: eine offene ScopedActingPlayer nennt den Spieler
    /// AUSDRUECKLICH und schlaegt den ambienten Fensterbesitz - auch dann, wenn sie nullopt
    /// sagt ("ausdruecklich der Hauptspieler"). Ohne sie gilt der Besitzer des Fensters, in
    /// dessen Namen gerade verarbeitet wird.
    std::optional<uint8_t> GetActingPlayer() const
    {
        return hasExplicitActingPlayer_ ? explicitActingPlayerId_ : windowOwnerPlayerId_;
    }
    /// Der Spieler, der aus dem AMBIENTEN Fensterbesitz faellt. Ohne RAII, weil die Klammer,
    /// die ihn setzt, ihren Vorzustand selbst verwaltet: WindowManager::ScopedWindowOwner meldet
    /// jeden Wechsel ueber dskGameInterface::OnWindowOwnerChanged hierher und stellt den vorigen
    /// Besitzer beim Verlassen wieder her.
    ///
    /// BEFUND C: bewusst ein EIGENES Feld und nicht dasselbe wie das der ScopedActingPlayer.
    /// Solange beide Klammern in denselben Wert schrieben, ueberschrieb eine Besitzklammer, die
    /// innerhalb einer ScopedActingPlayer geoeffnet und geschlossen wurde, deren Wert fuer die
    /// Restlaufzeit der aeusseren Klammer - und keine der beiden konnte das bemerken. Getrennte
    /// Felder mit festem Vorrang machen die Kollision unmoeglich statt bloss unwahrscheinlich.
    void SetWindowOwnerPlayer(std::optional<uint8_t> playerId) { windowOwnerPlayerId_ = playerId; }
    /// Zusaetzlich zum Hauptspieler lokal gesteuerte Slots (Splitscreen).
    /// Muss VOR startGame() gesetzt werden. Nur in einer rein lokalen Partie (ServerType::Local,
    /// Host) und nur fuer Slots gueltig, die zum Spielstart PlayerState::AI sind.
    /// Die Lobby prueft das vorab ueber ValidateAdditionalLocalPlayers und bricht bei einem
    /// Fehler ab; startGame verwirft ansonsten nur noch, was ein Bug hinterlassen hat.
    void SetAdditionalLocalPlayers(std::vector<uint8_t> playerIds);
    /// Vor dem Spielstart: die ANGEFORDERTEN Zusatzslots.
    /// Ab startGame(): die tatsaechlich registrierten - abgeleitet aus gameCommands_, der
    /// einzigen Wahrheit, und bei jedem Ingame-Spielertausch nachgefuehrt.
    const std::vector<uint8_t>& GetAdditionalLocalPlayers() const { return additionalLocalPlayers_; }
    /// s25coop: extra local views that control the MAIN player (couch coop: several people, one tribe).
    /// Unlike additional local players they take no slot and need no registration: their orders go
    /// through the main player's command factory. Set before startGame(); cleared when the game ends.
    /// numSeats: the seats beyond the host's that play the main player (ROADMAP 13f: up to MAX_LOCAL_SEATS - 1).
    /// numViews <= MAX_VIEWPORTS - 1; seat n (pad slot n of the party page) plays in view n % (numViews + 1).
    void SetSharedLocalViews(unsigned numViews, unsigned numSeats)
    {
        sharedLocalViews_ = numViews;
        sharedLocalSeats_ = numSeats;
    }
    void SetSharedLocalViews(unsigned numViews) { SetSharedLocalViews(numViews, numViews); }
    unsigned GetSharedLocalViews() const { return sharedLocalViews_; }
    /// ROADMAP 13g: the slots a co-op mission variant adds for further human tribes (world/CoopSlots), from the
    /// lobby's map and script; empty: none
    const std::vector<unsigned>& GetCoopTribeSlots() const { return coopTribeSlots_; }
    unsigned GetSharedLocalSeats() const { return sharedLocalViews_ ? sharedLocalSeats_ : 0u; }
    /// s25coop: the game being hosted is a campaign mission (one human side). Set before hostGame, cleared by Stop.
    void SetHostingCampaign(bool campaign) { hostingCampaign_ = campaign; }
    bool IsHostingCampaign() const { return hostingCampaign_; }

    /// Prueft eine Anforderung zusaetzlicher lokaler Spieler gegen eine konkrete Lobby.
    /// Rueckgabe: leerer String = gueltig, sonst die Fehlerursache (der Aufrufer bricht ab).
    /// Bewusst statisch und ohne Clientzustand: ohne Singleton und ohne Netzwerk testbar.
    static std::string ValidateAdditionalLocalPlayers(const GameLobby& lobby, unsigned mainPlayerId,
                                                      const std::vector<uint8_t>& playerIds, bool isAIBattle);
    /// Konfiguriert die angeforderten Slots als Dummy-KI-Platzhalter fuer lokale Menschen.
    /// Vorbedingung: ValidateAdditionalLocalPlayers hat "" geliefert.
    static void ApplyAdditionalLocalPlayers(IGameLobbyController& lobbyController,
                                            const std::vector<uint8_t>& playerIds);

    void setPause(bool pause);
    void togglePause() { setPause(!framesinfo.isPaused); }
    /// Hide or show the fog-of-war. Only in replay mode
    void setReplayFOW(bool hideFOW);
    /// Return whether we are in replay mode and fog-of-war is disabled
    bool isReplayFOWDisabled() const;
    /// Gibt Replay-Ende (GF) zurück
    unsigned getLastReplayGF() const;
    /// Wandelt eine GF-Angabe in eine Zeitangabe um (HH:MM:SS oder MM:SS wenn Stunden = 0)
    std::string formatGFTime(unsigned gf) const override;

    /// Gibt Replay-Dateiname zurück
    const boost::filesystem::path& getReplayFilename() const;
    /// Wird ein Replay abgespielt?
    bool isReplayModeOn() const { return replayMode; }
    /// The game exists and ran its start (map script's onStart included)
    bool IsGameStarted() const;

    /// Is tournament mode activated (0 if not)? Returns the durations of the tournament mode in gf otherwise
    unsigned getTournamentModeDuration() const;

    void skipGF(unsigned gf, GameWorldView& gwv);

    /// Changes the player ingame (for replay or debugging)
    void changePlayerIngame(unsigned char playerId1, unsigned char playerId2);
    /// Sends a request to swap places with the requested player. Only for debugging!
    void requestSwapToPlayer(unsigned char newId);

    /// Spiel pausiert?
    bool isPaused() const { return framesinfo.isPaused; }
    /// Schreibt Header der Save-Datei
    bool saveToFile(const boost::filesystem::path& filepath);
    /// Visuelle Einstellungen aus den richtigen ableiten
    void resetVisualSettings();
    void systemChat(const std::string& text) override;
    void systemChat(const std::string& text, unsigned char fromPlayerIdx);

    /// Toggle current player to be an AI player of the given type
    void toggleHumanAIPlayer(const AI::Info& aiInfo);
    /// s25coop (B7 online): host only, in a game: a tribe whose client left and that only has the idle stand-in
    /// (Dummy) gets this AI instead. Only the host runs AIs, so nobody else needs to know. False if not possible.
    bool HandLeftPlayerToAI(unsigned playerId, const AI::Info& aiInfo);
    /// Is this a tribe whose client left the running game and that nobody plays now (idle)?
    bool IsLeftPlayerIdle(unsigned playerId) const;

    NetworkPlayer& getMainPlayer() { return mainPlayer; }

private:
    /// Create an AI player for the current world
    std::unique_ptr<AIPlayer> createAIPlayer(unsigned playerId, const AI::Info& aiInfo);

    /// Add the gamecommand. Return true in success, false otherwise (paused, or defeated)
    bool addGC(gc::GameCommandPtr gc) override;

    unsigned getNumPlayers() const;
    /// Liefert einen Player zurück
    GamePlayer& getPlayer(unsigned id);

    /// The moon shown while loading or saving (nothing without a video driver)
    void DrawWaitCursor();
    /// Versucht einen neuen GameFrame auszuführen, falls die Zeit dafür gekommen ist
    void executeGameFrame();
    void executeGameFrameReplay();
    void ExecuteGameFrame_WzReplay();
    void ExecuteGameFrame_WzSpectate();
    /// Spectator: moves what the bridge received into the stream (until the game runs: up to its keyframe only)
    bool FeedWzSpectator(bool keyframeOnly);
    void executeNWF();
    /// Filtert aus einem Network-Command-Paket alle Commands aus und führt sie aus, falls ein Spielerwechsel-Command
    /// dabei ist, füllt er die übergebenen IDs entsprechend aus
    void executeAllGCs(uint8_t playerId, const PlayerGameCommands& gcs);
    /// Sendet ein NC-Paket ohne Befehle
    void sendNothingNC(uint8_t player = 0xFF);

    /// Führt notwendige Dinge für nächsten GF aus
    void nextGF(bool wasNWF);
    /// Checks if its time for autosaving (if enabled) and does it
    void handleAutosave();

    /// Interpolate implementation for generic types
    /// Returns x in [x1, x2] according to the current time in the range of the events duration.
    template<typename T>
    T doInterpolate(T x1, T x2, const GameEvent& ev) const;

    //  Netzwerknachrichten
    RTTR_IGNORE_OVERLOADED_VIRTUAL
    bool onGameMessage(const GameMessage_Ping& msg) override;

    bool onGameMessage(const GameMessage_Server_TypeOK& msg) override;
    bool onGameMessage(const GameMessage_Server_Password& msg) override;
    bool onGameMessage(const GameMessage_Server_Name& msg) override;
    bool onGameMessage(const GameMessage_Server_Start& msg) override;
    bool onGameMessage(const GameMessage_Chat& msg) override;
    bool onGameMessage(const GameMessage_Server_Async& msg) override;
    bool onGameMessage(const GameMessage_Countdown& msg) override;
    bool onGameMessage(const GameMessage_CancelCountdown& msg) override;

    bool onGameMessage(const GameMessage_Player_Id& msg) override;
    bool onGameMessage(const GameMessage_Coop_JoinMember& msg) override;
    bool onGameMessage(const GameMessage_Coop_Members& msg) override;
    bool onGameMessage(const GameMessage_Coop_Removed& msg) override;
    bool onGameMessage(const GameMessage_Coop_TakeOver& msg) override;
    bool onGameMessage(const GameMessage_Coop_View& msg) override;
    bool onGameMessage(const GameMessage_Player_List& msg) override;
    bool onGameMessage(const GameMessage_Player_Name& msg) override;
    bool onGameMessage(const GameMessage_Player_Portrait& msg) override;
    bool onGameMessage(const GameMessage_Player_State& msg) override;
    bool onGameMessage(const GameMessage_Player_Nation& msg) override;
    bool onGameMessage(const GameMessage_Player_Team& msg) override;
    bool onGameMessage(const GameMessage_Player_StartWares& msg) override;
    bool onGameMessage(const GameMessage_Player_Color& msg) override;
    bool onGameMessage(const GameMessage_Player_Kicked& msg) override;
    bool onGameMessage(const GameMessage_Player_Ping& msg) override;
    bool onGameMessage(const GameMessage_Player_New& msg) override;
    bool onGameMessage(const GameMessage_Player_Ready& msg) override;
    bool onGameMessage(const GameMessage_Player_Swap& msg) override;

    bool onGameMessage(const GameMessage_Map_Info& msg) override;
    bool onGameMessage(const GameMessage_Map_Data& msg) override;
    bool onGameMessage(const GameMessage_Map_ChecksumOK& msg) override;

    bool onGameMessage(const GameMessage_Pause& msg) override;
    bool onGameMessage(const GameMessage_SkipToGF& msg) override;
    bool onGameMessage(const GameMessage_Server_NWFDone& msg) override;
    bool onGameMessage(const GameMessage_GameCommand& msg) override;

    bool onGameMessage(const GameMessage_GGSChange& msg) override;
    bool onGameMessage(const GameMessage_RemoveLua& msg) override;

    bool onGameMessage(const GameMessage_GetAsyncLog& msg) override;
    RTTR_POP_DIAGNOSTIC

    /// Report the error and stop
    void onError(ClientError error);
    /// Advance to new connect state
    void advanceState(ConnectState newState);
    /// Verifies that the current connect state matches the expected one
    /// On error the error is reported and the connection terminated as likely the server is faulty
    bool verifyState(ConnectState expectedState);

    bool createLobby();

    /// Wird aufgerufen, wenn der Server gegangen ist (Verbindung verloren, ungültige Nachricht etc.)
    void serverLost();

    // Replaymethoden

    /// Schreibt den Header der Replaydatei
    void startReplayRecording(unsigned random_init);
    void writePlayerInfo(SavedFile& file);

public:
    /// Virtuelle Werte der Einstellungsfenster, die aber noch nicht wirksam sind, nur um die
    /// Verzögerungen zu verstecken - JE SPIELER-SLOT.
    ///
    /// Bis Phase 4c war das EIN Feld fuer den ganzen Client. Bei mehreren lokalen Spielern war
    /// das kein Anzeigefehler, sondern Datenverlust im Spielzustand: die fuenf
    /// Wirtschaftsfenster laden ihre Regler beim Oeffnen HIERAUS und bauen beim Senden ihr
    /// Kommando ebenfalls HIERAUS. Bewegte Spieler 1 einen einzigen Regler, uebertrug er damit
    /// die vollstaendige Einstellungsgruppe des HAUPTSPIELERS auf sich selbst - gemessen:
    ///     Spieler 1 vorher : 10 5 5 5 8 8 8 8
    ///     Spieler 1 nachher:  1 0 0 0 0 0 0 0
    /// - und ueberschrieb hinterher auch noch den Anzeigezustand des Hauptspielers.
    ///
    /// Array ueber MAX_PLAYERS statt Map ueber die lokalen Spieler, obwohl es hoechstens
    /// MAX_VIEWPORTS lokale Spieler gibt:
    ///   * Es muss fuer JEDE gueltige Spieler-Id ein Eintrag da sein, nicht nur fuer die lokal
    ///     gesteuerten. Im Replaymodus setzt changePlayerIngame den Betrachter auf einen
    ///     beliebigen Slot - auch auf einen KI-Slot - und die Fenster lesen dann dessen
    ///     Anzeigewerte. Eine Map ueber die lokalen Spieler haette dort kein Ergebnis und
    ///     brauchte einen Rueckfallwert, also genau die stille Falschanzeige, die hier
    ///     abgestellt wird.
    ///   * Es gibt keine Reihenfolgeabhaengigkeit zur Registrierung der lokalen Spieler:
    ///     startGame() befuellt die Werkseinstellungen, bevor irgendein Fenster existiert.
    ///   * MAX_PLAYERS ist 8 und VisualSettings ist ein paar Dutzend Byte gross - die
    ///     ungenutzten Slots kosten nichts, und der Rest des Codes haelt Spielerzustand
    ///     genauso (PostManager, EconomyModeHandler, ctrlPreviewMinimap).
    // TODO: Move to viewer
    VisualSettings& GetVisualSettings(unsigned playerId);
    const VisualSettings& GetVisualSettings(unsigned playerId) const;
    /// Werkseinstellungen desselben Slots ("Standard"-Knopf der Wirtschaftsfenster).
    const VisualSettings& GetDefaultSettings(unsigned playerId) const;
    /// skip ahead how many gf?
    unsigned skiptogf;

private:
    /// Siehe GetVisualSettings(). Index = Spieler-Slot.
    std::array<VisualSettings, MAX_PLAYERS> visualSettings_{}, defaultSettings_{};

    NetworkPlayer mainPlayer;

    ClientState state;
    ConnectState connectState;

    /// Game state itself (valid during LOADING and GAME state)
    std::shared_ptr<Game> game;
    /// NWF info
    std::shared_ptr<NWFInfo> nwfInfo;
    /// Game lobby (valid during CONFIG state)
    std::shared_ptr<GameLobby> gameLobby;

    class ClientConfig
    {
    public:
        ClientConfig() { clear(); }
        void clear();

        std::string server;
        std::string gameName;
        std::string password;
        ServerType servertyp;
        unsigned short port;
        bool isHost;
        /// Player to join as a member, 0xFF = none
        uint8_t coopMemberOf;
        /// The game was full and we asked to play the host's tribe instead: a refusal means "full" (s25coop)
        bool autoCoopMember = false;
    } clientconfig;

    MapInfo mapinfo;
    /// The map (and script) hostGame was given, before the copy into the played maps (warp remembers it).
    std::optional<MapDescription> hostedMap_;

    FramesInfoClient framesinfo;
    /// See SetShellClock
    const FramesInfo* shellFrames_ = nullptr;
    const EventManager* shellEm_ = nullptr;
    bool UsesShellClock() const;
    const FramesInfo& DrawClock() const;

    ClientInterface* ci;

    /// GameCommands, die vom Client noch an den Server gesendet werden müssen - je lokalem Spieler
    LocalPlayerCommands gameCommands_;
    /// Zusaetzlich (neben mainPlayer) lokal gesteuerte Slots. Vor dem Spielstart gesetzt,
    /// in startGame() validiert, danach unveraenderlich.
    std::vector<uint8_t> additionalLocalPlayers_;
    /// See SetSharedLocalViews
    unsigned sharedLocalViews_ = 0;
    unsigned sharedLocalSeats_ = 0;
    std::vector<unsigned> coopTribeSlots_;
    /// See SetHostingCampaign
    bool hostingCampaign_ = false;
    /// Je lokalem Spieler eine GameCommandFactory (Injektionspunkt fuer die spaetere UI-Phase)
    std::map<uint8_t, std::unique_ptr<LocalPlayerGCFactory>> localGCFactories_;
    /// Siehe ScopedActingPlayer. Gilt nur zusammen mit hasExplicitActingPlayer_.
    std::optional<uint8_t> explicitActingPlayerId_;
    /// Steht gerade eine ScopedActingPlayer offen? Noetig, weil nullopt dort eine BEDEUTUNG hat
    /// ("ausdruecklich der Hauptspieler") und deshalb nicht "nichts gesagt" heissen kann.
    bool hasExplicitActingPlayer_ = false;
    /// Siehe SetWindowOwnerPlayer. Ausserhalb jeder Besitzklammer nullopt.
    std::optional<uint8_t> windowOwnerPlayerId_;
    /// Legt die Menge der lokal gesteuerten Spieler fest (in startGame, vor CI_GameLoading).
    /// false, wenn ein angeforderter Zusatzslot NICHT registriert werden konnte - der Aufrufer
    /// bricht den Spielstart dann mit ClientError::LocalPlayerSetup ab, statt still als
    /// Einzelspieler weiterzumachen.
    [[nodiscard]] bool SetupLocalPlayers();
    /// Fuehrt die clientlokale Buchhaltung (Kommandopuffer, GC-Factories, additionalLocalPlayers_)
    /// nach einem bereits vollzogenen Ingame-Spielertausch nach. Veraendert KEINEN Weltzustand.
    void OnPlayerSlotsSwappedIngame(uint8_t playerId1, uint8_t playerId2);
    /// Setzt additionalLocalPlayers_ auf die tatsaechlich registrierten Slots ausser dem Hauptspieler.
    void RefreshAdditionalLocalPlayers();

    std::unique_ptr<ReplayInfo> replayinfo;
    bool replayMode;
    /// s25coop (ROADMAP B11): the Warpzone replay of a game started from a map, beside the .rpl
    std::unique_ptr<warpzone::replays::Recorder> wzReplay_;
    /// Closes the recording and hands it to the account upload (B11c)
    void EndWzReplayRecording();
    void StartWzReplayRecording(unsigned random_init);
    void BeginWzReplayTick();
    /// s25coop (ROADMAP B11b): the Warpzone replay being played
    struct WzPlayback;
    std::unique_ptr<WzPlayback> wzPlayback_;
    /// Inside a call into libwarpzone's player: Stop() parks the playback in wzPlaybackStopped_ until it returned
    bool wzPlaybackBusy_ = false;
    std::unique_ptr<WzPlayback> wzPlaybackStopped_;
    std::string wzReplayError_;
    bool SetupWzReplayGame(const warpzone::replays::StartState& start);
    void StepWzReplay(uint64_t tick, const std::vector<warpzone::replays::SeatInput>& inputs);

    // s25coop
    std::vector<CoopMemberInfo> coopMembers_;
    bool coopMembersAllowed_ = false;
    /// Leader we asked to join from the lobby, 0xFF = none
    uint8_t coopSwitchPending_ = 0xFF;
    /// We were a member and took over our player when its client left: may still be catching up like a member
    bool tookOverCoopPlayer_ = false;
    /// Where our remote co-players look, by CoopView::source
    std::map<uint32_t, MapPoint> coopViews_;
    /// Is source still one of our co-players (as the members list says)?
    bool IsCoopPartner(uint32_t source) const;

    /// Configured players for an AI battle.
    std::vector<AI::Info> aiBattlePlayers_;
};

///////////////////////////////////////////////////////////////////////////////
// Makros / Defines
#define GAMECLIENT GameClient::inst()
