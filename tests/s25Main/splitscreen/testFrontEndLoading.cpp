// Copyright (C) 2026 s25coop contributors
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "LocalGameFixture.h"
#include "MenuPadFixture.h"
#include "PadFixture.h"
#include "controls/ctrlMultiline.h"
#include "controls/ctrlText.h"
#include "controls/ctrlTimer.h"
#include "desktops/dskDirectIP.h"
#include "desktops/dskGameLoader.h"
#include "desktops/dskHome.h"
#include "desktops/dskSinglePlayer.h"
#include "desktops/dskTitle.h"
#include "driver/KeyEvent.h"
#include "driver/MouseCoords.h"
#include "ingameWindows/iwMsgbox.h"
#include "postSystem/PostBox.h"
#include "postSystem/PostManager.h"
#include <boost/nowide/fstream.hpp>
#include <boost/test/unit_test.hpp>
#include <chrono>
#include <stdexcept>
#include <thread>

namespace {
using Page = dskGameLoader;
constexpr PadDeviceId pad = 97;

[[noreturn]] void cleanupProbe()
{
    throw std::runtime_error("deliberate loading-fixture cleanup probe");
}

// Original S2 graphics are the sole bypass. The timed loader, real views, postboxes,
// client/server gameLoaded handshake and first simulation frames stay in production code.
class GraphicsBypass : public Page
{
public:
    explicit GraphicsBypass(std::shared_ptr<Game> game, unsigned failureMode = 0)
        : Page(game), game_(std::move(game)), failureMode_(failureMode)
    {}

protected:
    bool loadTextures() override
    {
        LOADER.loadDummyMapFiles();
        if(failureMode_ == 2)
            CI_Error(ClientError::ConnectionLost);
        return true;
    }
    std::unique_ptr<dskGameInterface> CreateGameInterface() override
    {
        if(failureMode_ == 1)
            throw std::runtime_error("deliberate game-view initialization failure");
        if(failureMode_ == 3)
            CI_Error(ClientError::ConnectionLost);
        return std::make_unique<rttr::test::TestableGameInterface>(game_, GAMECLIENT.getNWFInfo(),
                                                                   GAMECLIENT.getPlayerId(), false);
    }

private:
    std::shared_ptr<Game> game_;
    unsigned failureMode_;
};

struct LoadingFixture : rttr::test::LocalGameFixture, rttr::test::MenuPadFixture
{
    const decltype(SETTINGS.video) savedVideo = SETTINGS.video;
    const VideoMode savedSize = VIDEODRIVER.getWindowSize();
    const DisplayMode savedMode = VIDEODRIVER.getDisplayMode();
    const decltype(SETTINGS.windows.persistentSettings) savedWindows = SETTINGS.windows.persistentSettings;
    const bool savedSmartCursor = SETTINGS.global.smartCursor;
    const unsigned savedScale = VIDEODRIVER.getGuiScale().percent();

