// Copyright (C) 2026 s25coop contributors
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "frontend/MenuShell.h"
#include "Cheats.h"
#include "EventManager.h"
#include "Game.h"
#include "GameInterface.h"
#include "GamePlayer.h"
#include "Loader.h"
#include "PlayerInfo.h"
#include "RttrConfig.h"
#include "Settings.h"
#include "SoundManager.h"
#include "ai/AIPlayer.h"
#include "factories/AIFactory.h"
#include "factories/GameCommandFactory.h"
#include "files.h"
#include "network/GameClient.h"
#include "world/GameWorld.h"
#include "world/GameWorldView.h"
#include "world/GameWorldViewer.h"
#include "world/MapLoader.h"
#include "gameTypes/RoadBuildState.h"
#include "gameData/GameConsts.h"
#include "gameData/GameLoader.h"
#include "s25util/Log.h"
#include "s25util/colors.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <exception>

namespace frontend {

namespace {
    using namespace std::chrono_literals;

    /// Every 20th GF executes the AIs' commands, as in a real game (and the ai-battle runner)
    constexpr unsigned nwfLength = 20;
    /// A frame never runs more GFs than this; the rest of a stall is skipped
    constexpr unsigned maxGFsPerAdvance = 4;

    constexpr std::array<Nation, 4> nations = {Nation::Romans, Nation::Vikings, Nation::Africans, Nation::Japanese};

    struct RunningShell
    {
        std::unique_ptr<MenuShell> shell;
        /// The first DrawRunning only asks for it, the next one creates it
        bool requested = false;
        /// Loading failed once: the still picture for the rest of the session
        bool failed = false;
    };

    RunningShell& running()
    {
        static RunningShell instance;
        return instance;
    }

    /// Shortest step from a to b on a ring of `size` (size 0: no wrapping)
    int wrapDelta(int a, int b, int size)
    {
        int d = b - a;
        if(size > 0)
        {
            d %= size;
            if(d > size / 2)
                d -= size;
            else if(d < -size / 2)
                d += size;
        }
        return d;
    }

    /// Into [0, size) (size 0: unchanged)
    int wrap(int v, int size) { return size > 0 ? ((v % size) + size) % size : v; }

    double smoothStep(double t)
    {
        t = std::clamp(t, 0., 1.);
        return t * t * (3 - 2 * t);
    }

