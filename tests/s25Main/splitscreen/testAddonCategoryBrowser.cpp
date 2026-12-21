// Copyright (C) 2026 s25coop contributors
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "AddonPadNavigation.h"
#include "DeckLayoutCheck.h"
#include "GlobalGameSettings.h"
#include "Loader.h"
#include "addons/Addon.h"
#include "addons/AddonCategory.h"
#include "controls/ctrlButton.h"
#include "controls/ctrlCheck.h"
#include "controls/ctrlComboBox.h"
#include "controls/ctrlEdit.h"
#include "controls/ctrlGroup.h"
#include "controls/ctrlOptionGroup.h"
#include "controls/ctrlScrollBar.h"
#include "controls/ctrlTable.h"
#include "controls/ctrlText.h"
#include "desktops/dskMainMenu.h"
#include "driver/KeyEvent.h"
#include "driver/MouseCoords.h"
#include "files.h"
#include "ingameWindows/iwAddonPresets.h"
#include "ingameWindows/iwAddons.h"
#include "libsiedler2/Archiv.h"
#include "libsiedler2/ArchivItem_Ini.h"
#include "libsiedler2/libsiedler2.h"
#include "rttr/test/ConfigOverride.hpp"
#include "rttr/test/TmpFolder.hpp"
#include <boost/filesystem.hpp>
#include <boost/test/unit_test.hpp>
#include <memory>
#include <stdexcept>
#include <utility>

namespace {
constexpr PadDeviceId pad = 137;
constexpr unsigned tabsId = 6;
constexpr unsigned scrollId = 7;
constexpr unsigned changedId = 1000;
constexpr unsigned developerId = 1001;
constexpr unsigned emptyId = 1002;

[[noreturn]] void throwBrowserCleanupProbe()
{
    throw std::runtime_error("category browser cleanup probe");
}

class BrowserDesktop : public dskMainMenu
{
public:
    unsigned GetNumPadSlots() const override { return 2; }
};

struct CategoryBrowserFixture : rttr::test::MenuPadFixture
{
    rttr::test::TmpFolder userData;
    rttr::test::ConfigOverride userDataOverride{"USERDATA", userData};
    GlobalGameSettings model;
    iwAddons* window = nullptr;

    // The game creates the presets folder at startup; the preset windows no longer do it themselves.
    CategoryBrowserFixture()
    {
        boost::filesystem::create_directories(RTTRCONFIG.expandPath(s25::folders::addonPresets));
    }

    template<class F>
    void run(F&& test)
    {
        try
        {
            std::forward<F>(test)();
        } catch(...)
        {
            WINDOWMANAGER.cleanUp();
            throw;
        }
        WINDOWMANAGER.cleanUp();
    }

    void open(AddonChangeAllowed policy = AddonChangeAllowed::All)
    {
        LOADER.LoadDummyLanguageFiles();
        WINDOWMANAGER.switchTo(std::make_unique<BrowserDesktop>());
        frame();
        auto owned = std::make_unique<iwAddons>(model, desktop(), policy);
        window = owned.get();
        WINDOWMANAGER.show(std::move(owned));
        frame();
        pickUp(pad);
    }

    void focus(const Window* target) { rttr::test::FocusAddonControl(*this, pad, target); }

    void click(Window* target, const DrawPoint& offset = DrawPoint(5, 5))
    {
        const auto point = target->getDrawRect().getOrigin() + offset;
        WINDOWMANAGER.msgLeftDown(MouseCoords(point));
        WINDOWMANAGER.msgLeftUp(MouseCoords(point));
        frame();
    }

    void toggle(unsigned id)
    {
        focus(window->getCtrl<ctrlCheck>(id));
        press(pad, PadButton::A);
    }

    ctrlGroup& group(AddonId id) const
    {
        for(unsigned i = 0; i < model.getNumAddons(); ++i)
        {
            if(model.getAddon(i)->getId() == id)
                return *window->getCtrl<ctrlGroup>(8 + i);
        }
        throw std::runtime_error("Expected registered addon");
    }

