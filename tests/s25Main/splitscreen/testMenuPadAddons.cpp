// Copyright (C) 2026 s25coop contributors
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "AddonPadNavigation.h"
#include "GameLobby.h"
#include "GlobalGameSettings.h"
#include "ILobbyClient.hpp"
#include "Loader.h"
#include "LocalGameFixture.h"
#include "MenuPadFixture.h"
#include "addons/Addon.h"
#include "controls/ctrlButton.h"
#include "controls/ctrlCheck.h"
#include "controls/ctrlComboBox.h"
#include "controls/ctrlGroup.h"
#include "controls/ctrlOptionGroup.h"
#include "controls/ctrlScrollBar.h"
#include "desktops/dskGameLobby.h"
#include "desktops/dskMainMenu.h"
#include "desktops/dskOptions.h"
#include "driver/MouseCoords.h"
#include "files.h"
#include "ingameWindows/iwAddons.h"
#include "libsiedler2/Archiv.h"
#include "libsiedler2/ArchivItem_Ini.h"
#include "libsiedler2/libsiedler2.h"
#include "rttr/test/ConfigOverride.hpp"
#include "rttr/test/TmpFolder.hpp"
#include <boost/filesystem.hpp>
#include <boost/test/unit_test.hpp>
#include <algorithm>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>

namespace {
constexpr PadDeviceId pad = 102;
constexpr unsigned apply = 1;
constexpr unsigned abortChanges = 2;
constexpr unsigned defaults = 3;
constexpr unsigned categories = 6;
constexpr unsigned scrollbar = 7;
constexpr unsigned addonGroups = 8;

[[noreturn]] void throwCleanupProbe()
{
    throw std::runtime_error("addon cleanup probe");
}

struct AddonsPadFixture : rttr::test::MenuPadFixture
{
    rttr::test::TmpFolder userData;
    rttr::test::ConfigOverride userDataOverride{"USERDATA", userData};
    decltype(SETTINGS.addons.configuration)& configuration = SETTINGS.addons.configuration;
    decltype(SETTINGS.addons.configuration) savedConfiguration = configuration;
    GlobalGameSettings model;
    iwAddons* window = nullptr;

    AddonsPadFixture()
    {
        LOADER.LoadDummyLanguageFiles();
        configuration.clear();
        model.saveSettings();
    }
    ~AddonsPadFixture() override { configuration.swap(savedConfiguration); }

    template<class F>
    static void run(F&& test)
    {
        try
        {
            std::forward<F>(test)();
        } catch(...)
        {
            WINDOWMANAGER.cleanUp();
            throw;
        }
        // dskOptions saves its own ggs on destruction. Destroy it before restoring SETTINGS.
        WINDOWMANAGER.cleanUp();
    }

    void focusUntil(const Window* target)
    {
        if(dynamic_cast<iwAddons*>(WINDOWMANAGER.getTopMostWindow()))
            rttr::test::FocusAddonControl(*this, pad, target);
        else
        {
            for(unsigned i = 0; i < 100 && focused(0) != target; ++i)
                press(pad, PadButton::LeftShoulder);
            for(unsigned i = 0; i < 100 && focused(0) != target; ++i)
                press(pad, PadButton::RightShoulder);
        }
        BOOST_TEST_REQUIRE(focused(0) == target);
    }

    void act(const unsigned id)
    {
        focusUntil(window->getCtrl<ctrlButton>(id));
        press(pad, PadButton::A);
    }

    void selectCategory(const AddonCategory group)
    {
        auto* tabs = window->getCtrl<ctrlOptionGroup>(categories);
        focusUntil(tabs->getCtrl<ctrlButton>(static_cast<unsigned>(group)));
        press(pad, PadButton::A);
        BOOST_TEST(tabs->getSelection() == static_cast<unsigned>(group));
        BOOST_TEST(window->getCtrl<ctrlScrollBar>(scrollbar)->getScrollPos() == 0u);
    }

    ctrlGroup& groupFor(const AddonId id) const
    {
        for(unsigned i = 0; i < model.getNumAddons(); ++i)
        {
            if(model.getAddon(i)->getId() == id)
                return *window->getCtrl<ctrlGroup>(addonGroups + i);
        }
        throw std::runtime_error("Expected addon not registered"); // LCOV_EXCL_LINE
    }

