// Copyright (C) 2026 s25coop contributors
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "AsyncChecksum.h"
#include "PadGameFixture.h"
#include "buildings/noBaseBuilding.h"
#include "buildings/nobBaseWarehouse.h"
#include "controls/ctrlImage.h"
#include "controls/ctrlImageButton.h"
#include "controls/ctrlTextButton.h"
#include "driver/KeyEvent.h"
#include "driver/MouseCoords.h"
#include "factories/BuildingFactory.h"
#include "helpers/EnumRange.h"
#include "ingameWindows/iwBaseWarehouse.h"
#include "ingameWindows/iwBuilding.h"
#include "ingameWindows/iwBuildings.h"
#include "ingameWindows/iwHelp.h"
#include "ingameWindows/iwMainMenu.h"
#include "ingameWindows/iwMilitaryBuilding.h"
#include "ingameWindows/iwPadSystemMenu.h"
#include "ingameWindows/iwTempleBuilding.h"
#include "world/GameWorldView.h"
#include "gameData/BuildingConsts.h"
#include "gameData/const_gui_ids.h"
#include <boost/test/unit_test.hpp>
#include <array>
#include <memory>
#include <stdexcept>
#include <string>

namespace {
constexpr PadDeviceId pad = 114;
constexpr unsigned wine = 1;
constexpr unsigned leather = 2;
constexpr unsigned charburner = 4;

[[noreturn]] void throwCleanupProbe()
{
    throw std::runtime_error("buildings cleanup probe");
}

struct BuildingsPadFixture : uiHelper::Fixture, rttr::test::LocalGameFixture
{
    rttr::test::PadFeeder pads{*uiHelper::getVideoDriver()};
    rttr::test::TestableGameInterface* dsk = nullptr;
    iwBuildings* window = nullptr;
    unsigned finalGF = 0;
    AsyncChecksum finalChecksum;
    const bool savedDebugMode = SETTINGS.global.debugMode;
    const decltype(SETTINGS.windows.persistentSettings) savedWindows = SETTINGS.windows.persistentSettings;