    /// Slow sideways drift while the camera rests, map pixels per second
    constexpr double driftX = 6, driftY = 2;
} // namespace

/// The world's link to a game screen. Nobody plays here: every callback is ignored, and the cheats (asked by the
/// drawing code) are never switched on, so their command factory never sends anything.
class MenuShell::Interface : public GameInterface, private GameCommandFactory
{
public:
    explicit Interface(GameWorld& world) : cheats_(world, *this) {}
    void GI_PlayerDefeated(unsigned) override {}
    void GI_UpdateMinimap(MapPoint) override {}
    void GI_FlagDestroyed(MapPoint) override {}
    void GI_TreatyOfAllianceChanged(unsigned) override {}
    void GI_Winner(unsigned) override {}
    void GI_TeamWinner(unsigned) override {}
    void GI_StartRoadBuilding(MapPoint, bool) override {}
    void GI_CancelRoadBuilding() override {}
    void GI_BuildRoad() override {}
    Cheats& GI_GetCheats() override { return cheats_; }

private:
    bool addGC(gc::GameCommandPtr) override { return false; }
    Cheats cheats_;
};

struct MenuShell::View
{
    GameWorldViewer viewer;
    GameWorldView view;
    View(GameWorld& world, const Extent& size) : viewer(0, world), view(viewer, Position(0, 0), size)
    {
        viewer.initTerrainRenderer();
        // A clean picture: no building-site markers, names or productivity, and nothing saved to the settings
        view.StopPersistingHudSettings();
        view.SetBqMode(BqMode::Off);
        if(view.IsShowingNames())
            view.toggleShowNames();
        if(view.IsShowingProductivity())
            view.toggleShowProductivity();
    }
};

MenuShell::MenuShell(const Options& options, Clock::time_point now) : start_(now)
{
    GlobalGameSettings ggs;
    ggs.exploration = Exploration::Disabled;
    ggs.objective = GameObjective::None;
    std::vector<PlayerInfo> players;
    for(unsigned i = 0; i < options.numPlayers; ++i)
    {
        PlayerInfo pi;
        pi.ps = PlayerState::AI;
        pi.aiInfo = AI::Info(AI::Type::Default, AI::Level::Hard);
        pi.name = "AI " + std::to_string(i + 1);
        pi.nation = nations[i % nations.size()];
        pi.color = PLAYER_COLORS[i % PLAYER_COLORS.size()];
        players.push_back(pi);
    }
    game_ = std::make_shared<Game>(std::move(ggs), 0u, players);
    GameWorld& world = game_->world_;
    MapLoader loader(world);
    if(!loader.load(options.map))
        throw std::runtime_error("cannot load map " + options.map.string());
    MapLoader::setupResources(world);
    for(unsigned i = 0; i < world.getNumPlayers(); ++i)
        world.getPlayer(i).makeStartPacts();
    for(unsigned i = 0; i < world.getNumPlayers(); ++i)
        ais_.push_back(AIFactory::create(world.getPlayer(i).aiInfo, i, world));
    // Under the menu music: no chopping, hammering or sheep
    world.getSoundMgr().SetMuted(true);
    interface_ = std::make_unique<Interface>(world);
    world.setGameInterface(interface_.get());
    world.initAfterLoad();
    if(options.loadGraphics)
    {
        GameLoader gfx(LOADER, game_);
        if(!gfx.load())
            throw std::runtime_error("cannot load the game graphics");
    }
    // Deliberately no Game::Start: it would clear a campaign victory that is still waiting to be shown

    frames_.gf_length = SPEED_GF_LENGTHS[GameSpeed::Normal];
    frames_.gfLengthReq = frames_.gf_length;
    frames_.nwf_length = nwfLength;
    frames_.isPaused = false;

    const auto warmupStart = Clock::now();
    while(getGF() < options.warmupGFs && Clock::now() - warmupStart < options.warmupBudget)
        runGF();
    frames_.lastTime = now;
    frames_.frameTime = 0ms;

    if(options.loadGraphics)
        view_ = std::make_unique<View>(world, Extent(800, 600));
}

MenuShell::~MenuShell()
{
    // The view and the AIs refer to the world
    view_.reset();
    ais_.clear();
    if(game_)
        game_->world_.setGameInterface(nullptr);
}

std::unique_ptr<MenuShell> MenuShell::create(const Options& options, Clock::time_point now)
{
    try
    {
        return std::unique_ptr<MenuShell>(new MenuShell(options, now));
    } catch(const std::exception& e)
    {
        LOG.write("Living menu background not available: %1%\n") % e.what();
    }
    return nullptr;
}

unsigned MenuShell::getGF() const
{
    return game_->em_->getCurrentGF();
}

const GameWorld& MenuShell::getWorld() const
{
    return game_->world_;
}

void MenuShell::runGF()
{
    GameWorld& world = game_->world_;
    if(getGF() % nwfLength == 0)
    {
        for(auto& ai : ais_)
        {
            for(const auto& gc : ai->fetchGameCommands())
                gc->execute(world, ai->getPlayerId());
        }
    }
    const bool isNWF = getGF() % nwfLength == 0;
    for(auto& ai : ais_)
        ai->runGF(getGF(), isNWF);
    game_->runGF();
}

void MenuShell::Advance(Clock::time_point now)
{
    const auto gfLength = frames_.gf_length;
    for(unsigned i = 0; i < maxGFsPerAdvance && now - frames_.lastTime >= gfLength; ++i)
    {
        runGF();
        frames_.lastTime += gfLength;
    }
    // Behind by more than a GF after that (a stall, a debugger): skip the lost time instead of racing
    if(now - frames_.lastTime >= gfLength)
        frames_.lastTime = now - (gfLength - 1ms);
    if(now < frames_.lastTime)
        frames_.lastTime = now;
    frames_.frameTime = std::chrono::duration_cast<std::chrono::milliseconds>(now - frames_.lastTime);
}

DrawPoint MenuShell::CameraPath(const std::vector<DrawPoint>& targets, double seconds, const DrawPoint& mapSize)
{
    if(targets.empty())
        return DrawPoint(static_cast<int>(seconds * driftX), static_cast<int>(seconds * driftY));
    constexpr double period = HoldSeconds + GlideSeconds;
    seconds = std::max(seconds, 0.);
    const auto segment = static_cast<std::size_t>(seconds / period);
    const double phase = seconds - static_cast<double>(segment) * period;
    const DrawPoint from = targets[segment % targets.size()];
    const DrawPoint to = targets[(segment + 1) % targets.size()];
    const double held = std::min(phase, HoldSeconds);
    const DrawPoint rest(from.x + static_cast<int>(held * driftX), from.y + static_cast<int>(held * driftY));
    if(phase <= HoldSeconds)
        return DrawPoint(wrap(rest.x, mapSize.x), wrap(rest.y, mapSize.y));
    const double t = smoothStep((phase - HoldSeconds) / GlideSeconds);
    const int x = rest.x + static_cast<int>(std::lround(t * wrapDelta(rest.x, to.x, mapSize.x)));
    const int y = rest.y + static_cast<int>(std::lround(t * wrapDelta(rest.y, to.y, mapSize.y)));
    return DrawPoint(wrap(x, mapSize.x), wrap(y, mapSize.y));
}

DrawPoint MenuShell::GetCameraOffset(Clock::time_point now, const Extent& viewSize) const
{
    const GameWorld& world = game_->world_;
    hqNodes_.resize(world.getNumPlayers(), DrawPoint::invalid());
    std::vector<DrawPoint> targets;
    for(unsigned i = 0; i < world.getNumPlayers(); ++i)
    {
        const MapPoint hq = world.getPlayer(i).getHQPos();
        if(hq.isValid())
            hqNodes_[i] = world.getNodePos(hq);
        if(hqNodes_[i].isValid())
            targets.push_back(hqNodes_[i] - DrawPoint(viewSize / 2u));
    }
    const DrawPoint mapSize(world.getWidth() * TR_W, world.getHeight() * TR_H);
    const double seconds = std::chrono::duration<double>(now - start_).count();
    return CameraPath(targets, seconds, mapSize);
}

void MenuShell::draw(const Rect& area, Clock::time_point now)
{
    if(!view_)
        return;
    GameWorldView& view = view_->view;
    if(view.getSize() != area.getSize())
        view.resize(area.getSize());
    view.setPos(area.getOrigin());
    view.moveTo(GetCameraOffset(now, area.getSize()));
    RoadBuildState noRoad;
    noRoad.mode = RoadBuildMode::Disabled;
    view.draw(noRoad, MapPoint::invalid(), false);
}

boost::filesystem::path MenuShell::DefaultMap()
{
    return RTTRCONFIG.expandPath(s25::folders::mapsRttr) / "GreenPlains.SWD";
}

bool MenuShell::DrawRunning(const Rect& area)
{
    RunningShell& r = running();
    if(!SETTINGS.interface.livingMenu || GAMECLIENT.getState() != ClientState::Stopped)
    {
        StopRunning();
        return false;
    }
    if(!r.shell)
    {
        if(r.failed || !r.requested)
        {
            r.requested = true;
            return false;
        }
        Options options;
        options.map = DefaultMap();
        if(!StartRunning(options))
            return false;
    }
    const auto now = Clock::now();
    r.shell->Advance(now);
    r.shell->draw(area, now);
    return true;
}

bool MenuShell::StartRunning(const Options& options)
{
    RunningShell& r = running();
    if(!r.shell)
    {
        r.shell = create(options);
        if(!r.shell)
        {
            r.failed = true;
            return false;
        }
        GAMECLIENT.SetShellClock(&r.shell->frames_, r.shell->game_->em_.get());
    }
    return true;
}

void MenuShell::StopRunning()
{
    RunningShell& r = running();
    r.requested = false;
    if(!r.shell)
        return;
    GAMECLIENT.SetShellClock(nullptr, nullptr);
    r.shell.reset();
}

bool MenuShell::IsRunning()
{
    return running().shell != nullptr;
}

} // namespace frontend
