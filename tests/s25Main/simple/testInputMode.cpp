// Copyright (C) 2026 s25coop contributors
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "input/InputMode.h"
#include <boost/test/unit_test.hpp>

BOOST_AUTO_TEST_SUITE(InputModeTests)

BOOST_AUTO_TEST_CASE(GlyphsFollowTheLastInput)
{
    input::reset();
    BOOST_TEST(!input::ShowPadGlyphs()); // nothing used yet
    input::PadConnected();
    input::PadUsed();
    BOOST_TEST(input::ShowPadGlyphs());
    input::KeyUsed();
    BOOST_TEST(!input::ShowPadGlyphs());
    input::PadUsed();
    BOOST_TEST(input::ShowPadGlyphs());
    input::MouseMoved(Position(0, 0));
    input::MouseMoved(Position(300, 200));
    BOOST_TEST(!input::ShowPadGlyphs());
    input::PadUsed();
    // The game placing the pointer is no player's move, and the next delta starts there.
    input::PointerWarped(Position(900, 600));
    input::MouseMoved(Position(900, 600)); // a page switch replays the position
    BOOST_TEST(input::ShowPadGlyphs());
    input::MouseClicked();
    BOOST_TEST(!input::ShowPadGlyphs());
    input::reset();
}

BOOST_AUTO_TEST_SUITE_END()
