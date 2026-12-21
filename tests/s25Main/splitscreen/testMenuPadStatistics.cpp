// Copyright (C) 2026 s25coop contributors
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "AsyncChecksum.h"
#include "LocalGameFixture.h"
#include "PadFixture.h"
#include "controls/ctrlImageButton.h"
#include "controls/ctrlOptionGroup.h"
#include "controls/ctrlText.h"
#include "controls/ctrlTextButton.h"
#include "driver/MouseCoords.h"
#include "ingameWindows/iwHelp.h"
#include "ingameWindows/iwMainMenu.h"
#include "ingameWindows/iwPadSystemMenu.h"
#include "ingameWindows/iwStatistics.h"
#include "gameTypes/StatisticTypes.h"
#include <boost/test/data/test_case.hpp>
#include <boost/test/unit_test.hpp>
#include <algorithm>
#include <array>
#include <chrono>
#include <limits>
#include <memory>
#include <set>
#include <stdexcept>
#include <thread>
#include <vector>

namespace {
constexpr PadDeviceId pad = 107;
constexpr unsigned typeGroup = MAX_PLAYERS + 1u;
constexpr unsigned timeGroup = typeGroup + 9u;
constexpr unsigned headlineId = timeGroup + 5u;
constexpr unsigned timeLabelStart = headlineId + 1u;
constexpr unsigned maxY = timeLabelStart + iwStatistics::MAX_TIME_LABELS;
constexpr unsigned minY = maxY + 1u;
constexpr unsigned helpId = minY + 1u;

[[noreturn]] void throwCleanupProbe()
{
    throw std::runtime_error("statistics cleanup probe");
}

struct StatisticsPadFixture : uiHelper::Fixture, rttr::test::LocalGameFixture
{
    rttr::test::PadFeeder pads{*uiHelper::getVideoDriver()};
    rttr::test::TestableGameInterface* dsk = nullptr;
    iwStatistics* window = nullptr;
    const bool savedDebugMode = SETTINGS.global.debugMode;
    const bool savedScale = SETTINGS.ingame.scaleStatistics;
    const decltype(SETTINGS.windows.persistentSettings) savedWindows = SETTINGS.windows.persistentSettings;

    template<class F>
    void run(const unsigned policy, F&& body)
    {
        try
        {
            beginGame(policy);
            body();
        } catch(...)
        {
            cleanup();
            throw;
        }
        cleanup();
    }

    void cleanup()
    {
        cleanupDesktop();
        SETTINGS.global.debugMode = savedDebugMode;
        SETTINGS.ingame.scaleStatistics = savedScale;
        SETTINGS.windows.persistentSettings = savedWindows;
    }

    void cleanupDesktop()
    {
        // The windows retain their viewer/factory: destroy them before stopping the backend.
        WINDOWMANAGER.switchTo(std::make_unique<Desktop>(nullptr));
        WINDOWMANAGER.draw();
        if(ci().game)
            world().setGameInterface(nullptr);
        dsk = nullptr;
        window = nullptr;
    }

    void beginGame(const unsigned policy)
    {
        SETTINGS.global.debugMode = false;
        SETTINGS.ingame.scaleStatistics = policy >= 3u;
        preventWindowRestore();
        hostAndEnterLobby();
        lobby().setPlayerState(1, PlayerState::AI, AI::Info(AI::Type::Dummy));
        lobby().setPlayerState(2, PlayerState::AI, AI::Info(AI::Type::Dummy));
        pumpUntil(
          [] {
              const auto lobby = GAMECLIENT.getGameLobby();
              return lobby->getPlayer(1).ps == PlayerState::AI && lobby->getPlayer(2).ps == PlayerState::AI;
          },
          "dummy AI configuration");
        lobby().setTeam(0, Team::Team1);
        lobby().setTeam(1, Team::Team1);
        lobby().setTeam(2, Team::Team2);
        pumpUntil(
          [] {
              const auto lobby = GAMECLIENT.getGameLobby();
              return lobby->getPlayer(0).team == Team::Team1 && lobby->getPlayer(1).team == Team::Team1
                     && lobby->getPlayer(2).team == Team::Team2;
          },
          "team broadcast");
        const auto before = GAMECLIENT.getGameLobby()->getSettings();
        auto settings = before;
        settings.setSelection(AddonId::STATISTICS_VISIBILITY, policy % 3u);
        lobby().changeGlobalGameSettings(settings);
        GAMECLIENT.getGameLobby()->getSettings() = before;
        GAMECLIENT.getGameLobby()->getSettings().setSelection(AddonId::STATISTICS_VISIBILITY, (policy + 1u) % 3u);
        pumpUntil(
          [policy] {
              return GAMECLIENT.getGameLobby()->getSettings().getSelection(AddonId::STATISTICS_VISIBILITY)
                     == policy % 3u;
          },
          "statistics visibility broadcast");
        startGame();
        BOOST_TEST(world().getGGS().getSelection(AddonId::STATISTICS_VISIBILITY) == policy % 3u);
        BOOST_TEST(world().getPlayer(0).isAlly(1));
        BOOST_TEST(!world().getPlayer(0).isAlly(2));
        makeDesktop();
    }

