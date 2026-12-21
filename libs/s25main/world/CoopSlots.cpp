// Copyright (C) 2026 s25coop contributors
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "CoopSlots.h"
#include "gameData/MaxPlayers.h"
#include <boost/filesystem/operations.hpp>
#include <boost/nowide/fstream.hpp>
#include <algorithm>
#include <iterator>
#include <limits>
#include <regex>
#include <string>

namespace coop {

std::vector<StartPosition> ReadExtraStartPositions(const boost::filesystem::path& luaFile)
{
    std::vector<StartPosition> result;
    boost::system::error_code ec;
    if(luaFile.empty() || !boost::filesystem::is_regular_file(luaFile, ec))
        return result;
    boost::nowide::ifstream file(luaFile);
    const std::string script((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    // Read as text, never run: host and clients (Linux and Windows alike) must get exactly the same slots, and a
    // script must not be able to stall or crash the lobby. So the table is a literal of plain integers:
    //     coopStartPositions = {{x = 20, y = 30}, {x = 40, y = 12}}
    static const std::regex declaration(R"((^|\n)\s*coopStartPositions\s*=\s*\{)");
    static const std::regex entry(
      R"(^\s*\{\s*x\s*=\s*(\d{1,5})\s*,\s*y\s*=\s*(\d{1,5})\s*(?:,\s*slot\s*=\s*(\d{1,2})\s*)?,?\s*\}\s*,?)");
    std::smatch m;
    if(!std::regex_search(script, m, declaration))
        return result;
    auto it = m[0].second;
    while(result.size() < MAX_PLAYERS && std::regex_search(it, script.cend(), m, entry))
    {
        const unsigned long x = std::stoul(m[1].str()), y = std::stoul(m[2].str());
        if(x > std::numeric_limits<MapCoord>::max() || y > std::numeric_limits<MapCoord>::max())
            break;
        StartPosition pos{MapPoint(static_cast<MapCoord>(x), static_cast<MapCoord>(y)), std::nullopt};
        if(m[3].matched)
            pos.slot = static_cast<unsigned>(std::stoul(m[3].str()));
        result.push_back(pos);
        it = m[0].second;
    }
    return result;
}

std::vector<unsigned> TribeSlots(const unsigned headerPlayers, const boost::filesystem::path& luaFile)
{
    std::vector<unsigned> slots;
    unsigned next = headerPlayers;
    for(const StartPosition& pos : ReadExtraStartPositions(luaFile))
    {
        if(pos.slot)
        {
            if(*pos.slot > 0 && *pos.slot < headerPlayers)
                slots.push_back(*pos.slot);
        } else if(next < MAX_PLAYERS)
            slots.push_back(next++);
    }
    return slots;
}

unsigned NumPlayersWithExtras(const unsigned headerPlayers, const boost::filesystem::path& luaFile)
{
    const auto extras = ReadExtraStartPositions(luaFile);
    const auto added = std::count_if(extras.begin(), extras.end(), [](const StartPosition& p) { return !p.slot; });
    return std::min<unsigned>(MAX_PLAYERS, headerPlayers + static_cast<unsigned>(added));
}

} // namespace coop