    void category(AddonCategory value)
    {
        auto* tabs = window->getCtrl<ctrlOptionGroup>(tabsId);
        for(unsigned i = 0; i < 7 && tabs->getSelection() != static_cast<unsigned>(value); ++i)
            press(pad, PadButton::RightShoulder);
        BOOST_TEST_REQUIRE(tabs->getSelection() == static_cast<unsigned>(value));
    }

    void selectFirstPreset(iwAddonPresetsBase* presets)
    {
        auto* table = presets->getCtrl<ctrlTable>(iwAddonPresetsBase::ID_tblPresets);
        BOOST_TEST_REQUIRE(table->getNumRows() > 0u);
        click(table, DrawPoint(5, table->getCtrl<ctrlButton>(1)->getSize().y + 3));
    }

    void saveWithMouse(const std::string& filename)
    {
        auto* save = dynamic_cast<iwSaveAddonPreset*>(WINDOWMANAGER.getTopMostWindow());
        BOOST_TEST_REQUIRE(save != nullptr);
        click(save->getCtrl<ctrlEdit>(iwAddonPresetsBase::ID_edtName));
        for(const char c : filename)
            WINDOWMANAGER.msgKeyDown(KeyEvent{static_cast<char32_t>(c)});
        click(save->getCtrl<ctrlButton>(iwAddonPresetsBase::ID_btAction));
        BOOST_TEST_REQUIRE(WINDOWMANAGER.getTopMostWindow() == window);
    }

    void persistPreview(bool accept, bool save)
    {
        model.setSelection(AddonId::NUM_SCOUTS_EXPLORATION, 1);
        open();
        category(AddonCategory::Economy);
        reveal(AddonId::NUM_SCOUTS_EXPLORATION);
        auto* combo = group(AddonId::NUM_SCOUTS_EXPLORATION).getCtrl<ctrlComboBox>(2);
        focus(combo);
        press(pad, PadButton::A);
        press(pad, PadButton::DpadDown);
        BOOST_TEST_REQUIRE((combo->getSelection() == 2u));
        if(accept)
            press(pad, PadButton::A);
        const PadDeviceId other = 138;
        pickUp(other);
        BOOST_TEST_REQUIRE(focused(1) == window->getCtrl<ctrlButton>(1));
        if(save)
        {
            press(other, PadButton::DpadUp);
            BOOST_TEST_REQUIRE(focused(1) == window->getCtrl<ctrlButton>(4));
            press(other, PadButton::A);
            saveWithMouse("Preview");
            libsiedler2::Archiv stored;
            BOOST_TEST_REQUIRE(
              libsiedler2::load(RTTRCONFIG.expandPath(s25::folders::addonPresets) / "Preview.ini", stored) == 0);
            const auto* values = dynamic_cast<const libsiedler2::ArchivItem_Ini*>(stored.find("addons"));
            BOOST_TEST_REQUIRE(values != nullptr);
            BOOST_TEST(values->getIntValue(std::to_string(static_cast<unsigned>(AddonId::NUM_SCOUTS_EXPLORATION)))
                       == (accept ? 2 : 1));
            BOOST_TEST(model.getSelection(AddonId::NUM_SCOUTS_EXPLORATION) == 1u);
        } else
        {
            press(other, PadButton::A);
            BOOST_TEST_REQUIRE(WINDOWMANAGER.getTopMostWindow() == nullptr);
            BOOST_TEST(model.getSelection(AddonId::NUM_SCOUTS_EXPLORATION) == (accept ? 2u : 1u));
        }
    }

    void reveal(AddonId id)
    {
        auto& row = group(id);
        auto* scroll = window->getCtrl<ctrlScrollBar>(scrollId);
        for(unsigned i = 0; i < model.getNumAddons() && !row.isVisible(); ++i)
        {
            focus(scroll);
            press(pad, PadButton::DpadDown);
        }
        BOOST_TEST_REQUIRE(row.isVisible());
    }
};
} // namespace

BOOST_AUTO_TEST_SUITE(AddonCategoryBrowserTests)

