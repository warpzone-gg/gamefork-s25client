// Copyright (C) 2026 s25coop contributors
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "TestInput.h"
#include "buildings/nobBaseMilitary.h"
#include "GamePlayer.h"
#include "buildings/nobBaseWarehouse.h"
#include "helpers/EnumRange.h"
#include "lua/LuaHelpers.h"
#include "pathfinding/FindPathForRoad.h"
#include "world/GameWorld.h"
#include "nodeObjs/noFlag.h"
#include "gameData/BuildingConsts.h"
#include <kaguya/kaguya.hpp>
#include <algorithm>
#include <set>

TestInput::TestInput(const GameWorld& world) : world_(world), queues_(world.getNumPlayers()) {}

void TestInput::Register(kaguya::State& state)
{
    state["TestInput"].setClass(kaguya::UserdataMetatable<TestInput>()
                                  .addFunction("SetBuildingSite", &TestInput::SetBuildingSite)
                                  .addFunction("DestroyBuilding", &TestInput::DestroyBuilding)
                                  .addFunction("SetFlag", &TestInput::SetFlag)
                                  .addFunction("DestroyFlag", &TestInput::DestroyFlag)
                                  .addFunction("BuildRoad", &TestInput::BuildRoad)
                                  .addFunction("ConnectFlags", &TestInput::ConnectFlags)
                                  .addFunction("ConnectToNetwork", &TestInput::ConnectToNetwork)
                                  .addFunction("Attack", &TestInput::Attack)
                                  .addFunction("CallSpecialist", &TestInput::CallSpecialist)
                                  .addFunction("GetFlagPos", &TestInput::getFlagPos)
                                  .addFunction("FindBuildingSpot", &TestInput::FindBuildingSpot)
                                  .addFunction("FindAttackTarget", &TestInput::FindAttackTarget)
                                  .addFunction("Finish", &TestInput::Finish));
}

std::vector<gc::GameCommandPtr> TestInput::fetchGameCommands(unsigned playerId)
{
    std::vector<gc::GameCommandPtr> result;
    std::swap(result, queues_.at(playerId).gcs);
    return result;
}

TestInput::Queue& TestInput::queueFor(unsigned player)
{
    lua::assertTrue(player < queues_.size(), "test: invalid player " + std::to_string(player));
    return queues_[player];
}

MapPoint TestInput::toPoint(unsigned x, unsigned y) const
{
    lua::assertTrue(x < world_.getWidth() && y < world_.getHeight(),
                    "test: point " + std::to_string(x) + "," + std::to_string(y) + " is outside the map");
    return MapPoint(x, y);
}

bool TestInput::SetBuildingSite(unsigned player, unsigned x, unsigned y, lua::SafeEnum<BuildingType> bld)
{
    return queueFor(player).SetBuildingSite(toPoint(x, y), bld);
}

bool TestInput::DestroyBuilding(unsigned player, unsigned x, unsigned y)
{
    return queueFor(player).DestroyBuilding(toPoint(x, y));
}

bool TestInput::SetFlag(unsigned player, unsigned x, unsigned y)
{
    return queueFor(player).SetFlag(toPoint(x, y));
}

bool TestInput::DestroyFlag(unsigned player, unsigned x, unsigned y)
{
    return queueFor(player).DestroyFlag(toPoint(x, y));
}

bool TestInput::BuildRoad(unsigned player, unsigned x, unsigned y, const std::string& route)
{
    Queue& queue = queueFor(player);
    const MapPoint start = toPoint(x, y);
    lua::assertTrue(!route.empty(), "test: empty road route");
    std::vector<Direction> dirs;
    dirs.reserve(route.size());
    for(const char c : route)
    {
        lua::assertTrue(c >= '0' && c <= '5', "test: road route must be digits 0-5, got '" + route + "'");
        dirs.push_back(static_cast<Direction>(c - '0'));
    }
    return queue.BuildRoad(start, false, dirs);
}

bool TestInput::ConnectFlags(unsigned player, unsigned x1, unsigned y1, unsigned x2, unsigned y2)
{
    Queue& queue = queueFor(player);
    const MapPoint start = toPoint(x1, y1);
    const std::vector<Direction> route = findPathForRoad(world_, start, toPoint(x2, y2), false);
    if(route.empty())
        return false;
    return queue.BuildRoad(start, false, route);
}