    void reveal(const AddonId id)
    {
        auto& group = groupFor(id);
        auto* scroll = window->getCtrl<ctrlScrollBar>(scrollbar);
        for(unsigned i = 0; i < model.getNumAddons() && !group.isVisible(); ++i)
        {
            focusUntil(scroll);
            press(pad, PadButton::DpadDown);
        }
        BOOST_TEST_REQUIRE(group.isVisible());
    }

    ctrlCheck& peaceful()
    {
        const unsigned category = window->getCtrl<ctrlOptionGroup>(categories)->getSelection();
        if(category != static_cast<unsigned>(AddonCategory::All)
           && category != static_cast<unsigned>(AddonCategory::Easier))
            selectCategory(AddonCategory::Easier);
        reveal(AddonId::PEACEFULMODE);
        auto* check = groupFor(AddonId::PEACEFULMODE).getCtrl<ctrlCheck>(2);
        BOOST_TEST_REQUIRE(check != nullptr);
        return *check;
    }

    void togglePeaceful()
    {
        auto& check = peaceful();
        const bool before = check.isChecked();
        focusUntil(&check);
        press(pad, PadButton::A);
        BOOST_TEST(check.isChecked() != before);
    }

    void expectSkipped(const Window* locked)
    {
        BOOST_CHECK_THROW(rttr::test::FocusAddonControl(*this, pad, locked), std::runtime_error);
    }

    void enterOptions()
    {
        WINDOWMANAGER.switchTo(std::make_unique<dskOptions>());
        frame();
        pickUp(pad);
        const auto buttons = desktop()->getCtrls<ctrlButton>();
        const auto addonButton = std::find_if(buttons.begin(), buttons.end(), [](const ctrlButton* button) {
            return button->getPos() == DrawPoint(520, 570);
        });
        BOOST_TEST_REQUIRE((addonButton != buttons.end()));
        focusUntil(*addonButton);
        press(pad, PadButton::A);
        window = dynamic_cast<iwAddons*>(WINDOWMANAGER.getTopMostWindow());
        BOOST_TEST_REQUIRE(window != nullptr);
        frame();
    }
};

struct LobbyAddonsPadFixture : rttr::test::LocalGameFixture, AddonsPadFixture
{
    void frame() override
    {
        GAMECLIENT.run();
        GAMESERVER.run();
        AddonsPadFixture::frame();
    }

    void enterLobby()
    {
        hostAndEnterLobby();
        WINDOWMANAGER.switchTo(std::make_unique<dskGameLobby>(ServerType::Local, GAMECLIENT.getGameLobby(),
                                                            GAMECLIENT.getPlayerId(), nullptr));
        frame();
        pickUp(pad);
        BOOST_TEST_REQUIRE(desktopAs<dskGameLobby>() != nullptr);
    }

    void openFromLobby()
    {
        const auto buttons = desktop()->getCtrls<ctrlButton>();
        const auto addonButton = std::find_if(buttons.begin(), buttons.end(), [](const ctrlButton* button) {
            return button->getPos() == DrawPoint(600, 495);
        });
        BOOST_TEST_REQUIRE((addonButton != buttons.end()));
        focusUntil(*addonButton);
        press(pad, PadButton::A);
        window = dynamic_cast<iwAddons*>(WINDOWMANAGER.getTopMostWindow());
        BOOST_TEST_REQUIRE(window != nullptr);
        frame();
    }

    void openPolicy(const AddonChangeAllowed policy)
    {
        // Isolate the window's policy contract from campaign Lua policy selection. The parent
        // is still the real, connected lobby: Apply must use its production settings callback.
        auto owned = std::make_unique<iwAddons>(GAMECLIENT.getGameLobby()->getSettings(), desktop(), policy,
                                                std::vector<AddonId>{AddonId::PEACEFULMODE});
        window = owned.get();
        WINDOWMANAGER.show(std::move(owned));
        frame();
    }
};
} // namespace

BOOST_AUTO_TEST_SUITE(MenuPadAddonsTests)