BOOST_FIXTURE_TEST_CASE(ShouldersCycleRealCategoriesAndDeveloperRequiresOptIn, CategoryBrowserFixture)
{
    run([&] {
        open();
        auto* tabs = window->getCtrl<ctrlOptionGroup>(tabsId);
        auto* developer = tabs->getCtrl<ctrlButton>(static_cast<unsigned>(AddonCategory::Developer));
        BOOST_TEST(!developer->isVisible());
        BOOST_TEST(!group(AddonId::AI_DEBUG_WINDOW).isVisible());
        for(unsigned expected = 1; expected <= 6; ++expected)
        {
            press(pad, PadButton::RightShoulder);
            BOOST_TEST(tabs->getSelection() == expected % 6);
            BOOST_TEST(focused(0) == tabs->getCtrl<ctrlButton>(expected % 6));
            BOOST_TEST(window->getCtrl<ctrlScrollBar>(scrollId)->getScrollPos() == 0u);
        }
        press(pad, PadButton::LeftShoulder);
        BOOST_TEST(tabs->getSelection() == static_cast<unsigned>(AddonCategory::Easier));
        toggle(developerId);
        BOOST_TEST(developer->isVisible());
        press(pad, PadButton::RightShoulder);
        BOOST_TEST(tabs->getSelection() == static_cast<unsigned>(AddonCategory::Developer));
        BOOST_TEST(group(AddonId::AI_DEBUG_WINDOW).isVisible());
        click(window->getCtrl<ctrlCheck>(developerId));
        BOOST_TEST(!developer->isVisible());
        BOOST_TEST(tabs->getSelection() == static_cast<unsigned>(AddonCategory::All));
        BOOST_TEST(!group(AddonId::AI_DEBUG_WINDOW).isVisible());
        BOOST_TEST(model.getSelection(AddonId::AI_DEBUG_WINDOW) == 0u);
    });
}

BOOST_FIXTURE_TEST_CASE(ChangedOnlyUsesStagedEditsAndDefaultsCanEmptyTheLastPage, CategoryBrowserFixture)
{
    run([&] {
        model.setSelection(AddonId::PEACEFULMODE, 1);
        model.setSelection(AddonId::EXHAUSTIBLE_WATER, 2);
        open();
        toggle(changedId);
        BOOST_TEST(group(AddonId::PEACEFULMODE).isVisible());
        BOOST_TEST(group(AddonId::EXHAUSTIBLE_WATER).isVisible());
        BOOST_TEST(!group(AddonId::WINE).isVisible());
        BOOST_TEST(group(AddonId::PEACEFULMODE).getCtrl<ctrlText>(4)->getText() == "Easier");
        BOOST_TEST(group(AddonId::EXHAUSTIBLE_WATER).getCtrl<ctrlText>(4)->getText() == "Harder");
        auto* peaceful = group(AddonId::PEACEFULMODE).getCtrl<ctrlCheck>(2);
        focus(peaceful);
        press(pad, PadButton::A);
        BOOST_TEST(!group(AddonId::PEACEFULMODE).isVisible());
        BOOST_TEST(model.getSelection(AddonId::PEACEFULMODE) == 1u);
        category(AddonCategory::Easier);
        BOOST_TEST(window->getCtrl<ctrlText>(emptyId)->isVisible());
        category(AddonCategory::All);
        click(window->getCtrl<ctrlButton>(3));
        BOOST_TEST(window->getCtrl<ctrlText>(emptyId)->isVisible());
        BOOST_TEST(!window->getCtrl<ctrlScrollBar>(scrollId)->isVisible());
        toggle(changedId);
        reveal(AddonId::PEACEFULMODE);
        BOOST_TEST(!peaceful->isChecked());
        BOOST_TEST(group(AddonId::PEACEFULMODE).getCtrl<ctrlText>(4)->getText().empty());
        focus(window->getCtrl<ctrlScrollBar>(scrollId));
        pressN(pad, PadButton::DpadDown, 60);
        BOOST_TEST(window->getCtrl<ctrlScrollBar>(scrollId)->getScrollPos() > 0u);
        toggle(changedId);
        BOOST_TEST(window->getCtrl<ctrlScrollBar>(scrollId)->getScrollPos() == 0u);
        BOOST_TEST(window->getCtrl<ctrlText>(emptyId)->isVisible());
    });
}

