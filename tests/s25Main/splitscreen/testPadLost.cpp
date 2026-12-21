// Copyright (C) 2026 s25coop contributors
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "PadFixture.h"
#include "WindowManager.h"
#include "Game.h"
#include "controls/ctrlButton.h"
#include "ingameWindows/iwPadLost.h"
#include "ingameWindows/iwPlayerLeft.h"
#include "network/GameClient.h"
#include <boost/test/unit_test.hpp>

using namespace rttr::test;

namespace {
/// B7: a player's controller unplugged in the middle of the game.
struct PadLostFixture : PadViewFixture<2>
{
    PadLostFixture()
    {
        pads.pickUp(10);
        step(16);
        pads.pickUp(11);
        step(16);
        BOOST_TEST_REQUIRE(view(1).HasPadCursor());
    }
    ~PadLostFixture()
    {
        while(auto* window = WINDOWMANAGER.getTopMostWindow())
            WINDOWMANAGER.closeNow(window);
    }
    static bool noticeOpen() { return iwPadLost::Current() && !iwPadLost::Current()->shouldBeClosed(); }
};
} // namespace

BOOST_AUTO_TEST_SUITE(PadLostTests)

BOOST_FIXTURE_TEST_CASE(AnotherControllerTakesTheLostSeat, PadLostFixture)
{
    BOOST_TEST(!noticeOpen());
    pads.disconnect(11);
    step(16);
    BOOST_TEST_REQUIRE(noticeOpen());
    BOOST_TEST(!view(1).HasPadCursor());
    // A free controller's first press gives the lost player their view back, and the notice goes.
    pads.connect(12);
    pads.pickUp(12);
    step(16);
    BOOST_TEST(view(1).HasPadCursor());
    BOOST_TEST(!noticeOpen());
    // A pad nobody played with going away is no reason to stop.
    pads.connect(13);
    step(16);
    pads.disconnect(13);
    step(16);
    BOOST_TEST(!noticeOpen());
}

BOOST_FIXTURE_TEST_CASE(ContinueWithoutIt, PadLostFixture)
{
    pads.disconnect(11);
    step(16);
    BOOST_TEST_REQUIRE(noticeOpen());
    iwPadLost::Current()->msgButtonClick(1);
    BOOST_TEST(!noticeOpen());
    // Asked once per loss: the next one asks again.
    pads.connect(12);
    pads.pickUp(12);
    step(16);
    pads.disconnect(12);
    step(16);
    BOOST_TEST(noticeOpen());
}

BOOST_FIXTURE_TEST_CASE(TwoLostAtOnceWaitForBoth, PadLostFixture)
{
    pads.disconnect(10);
    pads.disconnect(11);
    step(16);
    BOOST_TEST_REQUIRE(noticeOpen());
    pads.connect(12);
    pads.pickUp(12);
    step(16);
    BOOST_TEST(noticeOpen()); // one still has no controller
    pads.connect(13);
    pads.pickUp(13);
    step(16);
    BOOST_TEST(view(0).HasPadCursor());
    BOOST_TEST(view(1).HasPadCursor());
    BOOST_TEST(!noticeOpen());
}

namespace {
/// View 0 is played with mouse and keyboard, view 1 with a pad.
struct MouseAndPadFixture : PadViewFixture<2>
{
    MouseAndPadFixture()
    {
        pads.pickUp(11);
        step(16);
        // The first pad took the lowest seat; move it to seat 1 as a mouse player beside it would have it.
        BOOST_TEST_REQUIRE(dsk->GetPadRouter().AssignSlot(11, 1));
        step(16);
        BOOST_TEST_REQUIRE(view(1).HasPadCursor());
        BOOST_TEST_REQUIRE(!view(0).HasPadCursor());
    }
    ~MouseAndPadFixture()
    {
        while(auto* window = WINDOWMANAGER.getTopMostWindow())
            WINDOWMANAGER.closeNow(window);
    }
};
} // namespace

BOOST_FIXTURE_TEST_CASE(TheReturningPadGoesToTheWaitingSeat, MouseAndPadFixture)
{
    pads.disconnect(11);
    step(16);
    BOOST_TEST_REQUIRE((iwPadLost::Current() && !iwPadLost::Current()->shouldBeClosed()));
    pads.connect(11);
    pads.pickUp(11);
    step(16);
    BOOST_TEST(view(1).HasPadCursor());  // its own seat ...
    BOOST_TEST(!view(0).HasPadCursor()); // ... not the mouse player's
    BOOST_TEST(!(iwPadLost::Current() && !iwPadLost::Current()->shouldBeClosed()));
}

BOOST_FIXTURE_TEST_CASE(TheComputerPlaysUntilTheControllerIsBack, PadLostFixture)
{
    Game& game = *worldFixture.game;
    const unsigned player = view(1).getPlayerId();
    pads.disconnect(11);
    step(16);
    BOOST_TEST_REQUIRE(noticeOpen());
    // Seat 1 has a tribe of its own: the AI may take it.
    BOOST_TEST_REQUIRE(iwPadLost::Current()->getCtrl<ctrlButton>(2)->isVisible());
    iwPadLost::Current()->msgButtonClick(2);
    BOOST_TEST(!noticeOpen());
    BOOST_TEST(game.getAIPlayer(player) != nullptr);
    BOOST_TEST(game.getAIPlayer(view(0).getPlayerId()) == nullptr);
    // The next controller used goes to that seat and the player takes the tribe back.
    pads.connect(12);
    pads.pickUp(12);
    step(16);
    BOOST_TEST(view(1).HasPadCursor());
    BOOST_TEST(game.getAIPlayer(player) == nullptr);
}

// B7 online: the host's choice for a remote player who left. The window calls back once and closes.
BOOST_FIXTURE_TEST_CASE(PlayerLeftWindowAsksIdleOrComputer, PadLostFixture)
{
    int idle = 0, ai = 0;
    const auto onIdle = [&]() noexcept { idle++; };
    const auto onAI = [&]() noexcept { ai++; };
    auto* wnd = &WINDOWMANAGER.show(std::make_unique<iwPlayerLeft>("Leaver", onIdle, onAI));
    BOOST_TEST_REQUIRE(iwPlayerLeft::Current() == wnd);
    wnd->msgButtonClick(2);
    BOOST_TEST(ai == 1);
    BOOST_TEST(idle == 0);
    BOOST_TEST(wnd->shouldBeClosed());
    wnd = &WINDOWMANAGER.show(std::make_unique<iwPlayerLeft>("Leaver", onIdle, onAI));
    wnd->msgButtonClick(1);
    BOOST_TEST(idle == 1);
    BOOST_TEST(ai == 1);
}

// Only the host decides: on any other machine a player leaving opens nothing and does not pause.
BOOST_FIXTURE_TEST_CASE(PlayerLeftOnAClientOnlyTellsIt, PadLostFixture)
{
    BOOST_TEST_REQUIRE(!GAMECLIENT.isHost());
    dsk->CI_PlayerLeft(1);
    step(16);
    BOOST_TEST(!(iwPlayerLeft::Current() && !iwPlayerLeft::Current()->shouldBeClosed()));
    BOOST_TEST(!GAMECLIENT.IsLeftPlayerIdle(1));
}

BOOST_AUTO_TEST_SUITE_END()