    void preventWindowRestore()
    {
        // Desktop destruction preserves open-window intent; each input path starts with no windows.
        for(auto& entry : SETTINGS.windows.persistentSettings)
            entry.second.isOpen = false;
    }

    void expectRestored() const
    {
        BOOST_TEST(SETTINGS.global.debugMode == savedDebugMode);
        BOOST_TEST(SETTINGS.ingame.scaleStatistics == savedScale);
        BOOST_TEST(SETTINGS.windows.persistentSettings.size() == savedWindows.size());
        for(const auto& entry : savedWindows)
        {
            const auto it = SETTINGS.windows.persistentSettings.find(entry.first);
            BOOST_REQUIRE(it != SETTINGS.windows.persistentSettings.end());
            const auto& actual = it->second;
            BOOST_TEST(actual.isOpen == entry.second.isOpen);
            BOOST_TEST(actual.isMinimized == entry.second.isMinimized);
            BOOST_TEST(actual.isPinned == entry.second.isPinned);
            BOOST_TEST((actual.lastPos == entry.second.lastPos));
            BOOST_TEST((actual.restorePos == entry.second.restorePos));
        }
    }

    void makeDesktop()
    {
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
        // Closing a window may reactivate the desktop and replace the backend observer.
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
            // Shoulder navigation does not wrap; returning to an earlier control needs Left.
            for(const auto direction : {PadButton::RightShoulder, PadButton::LeftShoulder})
            {
                for(unsigned i = 0; i < 40 && focused() != target; ++i)
                    press(direction);
            }
        }
        BOOST_TEST_REQUIRE(focused() == target);
    }

    void enter()
    {
        press(PadButton::Back);
        auto* system = dynamic_cast<iwPadSystemMenu*>(WINDOWMANAGER.getTopMostWindow());
        BOOST_TEST_REQUIRE(system != nullptr);
        focusUntil(system->getCtrl<ctrlTextButton>(iwPadSystemMenu::ID_MAIN_SELECTION));
        press(PadButton::A);
        openFromMain();
    }

    void openFromMain()
    {
        auto* main = dynamic_cast<iwMainMenu*>(WINDOWMANAGER.getTopMostWindow());
        BOOST_TEST_REQUIRE(main != nullptr);
        press(PadButton::Y);
        focusUntil(main->getCtrl<ctrlImageButton>(3));
        press(PadButton::A);
        window = dynamic_cast<iwStatistics*>(WINDOWMANAGER.getTopMostWindow());
        BOOST_TEST_REQUIRE(window != nullptr);
        press(PadButton::Y);
        BOOST_TEST_REQUIRE(dsk->GetPlayerView(0).GetFocus().GetRoot() == window);
    }

    void mouseClick(const Window& control, const DrawPoint& offset = DrawPoint(10, 5))
    {
        MouseCoords mc(control.getDrawPos() + offset);
        mc.ldown = true;
        WINDOWMANAGER.msgLeftDown(mc);
        mc.ldown = false;
        WINDOWMANAGER.msgLeftUp(mc);
        frame();
    }

    std::array<bool, 3> visible{};
    StatisticType category = StatisticType::Country;
    StatisticTime duration = StatisticTime::T15Minutes;

    void click(Window* control)
    {
        focusUntil(control);
        press(PadButton::A);
    }
    ctrlOptionGroup& group(const unsigned id) const { return *window->getCtrl<ctrlOptionGroup>(id); }
    ctrlText& label(const unsigned id) const { return *window->getCtrl<ctrlText>(id); }