BOOST_FIXTURE_TEST_CASE(OpenDropdownKeepsItsPreviewUntilAOrBAndFiltersSeeOnlyAcceptedValues, CategoryBrowserFixture)
{
    run([&] {
        model.setSelection(AddonId::NUM_SCOUTS_EXPLORATION, 1);
        open();
        category(AddonCategory::Economy);
        toggle(changedId);
        auto* combo = group(AddonId::NUM_SCOUTS_EXPLORATION).getCtrl<ctrlComboBox>(2);
        focus(combo);
        press(pad, PadButton::A);
        press(pad, PadButton::DpadDown);
        BOOST_TEST_REQUIRE((combo->getSelection() == 2u));
        press(pad, PadButton::LeftShoulder);
        press(pad, PadButton::RightShoulder);
        BOOST_TEST(combo->IsListOpen());
        BOOST_TEST(focused(0) == combo);
        BOOST_TEST(window->getCtrl<ctrlOptionGroup>(tabsId)->getSelection()
                   == static_cast<unsigned>(AddonCategory::Economy));
        BOOST_TEST(group(AddonId::NUM_SCOUTS_EXPLORATION).getCtrl<ctrlText>(4)->getText() == "Easier");
        WINDOWMANAGER.msgWheelDown(MouseCoords(window->getDrawPos() + DrawPoint(15, 150)));
        frame();
        press(pad, PadButton::B);
        BOOST_TEST(!combo->IsListOpen());
        BOOST_TEST((combo->getSelection() == 1u));
        BOOST_TEST(group(AddonId::NUM_SCOUTS_EXPLORATION).isVisible());
        press(pad, PadButton::A);
        press(pad, PadButton::DpadDown);
        press(pad, PadButton::A);
        BOOST_TEST(!combo->IsListOpen());
        BOOST_TEST(!group(AddonId::NUM_SCOUTS_EXPLORATION).isVisible());
        BOOST_TEST(window->getCtrl<ctrlText>(emptyId)->isVisible());
        BOOST_TEST(model.getSelection(AddonId::NUM_SCOUTS_EXPLORATION) == 1u);
        click(window->getCtrl<ctrlButton>(2));
        BOOST_TEST_REQUIRE(WINDOWMANAGER.getTopMostWindow() == nullptr);
        BOOST_TEST(model.getSelection(AddonId::NUM_SCOUTS_EXPLORATION) == 1u);
    });
}

BOOST_FIXTURE_TEST_CASE(MouseWheelScrollsClosedRowsButPreservesAnOpenPreview, CategoryBrowserFixture)
{
    run([&] {
        model.setSelection(AddonId::NUM_SCOUTS_EXPLORATION, 1);
        open();
        category(AddonCategory::All);
        auto* scroll = window->getCtrl<ctrlScrollBar>(scrollId);
        const MouseCoords outside(window->getDrawPos() + DrawPoint(15, 150));
        BOOST_TEST_REQUIRE(scroll->getScrollPos() == 0u);
        WINDOWMANAGER.msgWheelDown(outside);
        frame();
        BOOST_TEST(scroll->getScrollPos() == 2u);
        WINDOWMANAGER.msgWheelUp(outside);
        frame();
        BOOST_TEST(scroll->getScrollPos() == 0u);
        reveal(AddonId::NUM_SCOUTS_EXPLORATION);
        auto* combo = group(AddonId::NUM_SCOUTS_EXPLORATION).getCtrl<ctrlComboBox>(2);
        focus(combo);
        press(pad, PadButton::A);
        press(pad, PadButton::DpadDown);
        BOOST_TEST_REQUIRE(combo->IsListOpen());
        BOOST_TEST_REQUIRE((combo->getSelection() == 2u));
        const auto before = scroll->getScrollPos();
        WINDOWMANAGER.msgWheelUp(outside);
        frame();
        BOOST_TEST(scroll->getScrollPos() == before);
        BOOST_TEST(combo->IsListOpen());
        BOOST_TEST((combo->getSelection() == 2u));
        WINDOWMANAGER.msgWheelDown(outside);
        frame();
        BOOST_TEST(scroll->getScrollPos() == before);
        BOOST_TEST(combo->IsListOpen());
        BOOST_TEST((combo->getSelection() == 2u));
        BOOST_TEST(group(AddonId::NUM_SCOUTS_EXPLORATION).getCtrl<ctrlText>(4)->getText() == "Easier");
        press(pad, PadButton::B);
        BOOST_TEST(!combo->IsListOpen());
        BOOST_TEST((combo->getSelection() == 1u));
        click(window->getCtrl<ctrlButton>(1));
        BOOST_TEST(model.getSelection(AddonId::NUM_SCOUTS_EXPLORATION) == 1u);
    });
}

