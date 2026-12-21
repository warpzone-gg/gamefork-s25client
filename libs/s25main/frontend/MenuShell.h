// Copyright (C) 2026 s25coop contributors
//
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "DrawPoint.h"
#include "FramesInfo.h"
#include "Rect.h"
#include <boost/filesystem/path.hpp>
#include <chrono>
#include <memory>
#include <vector>

class AIPlayer;
class Game;
class GameWorld;

namespace frontend {

/// The living menu background (F11): a small game of AI players on a map shipped with RTTR, running at normal
/// speed behind the title and home pages while no game is on, with a camera that drifts from settlement to
/// settlement. It owns its own Game, so it must never live beside a real game (GameObject has one world at a
/// time): it pauses on the other pages of the new menus, every other desktop stops it (WindowManager), and so
/// does every game start (GameClient::startGame). Its sounds are muted.
class MenuShell
{
public:
    using Clock = FramesInfo::UsedClock;

    struct Options
    {
        boost::filesystem::path map;
        /// Number of AI players; the map must have at least as many start positions
        unsigned numPlayers = 4;
        /// GFs simulated right away so the settlements already stand when the menu appears ...
        unsigned warmupGFs = 2400;
        /// ... but never longer than this (a slow machine just starts with smaller settlements)
        std::chrono::milliseconds warmupBudget{400};
        /// False in tests: no textures, no view (simulation only)
        bool loadGraphics = true;
    };

    /// nullptr (and a log line) when the map or the graphics cannot be loaded
    static std::unique_ptr<MenuShell> create(const Options& options, Clock::time_point now = Clock::now());
    ~MenuShell();

    /// Runs the GFs that are due at `now`; a long stall is skipped, not caught up
    void Advance(Clock::time_point now);
    /// Draws the world into `area` (render units), camera at `now`
    void draw(const Rect& area, Clock::time_point now);

    unsigned getGF() const;
    const GameWorld& getWorld() const;
    const FramesInfo& GetFrames() const { return frames_; }
    /// Where the camera looks (view offset, map pixels) at `now` for a view of `viewSize`
    DrawPoint GetCameraOffset(Clock::time_point now, const Extent& viewSize) const;

    /// Camera path, pure: it rests on each target in turn (drifting slowly) and glides to the next one by the
    /// shortest way around the (wrapping) map. `targets` are view offsets, `mapSize` the map in pixels.
    static DrawPoint CameraPath(const std::vector<DrawPoint>& targets, double seconds, const DrawPoint& mapSize);
    static constexpr double HoldSeconds = 18;
    static constexpr double GlideSeconds = 12;

    /// The map the menu uses (RTTR's "Green Plains")
    static boost::filesystem::path DefaultMap();

    /// --- The one shell of the process, driven by the pages that show it ---
    /// Draws the running shell into `area`, creating it on the second call (so the first frame of the menu is
    /// never held up). False = nothing drawn (switched off in the settings, a game is on, or it cannot be
    /// loaded): the caller draws its still picture.
    static bool DrawRunning(const Rect& area);
    static void StopRunning();
    static bool IsRunning();
    /// Tests: start (or keep) the shell right away with these options; false when it cannot be loaded
    static bool StartRunning(const Options& options);

private:
    MenuShell(const Options& options, Clock::time_point now);
    void runGF();

    /// Declared before the game: if loading fails half-way, the world dies before the interface it points to
    class Interface;
    std::unique_ptr<Interface> interface_;
    std::shared_ptr<Game> game_;
    std::vector<std::unique_ptr<AIPlayer>> ais_;
    struct View;
    std::unique_ptr<View> view_;
    FramesInfo frames_;
    Clock::time_point start_;
    /// Last known HQ of every player (an HQ that falls keeps its place on the camera tour)
    mutable std::vector<DrawPoint> hqNodes_;
};

} // namespace frontend
