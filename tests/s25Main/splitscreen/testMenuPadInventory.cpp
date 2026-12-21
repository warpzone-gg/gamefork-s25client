// Copyright (C) 2026 s25coop contributors
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "AsyncChecksum.h"
#include "PadGameFixture.h"
#include "buildings/nobBaseWarehouse.h"
#include "controls/ctrlGroup.h"
#include "controls/ctrlImage.h"
#include "controls/ctrlImageButton.h"
#include "controls/ctrlText.h"
#include "controls/ctrlTextButton.h"
#include "driver/KeyEvent.h"
#include "driver/MouseCoords.h"
#include "factories/BuildingFactory.h"
#include "helpers/EnumRange.h"
#include "ingameWindows/iwHelp.h"
#include "ingameWindows/iwInventory.h"
#include "ingameWindows/iwMainMenu.h"
#include "ingameWindows/iwPadSystemMenu.h"
#include "gameData/JobConsts.h"
#include "gameData/ShieldConsts.h"
#include <boost/test/unit_test.hpp>
#include <array>
#include <memory>
#include <stdexcept>
#include <string>

namespace {
constexpr PadDeviceId pad = 114;
constexpr unsigned warePage = 100;
constexpr unsigned peoplePage = 101;
constexpr unsigned wine = 1;
constexpr unsigned leather = 2;
constexpr unsigned charburner = 4;

[[noreturn]] void throwCleanupProbe()
{
    throw std::runtime_error("stock cleanup probe");
}

struct InventoryPadFixture : uiHelper::Fixture, rttr::test::LocalGameFixture
{
    rttr::test::PadFeeder pads{*uiHelper::getVideoDriver()};
    rttr::test::TestableGameInterface* dsk = nullptr;
    iwInventory* window = nullptr;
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
          "stock nation and dummy AI slots");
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
                for(unsigned i = 0; i < 20 && focused() != target; ++i)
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
        activate(main->getCtrl<ctrlImageButton>(6));
        window = dynamic_cast<iwInventory*>(WINDOWMANAGER.getTopMostWindow());
        BOOST_REQUIRE(window != nullptr);
        press(PadButton::Y);
        BOOST_TEST_REQUIRE(dsk->GetPlayerView(0).GetFocus().GetRoot() == window);
        expectPage(warePage);
    }
    ctrlGroup& page(const unsigned id) const
    {
        auto* group = window->getCtrl<ctrlGroup>(id);
        BOOST_REQUIRE(group != nullptr);
        return *group;
    }
    void expectPage(const unsigned id) const
    {
        BOOST_TEST(page(warePage).isVisible() == (id == warePage));
        BOOST_TEST(page(peoplePage).isVisible() == (id == peoplePage));
    }
    void nextPage(const unsigned expected)
    {
        activate(window->getCtrl<ctrlImageButton>(0));
        expectPage(expected);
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
    void close()
    {
        press(PadButton::B);
        BOOST_TEST_REQUIRE(WINDOWMANAGER.getTopMostWindow() == window);
        press(PadButton::B);
        BOOST_REQUIRE(dynamic_cast<iwMainMenu*>(WINDOWMANAGER.getTopMostWindow()) != nullptr);
        window = nullptr;
    }
    nobBaseWarehouse& hq()
    {
        auto* result = world().getSpecObj<nobBaseWarehouse>(world().getPlayer(0).getHQPos());
        BOOST_REQUIRE(result != nullptr);
        return *result;
    }
    void seedStock()
    {
        GoodsAndPeopleCounts added;
        for(const auto good : helpers::EnumRange<GoodType>{})
            if(convertShields(good) == good)
                added[good] = 1000u + rttr::enumCast(good);
        for(const auto job : helpers::EnumRange<Job>{})
            if(job != Job::BoatCarrier)
                added[job] = 2000u + rttr::enumCast(job);
        for(const auto soldier : helpers::EnumRange<ArmoredSoldier>{})
            added[soldier] = 10u + rttr::enumCast(soldier);
        // Seed the actual HQ and the player's aggregate together, so a saved replay is valid.
        hq().addToInventory(added, true);
        frame();
    }
    void expectAmount(const unsigned pageId, const unsigned item, const unsigned amount) const
    {
        const auto* text = page(pageId).getCtrl<ctrlText>(600u + item);
        BOOST_REQUIRE(text != nullptr);
        BOOST_TEST(text->getText() == std::to_string(amount));
        BOOST_TEST(text->getTextColor() == (amount ? COLOR_YELLOW : COLOR_RED));
        const auto* background = page(pageId).getCtrl<ctrlImage>(100u + item);
        BOOST_REQUIRE(background != nullptr);
        BOOST_TEST(!background->CanFocus());
        BOOST_TEST(page(pageId).getCtrl<ctrlButton>(100u + item) == nullptr);
        for(const unsigned offset : {400u, 500u, 700u})
        {
            const auto* overlay = page(pageId).getCtrl<ctrlImage>(offset + item);
            BOOST_REQUIRE(overlay != nullptr);
            BOOST_TEST(!overlay->isVisible());
        }
    }
    void expectVisibleCounts(const unsigned pageId)
    {
        const auto& inventory = world().getPlayer(0).getInventory();
        if(pageId == warePage)
        {
            for(const auto good : helpers::EnumRange<GoodType>{})
                if(page(warePage).getCtrl<ctrlText>(600u + rttr::enumCast(good)))
                    expectAmount(warePage, rttr::enumCast(good), inventory[good]);
        } else
        {
            for(const auto job : helpers::EnumRange<Job>{})
                if(page(peoplePage).getCtrl<ctrlText>(600u + rttr::enumCast(job)))
                    expectAmount(peoplePage, rttr::enumCast(job), inventory[job]);
        }
    }
    void expectStock(const Inventory& expected)
    {
        const auto& actual = world().getPlayer(0).getInventory();
        for(const auto good : helpers::EnumRange<GoodType>{})
            BOOST_TEST(actual[good] == expected[good]);
        for(const auto job : helpers::EnumRange<Job>{})
            BOOST_TEST(actual[job] == expected[job]);
        for(const auto soldier : helpers::EnumRange<ArmoredSoldier>{})
            BOOST_TEST(actual[soldier] == expected[soldier]);
        BOOST_TEST(ci().numErrors == 0u);
        BOOST_TEST(ci().numAsync == 0u);
        BOOST_TEST(ci().numReplayAsync == 0u);
    }
    void expectRows(const unsigned addons) const
    {
        const auto wareShown = [this](const GoodType good, const bool expected) {
            BOOST_TEST((page(warePage).getCtrl<ctrlText>(600u + rttr::enumCast(good)) != nullptr) == expected);
        };
        const auto jobShown = [this](const Job job, const bool expected) {
            BOOST_TEST((page(peoplePage).getCtrl<ctrlText>(600u + rttr::enumCast(job)) != nullptr) == expected);
        };
        wareShown(GoodType::Wood, true);
        wareShown(GoodType::ShieldRomans, true);
        for(const auto good :
            {GoodType::ShieldVikings, GoodType::ShieldAfricans, GoodType::ShieldJapanese, GoodType::WaterEmpty})
            wareShown(good, false);
        for(const auto good : {GoodType::Grapes, GoodType::Wine})
            wareShown(good, (addons & wine) != 0);
        for(const auto good : {GoodType::Skins, GoodType::Leather, GoodType::Armor})
            wareShown(good, (addons & leather) != 0);
        jobShown(Job::Helper, true);
        jobShown(Job::General, true);
        jobShown(Job::BoatCarrier, false);
        jobShown(Job::CharBurner, (addons & charburner) != 0);
        for(const auto job : {Job::Winegrower, Job::Vintner, Job::TempleServant})
            jobShown(job, (addons & wine) != 0);
        for(const auto job : {Job::Skinner, Job::Tanner, Job::LeatherWorker})
            jobShown(job, (addons & leather) != 0);
        BOOST_TEST(page(warePage).getCtrls<ctrlText>().size()
                   == 31u + ((addons & wine) ? 2u : 0u) + ((addons & leather) ? 3u : 0u));
        BOOST_TEST(page(peoplePage).getCtrls<ctrlText>().size()
                   == 30u + ((addons & wine) ? 3u : 0u) + ((addons & leather) ? 3u : 0u)
                        + ((addons & charburner) ? 1u : 0u));
    }
    boost::filesystem::path recordSavedStock()
    {
        const auto save = RTTRCONFIG.expandPath(s25::folders::save) / "stock.sav";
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
            if(GAMECLIENT.hostGame(CreateServerInfo(ServerType::Local, port, "Saved stock"),
                                   MapDescription(save, MapType::Savegame)))
                inLobby =
                  pumpWhile([] { return GAMECLIENT.getState() == ClientState::Config; }, std::chrono::seconds(10));
        }
        BOOST_TEST_REQUIRE(inLobby);
        ci().numErrors = 0;
        GameLobbyController controller(GAMECLIENT.getGameLobby(), GAMECLIENT.getMainPlayer());
        GAMECLIENT.commandSetReady(true);
        controller.startCountdown(0);
        pumpUntil([] { return GAMECLIENT.getState() == ClientState::Loading; }, "saved stock loading");
        GAMECLIENT.gameLoaded();
        pumpUntil([] { return GAMECLIENT.getState() == ClientState::Game; }, "saved stock game");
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
          "recorded stock command roundtrip");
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

