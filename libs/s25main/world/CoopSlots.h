// Copyright (C) 2026 s25coop contributors
//
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "gameTypes/MapCoordinates.h"
#include <boost/filesystem/path.hpp>
#include <optional>
#include <vector>

/// Co-op campaign for several factions (ROADMAP 13g, G1): a mission script may give the map more player slots than
/// its header has, one per extra start position, so every co-op player gets a tribe of their own. The script declares
/// them at the start of a line as a literal table of integers (read as text, never run, so every machine and
/// platform gets the same slots):
///
///     coopStartPositions = {{x = 20, y = 30}, {x = 40, y = 12}, {x = 9, y = 50, slot = 2}}
///
/// An entry with `slot` gives that slot of the map (one without a start position of its own) a start position; the
/// others add slots after the map's own, in order: slot header + i starts at the i-th of them. Server, clients, the map loader and the headless runner all read it the same
/// way, so the slot count and HQs agree everywhere. Capped at MAX_PLAYERS slots in all.
namespace coop {

struct StartPosition
{
    MapPoint pt;
    /// A slot of the map itself; empty: a new slot after them
    std::optional<unsigned> slot;
};

/// The extra start positions `luaFile` declares (empty: none, no script, or not readable)
std::vector<StartPosition> ReadExtraStartPositions(const boost::filesystem::path& luaFile);
/// The slots the extra tribes of `luaFile` play on a map whose header has `headerPlayers` (slot 0 not included)
std::vector<unsigned> TribeSlots(unsigned headerPlayers, const boost::filesystem::path& luaFile);
/// Player slots of a map whose header has `headerPlayers`, with the extra ones of `luaFile`
unsigned NumPlayersWithExtras(unsigned headerPlayers, const boost::filesystem::path& luaFile);

} // namespace coop