BOOST_FIXTURE_TEST_CASE(OptionsApplyChangesSettingsAndTheSavedConfig, AddonsPadFixture)
{
    run([&] {
        enterOptions();
        togglePeaceful();
        BOOST_TEST(configuration.at(static_cast<unsigned>(AddonId::PEACEFULMODE)) == 0u);
        act(apply);
        BOOST_TEST_REQUIRE(WINDOWMANAGER.getTopMostWindow() == nullptr);
        GlobalGameSettings loaded;
        loaded.loadSettings();
        BOOST_TEST(loaded.getSelection(AddonId::PEACEFULMODE) == 1u);
        press(pad, PadButton::B); // Options' existing save-and-return action writes the file.
        BOOST_TEST_REQUIRE(desktopAs<dskMainMenu>() != nullptr);
        libsiedler2::Archiv persisted;
        BOOST_TEST_REQUIRE(libsiedler2::load(RTTRCONFIG.expandPath(s25::resources::config), persisted) == 0);
        const auto* addons = dynamic_cast<const libsiedler2::ArchivItem_Ini*>(persisted.find("addons"));
        BOOST_TEST_REQUIRE(addons != nullptr);
        BOOST_TEST(addons->getIntValue(std::to_string(static_cast<unsigned>(AddonId::PEACEFULMODE))) == 1);
    });
}

BOOST_FIXTURE_TEST_CASE(AbortAndCustomCloseGesturesPreserveOptions, AddonsPadFixture)
{
    run([&] {
        enterOptions();
        togglePeaceful();
        const auto before = configuration;
        press(pad, PadButton::B);
        BOOST_TEST(WINDOWMANAGER.getTopMostWindow() == window);
        WINDOWMANAGER.msgRightUp(MouseCoords(window->getDrawPos() + DrawPoint(10, 10)));
        frame();
        BOOST_TEST(WINDOWMANAGER.getTopMostWindow() == window);
        act(abortChanges);
        BOOST_TEST_REQUIRE(WINDOWMANAGER.getTopMostWindow() == nullptr);
        BOOST_TEST((configuration == before));
        enterOptions();
        BOOST_TEST(!peaceful().isChecked());
        act(abortChanges);
    });
}

BOOST_FIXTURE_TEST_CASE(CategoryChangesResetScrollAndKeepPendingCheckboxEdits, AddonsPadFixture)
{
    run([&] {
        enterOptions();
        togglePeaceful();
        BOOST_TEST(window->getCtrl<ctrlScrollBar>(scrollbar)->getScrollPos() > 0u);
        selectCategory(AddonCategory::Economy);
        BOOST_TEST(!groupFor(AddonId::PEACEFULMODE).isVisible());
        selectCategory(AddonCategory::Easier);
        BOOST_TEST(peaceful().isChecked());
        selectCategory(AddonCategory::All);
        BOOST_TEST(peaceful().isChecked());
        act(abortChanges);
    });
}

BOOST_FIXTURE_TEST_CASE(BDiscardsAddonDropdownBeforeReturningToItsParent, AddonsPadFixture)
{
    run([&] {
        enterOptions();
        selectCategory(AddonCategory::Combat);
        reveal(AddonId::LIMIT_CATAPULTS);
        auto* combo = groupFor(AddonId::LIMIT_CATAPULTS).getCtrl<ctrlComboBox>(2);
        BOOST_TEST_REQUIRE(combo != nullptr);
        focusUntil(combo);
        const auto before = combo->getSelection();
        press(pad, PadButton::A);
        BOOST_TEST_REQUIRE(combo->IsListOpen());
        press(pad, PadButton::DpadDown);
        BOOST_TEST_REQUIRE((combo->getSelection() != before));
        press(pad, PadButton::B);
        BOOST_TEST(!combo->IsListOpen());
        BOOST_TEST((combo->getSelection() == before));
        BOOST_TEST(WINDOWMANAGER.getTopMostWindow() == window);
        act(abortChanges);
    });
}

