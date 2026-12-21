// Copyright (C) 2005 - 2021 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "gameTypes/AIInfo.h"
#include <boost/filesystem/path.hpp>
#include <string>
#include <vector>

/// Parse --ai flags specified in the command line
std::vector<AI::Info> parseAIOptions(const std::vector<std::string>& aiOptions);

/// Tries to start a game (map, savegame, replay, or ai-battle) and returns whether this was successfull
/// numLocalPlayers > 1 additionally puts slots 1..numLocalPlayers-1 under local (splitscreen) control.
/// The caller must have clamped it to MAX_VIEWPORTS (world/ViewportLayout.h): there is one view per local
/// player, and a local player without a view has neither an input device nor an AI.
/// sharePlayer (s25coop): the extra local players get views on the MAIN player instead of slots of their own.
bool quickStartGame(const boost::filesystem::path& mapOrReplayPath, const std::vector<std::string>& ais,
                    unsigned numLocalPlayers = 1, bool sharePlayer = false);