BOOST_FIXTURE_TEST_CASE(MouseCategoriesAndReadonlyChangedSettingsRemainBrowsable, CategoryBrowserFixture)
{
    run([&] {
        model.setSelection(AddonId::WINE, 1);
        open(AddonChangeAllowed::None);
        auto* tabs = window->getCtrl<ctrlOptionGroup>(tabsId);
        click(tabs->getCtrl<ctrlButton>(static_cast<unsigned>(AddonCategory::Content)));
        BOOST_TEST(group(AddonId::WINE).isVisible());
        auto* wine = group(AddonId::WINE).getCtrl<ctrlCheck>(2);
        BOOST_TEST(wine->isReadOnly());
        BOOST_TEST(wine->isChecked());
        toggle(changedId);
        BOOST_TEST(group(AddonId::WINE).isVisible());
        BOOST_TEST(!group(AddonId::LEATHER).isVisible());
        click(wine);
        BOOST_TEST(wine->isChecked());
        BOOST_CHECK_THROW(rttr::test::FocusAddonControl(*this, pad, wine), std::runtime_error);
        BOOST_CHECK_THROW(group(static_cast<AddonId>(0xFFFFFFFF)), std::runtime_error);
        BOOST_TEST(window->getCtrl<ctrlButton>(1) == nullptr);
        click(window->getCtrl<ctrlButton>(2));
        BOOST_TEST(model.getSelection(AddonId::WINE) == 1u);
    });
}

BOOST_FIXTURE_TEST_CASE(PresetLoadRebuildsFilteredRowsAndSaveRetainsHiddenValues, CategoryBrowserFixture)
{
    run([&] {
        const auto folder = RTTRCONFIG.expandPath(s25::folders::addonPresets);
        boost::filesystem::create_directories(folder);
        libsiedler2::Archiv seed;
        auto ini = std::make_unique<libsiedler2::ArchivItem_Ini>("addons");
        ini->setValue(std::to_string(static_cast<unsigned>(AddonId::WINE)), "1");
        ini->setValue(std::to_string(static_cast<unsigned>(AddonId::PEACEFULMODE)), "1");
        ini->setValue(std::to_string(static_cast<unsigned>(AddonId::AI_DEBUG_WINDOW)), "1");
        ini->setValue(std::to_string(static_cast<unsigned>(AddonId::SHIP_SPEED)), "999");
        seed.push(std::move(ini));
        BOOST_TEST_REQUIRE(libsiedler2::write(folder / "Fixture.ini", seed) == 0);
        open();
        category(AddonCategory::Content);
        toggle(changedId);
        BOOST_TEST(window->getCtrl<ctrlText>(emptyId)->isVisible());
        click(window->getCtrl<ctrlButton>(5));
        auto* load = dynamic_cast<iwLoadAddonPreset*>(WINDOWMANAGER.getTopMostWindow());
        BOOST_TEST_REQUIRE(load != nullptr);
        selectFirstPreset(load);
        click(load->getCtrl<ctrlButton>(iwAddonPresetsBase::ID_btAction));
        BOOST_TEST_REQUIRE(WINDOWMANAGER.getTopMostWindow() == window);
        BOOST_TEST(group(AddonId::WINE).isVisible());
        BOOST_TEST(group(AddonId::WINE).getCtrl<ctrlCheck>(2)->isChecked());
        BOOST_TEST(!group(AddonId::PEACEFULMODE).isVisible());
        BOOST_TEST(!group(AddonId::AI_DEBUG_WINDOW).isVisible());
        BOOST_TEST(model.getSelection(AddonId::WINE) == 0u);
        click(window->getCtrl<ctrlButton>(4));
        saveWithMouse("Saved");
        libsiedler2::Archiv stored;
        BOOST_TEST_REQUIRE(libsiedler2::load(folder / "Saved.ini", stored) == 0);
        const auto* values = dynamic_cast<const libsiedler2::ArchivItem_Ini*>(stored.find("addons"));
        BOOST_TEST_REQUIRE(values != nullptr);
        BOOST_TEST(values->getIntValue(std::to_string(static_cast<unsigned>(AddonId::WINE))) == 1);
        BOOST_TEST(values->getIntValue(std::to_string(static_cast<unsigned>(AddonId::PEACEFULMODE))) == 1);
        BOOST_TEST(values->getIntValue(std::to_string(static_cast<unsigned>(AddonId::AI_DEBUG_WINDOW))) == 1);
        BOOST_TEST(values->getIntValue(std::to_string(static_cast<unsigned>(AddonId::SHIP_SPEED))) == 2);
        click(window->getCtrl<ctrlButton>(2));
    });
}