    template<class F>
    void run(F&& body, const Nation nation = Nation::Romans, const unsigned addons = 0)
    {
        try
        {
            beginGame(nation, addons);
            body();
            if(GAMECLIENT.getState() == ClientState::Game && !GAMECLIENT.isReplayModeOn())
                expectNoCommands();
        } catch(...)
        {
            cleanup();
            throw;
        }
        cleanup();
        expectRestored();
    }
    void expectRestored() const
    {
        BOOST_TEST(SETTINGS.global.debugMode == savedDebugMode);
        BOOST_TEST(SETTINGS.windows.persistentSettings.size() == savedWindows.size());
        for(const auto& entry : savedWindows)
        {
            const auto it = SETTINGS.windows.persistentSettings.find(entry.first);
            BOOST_REQUIRE(it != SETTINGS.windows.persistentSettings.end());
            BOOST_TEST(it->second.isOpen == entry.second.isOpen);
            BOOST_TEST(it->second.isMinimized == entry.second.isMinimized);
            BOOST_TEST(it->second.isPinned == entry.second.isPinned);
            BOOST_TEST((it->second.lastPos == entry.second.lastPos));
            BOOST_TEST((it->second.restorePos == entry.second.restorePos));
        }
    }
    void cleanupDesktop()
    {
        WINDOWMANAGER.switchTo(std::make_unique<Desktop>(nullptr));
        WINDOWMANAGER.draw();
        if(ci().game)
            world().setGameInterface(nullptr);
        dsk = nullptr;
        window = nullptr;
    }
    void cleanup()
    {
        // Open windows retain pointers into persistentSettings until destruction.
        cleanupDesktop();
        SETTINGS.windows.persistentSettings = savedWindows;
        SETTINGS.global.debugMode = savedDebugMode;
    }
    void beginGame(const Nation nation, const unsigned addons)
    {
        SETTINGS.global.debugMode = false;
        hostAndEnterLobby();
        ci().numErrors = 0;
        lobby().setNation(0, nation);
        lobby().setPlayerState(1, PlayerState::AI, AI::Info(AI::Type::Dummy));
        lobby().setPlayerState(2, PlayerState::AI, AI::Info(AI::Type::Dummy));
        auto settings = lobby().getGGS();
        settings.resetAddons();
        settings.setSelection(AddonId::WINE, (addons & wine) != 0);
        settings.setSelection(AddonId::LEATHER, (addons & leather) != 0);
        settings.setSelection(AddonId::CHARBURNER, (addons & charburner) != 0);
        lobby().changeGlobalGameSettings(settings);
        pumpUntil(
          [nation] {
              const auto lobby = GAMECLIENT.getGameLobby();
              return lobby->getPlayer(0).nation == nation && lobby->getPlayer(1).ps == PlayerState::AI
                     && lobby->getPlayer(2).ps == PlayerState::AI;
          },
          "buildings nation and dummy AI slots");
        startGame();
        BOOST_TEST_REQUIRE((world().getPlayer(0).nation == nation));
        BOOST_TEST(world().getGGS().isEnabled(AddonId::WINE) == ((addons & wine) != 0));
        BOOST_TEST(world().getGGS().isEnabled(AddonId::LEATHER) == ((addons & leather) != 0));
        BOOST_TEST(world().getGGS().isEnabled(AddonId::CHARBURNER) == ((addons & charburner) != 0));
        makeDesktop();
    }
    void makeDesktop()
    {
        for(auto& entry : SETTINGS.windows.persistentSettings)
            entry.second.isOpen = false;
        LOADER.loadDummyMapFiles();
        LOADER.LoadDummyBuildingFiles();
        auto desktop = std::make_unique<rttr::test::TestableGameInterface>(ci().game, GAMECLIENT.getNWFInfo(),
                                                                           GAMECLIENT.getPlayerId(), false);
        dsk = desktop.get();
        WINDOWMANAGER.switchTo(std::move(desktop));
        WINDOWMANAGER.draw();
        GAMECLIENT.setInterface(&ci());
        BOOST_TEST_REQUIRE(dsk->GetNumViews() == 1u);
        pads.pickUp(pad);
        frame();
        BOOST_TEST_REQUIRE(dsk->GetPlayerView(0).HasPadCursor());
    }
    void frame()
    {
        dsk->UpdateInput(16, Position(-10000, -10000));
        WINDOWMANAGER.draw();
        GAMECLIENT.setInterface(&ci());
    }
    void press(const PadButton button)
    {
        pads.tap(pad, button);
        frame();
    }
    Window* focused() const { return dsk->GetPlayerView(0).GetFocus().GetFocused(); }
    void focusUntil(const Window* target)
    {
        BOOST_REQUIRE(target != nullptr);
        if(dsk->GetPlayerView(0).GetRing().isOpen())
        {
            // A ring of more than 8 entries (a replay's Back menu) has pages: RB turns to the next
            for(unsigned page = 0; page < 3 && focused() != target; ++page)
            {
                if(page > 0)
                    press(PadButton::RightShoulder);
                for(unsigned sector = 0; sector < 8 && focused() != target; ++sector)
                    press(PadButton::DpadRight);
            }
        } else
        {
            for(const auto direction : {PadButton::RightShoulder, PadButton::LeftShoulder})
                for(unsigned i = 0; i < 50 && focused() != target; ++i)
                    press(direction);
        }
        BOOST_TEST_REQUIRE(focused() == target);
    }
    void activate(Window* control)
    {
        focusUntil(control);
        press(PadButton::A);
    }
    void enter()
    {
        press(PadButton::Back);
        auto* system = dynamic_cast<iwPadSystemMenu*>(WINDOWMANAGER.getTopMostWindow());
        BOOST_REQUIRE(system != nullptr);
        focusUntil(system->getCtrl<ctrlTextButton>(iwPadSystemMenu::ID_MAIN_SELECTION));
        press(PadButton::A);
        openFromMain();
    }
    void openFromMain()
    {
        auto* main = dynamic_cast<iwMainMenu*>(WINDOWMANAGER.getTopMostWindow());
        BOOST_REQUIRE(main != nullptr);
        press(PadButton::Y);
        activate(main->getCtrl<ctrlImageButton>(5));
        window = dynamic_cast<iwBuildings*>(WINDOWMANAGER.getTopMostWindow());
        BOOST_REQUIRE(window != nullptr);
        press(PadButton::Y);
        BOOST_TEST_REQUIRE(dsk->GetPlayerView(0).GetFocus().GetRoot() == window);
    }
    void mouseClick(const Window& control)
    {
        MouseCoords event(control.getDrawPos() + control.getSize() / 2u);
        event.ldown = true;
        WINDOWMANAGER.msgLeftDown(event);
        event.ldown = false;
        WINDOWMANAGER.msgLeftUp(event);
        frame();
    }
    void closeTop()
    {
        auto* top = WINDOWMANAGER.getTopMostWindow();
        BOOST_REQUIRE(top != nullptr);
        BOOST_REQUIRE(dsk->GetPlayerView(0).GetFocus().GetRoot() != nullptr);
        press(PadButton::B);
        BOOST_TEST_REQUIRE(WINDOWMANAGER.getTopMostWindow() == top);
        press(PadButton::B);
        BOOST_TEST_REQUIRE(WINDOWMANAGER.getTopMostWindow() != top);
    }
    ctrlImageButton& button(const BuildingType type) const
    {
        for(auto* control : window->getCtrls<ctrlImageButton>())
            if(control->getTooltip() == _(BUILDING_NAMES[type]))
                return *control;
        BOOST_FAIL("Building button missing: " << rttr::enumCast(type)); // LCOV_EXCL_LINE
        throw std::logic_error("missing building button");                // LCOV_EXCL_LINE
    }
    MapPoint seed(const BuildingType type, const bool fromEnd = false)
    {
        auto& gameWorld = world();
        MapPoint pos = MapPoint::invalid();
        RTTR_FOREACH_PT(MapPoint, gameWorld.getSize())
        {
            bool clear = gameWorld.getNode(pt).obj == nullptr;
            for(const auto direction : helpers::EnumRange<Direction>{})
                clear = clear && gameWorld.getNode(gameWorld.getNeighbour(pt, direction)).obj == nullptr;
            // Direct factory seeding needs room for the flag and castle extensions too.
            if(clear && gameWorld.getBQ(pt, 0) == BuildingQuality::Castle)
            {
                pos = pt;
                if(!fromEnd)
                    break;
            }
        }
        BOOST_REQUIRE(pos.isValid());
        auto* building = BuildingFactory::createBuilding(world(), type, pos, 0, world().getPlayer(0).nation);
        BOOST_REQUIRE(building != nullptr);
        BOOST_TEST(building->getPlayer() == 0u);
        BOOST_TEST((building->getBuildingType() == type));
        return pos;
    }
    void expectCentered(const MapPoint target)
    {
        const auto& view = dsk->GetPlayerView(0).getView();
        const Position observed = view.viewPosToMap(view.getPos() + view.getSize() / 2u) + view.getOffset();
        const Position expected = world().getNodePos(target);
        const Position mapPixels(world().getWidth() * TR_W, world().getHeight() * TR_H);
        BOOST_TEST((observed.x - expected.x) % mapPixels.x == 0);
        BOOST_TEST((observed.y - expected.y) % mapPixels.y == 0);
    }
    template<class Child>
    void select(const BuildingType type, const MapPoint expected)
    {
        activate(&button(type));
        auto* child = dynamic_cast<Child*>(WINDOWMANAGER.getTopMostWindow());
        BOOST_REQUIRE(child != nullptr);
        // The GUI identity includes the map location of the actual selected building.
        BOOST_TEST(child->getID() == CGI_BUILDING + MapBase::createGUIID(expected));
        BOOST_TEST(child->getTitle() == _(BUILDING_NAMES[type]));
        expectCentered(expected);
        BOOST_TEST(WINDOWMANAGER.findNonModalWindow(CGI_BUILDINGS, window->getOwner()) == window);
        closeTop();
        BOOST_TEST_REQUIRE(WINDOWMANAGER.getTopMostWindow() == window);
        press(PadButton::Y);
    }
    void expectUnchanged(const AsyncChecksum& checksum, const unsigned gf, const Inventory& stock)
    {
        BOOST_TEST((AsyncChecksum::create(*ci().game) == checksum));
        BOOST_TEST(GAMECLIENT.getGFNumber() == gf);
        for(const auto good : helpers::EnumRange<GoodType>{})
            BOOST_TEST(world().getPlayer(0).getInventory()[good] == stock[good]);
        for(const auto job : helpers::EnumRange<Job>{})
            BOOST_TEST(world().getPlayer(0).getInventory()[job] == stock[job]);
        BOOST_TEST(ci().numErrors == 0u);
        BOOST_TEST(ci().numAsync == 0u);
        BOOST_TEST(ci().numReplayAsync == 0u);
    }
    void expectNoCommands()
    {
        pumpUntilGF(GAMECLIENT.getGFNumber() + 40u);
        const auto replay = RTTRCONFIG.expandPath(s25::folders::replays) / GAMECLIENT.getReplayFilename();
        cleanupDesktop();
        GAMECLIENT.stop();
        GAMESERVER.stop();
        BOOST_TEST(rttr::test::numGCsForPlayer(replay, 0) == 0u);
    }
    boost::filesystem::path recordSavedBuildings()
    {
        const auto save = RTTRCONFIG.expandPath(s25::folders::save) / "buildings.sav";
        boost::filesystem::create_directories(save.parent_path());
        BOOST_TEST_REQUIRE(GAMECLIENT.saveToFile(save));
        cleanupDesktop();
        bool inLobby = false;
        for(unsigned attempt = 0; attempt < 10 && !inLobby; ++attempt)
        {
            GAMECLIENT.stop();
            GAMESERVER.stop();
            GAMECLIENT.setInterface(&ci());
            const auto port = static_cast<uint16_t>(rttr::test::randomValue(1024, 49151));
            if(GAMECLIENT.hostGame(CreateServerInfo(ServerType::Local, port, "Saved buildings"),
                                   MapDescription(save, MapType::Savegame)))
                inLobby =
                  pumpWhile([] { return GAMECLIENT.getState() == ClientState::Config; }, std::chrono::seconds(10));
        }
        BOOST_TEST_REQUIRE(inLobby);
        ci().numErrors = 0;
        GameLobbyController controller(GAMECLIENT.getGameLobby(), GAMECLIENT.getMainPlayer());
        GAMECLIENT.commandSetReady(true);
        controller.startCountdown(0);
        pumpUntil([] { return GAMECLIENT.getState() == ClientState::Loading; }, "saved buildings loading");
        GAMECLIENT.gameLoaded();
        pumpUntil([] { return GAMECLIENT.getState() == ClientState::Game; }, "saved buildings game");
        GAMECLIENT.onGameStart();
        BOOST_TEST_REQUIRE(ci().game->isStarted());
        const MilitarySettings recorded{{1, 2, 3, 4, 5, 6, 7, 8}};
        BOOST_TEST_REQUIRE(GAMECLIENT.GetGCFactory(0)->ChangeMilitary(recorded));
        pumpUntil(
          [this, &recorded] {
              VisualSettings actual;
              world().getPlayer(0).fillVisualSettings(actual);
              return actual.military_settings == recorded;
          },
          "recorded buildings command roundtrip");
        pumpUntilGF(GAMECLIENT.getGFNumber() + 40u);
        finalGF = GAMECLIENT.getGFNumber();
        finalChecksum = AsyncChecksum::create(*ci().game);
        const auto replay = RTTRCONFIG.expandPath(s25::folders::replays) / GAMECLIENT.getReplayFilename();
        GAMECLIENT.stop();
        GAMESERVER.stop();
        BOOST_TEST_REQUIRE(boost::filesystem::is_regular_file(replay));
        return replay;
    }
};
} // namespace

