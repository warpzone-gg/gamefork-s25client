// Copyright (C) 2026 s25coop contributors
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "MenuPadFixture.h"
#include "controls/ctrlButton.h"
#include "controls/ctrlEdit.h"
#include "controls/ctrlOptionGroup.h"
#include "controls/ctrlText.h"
#include "desktops/dskDirectIP.h"
#include "desktops/dskLAN.h"
#include "desktops/dskMultiPlayer.h"
#include "desktops/dskSelectMap.h"
#include "driver/KeyEvent.h"
#include "driver/MouseCoords.h"
#include "ingameWindows/iwDirectIPCreate.h"
#include "ingameWindows/iwMsgbox.h"
#include "network/GameClient.h"
#include "rttr/test/ConfigOverride.hpp"
#include "rttr/test/TmpFolder.hpp"
#include <boost/test/unit_test.hpp>
#include <algorithm>
#include <memory>
#include <string>
#include <vector>

namespace {
constexpr PadDeviceId pad = 99;

struct CreateGamePadFixture : rttr::test::MenuPadFixture
{
    rttr::test::TmpFolder userData;
    rttr::test::ConfigOverride userDataOverride{"USERDATA", userData};
    ProxyType& proxy = SETTINGS.proxy.type;
    const ProxyType savedProxy = proxy;

    CreateGamePadFixture() { proxy = ProxyType::None; }
    ~CreateGamePadFixture() override { proxy = savedProxy; }

    void focusUntil(const Window* target)
    {
        for(unsigned i = 0; i < 30 && focused(0) != target; ++i)
            press(pad, PadButton::RightShoulder);
        BOOST_TEST_REQUIRE(focused(0) == target);
    }

    iwDirectIPCreate* enter(const bool lan)
    {
        padInput().reset();
        if(lan)
            WINDOWMANAGER.switchTo(std::make_unique<dskLAN>());
        else
            WINDOWMANAGER.switchTo(std::make_unique<dskDirectIP>());
        frame();
        pickUp(pad);
        const auto buttons = desktop()->getCtrls<ctrlButton>();
        BOOST_TEST_REQUIRE(!buttons.empty());
        const auto createButton = std::find_if(buttons.begin(), buttons.end(), [lan](const auto* button) {
            return button->getPos().y == (lan ? 250 : 180);
        });
        BOOST_TEST_REQUIRE((createButton != buttons.end()));
        focusUntil(*createButton);
        press(pad, PadButton::A);
        auto* create = dynamic_cast<iwDirectIPCreate*>(WINDOWMANAGER.getTopMostWindow());
        BOOST_TEST_REQUIRE(create != nullptr);
        // The new window becomes the focus root on the next frame.
        frame();
        BOOST_TEST_REQUIRE((router().GetSlot(pad) == 0u));
        return create;
    }

    void expectCancelled(const Desktop* parent)
    {
        BOOST_TEST_REQUIRE(desktop() == parent);
        BOOST_TEST(WINDOWMANAGER.getTopMostWindow() == nullptr);
        // Same parent, no map-selection transition and a stopped client: the hosting flow was not entered.
        BOOST_TEST((GAMECLIENT.getState() == ClientState::Stopped));
        BOOST_TEST(video.padEvents_.empty());
        frame();
        BOOST_TEST(desktop() == parent);
        BOOST_TEST(WINDOWMANAGER.getTopMostWindow() == nullptr);
    }

    void click(const DrawPoint pos)
    {
        MouseCoords mc(pos);
        mc.ldown = true;
        WINDOWMANAGER.msgLeftDown(mc);
        mc.ldown = false;
        WINDOWMANAGER.msgLeftUp(mc);
        frame();
    }

    void typeInto(ctrlEdit& edit, const std::string& text)
    {
        click(edit.getDrawPos() + DrawPoint(5, 5));
        WINDOWMANAGER.msgKeyDown(KeyEvent(KeyType::End));
        const auto length = edit.getText().size();
        for(size_t i = 0; i < length; ++i)
            WINDOWMANAGER.msgKeyDown(KeyEvent(KeyType::Backspace));
        for(const unsigned char c : text)
            WINDOWMANAGER.msgKeyDown(KeyEvent(c));
        BOOST_TEST_REQUIRE(edit.getText() == text);
    }
};
} // namespace

