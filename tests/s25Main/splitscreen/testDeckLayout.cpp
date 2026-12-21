// Copyright (C) 2026 s25coop contributors
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "DeckLayoutCheck.h"
#include "PadFixture.h"
#include "Settings.h"
#include "WindowManager.h"
#include "desktops/ControllerPanelPages.h"
#include "input/ControllerPanelModel.h"
#include "mygettext/mygettext.h"
#include "ogl/glFont.h"
#include "world/GameWorld.h"
#include "gameData/const_gui_ids.h"
#include "rttr/test/LocaleResetter.hpp"
#include <boost/test/unit_test.hpp>
#include <algorithm>
#include <set>
#include <string>

// Deck auto-layout, in game (roadmap siedler-deck-auto-layout): with the Deck's first-run display (1280x800,
// automatic 125 % = 1024x640 units) the world views, each seat's brief and each seat's controller side panel fit
// their view without clipping or overlap, with 1, 2 and 4 seats, in English and German. The menus are checked
// in testFrontEndParty.cpp (DeckFirstRunScreensFitWithoutClippingOrOverlap).

using namespace rttr::test;
using Tab = ControllerPanelNavigation::Tab;

namespace {

bool inside(const Rect& inner, const Rect& outer)
{
    return inner.left >= outer.left && inner.top >= outer.top && inner.right <= outer.right
           && inner.bottom <= outer.bottom;
}
bool intersects(const Rect& a, const Rect& b)
{
    return a.left < b.right && b.left < a.right && a.top < b.bottom && b.top < a.bottom;
}
std::string str(const Rect& r)
{
    return "[" + std::to_string(r.left) + "," + std::to_string(r.top) + "-" + std::to_string(r.right) + ","
           + std::to_string(r.bottom) + "]";
}

template<unsigned N, class Screen = DeckScreen>
struct DeckGameFixture : PadViewFixture<N>
{
    const bool savedPanel = SETTINGS.interface.controllerPanel;

    // NOLINTNEXTLINE(bugprone-exception-escape)
    ~DeckGameFixture()
    {
        while(auto* window = WINDOWMANAGER.getTopMostWindow())
            WINDOWMANAGER.closeNow(window);
        SETTINGS.interface.controllerPanel = savedPanel;
    }