BOOST_AUTO_TEST_SUITE(PadBuildingsTests)

BOOST_FIXTURE_TEST_CASE(PhysicalSelectionUsesFirstMatchingBuildingAndCorrectChildType, BuildingsPadFixture)
{
    run([this] {
        const auto guardhouse = seed(BuildingType::Guardhouse);
        const auto barracks = seed(BuildingType::Barracks);
        seed(BuildingType::Barracks);
        const auto warehouse = seed(BuildingType::Storehouse);
        seed(BuildingType::Storehouse);
        const auto sawmill = seed(BuildingType::Sawmill);
        const auto woodcutter = seed(BuildingType::Woodcutter, true);
        const auto laterWoodcutter = seed(BuildingType::Woodcutter);
        BOOST_TEST_REQUIRE(MapBase::createGUIID(woodcutter) > MapBase::createGUIID(laterWoodcutter));
        const auto stock = world().getPlayer(0).getInventory();
        const auto checksum = AsyncChecksum::create(*ci().game);
        const unsigned gf = GAMECLIENT.getGFNumber();
        enter();
        select<iwBuilding>(BuildingType::Woodcutter, woodcutter);
        select<iwBuilding>(BuildingType::Sawmill, sawmill);
        // Military and warehouse registries contain other types before the requested one.
        select<iwMilitaryBuilding>(BuildingType::Barracks, barracks);
        select<iwMilitaryBuilding>(BuildingType::Guardhouse, guardhouse);
        select<iwBaseWarehouse>(BuildingType::Storehouse, warehouse);
        expectUnchanged(checksum, gf, stock);
    });
}