BOOST_AUTO_TEST_SUITE(MenuPadCreateGameTests)

BOOST_FIXTURE_TEST_CASE(BCancelsFromEveryFocusedFormControl, CreateGamePadFixture)
{
    for(const bool lan : {false, true})
    {
        auto* create = enter(lan);
        std::vector<unsigned> ids;
        for(const auto* button : create->getCtrls<ctrlButton>())
            ids.push_back(button->getID());
        BOOST_TEST_REQUIRE(ids.size() == 2u);
        for(const auto id : ids)
        {
            create = enter(lan);
            const auto* parent = desktop();
            focusUntil(create->getCtrl<Window>(id));
            press(pad, PadButton::B);
            expectCancelled(parent);
        }
        for(const unsigned id : {1u, 3u, 5u})
        {
            create = enter(lan);
            const auto* parent = desktop();
            auto* edit = create->getCtrl<ctrlEdit>(id);
            click(edit->getDrawPos() + DrawPoint(5, 5));
            BOOST_TEST_REQUIRE(edit->hasFocus()); // Text fields deliberately belong to the keyboard, not pad focus.
            press(pad, PadButton::B);
            expectCancelled(parent);
        }
        for(const unsigned id : {0u, 1u})
        {
            create = enter(lan);
            const auto* parent = desktop();
            focusUntil(create->getCtrl<ctrlOptionGroup>(12)->getCtrl<ctrlButton>(id));
            press(pad, PadButton::B);
            expectCancelled(parent);
        }
    }
}

BOOST_FIXTURE_TEST_CASE(BCancelsAfterValidationErrors, CreateGamePadFixture)
{
    for(const bool lan : {false, true})
    {
        for(const bool invalidPort : {false, true})
        {
            auto* create = enter(lan);
            const auto* parent = desktop();
            typeInto(*create->getCtrl<ctrlEdit>(1), invalidPort ? "Controller game" : "");
            typeInto(*create->getCtrl<ctrlEdit>(3), invalidPort ? "65536" : "12345");
            focusUntil(create->getCtrl<ctrlButton>(7));
            press(pad, PadButton::A);
            BOOST_TEST_REQUIRE(WINDOWMANAGER.getTopMostWindow() == create);
            BOOST_TEST_REQUIRE(!create->getCtrl<ctrlText>(6)->getText().empty());
            BOOST_TEST(!create->getCtrl<ctrlButton>(7)->getEnabled());
            BOOST_TEST(create->getCtrl<ctrlEdit>(invalidPort ? 3 : 1)->hasFocus());
            BOOST_TEST((GAMECLIENT.getState() == ClientState::Stopped));
            press(pad, PadButton::B);
            expectCancelled(parent);
        }
    }
}

BOOST_FIXTURE_TEST_CASE(ValidStartStillEntersMapSelection, CreateGamePadFixture)
{
    for(const bool lan : {false, true})
    {
        auto* create = enter(lan);
        typeInto(*create->getCtrl<ctrlEdit>(1), "Controller game");
        typeInto(*create->getCtrl<ctrlEdit>(3), "12345");
        focusUntil(create->getCtrl<ctrlButton>(7));
        press(pad, PadButton::A);
        BOOST_TEST_REQUIRE(desktopAs<dskSelectMap>() != nullptr);
        BOOST_TEST(WINDOWMANAGER.getTopMostWindow() == nullptr);
        BOOST_TEST((GAMECLIENT.getState() == ClientState::Stopped));
        press(pad, PadButton::B);
        if(lan)
            BOOST_TEST(desktopAs<dskLAN>() != nullptr);
        else
            BOOST_TEST(desktopAs<dskDirectIP>() != nullptr);
    }
}

