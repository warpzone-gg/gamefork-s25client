// Copyright (C) 2026 s25coop contributors
//
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <string>

/// Switching to another game from a running warp match (ROADMAP item 11 O2/O4, docs/kit.md "Switching games" and
/// "Seamless switching"). Offline and on the host the warp menu calls Begin; guests follow the host's messages on
/// the warp channel (prepare / room / go / abort, and the older "warp"). Where the target game can start in
/// standby, this game plays on while it loads and quits once it took over (saving first); otherwise the classic
/// hand-off starts the target and this game quits at once.
namespace warpzone::switching {

/// Offline or as the host of an online warp match: switch everybody to `to`. false + error when it cannot.
bool Begin(const std::string& to, std::string* error);
/// A switch is under way (the warp menu offers no other).
bool Busy();
/// The match ends (or the game quits) while a switch is under way: call it off for everybody.
void Cancel(const std::string& reason);
/// Every frame: the switch, the warp channel, the guests' game lists.
void Tick();
/// The line to show while the target game loads ("… is loading · 7 s"), empty = none.
std::string StatusLine();
/// Host: the guests' playable game lists as wz_warp_switchable_json wants them ([["id",…],…]), "" = none.
std::string RemotePlayable();
/// The current game is an online match through a Warpzone room (as host or guest).
bool Online();
bool IsGuest();

/// The warp-channel message type of a JSON message ("prepare", "room", "go", …), empty if none (tests).
std::string MessageType(const std::string& json);

} // namespace warpzone::switching
