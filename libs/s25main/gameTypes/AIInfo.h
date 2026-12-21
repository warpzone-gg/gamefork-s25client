// Copyright (C) 2005 - 2021 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <cstdint>
class Serializer;

namespace AI {
enum class Level : uint8_t
{
    Easy,
    Medium,
    Hard,
    Strong ///< s25coop: tuned in the arena (doc/ai/arena.md), added after Hard so old saves keep their levels
};
/// s25coop: whether the lobby offers Strong. A tuned level stays off until the arena shows it clearly beats Hard
/// (doc/ai/arena.md); it is then reachable only through ai-battle and map scripts (setAI(4)).
constexpr bool strongInLobby = true;
constexpr auto maxEnumValue(Level)
{
    return Level::Strong;
}

enum class Type : uint8_t
{
    Dummy,
    Default
};
constexpr auto maxEnumValue(Type)
{
    return Type::Default;
}

struct Info
{
    Type type;
    Level level;
    Info(Type t = Type::Dummy, Level l = Level::Easy) : type(t), level(l) {}
    Info(Serializer& ser);
    void serialize(Serializer& ser) const;

    bool operator==(const Info& rhs) const noexcept { return type == rhs.type && level == rhs.level; }
};
} // namespace AI