    void run(const std::string& language)
    {
        const Screen deck;
        const LocaleResetter locale{language.c_str()};
        if(language == "de") // the catalog must really be loaded, or this would test English twice
            BOOST_TEST_REQUIRE(std::string(_("Woodcutter")) != "Woodcutter");
        SETTINGS.interface.controllerPanel = true;
        // The game starts on the Deck screen: the views are built for 1024x640.
        this->restartDesktop();
        auto& dsk = *this->dsk;
        const Rect screen(Position(0, 0), VIDEODRIVER.getRenderSize());
        const std::string where = language + ", " + std::to_string(N) + " seat(s)";
        for(unsigned i = 0; i < N; ++i)
        {
            this->pads.pickUp(40 + i);
            this->step(16);
            BOOST_TEST_REQUIRE(this->view(i).HasPadCursor());
        }
        this->step(16);
        const glFont& font = *NormalFont;
        for(unsigned i = 0; i < N; ++i)
        {
            const PlayerView& view = this->view(i);
            const Rect area(view.getView().getPos(), view.getView().getSize());
            BOOST_TEST(inside(area, screen), where << ": view " << i << " " << str(area));
            for(unsigned j = i + 1; j < N; ++j)
            {
                const Rect other(this->view(j).getView().getPos(), this->view(j).getView().getSize());
                BOOST_TEST(!intersects(area, other), where << ": views " << i << " and " << j << " overlap");
            }

            // The brief: inside its view, every line inside the box, the box tall enough for all lines.
            const auto brief = dsk.LayoutBrief(view);
            BOOST_TEST_REQUIRE(!brief.lines.empty(), where << ": seat " << i << " has no brief");
            BOOST_TEST(inside(brief.panel, area), where << ": brief " << i << " " << str(brief.panel));
            const int textRight = brief.panel.right - (brief.textOrigin.x - brief.panel.left);
            for(const auto& line : brief.lines)
            {
                const int right = brief.textOrigin.x + static_cast<int>(font.getWidth(line.text));
                BOOST_TEST(right <= textRight, where << ": brief line too wide: '" << line.text << "'");
            }
            const int textBottom = brief.textOrigin.y + static_cast<int>(brief.lines.size() * brief.lineHeight);
            BOOST_TEST(textBottom <= brief.panel.bottom, where << ": brief " << i << " lines below its box");
        }

        // The controller side panel of every seat, on every tab.
        for(unsigned i = 0; i < N; ++i)
        {
            this->press(40 + i, PadButton::Back);
            BOOST_TEST_REQUIRE(this->view(i).GetPanel().isOpen(), where << ": panel " << i << " did not open");
        }
        for(unsigned i = 0; i < N; ++i)
        {
            PlayerView& view = this->view(i);
            const Rect area(view.getView().getPos(), view.getView().getSize());
            const ControllerPanelLayout layout = dsk.PanelLayout(view);
            const std::string seat = where + ", panel " + std::to_string(i);
            BOOST_TEST(inside(layout.panel, area), seat << " " << str(layout.panel) << " outside " << str(area));
            BOOST_TEST(inside(layout.panel, screen), seat);
            for(const Rect* part : {&layout.tabs, &layout.content, &layout.footer})
                BOOST_TEST(inside(*part, layout.panel), seat << ": part " << str(*part) << " outside the panel");
            BOOST_TEST(!intersects(layout.tabs, layout.content), seat << ": tabs over the content");
            BOOST_TEST(!intersects(layout.content, layout.footer), seat << ": content over the footer");
            BOOST_TEST(!intersects(layout.tabs, layout.footer), seat << ": tabs over the footer");
            // The panel never hides its neighbour's view.
            for(unsigned j = 0; j < N; ++j)
            {
                if(j == i)
                    continue;
                const Rect other(this->view(j).getView().getPos(), this->view(j).getView().getSize());
                BOOST_TEST(!intersects(layout.panel, other), seat << " covers view " << j);
            }
            BOOST_TEST(panel::VisibleRows(layout) >= 3u,
                       seat << ": room for only " << panel::VisibleRows(layout) << " rows");
            const unsigned rowsBottom =
              4 + panel::VisibleRows(layout) * (panel::RowHeight + panel::RowGap) - panel::RowGap;
            BOOST_TEST(rowsBottom <= layout.content.getSize().y, seat << ": last row below the content");
            const unsigned lineHeight = font.getHeight();
            std::set<Tab> seen;
            for(unsigned t = 0; t < 5; ++t)
            {
                const Tab tab = view.GetPanel().GetTab();
                seen.insert(tab);
                const panel::PanelText text = panel::LayoutText(layout, tab, font);
                // Tabs: the centred name whole, the ends beside it with a gap, nothing cut.
                const unsigned width = layout.tabs.getSize().x;
                const unsigned centre = font.getWidth(text.tabCentre);
                BOOST_TEST(text.tabCentre == panel::TabName(tab));
                BOOST_TEST(centre + 2 * std::max(font.getWidth(text.tabLeft), font.getWidth(text.tabRight)) + 16
                             <= width,
                           seat << ": tabs '" << text.tabLeft << "' '" << text.tabCentre << "' '" << text.tabRight
                                << "' do not fit " << width);
                // The value column must leave the names some room (Draw truncates names, not values).
                const unsigned rowWidth = layout.content.getSize().x - 6;
                for(const panel::Row& row : dsk.PanelRows(view))
                    BOOST_TEST(panel::RowHeight + font.getWidth(row.value) + 16 + 40 <= rowWidth,
                               seat << ": value '" << row.value << "' leaves no room for '" << row.name << "'");
                BOOST_TEST(text.body.empty() == panel::HasOwnPage(tab));
                for(const std::string& line : text.body)
                    BOOST_TEST(font.getWidth(line) <= layout.content.getSize().x,
                               seat << ": '" << line << "' wider than the content");
                BOOST_TEST(8 + text.body.size() * lineHeight <= layout.content.getSize().y, seat);
                BOOST_TEST_REQUIRE(!text.footer.empty());
                for(const std::string& line : text.footer)
                    BOOST_TEST(font.getWidth(line) <= layout.footer.getSize().x,
                               seat << ": footer '" << line << "' wider than the panel");
                BOOST_TEST(text.footer.size() * lineHeight <= layout.footer.getSize().y,
                           seat << ": " << text.footer.size() << " footer lines in " << layout.footer.getSize().y);
                // Nothing was dropped to fit: the last word of each text is still there.
                const auto endsLike = [](const std::vector<std::string>& lines, const std::string& full) {
                    const std::string last = full.substr(full.find_last_of(' ') + 1);
                    return !lines.empty() && lines.back().size() >= last.size()
                           && lines.back().compare(lines.back().size() - last.size(), last.size(), last) == 0;
                };
                BOOST_TEST(endsLike(text.footer, panel::FooterText(tab)), seat << ": footer cut short");
                if(!panel::HasOwnPage(tab))
                    BOOST_TEST(endsLike(text.body, panel::LegacyText(tab)), seat << ": body cut short");
                BOOST_TEST(centre <= text.tabCentreWidth, seat << ": centre tab name cut");
                this->press(40 + i, PadButton::RightShoulder);
            }
            BOOST_TEST(seen.size() == 5u, seat << ": only " << seen.size() << " tabs visited");
        }
    }
};

template<unsigned N>
using SmallGameFixture = DeckGameFixture<N, SmallScreen>;

} // namespace

BOOST_AUTO_TEST_SUITE(DeckLayoutTests)

BOOST_FIXTURE_TEST_CASE(OneSeatInGameFitTheDeckInEnglish, DeckGameFixture<1>)
{
    run("en");
}