BOOST_AUTO_TEST_SUITE(PadInventoryTests)

BOOST_FIXTURE_TEST_CASE(PhysicalPageBrowsingReadsLiveWholeRealmCountsWithoutEditingStock, InventoryPadFixture)
{
    run([this] {
        MapPoint storehousePos = MapPoint::invalid();
        RTTR_FOREACH_PT(MapPoint, world().getSize())
        {
            if(world().getBQ(pt, 0) >= BuildingQuality::House
               && world().getNO(pt)->getType() == NodalObjectType::Nothing)
            {
                storehousePos = pt;
                break;
            }
        }
        BOOST_REQUIRE(storehousePos.isValid());
        auto* storehouse = dynamic_cast<nobBaseWarehouse*>(
          BuildingFactory::createBuilding(world(), BuildingType::Storehouse, storehousePos, 0, Nation::Romans));
        BOOST_REQUIRE(storehouse != nullptr);
        storehouse->addToInventory(GoodCounts::make(GoodType::Wood, 137), true);
        storehouse->addToInventory(PeopleCounts::make(Job::Carpenter, 29), true);
        BOOST_TEST(world().getPlayer(0).getInventory()[GoodType::Wood] == hq().getInventory()[GoodType::Wood] + 137u);
        BOOST_TEST(world().getPlayer(0).getInventory()[Job::Carpenter] == hq().getInventory()[Job::Carpenter] + 29u);
        enter();
        expectVisibleCounts(warePage);
        expectRows(0);
        const auto previous = world().getPlayer(0).getInventory();
        seedStock();
        BOOST_TEST_REQUIRE(world().getPlayer(0).getInventory()[GoodType::Wood] > previous[GoodType::Wood]);
        expectVisibleCounts(warePage);
        const auto stock = world().getPlayer(0).getInventory();
        const auto checksum = AsyncChecksum::create(*ci().game);
        const unsigned gf = GAMECLIENT.getGFNumber();
        for(unsigned i = 0; i < 3; ++i)
        {
            nextPage(peoplePage);
            expectVisibleCounts(peoplePage);
            nextPage(warePage);
            expectVisibleCounts(warePage);
        }
        close();
        openFromMain();
        expectVisibleCounts(warePage);
        expectStock(stock);
        BOOST_TEST(GAMECLIENT.getGFNumber() == gf);
        BOOST_TEST((AsyncChecksum::create(*ci().game) == checksum));
        pumpUntilGF(gf + 40u);
        const auto replay = RTTRCONFIG.expandPath(s25::folders::replays) / GAMECLIENT.getReplayFilename();
        cleanupDesktop();
        GAMECLIENT.stop();
        GAMESERVER.stop();
        BOOST_TEST(rttr::test::numGCsForPlayer(replay, 0) == 0u);
    });
}