BOOST_FIXTURE_TEST_CASE(DefaultsFromAnotherControllerResolveTheOldPreviewBeforeReplacingIt, CategoryBrowserFixture)
{
    run([&] {
        model.setSelection(AddonId::NUM_SCOUTS_EXPLORATION, 1);
        open();
        category(AddonCategory::Economy);
        reveal(AddonId::NUM_SCOUTS_EXPLORATION);
        auto* combo = group(AddonId::NUM_SCOUTS_EXPLORATION).getCtrl<ctrlComboBox>(2);
        focus(combo);
        press(pad, PadButton::A);
        press(pad, PadButton::DpadDown);
        BOOST_TEST_REQUIRE((combo->getSelection() == 2u));
        const PadDeviceId other = 138;
        pickUp(other);
        press(other, PadButton::DpadUp);
        pressN(other, PadButton::DpadRight, 2);
        BOOST_TEST_REQUIRE(focused(1) == window->getCtrl<ctrlButton>(3));
        press(other, PadButton::A);
        BOOST_TEST(!combo->IsListOpen());
        BOOST_TEST((combo->getSelection() == 2u));
        press(pad, PadButton::B);
        BOOST_TEST((combo->getSelection() == 2u));
        BOOST_TEST(window->getCtrl<ctrlText>(emptyId)->isVisible() == false);
        disconnect(other);
        frame();
        pickUp(other);
        BOOST_TEST_REQUIRE(focused(1) == window->getCtrl<ctrlButton>(1));
        press(other, PadButton::A);
        BOOST_TEST(model.getSelection(AddonId::NUM_SCOUTS_EXPLORATION) == 2u);
    });
}

BOOST_FIXTURE_TEST_CASE(FilterFromAnotherControllerCancelsPreviewAndUsesTheAcceptedValue, CategoryBrowserFixture)
{
    run([&] {
        model.setSelection(AddonId::NUM_SCOUTS_EXPLORATION, 1);
        open();
        category(AddonCategory::Economy);
        reveal(AddonId::NUM_SCOUTS_EXPLORATION);
        auto* combo = group(AddonId::NUM_SCOUTS_EXPLORATION).getCtrl<ctrlComboBox>(2);
        focus(combo);
        press(pad, PadButton::A);
        press(pad, PadButton::DpadDown);
        BOOST_TEST_REQUIRE((combo->getSelection() == 2u));
        const PadDeviceId other = 138;
        pickUp(other);
        auto* filter = window->getCtrl<ctrlCheck>(changedId);
        rttr::test::FocusAddonControl(*this, other, filter, 1);
        press(other, PadButton::A);
        BOOST_TEST(filter->isChecked());
        BOOST_TEST(!combo->IsListOpen());
        BOOST_TEST((combo->getSelection() == 1u));
        BOOST_TEST(group(AddonId::NUM_SCOUTS_EXPLORATION).isVisible());
        BOOST_TEST(group(AddonId::NUM_SCOUTS_EXPLORATION).getCtrl<ctrlText>(4)->getText() == "Easier");
        press(pad, PadButton::B);
        BOOST_TEST_REQUIRE(WINDOWMANAGER.getTopMostWindow() == window);
        BOOST_TEST((combo->getSelection() == 1u));
    });
}