    void frame() override
    {
        video.tickCount_ += frameMs;
        pump();
        WINDOWMANAGER.draw();
    }
    void tick()
    {
        // ctrlTimer uses real elapsed time, not the mock driver's tick count.
        std::this_thread::sleep_for(std::chrono::milliseconds(55));
        frame();
    }
    template<class F>
    bool until(const F& done)
    {
        for(unsigned i = 0; i < 10000 && !done(); ++i)
        {
            frame();
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        return done();
    }
    void cleanup()
    {
        GAMECLIENT.stop();
        GAMESERVER.stop();
        WINDOWMANAGER.switchTo(std::make_unique<Desktop>(nullptr));
        frame();
        GAMECLIENT.setInterface(&ci());
        VIDEODRIVER.setGuiScalePercent(savedScale);
        VIDEODRIVER.resizeScreen(savedSize, savedMode);
        SETTINGS.video = savedVideo;
        SETTINGS.windows.persistentSettings = savedWindows;
        SETTINGS.global.smartCursor = savedSmartCursor;
        padInput().reset();
        video.padEvents_.clear();
        dskHome::ForgetLastChoice();
        BOOST_TEST((GAMECLIENT.getState() == ClientState::Stopped));
        BOOST_TEST((SETTINGS.video.windowedSize == savedVideo.windowedSize));
        BOOST_TEST((VIDEODRIVER.getWindowSize() == savedSize));
        BOOST_TEST(SETTINGS.global.smartCursor == savedSmartCursor);
    }
    template<class F>
    void checked(const F& body)
    {
        try
        {
            body();
        } catch(...)
        {
            cleanup();
            throw;
        }
        cleanup();
    }
    void prepare(unsigned controllers = 2)
    {
        for(auto& entry : SETTINGS.windows.persistentSettings)
            entry.second.isOpen = false;
        // A new game's actual mission onStart checks that loading created postboxes first.
        boost::nowide::ofstream(boost::filesystem::path(mapPath()).replace_extension("lua").string())
          << "function getRequiredLuaVersion() return 1 end\n"
             "function onStart(first) rttr:SetMissionGoal(0,'Loading mission goal') end\n";
        WINDOWMANAGER.switchTo(std::make_unique<dskTitle>());
        frame();
        for(unsigned i = 0; i < controllers; ++i)
        {
            connect(pad + i);
            press(pad + i, PadButton::A);
        }
        BOOST_TEST_REQUIRE(padInput().GetParty().Members().size() == controllers);
        frontend::SetMenuStyle(frontend::MenuStyle::FrontEnd);
        hostAndEnterLobby();
        for(unsigned i = 1; i < GAMECLIENT.getGameLobby()->getNumPlayers(); ++i)
            lobby().closeSlot(i);
        pumpUntil(
          [] {
              const auto current = GAMECLIENT.getGameLobby();
              for(unsigned i = 1; i < current->getNumPlayers(); ++i)
              {
                  if(current->getPlayer(i).ps != PlayerState::Locked)
                      return false;
              }
              return true;
          },
          "scripted solo lobby slots closed");
        GAMECLIENT.SetSharedLocalViews(controllers - 1);
        GAMECLIENT.commandSetReady(true);
        lobby().startCountdown(0);
        pumpUntil([] { return GAMECLIENT.getState() == ClientState::Loading; }, "real loading state");
        BOOST_TEST_REQUIRE(ci().game);
    }
    Page& show(bool bypass = true, unsigned failureMode = 0)
    {
        if(bypass)
            WINDOWMANAGER.switchTo(std::make_unique<GraphicsBypass>(ci().game, failureMode));
        else
            WINDOWMANAGER.switchTo(std::make_unique<Page>(ci().game));
        frame();
        auto* page = desktopAs<Page>();
        BOOST_TEST_REQUIRE(page);
        return *page;
    }
    void click(const Window& control)
    {
        MouseCoords mouse(control.getDrawPos() + Position(control.getSize() / 2u));
        WINDOWMANAGER.msgMouseMove(mouse);
        mouse.ldown = true;
        WINDOWMANAGER.msgLeftDown(mouse);
        mouse.ldown = false;
        WINDOWMANAGER.msgLeftUp(mouse);
        frame();
    }
    void acknowledge(bool controller)
    {
        auto* error = dynamic_cast<iwMsgbox*>(WINDOWMANAGER.getTopMostWindow());
        BOOST_TEST_REQUIRE(error);
        if(controller)
            press(pad, PadButton::A);
        else
            click(*error->getCtrl<Window>(2));
        frame();
        BOOST_TEST(WINDOWMANAGER.getTopMostWindow() == nullptr);
        BOOST_TEST((GAMECLIENT.getState() == ClientState::Stopped));
    }
};
} // namespace

BOOST_AUTO_TEST_SUITE(FrontEndLoadingTests)

BOOST_FIXTURE_TEST_CASE(RealTimedLoadCreatesViewsBeforeMissionGoalAndStartsTwoOrFourControllers, LoadingFixture)
{
    checked([&] {
        for(unsigned count : {2u, 4u})
        {
            prepare(count);
            auto& page = show();
            BOOST_TEST(page.getCtrl<ctrlText>(Page::ID_MapTitle)->getText() == GAMECLIENT.getMapTitle());
            BOOST_TEST(!page.WantsPadInput());
            BOOST_TEST(!page.HasBackAction());
            BOOST_TEST(page.GetPlayerStrip().size() == count);
            BOOST_TEST(page.GetFooterKeys().empty());
            BOOST_TEST(page.getCtrl<ctrlMultiline>(Page::ID_Tip)->getNumLines() == 1u);
            BOOST_TEST(page.getCtrl<ctrlMultiline>(Page::ID_Controls)->getNumLines() == 1u);
            BOOST_TEST_REQUIRE(until([] { return desktopAs<rttr::test::TestableGameInterface>(); }));
            auto* game = desktopAs<rttr::test::TestableGameInterface>();
            BOOST_TEST_REQUIRE(game);
            BOOST_TEST((GAMECLIENT.getState() == ClientState::Game));
            BOOST_TEST(ci().game->isStarted());
            BOOST_TEST(game->GetNumViews() == count);
            for(unsigned i = 0; i < count; ++i)
            {
                BOOST_TEST(game->GetPlayerView(i).getPlayerId() == GAMECLIENT.getPlayerId());
                BOOST_TEST((game->GetPadRouter().GetSlot(pad + i) == i));
            }
            const auto* box = ci().game->world_.getPostMgr().getPostBox(GAMECLIENT.getPlayerId());
            BOOST_TEST_REQUIRE(box);
            BOOST_TEST(box->getCurrentMissionGoal() == "Loading mission goal");
            GAMECLIENT.setInterface(&ci());
            const unsigned first = GAMECLIENT.getGFNumber();
            BOOST_TEST_REQUIRE(until([first] { return GAMECLIENT.getGFNumber() >= first + 12; }));
            BOOST_TEST(ci().numErrors == 0u);
            BOOST_TEST(ci().numAsync == 0u);
            cleanup();
        }
    });
}

BOOST_FIXTURE_TEST_CASE(StagesDescribeCompletedWorkAndTheActualClientWait, LoadingFixture)
{
    checked([&] {
        prepare();
        auto& page = show();
        for(const auto* status : {_("Map loaded"), _("Preparing tribes..."), _("Loading game resources..."),
                                  _("Creating game views..."), _("Waiting for the other players...")})
        {
            tick();
            BOOST_TEST(page.getCtrl<ctrlText>(Page::ID_Status)->getText() == status);
        }
        BOOST_TEST((GAMECLIENT.getState() == ClientState::Loaded));
        BOOST_TEST(!ci().game->isStarted());
        BOOST_TEST_REQUIRE(ci().game->world_.getPostMgr().getPostBox(GAMECLIENT.getPlayerId()));
        BOOST_TEST_REQUIRE(until([] { return desktopAs<rttr::test::TestableGameInterface>(); }));
        BOOST_TEST(ci().game->isStarted());
    });
}

BOOST_FIXTURE_TEST_CASE(ReentrantResourceOrViewErrorsCannotOverwriteFailureOrRestartTheTimer, LoadingFixture)
{
    checked([&] {
        for(unsigned mode : {2u, 3u})
        {
            prepare();
            auto& page = show(true, mode);
            BOOST_TEST_REQUIRE(until([] { return WINDOWMANAGER.getTopMostWindow(); }));
            BOOST_TEST(page.getCtrl<ctrlText>(Page::ID_Status)->getText() == _("Loading failed"));
            BOOST_TEST(!page.getCtrl<ctrlTimer>(Page::ID_Timer)->isRunning());
            BOOST_TEST((GAMECLIENT.getState() == ClientState::Loading));
            tick();
            BOOST_TEST(page.getCtrl<ctrlText>(Page::ID_Status)->getText() == _("Loading failed"));
            BOOST_TEST(!page.getCtrl<ctrlTimer>(Page::ID_Timer)->isRunning());
            acknowledge(true);
            BOOST_TEST_REQUIRE(desktopAs<dskHome>());
            cleanup();
        }
    });
}

BOOST_FIXTURE_TEST_CASE(PhysicalResizeAndPendingActivationKeepContentInFrameWithoutChangingParty, LoadingFixture)
{
    checked([&] {
        prepare();
        auto& page = show();
        for(const auto size : {VideoMode(800, 600), VideoMode(1280, 800)})
        {
            VIDEODRIVER.resizeScreen(size, DisplayMode::Windowed);
            frame();
            BOOST_TEST((page.getSize() == VIDEODRIVER.getRenderSize()));
            const auto& area = page.GetFrame().content;
            for(const unsigned id : {Page::ID_Tip, Page::ID_Controls})
            {
                const auto* control = page.getCtrl<Window>(id);
                if(control->isVisible())
                {
                    const auto rect = control->getDrawRect();
                    BOOST_TEST(rect.left >= area.left);
                    BOOST_TEST(rect.top >= area.top);
                    BOOST_TEST(rect.right <= area.right);
                    BOOST_TEST(rect.bottom <= area.bottom);
                }
            }
            BOOST_TEST(page.getCtrl<Window>(Page::ID_Controls)->isVisible() == true);
            BOOST_TEST(padInput().GetParty().Members().size() == 2u);
        }
        // Resize callbacks clamp to the smallest UI size (640x480, VideoDriverWrapper::MinUiSize). Actual small
        // render units apply on entry.
        VIDEODRIVER.resizeScreen(VideoMode(400, 240), DisplayMode::Windowed);
        frame();
        BOOST_TEST(page.getSize().x >= VideoDriverWrapper::MinUiSize.x);
        WINDOWMANAGER.switchTo(std::make_unique<GraphicsBypass>(ci().game));
        frame();
        auto* small = desktopAs<Page>();
        BOOST_TEST_REQUIRE(small);
        BOOST_TEST_REQUIRE(small->GetFrame().content.getSize().y < 180u);
        BOOST_TEST(!small->getCtrl<Window>(Page::ID_Controls)->isVisible());
        BOOST_TEST(!small->getCtrl<Window>(Page::ID_Tip)->isVisible());
        VIDEODRIVER.resizeScreen(VideoMode(1280, 800), DisplayMode::Windowed);
        frame();
        BOOST_TEST(small->getCtrl<Window>(Page::ID_Controls)->isVisible());
        WINDOWMANAGER.switchTo(std::make_unique<GraphicsBypass>(ci().game));
        VIDEODRIVER.resizeScreen(VideoMode(800, 600), DisplayMode::Windowed);
        frame();
        BOOST_TEST((desktopAs<Page>()->getSize() == VIDEODRIVER.getRenderSize()));
        BOOST_TEST(desktopAs<Page>()->getCtrl<Window>(Page::ID_Controls)->isVisible());
    });
}

BOOST_FIXTURE_TEST_CASE(LoadingConsumesNoPadEventsAndErrorAcknowledgementCannotReachHomeInTheSameBatch, LoadingFixture)
{
    checked([&] {
        prepare();
        auto& page = show();
        for(const auto button : {PadButton::A, PadButton::B, PadButton::Start, PadButton::DpadDown})
            tap(pad, button);
        const auto pending = video.padEvents_.size();
        frame();
        BOOST_TEST(video.padEvents_.size() == pending);
        WINDOWMANAGER.msgKeyDown(KeyEvent(KeyType::Escape));
        WINDOWMANAGER.msgKeyDown(KeyEvent(KeyType::Return));
        frame();
        BOOST_TEST(desktopAs<Page>() == &page);
        BOOST_TEST((GAMECLIENT.getState() == ClientState::Loading));
        BOOST_TEST(WINDOWMANAGER.getTopMostWindow() == nullptr);
        video.padEvents_.clear();
        page.CI_Error(ClientError::ConnectionLost);
        page.LC_Status_Error("second failure must not open another modal");
        auto* error = WINDOWMANAGER.getTopMostWindow();
        BOOST_TEST_REQUIRE(error);
        BOOST_TEST(page.WantsPadInput());
        BOOST_TEST(!page.getCtrl<ctrlTimer>(Page::ID_Timer)->isRunning());
        page.CI_GameStarted();
        BOOST_TEST(!WINDOWMANAGER.IsSwitchPending());
        tap(pad, PadButton::A);
        tap(pad, PadButton::B);
        frame();
        frame();
        BOOST_TEST_REQUIRE(desktopAs<dskHome>());
        BOOST_TEST(padInput().GetParty().Members().size() == 2u);
        BOOST_TEST(WINDOWMANAGER.getTopMostWindow() == nullptr);
        BOOST_TEST((GAMECLIENT.getState() == ClientState::Stopped));
    });
}

BOOST_FIXTURE_TEST_CASE(RealMissingResourcesStopLoadingAndPadAcknowledgementReturnsHome, LoadingFixture)
{
    checked([&] {
        prepare();
        rttr::test::TmpFolder empty;
        rttr::test::ConfigOverride gameOverride("GAME", empty);
        auto& page = show(false);
        BOOST_TEST_REQUIRE(until([] { return WINDOWMANAGER.getTopMostWindow(); }));
        BOOST_TEST(page.getCtrl<ctrlText>(Page::ID_Status)->getText() == _("Loading failed"));
        BOOST_TEST(!page.getCtrl<ctrlTimer>(Page::ID_Timer)->isRunning());
        BOOST_TEST((GAMECLIENT.getState() == ClientState::Loading));
        tick();
        BOOST_TEST(desktopAs<Page>() == &page);
        acknowledge(true);
        BOOST_TEST_REQUIRE(desktopAs<dskHome>());
    });
}

BOOST_FIXTURE_TEST_CASE(ViewInitializationFailureHasOneModalAndMouseCanAcknowledgeIt, LoadingFixture)
{
    checked([&] {
        prepare();
        auto& page = show(true, 1);
        BOOST_TEST_REQUIRE(until([] { return WINDOWMANAGER.getTopMostWindow(); }));
        auto* error = WINDOWMANAGER.getTopMostWindow();
        page.CI_Error(ClientError::ConnectionLost);
        frame();
        BOOST_TEST(WINDOWMANAGER.getTopMostWindow() == error);
        BOOST_TEST(!page.getCtrl<ctrlTimer>(Page::ID_Timer)->isRunning());
        acknowledge(false);
        BOOST_TEST_REQUIRE(desktopAs<dskHome>());
    });
}

BOOST_FIXTURE_TEST_CASE(ErrorBeforeActivationIsShownAfterThePendingSwitchAndDoesNotAdvanceLoading, LoadingFixture)
{
    checked([&] {
        prepare();
        auto pending = std::make_unique<GraphicsBypass>(ci().game);
        pending->CI_Error(ClientError::ConnectionLost);
        WINDOWMANAGER.switchTo(std::move(pending));
        frame();
        auto* page = desktopAs<Page>();
        BOOST_TEST_REQUIRE(page);
        BOOST_TEST_REQUIRE(dynamic_cast<iwMsgbox*>(WINDOWMANAGER.getTopMostWindow()));
        BOOST_TEST(page->getCtrl<ctrlText>(Page::ID_Status)->getText() == _("Loading failed"));
        BOOST_TEST(!page->getCtrl<ctrlTimer>(Page::ID_Timer)->isRunning());
        acknowledge(true);
        BOOST_TEST_REQUIRE(desktopAs<dskHome>());
    });
}

BOOST_FIXTURE_TEST_CASE(ClassicKeepsOriginalTextsAndMouseErrorReturnToSinglePlayer, LoadingFixture)
{
    checked([&] {
        prepare();
        frontend::SetMenuStyle(frontend::MenuStyle::Classic);
        auto& page = show();
        BOOST_TEST(!page.getCtrl<Window>(Page::ID_Tip));
        BOOST_TEST(!page.getCtrl<Window>(Page::ID_txtTitle)->isVisible());
        tick();
        tick();
        BOOST_TEST(page.getCtrl<ctrlText>(Page::ID_MapTitle)->getText() == GAMECLIENT.getMapTitle());
        BOOST_TEST(page.getCtrl<ctrlText>(Page::ID_Status)->getText() == _("Map was loaded and pinned at the wall..."));
        page.CI_Error(ClientError::ConnectionLost);
        acknowledge(false);
        BOOST_TEST_REQUIRE(desktopAs<dskSinglePlayer>());
    });
}

BOOST_FIXTURE_TEST_CASE(ClassicCompletesTheSameRealLoadingHandshakeAndMissionStart, LoadingFixture)
{
    checked([&] {
        prepare();
        frontend::SetMenuStyle(frontend::MenuStyle::Classic);
        show();
        BOOST_TEST_REQUIRE(until([] { return desktopAs<rttr::test::TestableGameInterface>(); }));
        BOOST_TEST((GAMECLIENT.getState() == ClientState::Game));
        BOOST_TEST(ci().game->isStarted());
        const auto* box = ci().game->world_.getPostMgr().getPostBox(GAMECLIENT.getPlayerId());
        BOOST_TEST_REQUIRE(box);
        BOOST_TEST(box->getCurrentMissionGoal() == "Loading mission goal");
    });
}

BOOST_FIXTURE_TEST_CASE(ExceptionalFixtureCleanupStopsARealStartedGameAndAllowsAnotherLoadingRun, LoadingFixture)
{
    bool reached = false;
    BOOST_CHECK_THROW(checked([&] {
                          prepare();
                          show();
                          BOOST_TEST_REQUIRE(until([] { return desktopAs<rttr::test::TestableGameInterface>(); }));
                          BOOST_TEST_REQUIRE((GAMECLIENT.getState() == ClientState::Game));
                          reached = true;
                          cleanupProbe();
                      }),
                      std::runtime_error);
    BOOST_TEST_REQUIRE(reached);
    BOOST_TEST((GAMECLIENT.getState() == ClientState::Stopped));
    BOOST_TEST((VIDEODRIVER.getWindowSize() == savedSize));
    checked([&] {
        prepare();
        auto& page = show();
        page.CI_Error(ClientError::ConnectionLost);
        acknowledge(true);
        BOOST_TEST_REQUIRE(desktopAs<dskHome>());
    });
}

BOOST_AUTO_TEST_SUITE_END()