BOOST_AUTO_TEST_CASE(AllFiveNationsUseTheirShieldIconAndOneCanonicalStockCount)
{
    const std::array<GoodType, 5> shieldTypes{GoodType::ShieldAfricans, GoodType::ShieldJapanese,
                                              GoodType::ShieldRomans, GoodType::ShieldVikings,
                                              GoodType::ShieldJapanese};
    for(const auto nation : helpers::EnumRange<Nation>{})
    {
        InventoryPadFixture fixture;
        fixture.run(
          [&fixture, nation, &shieldTypes] {
              fixture.seedStock();
              fixture.enter();
              const auto id = rttr::enumCast(GoodType::ShieldRomans);
              const auto* image = fixture.page(warePage).getCtrl<ctrlImage>(300u + id);
              BOOST_REQUIRE(image != nullptr);
              const auto* expected = LOADER.getWareTex(shieldTypes[rttr::enumCast(nation)]);
              BOOST_REQUIRE(expected != nullptr);
              BOOST_TEST(image->getImage() == expected);
              fixture.expectAmount(warePage, id, fixture.world().getPlayer(0).getInventory()[GoodType::ShieldRomans]);
              fixture.expectRows(0);
              fixture.nextPage(peoplePage);
              fixture.expectVisibleCounts(peoplePage);
          },
          nation);
    }
}

