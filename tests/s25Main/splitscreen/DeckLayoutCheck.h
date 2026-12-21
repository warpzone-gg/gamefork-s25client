// Copyright (C) 2026 s25coop contributors
//
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "Settings.h"
#include "SteamDeckUi.h"
#include "Window.h"
#include "controls/ctrlBaseText.h"
#include "controls/ctrlLobbyPlayerCard.h"
#include "controls/ctrlTextButton.h"
#include "drivers/VideoDriverWrapper.h"
#include "ogl/glFont.h"
#include <boost/test/unit_test.hpp>
#include <algorithm>
#include <string>
#include <typeinfo>
#include <vector>

// The Deck auto-layout check (roadmap siedler-deck-auto-layout): the screen exactly as a fresh profile on a
// detected Deck gets it — 1280×800, steam_deck_ui, automatic scale against the 640-unit reference height, i.e.
// 1024×640 GUI units — and one generic rule set applied to every visible control of a screen:
//  - it lies completely on the screen (nothing clipped at an edge),
//  - no two visible siblings PARTLY overlap (a frame holding a control, i.e. full containment, is fine),
//  - a text button's label fits its button.
// Each screen's own tests check its specific layout; this one catches what nobody thought to check.
namespace rttr::test {

/// Puts the Deck's first-run display on and restores the previous display on destruction.
class DeckScreen
{
public:
    DeckScreen()
    {
        SETTINGS.video.steamDeckUi = true;
        SETTINGS.video.guiScale = 0;
        SETTINGS.video.tvMode = false;
        VIDEODRIVER.resizeScreen(VideoMode(1280, 800), DisplayMode::Windowed);
        VIDEODRIVER.setUiReferenceHeight(deck::UiReferenceHeight(false, true));
        VIDEODRIVER.setGuiScalePercent(0);
        BOOST_TEST_REQUIRE((VIDEODRIVER.getRenderSize() == Extent(1024, 640)));
    }
    DeckScreen(const DeckScreen&) = delete;
    DeckScreen& operator=(const DeckScreen&) = delete;
    // NOLINTNEXTLINE(bugprone-exception-escape)
    ~DeckScreen()
    {
        SETTINGS.video = savedVideo_;
        VIDEODRIVER.setUiReferenceHeight(savedReference_);
        VIDEODRIVER.setGuiScalePercent(savedScale_);
        VIDEODRIVER.resizeScreen(savedSize_, savedMode_);
    }

private:
    const decltype(SETTINGS.video) savedVideo_ = SETTINGS.video;
    const VideoMode savedSize_ = VIDEODRIVER.getWindowSize();
    const DisplayMode savedMode_ = VIDEODRIVER.getDisplayMode();
    const unsigned savedScale_ = VIDEODRIVER.getGuiScale().percent();
    const unsigned savedReference_ = VIDEODRIVER.getUiReferenceHeight();
};

/// A 640x480 handheld (PortMaster, e.g. RG 35XX H) as a fresh profile gets it: no Deck UI, automatic scale = 100 %,
/// so the menus and the game lay themselves out for 640x480 GUI units (VideoDriverWrapper::MinUiSize).
class SmallScreen
{
public:
    SmallScreen()
    {
        SETTINGS.video.steamDeckUi = false;
        SETTINGS.video.guiScale = 0;
        SETTINGS.video.tvMode = false;
        VIDEODRIVER.setUiReferenceHeight(0);
        VIDEODRIVER.resizeScreen(VideoMode(640, 480), DisplayMode::Windowed);
        VIDEODRIVER.setGuiScalePercent(0);
        BOOST_TEST_REQUIRE((VIDEODRIVER.getRenderSize() == Extent(640, 480)));
    }
    SmallScreen(const SmallScreen&) = delete;
    SmallScreen& operator=(const SmallScreen&) = delete;
    // NOLINTNEXTLINE(bugprone-exception-escape)
    ~SmallScreen()
    {
        SETTINGS.video = savedVideo_;
        VIDEODRIVER.setUiReferenceHeight(savedReference_);
        VIDEODRIVER.setGuiScalePercent(savedScale_);
        VIDEODRIVER.resizeScreen(savedSize_, savedMode_);
    }

private:
    const decltype(SETTINGS.video) savedVideo_ = SETTINGS.video;
    const VideoMode savedSize_ = VIDEODRIVER.GetPhysicalWindowSize();
    const DisplayMode savedMode_ = VIDEODRIVER.getDisplayMode();
    const unsigned savedScale_ = VIDEODRIVER.getGuiScale().percent();
    const unsigned savedReference_ = VIDEODRIVER.getUiReferenceHeight();
};

namespace detail {
    inline bool hasArea(const Rect& r)
    {
        return r.right > r.left && r.bottom > r.top;
    }
    inline bool contains(const Rect& outer, const Rect& inner)
    {
        return inner.left >= outer.left && inner.top >= outer.top && inner.right <= outer.right
               && inner.bottom <= outer.bottom;
    }
    inline bool intersects(const Rect& a, const Rect& b)
    {
        return a.left < b.right && b.left < a.right && a.top < b.bottom && b.top < a.bottom;
    }
    inline std::string describe(const Window& w)
    {
        const Rect r = w.getBoundaryRect();
        return std::string(typeid(w).name()) + "#" + std::to_string(w.getID()) + " [" + std::to_string(r.left) + ","
               + std::to_string(r.top) + "-" + std::to_string(r.right) + "," + std::to_string(r.bottom) + "]";
    }
    inline void collect(const Window& parent, const Rect& screen, std::vector<std::string>& issues, unsigned& seen)
    {
        std::vector<const Window*> shown;
        for(const Window* child : parent.getCtrls<Window>())
        {
            if(!child->isVisible())
                continue;
            const Rect r = child->getBoundaryRect();
            if(!hasArea(r))
                continue;
            shown.push_back(child);
            ++seen;
            if(!contains(screen, r))
                issues.push_back("off screen: " + describe(*child));
            // A lobby player card draws its own title and steps it down to the small font itself (see
            // ctrlLobbyPlayerCard::drawContent); its button font is the one for its rows.
            const auto* button = dynamic_cast<const ctrlTextButton*>(child);
            if(button && typeid(*child) == typeid(ctrlLobbyPlayerCard))
                button = nullptr;
            if(button)
            {
                if(button->getFont() && button->getFont()->getWidth(button->getText()) + 4 > child->getSize().x)
                    issues.push_back("label wider than button: '" + button->getText() + "' " + describe(*child));
            }
            collect(*child, screen, issues, seen);
        }
        for(size_t i = 0; i < shown.size(); ++i)
            for(size_t j = i + 1; j < shown.size(); ++j)
            {
                const Rect a = shown[i]->getBoundaryRect();
                const Rect b = shown[j]->getBoundaryRect();
                if(intersects(a, b) && !contains(a, b) && !contains(b, a))
                    issues.push_back("overlap: " + describe(*shown[i]) + " and " + describe(*shown[j]));
            }
    }
} // namespace detail

/// Every layout fault of the visible controls below `root` on the current screen; empty when the screen fits.
inline std::vector<std::string> LayoutIssues(const Window& root, unsigned* numChecked = nullptr)
{
    std::vector<std::string> issues;
    unsigned seen = 0;
    detail::collect(root, Rect(Position(0, 0), VIDEODRIVER.getRenderSize()), issues, seen);
    if(numChecked)
        *numChecked = seen;
    return issues;
}

/// Reports every fault of `root` under the screen's name; true when there was none.
inline bool CheckDeckLayout(const Window& root, const std::string& screen)
{
    unsigned seen = 0;
    const auto issues = LayoutIssues(root, &seen);
    // A page whose controls were not found would pass every rule: each screen has its header, items and footer.
    BOOST_TEST(seen >= 3u, screen << ": only " << seen << " visible controls checked");
    BOOST_TEST_MESSAGE(screen << ": " << seen << " visible controls checked");
    for(const auto& issue : issues)
        BOOST_ERROR(screen << " at " << VIDEODRIVER.getRenderSize().x << "x" << VIDEODRIVER.getRenderSize().y
                           << " GUI units: " << issue);
    return issues.empty();
}

} // namespace rttr::test