BOOST_FIXTURE_TEST_CASE(EmptyCategoriesHelpMouseAndKeyboardReturnPreserveWorldAndCamera, BuildingsPadFixture)
{
    run([this] {
        enter();
        const auto stock = world().getPlayer(0).getInventory();
        const auto checksum = AsyncChecksum::create(*ci().game);
        const unsigned gf = GAMECLIENT.getGFNumber();
        const auto offset = dsk->GetPlayerView(0).getView().getOffset();
        for(const auto type :
            {BuildingType::Woodcutter, BuildingType::Barracks, BuildingType::Storehouse, BuildingType::HarborBuilding})
        {
            activate(&button(type));
            BOOST_TEST_REQUIRE(WINDOWMANAGER.getTopMostWindow() == window);
            BOOST_TEST((dsk->GetPlayerView(0).getView().getOffset() == offset));
        }
        activate(window->getCtrl<ctrlImageButton>(0));
        BOOST_REQUIRE(dynamic_cast<iwHelp*>(WINDOWMANAGER.getTopMostWindow()) != nullptr);
        closeTop();
        BOOST_TEST_REQUIRE(WINDOWMANAGER.getTopMostWindow() == window);
        press(PadButton::Y);
        mouseClick(button(BuildingType::Woodcutter));
        BOOST_TEST_REQUIRE(WINDOWMANAGER.getTopMostWindow() == window);
        mouseClick(*window->getCtrl<ctrlImageButton>(0));
        BOOST_REQUIRE(dynamic_cast<iwHelp*>(WINDOWMANAGER.getTopMostWindow()) != nullptr);
        WINDOWMANAGER.msgKeyDown(KeyEvent(KeyType::Escape));
        frame();
        BOOST_TEST_REQUIRE(WINDOWMANAGER.getTopMostWindow() == window);
        WINDOWMANAGER.msgKeyDown(KeyEvent(KeyType::Escape));
        frame();
        BOOST_REQUIRE(dynamic_cast<iwMainMenu*>(WINDOWMANAGER.getTopMostWindow()) != nullptr);
        openFromMain();
        BOOST_TEST((dsk->GetPlayerView(0).getView().getOffset() == offset));
        expectUnchanged(checksum, gf, stock);
    });
}