BOOST_FIXTURE_TEST_CASE(LobbyApplyUsesTheRealSettingsCallbackAndNetworkRoundtrip, LobbyAddonsPadFixture)
{
    run([&] {
        enterLobby();
        openFromLobby();
        togglePeaceful();
        BOOST_TEST(GAMECLIENT.getGameLobby()->getSettings().getSelection(AddonId::PEACEFULMODE) == 0u);
        act(apply);
        // Clear only the local copy after Apply queued its message. It must be restored by the
        // real server broadcast, so this assertion cannot pass on the window's local edit alone.
        GAMECLIENT.getGameLobby()->getSettings().setSelection(AddonId::PEACEFULMODE, 0);
        pumpUntil([] { return GAMECLIENT.getGameLobby()->getSettings().getSelection(AddonId::PEACEFULMODE) == 1u; },
                  "addon apply to reach the server");
        BOOST_TEST(GAMECLIENT.getGameLobby()->getSettings().getSelection(AddonId::PEACEFULMODE) == 1u);
        BOOST_TEST_REQUIRE(WINDOWMANAGER.getTopMostWindow() == nullptr);
        openFromLobby();
        BOOST_TEST(peaceful().isChecked());
        togglePeaceful();
        act(abortChanges);
        BOOST_TEST(GAMECLIENT.getGameLobby()->getSettings().getSelection(AddonId::PEACEFULMODE) == 1u);
    });
}

BOOST_FIXTURE_TEST_CASE(ReadOnlyPolicyExcludesEditingAndApply, LobbyAddonsPadFixture)
{
    run([&] {
        enterLobby();
        openPolicy(AddonChangeAllowed::None);
        auto& check = peaceful();
        BOOST_TEST(check.isReadOnly());
        BOOST_TEST(!check.CanFocus());
        expectSkipped(&check);
        BOOST_TEST(window->getCtrl<ctrlButton>(apply) == nullptr);
        BOOST_TEST(window->getCtrl<ctrlButton>(defaults) == nullptr);
        WINDOWMANAGER.msgLeftDown(MouseCoords(check.getDrawRect().getOrigin() + DrawPoint(5, 5)));
        frame();
        BOOST_TEST(!check.isChecked());
        act(abortChanges);
        BOOST_TEST(GAMECLIENT.getGameLobby()->getSettings().getSelection(AddonId::PEACEFULMODE) == 0u);
    });
}

BOOST_FIXTURE_TEST_CASE(WhitelistDefaultAndApplyPreserveLockedNonDefaultSelections, LobbyAddonsPadFixture)
{
    run([&] {
        enterLobby();
        GAMECLIENT.getGameLobby()->getSettings().setSelection(AddonId::LIMIT_CATAPULTS, 2);
        openPolicy(AddonChangeAllowed::WhitelistOnly);
        selectCategory(AddonCategory::Combat);
        reveal(AddonId::LIMIT_CATAPULTS);
        auto* locked = groupFor(AddonId::LIMIT_CATAPULTS).getCtrl<ctrlComboBox>(2);
        BOOST_TEST_REQUIRE(locked != nullptr);
        BOOST_TEST(!locked->CanFocus());
        expectSkipped(locked);
        BOOST_TEST((locked->getSelection() == 2u));
        togglePeaceful();
        act(defaults);
        BOOST_TEST(!peaceful().isChecked());
        BOOST_TEST((locked->getSelection() == 2u));
        togglePeaceful();
        act(apply);
        // Clear only the local copy after Apply queued its message. It must be restored by the
        // real server broadcast, so this assertion cannot pass on the window's local edit alone.
        GAMECLIENT.getGameLobby()->getSettings().setSelection(AddonId::PEACEFULMODE, 0);
        pumpUntil([] { return GAMECLIENT.getGameLobby()->getSettings().getSelection(AddonId::PEACEFULMODE) == 1u; },
                  "whitelisted addon apply to reach the server");
        BOOST_TEST(GAMECLIENT.getGameLobby()->getSettings().getSelection(AddonId::LIMIT_CATAPULTS) == 2u);
    });
}

BOOST_AUTO_TEST_CASE(ExceptionDestroysOptionsBeforeRestoringCapturedConfiguration)
{
    const auto original = SETTINGS.addons.configuration;
    {
        AddonsPadFixture fixture;
        fixture.run([&] {
            fixture.enterOptions();
            fixture.togglePeaceful();
            fixture.act(apply);
            BOOST_CHECK_THROW(fixture.run(throwCleanupProbe), std::runtime_error);
            BOOST_TEST(fixture.desktop() == nullptr);
        });
    }
    BOOST_TEST((SETTINGS.addons.configuration == original));
}

BOOST_AUTO_TEST_SUITE_END()
