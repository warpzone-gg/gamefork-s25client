// Copyright (C) 2026 s25coop contributors
//
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <boost/filesystem/path.hpp>

namespace frontend {

/// s25coop (ROADMAP 13c, resume from a replay): a replay (classic .rpl or .wzreplay) stopped at any frame can be
/// played on as a new game. RttR replays are deterministic, so the replay's world at this frame IS the game at
/// this frame: it is written as an ordinary savegame and handed over like one. On that save's party page the
/// recorded players' tribes, new players and computer players take the seats, locally or online.
/// Not for a watched live game (spectators, B11e) and not before the replayed game runs.
bool CanPlayOnFromReplay();
/// The savegame PlayOnFromReplay writes: "<map> (replay <game time>).sav" in the save folder.
boost::filesystem::path ReplayResumeSavePath();
/// Writes the replay's world at this frame as a savegame to filepath (no menus; coop-net tests use it directly).
bool SaveReplayToPlayOn(const boost::filesystem::path& filepath);
/// Writes the savegame of ReplayResumeSavePath, leaves the replay and opens the save's page in the new menus (Home >
/// Load with this save selected), from where it starts like any other save. False when it could not save: the replay
/// goes on then.
bool PlayOnFromReplay();

} // namespace frontend
