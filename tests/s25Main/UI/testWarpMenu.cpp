// Copyright (C) 2026 s25coop contributors
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "WindowManager.h"
#include "controls/ctrlButton.h"
#include "controls/ctrlText.h"
#include "driver/KeyEvent.h"
#include "ingameWindows/iwWarpMenu.h"
#include "uiHelper/uiHelpers.hpp"
#include <boost/test/unit_test.hpp>
#include <mockupDrivers/MockupVideoDriver.h>

namespace {
KeyEvent charKey(char32_t c)
{
    KeyEvent ke(c);
    return ke;
}
std::vector<iwWarpMenu::SeatTile> sampleSeats()
{
    return {{"Ida", 0xFF0000FF, "keyboard and mouse"},
            {"Computer", 0xFFFF0000, "Computer (easy)"},
            {"Free seat", 0xFF00FF00, "nobody"}};
}
} // namespace

BOOST_FIXTURE_TEST_SUITE(WarpMenu, uiHelper::Fixture)

BOOST_AUTO_TEST_CASE(LayoutHasSummarySeatsAndAllFiveActions)
{
    const iwWarpMenu wnd("Free game: Sacred Ground - players here: 1", sampleSeats());
    BOOST_TEST(wnd.getCtrl<ctrlText>(iwWarpMenu::ID_Summary)->getText()
               == "Free game: Sacred Ground - players here: 1");
    // A tile per seat, the computer player and the free seat included.
    for(unsigned i = 0; i < 3; ++i)
    {
        BOOST_TEST(wnd.getCtrl<ctrlText>(iwWarpMenu::ID_Tile + 2 * i)->getText() == sampleSeats()[i].name);
        BOOST_TEST(wnd.getCtrl<ctrlText>(iwWarpMenu::ID_Tile + 2 * i + 1)->getText() == sampleSeats()[i].control);
    }
    for(unsigned id : {iwWarpMenu::ID_Resume, iwWarpMenu::ID_Mode, iwWarpMenu::ID_Switch, iwWarpMenu::ID_Players,
                       iwWarpMenu::ID_Quit})
        BOOST_TEST_REQUIRE(wnd.getCtrl<ctrlButton>(id));
}

BOOST_AUTO_TEST_CASE(QuitNeedsAHeldKey)
{
    MockupVideoDriver* video = uiHelper::getVideoDriver();
    auto& wnd = WINDOWMANAGER.show(std::make_unique<iwWarpMenu>("x", sampleSeats()));
    const unsigned long t0 = video->tickCount_;
    wnd.Tick(t0);
    // A tap: Q goes down and is up again at the next frame - no quit, no ring left.
    video->keyStates_['q'] = 1;
    BOOST_TEST(wnd.msgKeyDown(charKey('q')));
    BOOST_TEST(wnd.HoldProgress() == 0.f);
    video->keyStates_['q'] = 0;
    wnd.Tick(t0 + 50);
    BOOST_TEST(wnd.HoldProgress() < 0.f);
    // Held: the ring fills; key repeats do not restart it.
    video->keyStates_['q'] = 1;
    wnd.msgKeyDown(charKey('q'));
    wnd.Tick(t0 + 450);
    wnd.msgKeyDown(charKey('q'));
    BOOST_TEST(wnd.HoldProgress() == 0.5f);
    // Let go before 0.8 s: nothing happens.
    video->keyStates_['q'] = 0;
    wnd.Tick(t0 + 600);
    BOOST_TEST(wnd.HoldProgress() < 0.f);
    BOOST_TEST(!wnd.shouldBeClosed());
    video->keyStates_.clear();
}

BOOST_AUTO_TEST_CASE(PadBHoldsAndReleases)
{
    auto& wnd = WINDOWMANAGER.show(std::make_unique<iwWarpMenu>("x", sampleSeats()));
    wnd.Tick(1000);
    wnd.OnPadButton(0, PadButton::B, true);
    wnd.Tick(1200);
    BOOST_TEST(wnd.HoldProgress() == 0.25f);
    // Another controller letting go of B does not end this hold.
    wnd.OnPadButton(1, PadButton::B, false);
    BOOST_TEST(wnd.HoldProgress() == 0.25f);
    wnd.OnPadButton(0, PadButton::B, false);
    BOOST_TEST(wnd.HoldProgress() < 0.f);
    // A resumes.
    wnd.OnPadButton(0, PadButton::A, true);
    BOOST_TEST(wnd.shouldBeClosed());
}

BOOST_AUTO_TEST_CASE(GameShortcutsStayBehindTheMenu)
{
    auto& wnd = WINDOWMANAGER.show(std::make_unique<iwWarpMenu>("x", sampleSeats()));
    // Every letter is the menu's: M does not reach the game (its main selection), P does not pause it.
    for(char32_t c : {U'm', U'p', U'x', U'P'})
        BOOST_TEST(wnd.msgKeyDown(charKey(c)));
    // Change mode without a running game: it cannot save, so it stays and says so.
    BOOST_TEST(!wnd.shouldBeClosed());
    BOOST_TEST(!wnd.getCtrl<ctrlText>(iwWarpMenu::ID_Status)->getText().empty());
}

BOOST_AUTO_TEST_CASE(RemoteSeatsKeepEverybodyInTheGame)
{
    const iwWarpMenu wnd("x", sampleSeats(), true);
    BOOST_TEST(!wnd.getCtrl<ctrlButton>(iwWarpMenu::ID_Mode)->getEnabled());
    BOOST_TEST(!wnd.getCtrl<ctrlButton>(iwWarpMenu::ID_Players)->getEnabled());
    BOOST_TEST(wnd.getCtrl<ctrlButton>(iwWarpMenu::ID_Resume)->getEnabled());
}

BOOST_AUTO_TEST_SUITE_END()