BOOST_FIXTURE_TEST_CASE(LoadingAPresetDuringPreviewLeavesItsReplacementAccepted, CategoryBrowserFixture)
{
    run([&] {
        const auto folder = RTTRCONFIG.expandPath(s25::folders::addonPresets);
        boost::filesystem::create_directories(folder);
        libsiedler2::Archiv seed;
        auto ini = std::make_unique<libsiedler2::ArchivItem_Ini>("addons");
        ini->setValue(std::to_string(static_cast<unsigned>(AddonId::NUM_SCOUTS_EXPLORATION)), "2");
        seed.push(std::move(ini));
        BOOST_TEST_REQUIRE(libsiedler2::write(folder / "Preview.ini", seed) == 0);
        model.setSelection(AddonId::NUM_SCOUTS_EXPLORATION, 1);
        open();
        category(AddonCategory::Economy);
        reveal(AddonId::NUM_SCOUTS_EXPLORATION);
        auto* combo = group(AddonId::NUM_SCOUTS_EXPLORATION).getCtrl<ctrlComboBox>(2);
        focus(combo);
        press(pad, PadButton::A);
        press(pad, PadButton::DpadDown);
        const PadDeviceId other = 138;
        pickUp(other);
        press(other, PadButton::DpadUp);
        press(other, PadButton::DpadRight);
        BOOST_TEST_REQUIRE(focused(1) == window->getCtrl<ctrlButton>(5));
        press(other, PadButton::A);
        auto* load = dynamic_cast<iwLoadAddonPreset*>(WINDOWMANAGER.getTopMostWindow());
        BOOST_TEST_REQUIRE(load != nullptr);
        selectFirstPreset(load);
        click(load->getCtrl<ctrlButton>(iwAddonPresetsBase::ID_btAction));
        BOOST_TEST_REQUIRE(WINDOWMANAGER.getTopMostWindow() == window);
        BOOST_TEST(!combo->IsListOpen());
        BOOST_TEST((combo->getSelection() == 2u));
        focus(combo);
        press(pad, PadButton::B);
        BOOST_TEST_REQUIRE(WINDOWMANAGER.getTopMostWindow() == window);
        BOOST_TEST((combo->getSelection() == 2u));
        click(window->getCtrl<ctrlButton>(1));
        BOOST_TEST(model.getSelection(AddonId::NUM_SCOUTS_EXPLORATION) == 2u);
    });
}

BOOST_FIXTURE_TEST_CASE(PresetLoadCancelsAMouseOpenedListWithoutControllerFocus, CategoryBrowserFixture)
{
    run([&] {
        const auto folder = RTTRCONFIG.expandPath(s25::folders::addonPresets);
        boost::filesystem::create_directories(folder);
        libsiedler2::Archiv seed;
        auto ini = std::make_unique<libsiedler2::ArchivItem_Ini>("addons");
        ini->setValue(std::to_string(static_cast<unsigned>(AddonId::NUM_SCOUTS_EXPLORATION)), "2");
        seed.push(std::move(ini));
        BOOST_TEST_REQUIRE(libsiedler2::write(folder / "MousePreview.ini", seed) == 0);
        model.setSelection(AddonId::NUM_SCOUTS_EXPLORATION, 1);
        open();
        category(AddonCategory::Economy);
        reveal(AddonId::NUM_SCOUTS_EXPLORATION);
        auto* combo = group(AddonId::NUM_SCOUTS_EXPLORATION).getCtrl<ctrlComboBox>(2);
        focus(window->getCtrl<ctrlButton>(5));
        click(combo);
        BOOST_TEST_REQUIRE(focused(0) == window->getCtrl<ctrlButton>(5));
        BOOST_TEST_REQUIRE(combo->IsListOpen());
        press(pad, PadButton::A);
        auto* load = dynamic_cast<iwLoadAddonPreset*>(WINDOWMANAGER.getTopMostWindow());
        BOOST_TEST_REQUIRE(load != nullptr);
        selectFirstPreset(load);
        // Root reconciliation must leave this mouse-owned list open until the real load callback.
        BOOST_TEST_REQUIRE(combo->IsListOpen());
        click(load->getCtrl<ctrlButton>(iwAddonPresetsBase::ID_btAction));
        BOOST_TEST_REQUIRE(WINDOWMANAGER.getTopMostWindow() == window);
        BOOST_TEST(!combo->IsListOpen());
        BOOST_TEST((combo->getSelection() == 2u));
        focus(combo);
        press(pad, PadButton::B);
        BOOST_TEST_REQUIRE(WINDOWMANAGER.getTopMostWindow() == window);
        BOOST_TEST((combo->getSelection() == 2u));
        click(window->getCtrl<ctrlButton>(1));
        BOOST_TEST(model.getSelection(AddonId::NUM_SCOUTS_EXPLORATION) == 2u);
    });
}