BOOST_AUTO_TEST_CASE(AddonCombinationsShowOnlySupportedRowsAndLiveArmoredSoldierDetails)
{
    for(unsigned addons = 0; addons < 8; ++addons)
    {
        InventoryPadFixture fixture;
        fixture.run(
          [&fixture, addons] {
              fixture.seedStock();
              fixture.enter();
              fixture.expectRows(addons);
              fixture.expectVisibleCounts(warePage);
              fixture.nextPage(peoplePage);
              fixture.expectVisibleCounts(peoplePage);
              for(const auto job : SOLDIER_JOBS)
              {
                  const auto* image = fixture.page(peoplePage).getCtrl<ctrlImage>(100u + rttr::enumCast(job));
                  BOOST_REQUIRE(image != nullptr);
                  std::string expected = _(JOB_NAMES[job]);
                  if(addons & leather)
                  {
                      const auto& stock = fixture.world().getPlayer(0).getInventory();
                      expected += " (" + std::to_string(stock[jobEnumToAmoredSoldierEnum(job)]) + "/"
                                  + std::to_string(stock[job]) + " " + _("with armor)");
                  }
                  BOOST_TEST(image->getTooltip() == expected);
              }
          },
          Nation::Romans, addons);
    }
}

BOOST_FIXTURE_TEST_CASE(MouseHelpKeyboardBackAndControllerReopenPreserveTheWorld, InventoryPadFixture)
{
    run([this] {
        seedStock();
        const auto stock = world().getPlayer(0).getInventory();
        const auto checksum = AsyncChecksum::create(*ci().game);
        enter();
        mouseClick(*window->getCtrl<ctrlImageButton>(0));
        expectPage(peoplePage);
        expectVisibleCounts(peoplePage);
        mouseClick(*window->getCtrl<ctrlImageButton>(0));
        expectPage(warePage);
        press(PadButton::Y);
        activate(window->getCtrl<ctrlImageButton>(12));
        BOOST_REQUIRE(dynamic_cast<iwHelp*>(WINDOWMANAGER.getTopMostWindow()) != nullptr);
        WINDOWMANAGER.msgKeyDown(KeyEvent(KeyType::Escape));
        frame();
        BOOST_TEST_REQUIRE(WINDOWMANAGER.getTopMostWindow() == window);
        expectPage(warePage);
        press(PadButton::Y);
        nextPage(peoplePage);
        activate(window->getCtrl<ctrlImageButton>(12));
        BOOST_REQUIRE(dynamic_cast<iwHelp*>(WINDOWMANAGER.getTopMostWindow()) != nullptr);
        press(PadButton::B);
        BOOST_REQUIRE(dynamic_cast<iwHelp*>(WINDOWMANAGER.getTopMostWindow()) != nullptr);
        press(PadButton::B);
        BOOST_TEST_REQUIRE(WINDOWMANAGER.getTopMostWindow() == window);
        expectPage(peoplePage);
        press(PadButton::Y);
        close();
        openFromMain();
        expectVisibleCounts(warePage);
        expectStock(stock);
        BOOST_TEST((AsyncChecksum::create(*ci().game) == checksum));
    });
}

BOOST_FIXTURE_TEST_CASE(SavedStockReplaysToExactFinalFrameWhilePhysicalBrowsingRemainsReadonly, InventoryPadFixture)
{
    run(
      [this] {
          seedStock();
          const auto replay = recordSavedStock();
          BOOST_TEST_REQUIRE(rttr::test::numGCsForPlayer(replay, 0) == 1u);
          const auto stock = world().getPlayer(0).getInventory();
          GAMECLIENT.setInterface(&ci());
          BOOST_TEST_REQUIRE(GAMECLIENT.startReplay(replay));
          GAMECLIENT.gameLoaded();
          makeDesktop();
          expectStock(stock);
          enter();
          expectRows(wine | leather | charburner);
          expectVisibleCounts(warePage);
          nextPage(peoplePage);
          expectVisibleCounts(peoplePage);
          nextPage(warePage);
          GAMECLIENT.setPause(false);
          GAMECLIENT.skiptogf = GAMECLIENT.getLastReplayGF();
          pumpUntil([this] { return ci().replayEnded || ci().numErrors || ci().numReplayAsync; }, "stock replay end");
          frame();
          BOOST_TEST(ci().replayEnded);
          BOOST_TEST(GAMECLIENT.getGFNumber() == finalGF);
          BOOST_TEST((AsyncChecksum::create(*ci().game) == finalChecksum));
          expectStock(stock);
          expectVisibleCounts(warePage);
          nextPage(peoplePage);
          expectVisibleCounts(peoplePage);
          close();
      },
      Nation::Vikings, wine | leather | charburner);
}

BOOST_AUTO_TEST_CASE(ExceptionalCleanupRestoresSettingsBeforeFixtureDestruction)
{
    {
        InventoryPadFixture fixture;
        bool reachedProbe = false;
        BOOST_CHECK_THROW(fixture.run([&fixture, &reachedProbe] {
            fixture.enter();
            fixture.nextPage(peoplePage);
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
