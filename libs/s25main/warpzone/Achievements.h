// Copyright (C) 2026 s25coop contributors
//
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <set>
#include <string>
#include <utility>
#include <vector>

/// Achievements per seat (ROADMAP item 10, B10; docs/integration.md "Achievements" of the platform). Every local
/// player of a game earns them on their own Warpzone account, offline too (the library journals and sends them).
/// The ids are declared in packaging/warpzone/s25coop.toml ([[achievements]]).
namespace warpzone::achievements {

/// The accounts playing on this machine in the game that starts now, with the player (tribe) each plays (the
/// party page's seats; nobody given = the primary account on every local tribe).
void SetSeatAccounts(std::vector<std::pair<unsigned, std::string>> seats);
/// What SetSeatAccounts got last (the replay header's participants, B11c).
std::vector<std::pair<unsigned, std::string>> SeatAccounts();
/// Watching a replay earns nothing.
void SetMuted(bool muted);

/// Everybody playing here earns it (only those on these tribes when given); newly earned ones are queued for the
/// game to show. Nothing without Warpzone accounts (accounts::Active: the game, never tests or tools).
void Unlock(const std::string& id, const std::set<unsigned>* onlyPlayers = nullptr);
/// The display names of achievements newly earned since the last call (shown once in the game).
std::vector<std::string> TakeNewlyEarned();

/// The game's events.
void OnChapterCompleted();
void OnCampaignCompleted(const std::string& campaignUid);
/// Tribes that won and are played here; together: also a co-player of somebody's tribe online.
void OnWin(const std::set<unsigned>& winners, bool coopMember);

/// The player-facing name of an id (English source text, translated by the caller's catalog).
const char* NameOf(const std::string& id);

} // namespace warpzone::achievements