    void initializeVisible(const unsigned policy)
    {
        for(unsigned p = 0; p < visible.size(); ++p)
            visible[p] = GAMECLIENT.isReplayModeOn() || policy % 3u == 0u || p == 0u || (policy % 3u == 1u && p == 1u);
        category = StatisticType::Country;
        duration = StatisticTime::T15Minutes;
    }
    void seedHistory()
    {
        // Populate actual statistic history through its public update path, without fake UI state.
        for(unsigned n = 0; n < 64; ++n)
        {
            for(unsigned p = 0; p < visible.size(); ++p)
            {
                auto& player = world().getPlayer(p);
                player.setStatisticValue(StatisticType::Country, (p + 1u) * 100u + n);
                player.setStatisticValue(StatisticType::Buildings, (p + 1u) * 20u + n);
                player.setStatisticValue(StatisticType::Gold, (p + 1u) * 50u + n);
                player.setStatisticValue(StatisticType::Vanquished, p * 30u + n);
                player.statisticStep();
            }
        }
        BOOST_TEST(world().getPlayer(2).getStatistic(StatisticTime::T16Hours).data[StatisticType::Country][1] > 0u);
    }
    using History = std::array<helpers::EnumArray<GamePlayer::Statistic, StatisticTime>, 3>;
    History snapshotHistory()
    {
        History result{};
        for(unsigned p = 0; p < result.size(); ++p)
            for(const auto time : helpers::enumRange<StatisticTime>())
                result[p][time] = world().getPlayer(p).getStatistic(time);
        return result;
    }
    void expectHistoryUnchanged(const History& expected)
    {
        for(unsigned p = 0; p < expected.size(); ++p)
        {
            for(const auto time : helpers::enumRange<StatisticTime>())
            {
                const auto& actual = world().getPlayer(p).getStatistic(time);
                const auto& before = expected[p][time];
                BOOST_TEST(actual.currentIndex == before.currentIndex);
                BOOST_TEST(actual.counter == before.counter);
                for(const auto type : helpers::enumRange<StatisticType>())
                    for(unsigned i = 0; i < NUM_STAT_STEPS; ++i)
                        BOOST_TEST(actual.data[type][i] == before.data[type][i]);
                for(unsigned ware = 0; ware < NUM_STAT_MERCHANDISE_TYPES; ++ware)
                    for(unsigned i = 0; i < NUM_STAT_STEPS; ++i)
                        BOOST_TEST(actual.merchandiseData[ware][i] == before.merchandiseData[ware][i]);
            }
        }
    }