BOOST_FIXTURE_TEST_CASE(ApplyFromAnotherControllerRejectsUnacceptedPreview, CategoryBrowserFixture)
{
    run([&] { persistPreview(false, false); });
}

BOOST_FIXTURE_TEST_CASE(ApplyFromAnotherControllerKeepsAcceptedSelection, CategoryBrowserFixture)
{
    run([&] { persistPreview(true, false); });
}

BOOST_FIXTURE_TEST_CASE(SaveFromAnotherControllerRejectsUnacceptedPreview, CategoryBrowserFixture)
{
    run([&] { persistPreview(false, true); });
}

BOOST_FIXTURE_TEST_CASE(SaveFromAnotherControllerKeepsAcceptedSelection, CategoryBrowserFixture)
{
    run([&] { persistPreview(true, true); });
}

BOOST_AUTO_TEST_CASE(ExceptionCleanupRunsAfterAnOpenBrowser)
{
    CategoryBrowserFixture fixture;
    bool reached = false;
    BOOST_CHECK_THROW(fixture.run([&] {
        fixture.open();
        BOOST_TEST_REQUIRE(WINDOWMANAGER.getTopMostWindow() == fixture.window);
        reached = true;
        throwBrowserCleanupProbe();
    }),
                      std::runtime_error);
    BOOST_TEST(reached);
    BOOST_TEST(fixture.desktop() == nullptr);
}

// PortMaster handhelds (ROADMAP M3.5 step 2): on a 640x480 screen the window takes the screen instead of hanging
// 60x50 over its edges, Apply and Abort stay reachable, and every addon row keeps its control left of the scrollbar.
BOOST_FIXTURE_TEST_CASE(SmallScreenAddonWindowFitsTheScreen, CategoryBrowserFixture)
{
    run([&] {
        const rttr::test::SmallScreen screen;
        open();
        const Rect onScreen(Position(0, 0), VIDEODRIVER.getRenderSize());
        const Rect area = window->getDrawRect();
        BOOST_TEST((window->getSize() == Extent(640, 480)));
        BOOST_TEST(rttr::test::detail::contains(onScreen, area));
        rttr::test::CheckDeckLayout(*window, "addon window");
        const int scrollLeft = window->getCtrl<Window>(scrollId)->getDrawRect().left;
        unsigned rows = 0;
        for(const ctrlGroup* row : window->getCtrls<ctrlGroup>())
        {
            if(!row->isVisible() || !row->getCtrl<Window>(0))
                continue;
            ++rows;
            for(const unsigned id : {0u, 2u, 4u})
            {
                if(const auto* ctrl = row->getCtrl<Window>(id))
                    BOOST_TEST(ctrl->getDrawRect().right <= scrollLeft, "row control " << id << " under the scrollbar");
            }
        }
        BOOST_TEST(rows >= 5u);
    });
}

BOOST_AUTO_TEST_SUITE_END()