BOOST_AUTO_TEST_CASE(AllNationsAndAddonCombinationsKeepCorrectIconsAndReachableRows)
{
    for(const auto nation : helpers::EnumRange<Nation>{})
        for(unsigned addons = 0; addons < 8; ++addons)
        {
            BuildingsPadFixture fixture;
            fixture.run(
              [&fixture, nation, addons] {
                  fixture.enter();
                  const auto buttons = fixture.window->getCtrls<ctrlImageButton>();
                  BOOST_TEST(buttons.size()
                             == 32u + ((addons & wine) ? 3u : 0u) + ((addons & leather) ? 3u : 0u)
                                  + ((addons & charburner) ? 1u : 0u));
                  for(const auto type : {BuildingType::Barracks, BuildingType::Woodcutter, BuildingType::Storehouse})
                  {
                      const auto& control = fixture.button(type);
                      const auto* expected = LOADER.getNationIcon(nation, type);
                      BOOST_REQUIRE(expected != nullptr);
                      BOOST_TEST(control.getImage() == expected);
                      LOADER.LoadDummyBuildingFiles();
                      BOOST_TEST(LOADER.getNationIcon(nation, type) == expected);
                      fixture.focusUntil(&control);
                  }
                  fixture.focusUntil(&fixture.button(BuildingType::Barracks));
                  fixture.press(PadButton::DpadRight);
                  BOOST_TEST_REQUIRE(fixture.focused() == &fixture.button(BuildingType::Guardhouse));
                  fixture.press(PadButton::DpadLeft);
                  BOOST_TEST_REQUIRE(fixture.focused() == &fixture.button(BuildingType::Barracks));
                  fixture.press(PadButton::DpadDown);
                  BOOST_TEST_REQUIRE(fixture.focused() == &fixture.button(BuildingType::GraniteMine));
                  fixture.press(PadButton::DpadUp);
                  BOOST_TEST_REQUIRE(fixture.focused() == &fixture.button(BuildingType::Barracks));
                  if(addons & wine)
                      fixture.focusUntil(&fixture.button(BuildingType::Temple));
                  if(addons & leather)
                      fixture.focusUntil(&fixture.button(BuildingType::LeatherWorks));
                  if(addons & charburner)
                      fixture.focusUntil(&fixture.button(BuildingType::Charburner));
                  fixture.closeTop();
                  fixture.openFromMain();
              },
              nation, addons);
        }
}