    void expectAxis()
    {
        unsigned maximum = 1;
        unsigned minimum = std::numeric_limits<unsigned>::max();
        for(unsigned p = 0; p < visible.size(); ++p)
        {
            if(!visible[p])
                continue;
            const auto& data = world().getPlayer(p).getStatistic(duration).data[category];
            maximum = std::max(maximum, *std::max_element(data.begin(), data.end()));
            minimum = std::min(minimum, *std::min_element(data.begin(), data.end()));
        }
        if(std::none_of(visible.begin(), visible.end(), [](const bool on) { return on; }))
            minimum = 0;
        if(SETTINGS.ingame.scaleStatistics && maximum == minimum)
        {
            --minimum;
            ++maximum;
        }
        BOOST_TEST(label(maxY).getText() == std::to_string(maximum));
        BOOST_TEST(label(minY).isVisible() == SETTINGS.ingame.scaleStatistics);
        if(SETTINGS.ingame.scaleStatistics)
            BOOST_TEST(label(minY).getText() == std::to_string(minimum));
    }
    void expectTimeLabels() const
    {
        const std::array<std::vector<std::string>, 4> values{{{"0", "-15", "-12", "-9", "-6", "-3"},
                                                              {"0", "-60", "-50", "-40", "-30", "-20", "-10"},
                                                              {"0", "-240", "-180", "-120", "-60"},
                                                              {"0", "-960", "-720", "-480", "-240"}}};
        const auto& expected = values[rttr::enumCast(duration)];
        for(unsigned i = 0; i < iwStatistics::MAX_TIME_LABELS; ++i)
        {
            const auto& text = label(timeLabelStart + i);
            BOOST_TEST(text.isVisible() == (i < expected.size()));
            if(i < expected.size())
                BOOST_TEST(text.getText() == expected[i]);
        }
    }
    void expectFocusPolicy(const unsigned policy)
    {
        std::set<const Window*> expected{window->getCtrl<ctrlImageButton>(helpId)};
        for(unsigned p = 0; p < visible.size(); ++p)
        {
            auto* button = window->getCtrl<ctrlImageButton>(p);
            BOOST_TEST_REQUIRE(button != nullptr);
            BOOST_TEST(button->getEnabled() == visible[p]);
            if(visible[p])
                expected.insert(button);
            else
            {
                // Mouse cannot turn an unavailable opponent's statistic on either.
                mouseClick(*button);
                expectAxis();
            }
        }
        for(unsigned i = 0; i < 8; ++i)
            expected.insert(group(typeGroup).getCtrl<ctrlImageButton>(typeGroup + 1u + i));
        for(unsigned i = 0; i < 4; ++i)
            expected.insert(group(timeGroup).getCtrl<ctrlTextButton>(timeGroup + 1u + i));
        focusUntil(window->getCtrl<ctrlImageButton>(helpId));
        std::set<const Window*> visited;
        for(const auto direction : {PadButton::LeftShoulder, PadButton::RightShoulder})
        {
            for(unsigned n = 0; n < 20; ++n)
            {
                visited.insert(focused());
                press(direction);
            }
        }
        BOOST_TEST(visited == expected);
        BOOST_TEST(world().getGGS().getSelection(AddonId::STATISTICS_VISIBILITY) == policy % 3u);
    }
    void browseAll()
    {
        const std::array<const char*, 8> headers{{"Size of country", "Buildings", "Inhabitants", "Merchandise",
                                                  "Military strength", "Gold", "Productivity", "Vanquished enemies"}};
        for(const auto time : helpers::enumRange<StatisticTime>())
        {
            click(group(timeGroup).getCtrl<ctrlTextButton>(timeGroup + 1u + rttr::enumCast(time)));
            duration = time;
            BOOST_TEST(group(timeGroup).getSelection() == timeGroup + 1u + rttr::enumCast(time));
            expectTimeLabels();
            for(unsigned i = 0; i < headers.size(); ++i)
            {
                click(group(typeGroup).getCtrl<ctrlImageButton>(typeGroup + 1u + i));
                category = static_cast<StatisticType>(i);
                BOOST_TEST(group(typeGroup).getSelection() == typeGroup + 1u + i);
                BOOST_TEST(label(headlineId).getText() == headers[i]);
                expectAxis();
            }
        }
    }
    void togglePlayers()
    {
        for(unsigned p = 0; p < visible.size(); ++p)
        {
            auto* button = window->getCtrl<ctrlImageButton>(p);
            if(!button->getEnabled())
                continue;
            click(button);
            visible[p] = !visible[p];
            expectAxis();
        }
        BOOST_TEST(std::none_of(visible.begin(), visible.end(), [](const bool on) { return on; }));
        browseAll();
        for(unsigned p = 0; p < visible.size(); ++p)
        {
            auto* button = window->getCtrl<ctrlImageButton>(p);
            if(!button->getEnabled())
                continue;
            mouseClick(*button);
            visible[p] = true;
            expectAxis();
        }
    }
    void helpCloseAndReopen(const unsigned policy)
    {
        click(window->getCtrl<ctrlImageButton>(helpId));
        BOOST_TEST_REQUIRE(dynamic_cast<iwHelp*>(WINDOWMANAGER.getTopMostWindow()) != nullptr);
        press(PadButton::B);
        BOOST_TEST_REQUIRE(dynamic_cast<iwHelp*>(WINDOWMANAGER.getTopMostWindow()) != nullptr);
        press(PadButton::B);
        BOOST_TEST_REQUIRE(WINDOWMANAGER.getTopMostWindow() == window);
        press(PadButton::Y);
        expectAxis();
        press(PadButton::B);
        BOOST_TEST_REQUIRE(WINDOWMANAGER.getTopMostWindow() == window);
        press(PadButton::B);
        BOOST_TEST_REQUIRE(dynamic_cast<iwMainMenu*>(WINDOWMANAGER.getTopMostWindow()) != nullptr);
        window = nullptr;
        openFromMain();
        // This window intentionally starts at its defaults; there is no saved selection state.
        initializeVisible(policy);
        BOOST_TEST(group(typeGroup).getSelection() == typeGroup + 1u);
        BOOST_TEST(group(timeGroup).getSelection() == timeGroup + 1u);
        expectTimeLabels();
        expectAxis();
    }
};
} // namespace

BOOST_AUTO_TEST_SUITE(PadStatisticsTests)

