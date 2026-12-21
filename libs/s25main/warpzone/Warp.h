// Copyright (C) 2026 s25coop contributors
//
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <boost/filesystem/path.hpp>
#include <map>
#include <string>
#include <vector>

/// Warp mode (ROADMAP item 10, B5; docs/kit.md "Warp mode" of the platform): started with --warpzone-warp (or the
/// launcher's "Start games in warp mode"), the game skips its menus and continues where the same players left
/// off. "Where" is the newest save of the last run of that player set, kept in the synced key "_wz.warp" of the
/// primary account ({"<player set key>": {"save": "<file name>", "updated_at": n}}), so it follows the players to
/// other devices together with the save itself (B4).
namespace warpzone::warp {

/// Read the launch arguments (main, after accounts::Enable). Without libwarpzone: never warp.
void ReadLaunch(const std::vector<std::string>& args);
/// This start asked for warp mode; true once (the title page takes it).
bool TakeLaunchRequest();
/// Online warp (ROADMAP item 11): who this start is in the match.
enum class OnlineRole
{
    None,
    /// Host the match: --warpzone-host, or a hand-off whose room says host:true.
    Host,
    /// Join the host's match: --warpzone-join/--warpzone-code, or a hand-off room with host:false.
    Join
};
OnlineRole LaunchRole();
/// Join: the room to join ("<id>" or "<id>#<secret>"), empty while unknown (a standby waits for the host's).
std::string LaunchRoom();
bool LaunchRoomIsCode();
/// The room's join code that comes with a switch (may be empty).
std::string LaunchRoomCode();
/// A standby learned the room to join from the host (id or "id#secret", and its code).
void SetLaunchRoom(const std::string& room, const std::string& code);
/// This start came through a hand-off (a game switch) rather than the launcher's buttons.
bool LaunchIsHandoff();
/// The launch's command line (the standby reads it again).
const std::vector<std::string>& LaunchArgs();

/// The current game is an online warp match: guests ready by themselves, the host starts once they are in.
void SetOnlineWarp(bool on);
bool OnlineWarp();
/// The host page that creates the match presses "Create Game" by itself once.
void RequestAutoHost();
bool TakeAutoHost();
/// The room the host opens for an online warp match: "public" from the launcher's Host button, "unlisted" when the
/// guests get its code with the switch.
std::string WarpRoomVisibility();

/// A new match when the player set has no save yet: the map and computer level of their last new match (kept in
/// "_wz.warp" with the save), else a default map with easy computer players. Empty map = no usable map here.
struct NewGame
{
    std::string map;
    /// The map's script, empty = none.
    std::string lua;
    unsigned aiLevel = 0;
};
NewGame NewGameSettings();
/// Remember the map and computer level of a new match the player set starts (warp or not), queued for sync.
void RememberNewGame(const std::string& map, const std::string& lua, unsigned aiLevel);
/// JSON helpers (tests).
NewGame NewGameOf(const std::string& stateJson, const std::string& setKey);
std::string WithNewGame(const std::string& stateJson, const std::string& setKey, const NewGame& game,
                        long long updatedAt);

/// The local accounts playing, in seat order (at least "primary").
const std::vector<std::string>& Players();
/// The players the launcher named (--warpzone-players), empty when it named none.
const std::vector<std::string>& LaunchPlayers();

/// The save warp continues: the player set's last one if it is here, "cloud:<blob>" when it is only in the
/// account (the load page downloads it), else the newest save; empty = none. The player set is the launch's
/// --warpzone-players (else the primary account); the state lives in the primary account only, for now.
/// stateOnly: no fallback to the newest save (an online match continues only its own save).
boost::filesystem::path ResumeTarget(bool stateOnly = false);
/// The party page starts the game by itself once (set when warp opened a save). The request lapses after half a
/// minute and when the player is back in a menu (ClearAutoStart), so no later, unrelated game starts by itself.
void RequestAutoStart();
bool TakeAutoStart();
void ClearAutoStart();
/// The running game was started by warp: START/ESC open the warp menu (B6). Cleared back in the menus.
void SetInWarpGame(bool on);
bool InWarpGame();
/// The warp menu sent the players to the menus to change the mode or the players ("Change mode", "Players"): the
/// game they start from there is a warp game again. Cleared when Home is reached without such a route.
void SetWarpReturn(bool on);
bool WarpReturn();

/// The warp menu's actions with labels in the player's language ("resume", "mode", "switch", "players", "quit").
struct MenuBinding
{
    std::string action, label, button, key;
    bool hold = false;
};
std::vector<MenuBinding> MenuBindings();
std::vector<MenuBinding> ParseMenuBindings(const std::string& json);

/// Other Warpzone games everyone here can play: id and name (scans for game data: not on the frame loop).
struct SwitchTarget
{
    std::string id, name;
    bool installed = false;
};
/// remoteJson: the other machines' playable lists ([["id",…],…]) in an online match, empty offline.
std::vector<SwitchTarget> SwitchableGames(const std::string& remoteJson = "");
std::vector<SwitchTarget> ParseSwitchable(const std::string& json);
/// Hand the players over to another game and start it; true = started, the game should quit now.
/// roomJson: the hand-off's room ({"id","host"}), empty = none.
bool SwitchTo(const std::string& gameId, std::string* error = nullptr, const std::string& roomJson = "");
/// The local players for a hand-off: [{"account","device","seat"}].
std::string HandoffPlayersJson();

/// At exit: the newest save written in this run becomes the player set's warp state.
/// true = it changed (and waits in the queue).
bool RememberState(long long sessionStart);

/// The state JSON (exposed for tests): the save name of a player set, or empty.
std::string SaveOf(const std::string& stateJson, const std::string& setKey);
std::string WithSave(const std::string& stateJson, const std::string& setKey, const std::string& save,
                     long long updatedAt);

} // namespace warpzone::warp