BOOST_FIXTURE_TEST_CASE(VisibleBackTitleCloseAndKeyboardCancelTheSameForm, CreateGamePadFixture)
{
    for(const bool lan : {false, true})
    {
        for(const unsigned method : {0u, 1u, 2u, 3u, 4u})
        {
            auto* create = enter(lan);
            const auto* parent = desktop();
            if(method == 0u)
            {
                focusUntil(create->getCtrl<ctrlButton>(8));
                press(pad, PadButton::A);
            } else if(method == 1u)
                click(create->getCtrl<ctrlButton>(8)->getDrawPos() + DrawPoint(5, 5));
            else if(method == 2u)
            {
                WINDOWMANAGER.msgKeyDown(KeyEvent(KeyType::Escape));
                frame();
            } else if(method == 3u)
                click(create->getPos() + DrawPoint(5, 5)); // Title close button.
            else
            {
                KeyEvent close('w');
                close.alt = true;
                WINDOWMANAGER.msgKeyDown(close);
                frame();
            }
            expectCancelled(parent);
        }
    }
}

BOOST_FIXTURE_TEST_CASE(OverlayKeepsItsOwnCancellationPolicy, CreateGamePadFixture)
{
    for(const bool confirmation : {false, true})
    {
        auto* create = enter(false);
        const auto* parent = desktop();
        if(confirmation)
            WINDOWMANAGER.show(std::make_unique<iwMsgbox>("Confirm", "Acknowledge first", nullptr, MsgboxButton::Ok,
                                                          MsgboxIcon::ExclamationGreen, 0));
        else
            WINDOWMANAGER.show(std::make_unique<IngameWindow>(CGI_HELP, IngameWindow::posCenter, Extent(100, 80),
                                                              "Overlay", nullptr, true));
        frame();
        const auto* overlay = WINDOWMANAGER.getTopMostWindow();
        BOOST_TEST_REQUIRE(overlay != create);
        press(pad, PadButton::B);
        if(confirmation)
        {
            BOOST_TEST_REQUIRE(WINDOWMANAGER.getTopMostWindow() == overlay);
            press(pad, PadButton::A);
        }
        BOOST_TEST_REQUIRE(WINDOWMANAGER.getTopMostWindow() == create);
        BOOST_TEST(desktop() == parent);
        press(pad, PadButton::B);
        expectCancelled(parent);
    }
}

BOOST_FIXTURE_TEST_CASE(StartNavigationAndRightClickDoNotCancel, CreateGamePadFixture)
{
    auto* create = enter(false);
    typeInto(*create->getCtrl<ctrlEdit>(5), "private test password");
    for(const auto button : {PadButton::Start, PadButton::RightShoulder, PadButton::LeftShoulder, PadButton::DpadDown})
    {
        press(pad, button);
        BOOST_TEST_REQUIRE(WINDOWMANAGER.getTopMostWindow() == create);
        BOOST_TEST(create->getCtrl<ctrlEdit>(5)->getText() == "private test password");
    }
    MouseCoords mc(create->getDrawPos() + DrawPoint(10, 170));
    mc.rdown = true;
    WINDOWMANAGER.msgRightDown(mc);
    mc.rdown = false;
    WINDOWMANAGER.msgRightUp(mc);
    frame();
    BOOST_TEST_REQUIRE(WINDOWMANAGER.getTopMostWindow() == create);
    const auto* parent = desktop();
    press(pad, PadButton::B);
    expectCancelled(parent);
}

BOOST_FIXTURE_TEST_CASE(BackBurstCancelsOnlyTheForm, CreateGamePadFixture)
{
    for(const bool lan : {false, true})
    {
        enter(lan);
        const auto* parent = desktop();
        tap(pad, PadButton::B);
        tap(pad, PadButton::B);
        frame();
        expectCancelled(parent);
        press(pad, PadButton::B);
        BOOST_TEST(desktopAs<dskMultiPlayer>() != nullptr);
    }
}

BOOST_AUTO_TEST_SUITE_END()