BOOST_DATA_TEST_CASE_F(StatisticsPadFixture, CategoriesTimesVisibilityAndEmptyScaledChart,
                       boost::unit_test::data::make({0u, 1u, 2u, 3u, 4u, 5u}), policy)
{
    run(policy, [this, policy] {
        seedHistory();
        enter();
        initializeVisible(policy);
        const auto before = AsyncChecksum::create(*ci().game);
        const auto gf = GAMECLIENT.getGFNumber();
        const auto history = snapshotHistory();
        expectAxis();
        expectFocusPolicy(policy);
        browseAll();
        togglePlayers();
        helpCloseAndReopen(policy);
        BOOST_TEST((AsyncChecksum::create(*ci().game) == before));
        BOOST_TEST(GAMECLIENT.getGFNumber() == gf);
        expectHistoryUnchanged(history);
        BOOST_TEST(ci().numErrors == 0u);
        BOOST_TEST(ci().numAsync == 0u);
    });
    expectRestored();
}

BOOST_FIXTURE_TEST_CASE(ConstantPositiveHistoryKeepsThePopulatedScaleMargin, StatisticsPadFixture)
{
    run(5, [this] {
        auto& player = world().getPlayer(0);
        for(unsigned i = 0; i < NUM_STAT_STEPS; ++i)
        {
            player.setStatisticValue(StatisticType::Country, 42);
            player.statisticStep();
        }
        enter();
        initializeVisible(5);
        BOOST_TEST(label(minY).getText() == "41");
        BOOST_TEST(label(maxY).getText() == "43");
        click(window->getCtrl<ctrlImageButton>(0));
        BOOST_TEST(label(minY).getText() == "0");
        BOOST_TEST(label(maxY).getText() == "1");
        mouseClick(*window->getCtrl<ctrlImageButton>(0));
        BOOST_TEST(label(minY).getText() == "41");
        BOOST_TEST(label(maxY).getText() == "43");
    });
    expectRestored();
}

BOOST_DATA_TEST_CASE_F(StatisticsPadFixture, ReplayAllowsOpponentBrowsingRegardlessOfLiveVisibility,
                       boost::unit_test::data::make({2u, 5u}), policy)
{
    run(policy, [this, policy] {
        pumpUntilGF(GAMECLIENT.getGFNumber() + 40u);
        const auto replay = RTTRCONFIG.expandPath(s25::folders::replays) / GAMECLIENT.getReplayFilename();
        cleanupDesktop();
        preventWindowRestore();
        GAMECLIENT.stop();
        GAMESERVER.stop();
        GAMECLIENT.setInterface(&ci());
        BOOST_TEST_REQUIRE(GAMECLIENT.startReplay(replay));
        GAMECLIENT.gameLoaded();
        makeDesktop();
        GAMECLIENT.setPause(false);
        enter();
        initializeVisible(policy);
        const auto history = snapshotHistory();
        expectFocusPolicy(policy);
        browseAll();
        togglePlayers();
        helpCloseAndReopen(policy);
        expectHistoryUnchanged(history);
        GAMECLIENT.skiptogf = GAMECLIENT.getLastReplayGF();
        pumpUntil([this] { return ci().replayEnded || ci().numErrors || ci().numReplayAsync; },
                  "statistics replay to finish");
        frame();
        BOOST_TEST(ci().replayEnded);
        expectAxis();
        BOOST_TEST(ci().numErrors == 0u);
        BOOST_TEST(ci().numReplayAsync == 0u);
    });
}

BOOST_AUTO_TEST_CASE(ExceptionalCleanupRestoresSettingsBeforeFixtureDestruction)
{
    const auto scaleBefore = SETTINGS.ingame.scaleStatistics;
    const auto debugBefore = SETTINGS.global.debugMode;
    {
        StatisticsPadFixture fixture;
        bool reachedProbe = false;
        BOOST_CHECK_THROW(fixture.run(3,
                                      [&fixture, &reachedProbe] {
                                          fixture.enter();
                                          reachedProbe = true;
                                          throwCleanupProbe();
                                      }),
                          std::runtime_error);
        BOOST_TEST(reachedProbe);
        BOOST_TEST(WINDOWMANAGER.getTopMostWindow() == nullptr);
        fixture.expectRestored();
        BOOST_TEST(SETTINGS.ingame.scaleStatistics == scaleBefore);
        BOOST_TEST(SETTINGS.global.debugMode == debugBefore);
    }
    BOOST_TEST(SETTINGS.ingame.scaleStatistics == scaleBefore);
    BOOST_TEST(SETTINGS.global.debugMode == debugBefore);
}

BOOST_AUTO_TEST_SUITE_END()