BOOST_FIXTURE_TEST_CASE(TempleHasSpecializedChildAndSelectionRefreshesAfterFirstBuildingDisappears, BuildingsPadFixture)
{
    run(
      [this] {
          const auto first = seed(BuildingType::Temple);
          const auto second = seed(BuildingType::Temple);
          enter();
          select<iwTempleBuilding>(BuildingType::Temple, first);
          world().destroyNO(first);
          frame();
          const auto stock = world().getPlayer(0).getInventory();
          const auto checksum = AsyncChecksum::create(*ci().game);
          const unsigned gf = GAMECLIENT.getGFNumber();
          select<iwTempleBuilding>(BuildingType::Temple, second);
          expectUnchanged(checksum, gf, stock);
          world().destroyNO(second);
          frame();
          const auto offset = dsk->GetPlayerView(0).getView().getOffset();
          activate(&button(BuildingType::Temple));
          BOOST_TEST_REQUIRE(WINDOWMANAGER.getTopMostWindow() == window);
          BOOST_TEST((dsk->GetPlayerView(0).getView().getOffset() == offset));
      },
      Nation::Babylonians, wine);
}

BOOST_FIXTURE_TEST_CASE(SavedBuildingsReplayToExactFinalFrameAndBrowseTheActualRegistry, BuildingsPadFixture)
{
    run([this] {
        const auto target = seed(BuildingType::Woodcutter);
        seed(BuildingType::Woodcutter);
        const auto replay = recordSavedBuildings();
        BOOST_TEST_REQUIRE(rttr::test::numGCsForPlayer(replay, 0) == 1u);
        GAMECLIENT.setInterface(&ci());
        BOOST_TEST_REQUIRE(GAMECLIENT.startReplay(replay));
        GAMECLIENT.gameLoaded();
        makeDesktop();
        enter();
        select<iwBuilding>(BuildingType::Woodcutter, target);
        GAMECLIENT.setPause(false);
        GAMECLIENT.skiptogf = GAMECLIENT.getLastReplayGF();
        pumpUntil([this] { return ci().replayEnded || ci().numErrors || ci().numReplayAsync; }, "buildings replay end");
        frame();
        BOOST_TEST(ci().replayEnded);
        BOOST_TEST(GAMECLIENT.getGFNumber() == finalGF);
        BOOST_TEST((AsyncChecksum::create(*ci().game) == finalChecksum));
        const auto stock = world().getPlayer(0).getInventory();
        select<iwBuilding>(BuildingType::Woodcutter, target);
        expectUnchanged(finalChecksum, finalGF, stock);
    });
}

BOOST_AUTO_TEST_CASE(ExceptionalCleanupRestoresSettingsBeforeFixtureDestruction)
{
    {
        BuildingsPadFixture fixture;
        bool reachedProbe = false;
        BOOST_CHECK_THROW(fixture.run([&fixture, &reachedProbe] {
            fixture.enter();
            fixture.activate(fixture.window->getCtrl<ctrlImageButton>(0));
            BOOST_REQUIRE(dynamic_cast<iwHelp*>(WINDOWMANAGER.getTopMostWindow()) != nullptr);
            reachedProbe = true;
            throwCleanupProbe();
        }),
                          std::runtime_error);
        BOOST_TEST(reachedProbe);
        BOOST_TEST(WINDOWMANAGER.getTopMostWindow() == nullptr);
        BOOST_TEST(dynamic_cast<dskGameInterface*>(WINDOWMANAGER.getCurrentDesktop()) == nullptr);
        fixture.expectRestored();
    }
    BOOST_TEST((GAMECLIENT.getState() == ClientState::Stopped));
}

BOOST_AUTO_TEST_SUITE_END()