BOOST_FIXTURE_TEST_CASE(OneSeatInGameFitTheDeckInGerman, DeckGameFixture<1>)
{
    run("de");
}

BOOST_FIXTURE_TEST_CASE(TwoSeatsInGameFitTheDeckInEnglish, DeckGameFixture<2>)
{
    run("en");
}

BOOST_FIXTURE_TEST_CASE(TwoSeatsInGameFitTheDeckInGerman, DeckGameFixture<2>)
{
    run("de");
}

BOOST_FIXTURE_TEST_CASE(FourSeatsInGameFitTheDeckInEnglish, DeckGameFixture<4>)
{
    run("en");
}

BOOST_FIXTURE_TEST_CASE(FourSeatsInGameFitTheDeckInGerman, DeckGameFixture<4>)
{
    run("de");
}

// PortMaster handhelds (ROADMAP M3.5 step 2): one player, or two with a second pad, on a 640x480 screen.
BOOST_FIXTURE_TEST_CASE(OneSeatInGameFitsSmallScreenInEnglish, SmallGameFixture<1>)
{
    run("en");
}

BOOST_FIXTURE_TEST_CASE(OneSeatInGameFitsSmallScreenInGerman, SmallGameFixture<1>)
{
    run("de");
}

BOOST_FIXTURE_TEST_CASE(TwoSeatsInGameFitSmallScreenInEnglish, SmallGameFixture<2>)
{
    run("en");
}

BOOST_FIXTURE_TEST_CASE(TwoSeatsInGameFitSmallScreenInGerman, SmallGameFixture<2>)
{
    run("de");
}

BOOST_AUTO_TEST_SUITE_END()

#include "controls/ctrlTextButton.h"
#include "desktops/dskTitle.h"
#include "SoundManager.h"
#include "ingameWindows/iwOptionsWindow.h"
#include "ingameWindows/iwSave.h"

BOOST_AUTO_TEST_SUITE(DeckLayoutTests)

// The check itself: a button pushed off the screen, a partial overlap and a label wider than its button are
// all reported, and the untouched title page is not.
// The game menu (Esc) is 525 rows tall; on a 640x480 screen it drops its header and stays on the screen
// instead of hanging its title bar above the top edge. On 800x600 it keeps its full size.
BOOST_FIXTURE_TEST_CASE(GameMenuFitsSmallScreen, uiHelper::Fixture)
{
    SoundManager sound;
    {
        auto full = std::make_unique<iwOptionsWindow>(sound);
        BOOST_TEST((full->getSize() == Extent(300, 525)));
    }
    const SmallScreen screen;
    WINDOWMANAGER.switchTo(dskTitle::create());
    WINDOWMANAGER.draw();
    auto& menu = WINDOWMANAGER.show(std::make_unique<iwOptionsWindow>(sound));
    const Rect area = menu.getDrawRect();
    BOOST_TEST(area.top >= 0);
    BOOST_TEST(area.bottom <= 480);
    CheckDeckLayout(menu, "game menu");
    WINDOWMANAGER.closeNow(&menu);
    // "Save game!" from that menu: 700 wide elsewhere, the screen's 640 here.
    auto& save = WINDOWMANAGER.show(std::make_unique<iwSave>());
    BOOST_TEST(save.getSize().x == 640u);
    BOOST_TEST(save.getDrawRect().left >= 0);
    BOOST_TEST(save.getDrawRect().right <= 640);
    CheckDeckLayout(save, "save window");
    WINDOWMANAGER.closeNow(&save);
}

BOOST_FIXTURE_TEST_CASE(TheCheckFindsWhatItLooksFor, uiHelper::Fixture)
{
    const DeckScreen deck;
    auto page = dskTitle::create();
    BOOST_TEST(LayoutIssues(*page).empty());
    const auto font = NormalFont;
    page->addTextButton(900, DrawPoint(500, 630), Extent(60, 20), TextureColor::Grey, "Off", font, "");
    page->addTextButton(901, DrawPoint(300, 300), Extent(100, 30), TextureColor::Grey, "A", font, "");
    page->addTextButton(902, DrawPoint(350, 310), Extent(100, 30), TextureColor::Grey, "B", font, "");
    page->addTextButton(903, DrawPoint(300, 400), Extent(20, 30), TextureColor::Grey, "A much too long label", font,
                        "");
    const auto issues = LayoutIssues(*page);
    const auto has = [&issues](const std::string& start) {
        return std::any_of(issues.begin(), issues.end(),
                           [&start](const std::string& issue) { return issue.rfind(start, 0) == 0; });
    };
    BOOST_TEST(has("off screen"));
    BOOST_TEST(has("overlap"));
    BOOST_TEST(has("label wider than button"));
    for(const auto& issue : issues)
        BOOST_TEST_MESSAGE(issue);
    BOOST_TEST(issues.size() == 3u);
}

BOOST_AUTO_TEST_SUITE_END()