std::tuple<int, int> TestInput::ConnectToNetwork(unsigned player, unsigned x, unsigned y, unsigned radius)
{
    Queue& queue = queueFor(player);
    const MapPoint start = toPoint(x, y);
    // Only flags a warehouse reaches by road count: joining two loose flags would leave both cut off
    std::set<const noRoadNode*> connected;
    std::vector<const noRoadNode*> todo;
    for(const nobBaseWarehouse* wh : world_.getPlayer(player).getBuildingRegister().getStorehouses())
        todo.push_back(wh);
    while(!todo.empty())
    {
        const noRoadNode* node = todo.back();
        todo.pop_back();
        if(!connected.insert(node).second)
            continue;
        for(const Direction dir : helpers::EnumRange<Direction>{})
        {
            if(const noRoadNode* next = node->getNeighbour(dir))
                todo.push_back(next);
        }
    }
    std::vector<MapPoint> flags;
    for(const MapPoint pt : world_.getPointsInRadius(start, radius))
    {
        const auto* flag = world_.getSpecObj<noFlag>(pt);
        if(flag && flag->getPlayer() == player && connected.count(flag))
            flags.push_back(pt);
    }
    // Nearest first; stable, so a map always gives the same road
    std::stable_sort(flags.begin(), flags.end(), [&](MapPoint a, MapPoint b) {
        return world_.calcDistance(start, a) < world_.calcDistance(start, b);
    });
    for(const MapPoint target : flags)
    {
        const std::vector<Direction> route = findPathForRoad(world_, start, target, false);
        if(!route.empty() && queue.BuildRoad(start, false, route))
            return {target.x, target.y};
    }
    return {-1, -1};
}

bool TestInput::Attack(unsigned player, unsigned x, unsigned y, unsigned soldiers, bool strong)
{
    return queueFor(player).Attack(toPoint(x, y), soldiers, strong);
}

bool TestInput::CallSpecialist(unsigned player, unsigned x, unsigned y, lua::SafeEnum<Job> job)
{
    lua::assertTrue(job == Job::Geologist || job == Job::Scout, "test: only geologists and scouts can be called");
    return queueFor(player).CallSpecialist(toPoint(x, y), job);
}

std::tuple<unsigned, unsigned> TestInput::getFlagPos(unsigned x, unsigned y) const
{
    const MapPoint flag = world_.getNeighbour(toPoint(x, y), Direction::SouthEast);
    return {flag.x, flag.y};
}

std::tuple<int, int> TestInput::FindBuildingSpot(unsigned player, lua::SafeEnum<BuildingType> bld, unsigned x,
                                                 unsigned y, unsigned radius) const
{
    lua::assertTrue(player < queues_.size(), "test: invalid player " + std::to_string(player));
    const MapPoint center = toPoint(x, y);
    const BuildingQuality size = BUILDING_SIZE[bld];
    std::tuple<int, int> best{-1, -1};
    unsigned bestDistance = radius + 1;
    // Nearest by map distance; among equally near spots the first in walk order, so a map always gives the same one
    for(const MapPoint pt : world_.getPointsInRadiusWithCenter(center, radius))
    {
        if(!canUseBq(world_.getBQ(pt, player), size))
            continue;
        const unsigned distance = world_.calcDistance(center, pt);
        if(distance < bestDistance)
        {
            bestDistance = distance;
            best = {pt.x, pt.y};
        }
    }
    return best;
}

std::tuple<int, int> TestInput::FindAttackTarget(unsigned player, unsigned x, unsigned y, unsigned radius) const
{
    lua::assertTrue(player < queues_.size(), "test: invalid player " + std::to_string(player));
    const MapPoint center = toPoint(x, y);
    const GamePlayer& attacker = world_.getPlayer(player);
    std::tuple<int, int> best{-1, -1};
    unsigned bestDistance = radius + 1;
    for(const MapPoint pt : world_.getPointsInRadiusWithCenter(center, radius))
    {
        const auto* target = world_.getSpecObj<nobBaseMilitary>(pt);
        if(!target || target->getPlayer() == player || !attacker.isAttackable(target->getPlayer())
           || !target->isAttackable(player))
            continue;
        const unsigned distance = world_.calcDistance(center, pt);
        if(distance < bestDistance)
        {
            bestDistance = distance;
            best = {pt.x, pt.y};
        }
    }
    return best;
}
