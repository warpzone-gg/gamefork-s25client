// Copyright (C) 2026 s25coop contributors
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "desktops/ControllerPanelPages.h"
#include "AddonHelperFunctions.h"
#include "BuildingRegister.h"
#include "GamePlayer.h"
#include "Loader.h"
#include "Window.h"
#include "helpers/containerUtils.h"
#include "mygettext/mygettext.h"
#include "ogl/FontStyle.h"
#include "ogl/ITexture.h"
#include "ogl/glFont.h"
#include "world/GameWorld.h"
#include "gameData/BuildingConsts.h"
#include "gameData/BuildingProperties.h"
#include "gameData/GoodConsts.h"
#include "gameData/JobConsts.h"
#include "gameData/ShieldConsts.h"
#include "s25util/colors.h"
#include <algorithm>

namespace panel {
namespace {
    // The classic stock window's order (iwWares), so a player switching presentations finds things
    // in the same place.
    const std::vector<GoodType> wareOrder{
      GoodType::Wood,    GoodType::Boards,     GoodType::Stones,   GoodType::Ham,        GoodType::Grain,
      GoodType::Flour,   GoodType::Fish,       GoodType::Meat,     GoodType::Bread,      GoodType::Water,
      GoodType::Beer,    GoodType::Coal,       GoodType::IronOre,  GoodType::Gold,       GoodType::Iron,
      GoodType::Coins,   GoodType::Tongs,      GoodType::Axe,      GoodType::Saw,        GoodType::PickAxe,
      GoodType::Hammer,  GoodType::Shovel,     GoodType::Crucible, GoodType::RodAndLine, GoodType::Scythe,
      GoodType::Cleaver, GoodType::Rollingpin, GoodType::Bow,      GoodType::Sword,      GoodType::ShieldRomans,
      GoodType::Boat,    GoodType::Grapes,     GoodType::Wine,     GoodType::Skins,      GoodType::Leather,
      GoodType::Armor,
    };
    const std::vector<Job> jobOrder{
      Job::Helper,        Job::Builder,
      Job::Planer,        Job::Woodcutter,
      Job::Forester,      Job::Stonemason,
      Job::Fisher,        Job::Hunter,
      Job::Carpenter,     Job::Farmer,
      Job::PigBreeder,    Job::DonkeyBreeder,
      Job::Miller,        Job::Baker,
      Job::Butcher,       Job::Brewer,
      Job::Miner,         Job::IronFounder,
      Job::Armorer,       Job::Minter,
      Job::Metalworker,   Job::Shipwright,
      Job::Geologist,     Job::Scout,
      Job::PackDonkey,    Job::CharBurner,
      Job::Winegrower,    Job::Vintner,
      Job::TempleServant, Job::Skinner,
      Job::Tanner,        Job::LeatherWorker,
      Job::Private,       Job::PrivateFirstClass,
      Job::Sergeant,      Job::Officer,
      Job::General,
    };
    // The classic buildings window's order (iwBuildings): military, mines, then production.
    const std::vector<BuildingType> buildingOrder{
      BuildingType::Barracks,   BuildingType::Guardhouse,     BuildingType::Watchtower,
      BuildingType::Fortress,   BuildingType::GraniteMine,    BuildingType::CoalMine,
      BuildingType::IronMine,   BuildingType::GoldMine,       BuildingType::LookoutTower,
      BuildingType::Catapult,   BuildingType::Woodcutter,     BuildingType::Fishery,
      BuildingType::Quarry,     BuildingType::Forester,       BuildingType::Slaughterhouse,
      BuildingType::Hunter,     BuildingType::Brewery,        BuildingType::Armory,
      BuildingType::Metalworks, BuildingType::Ironsmelter,    BuildingType::PigFarm,
      BuildingType::Storehouse, BuildingType::Mill,           BuildingType::Bakery,
      BuildingType::Sawmill,    BuildingType::Mint,           BuildingType::Well,
      BuildingType::Shipyard,   BuildingType::Farm,           BuildingType::DonkeyBreeder,
      BuildingType::Charburner, BuildingType::HarborBuilding, BuildingType::Vineyard,
      BuildingType::Winery,     BuildingType::Temple,         BuildingType::Skinner,
      BuildingType::Tannery,    BuildingType::LeatherWorks,
    };

    /// Military buildings, stores and the lookout tower have no output to measure.
    bool HasProductivity(const BuildingType type)
    {
        return !BuildingProperties::isMilitary(type) && !BuildingProperties::isWareHouse(type)
               && type != BuildingType::LookoutTower && type != BuildingType::Catapult;
    }

    unsigned PercentColor(const unsigned percent)
    {
        if(percent >= 60)
            return COLOR_60_PERCENT;
        if(percent >= 30)
            return COLOR_30_PERCENT;
        if(percent >= 20)
            return COLOR_20_PERCENT;
        return COLOR_0_PERCENT;
    }

    void DrawIcon(ITexture* icon, const Rect& box)
    {
        if(!icon)
            return;
        const Extent size = icon->getSize();
        if(size.x == 0 || size.y == 0)
            return;
        // Fit, never stretch: ware and building icons have very different aspect ratios.
        const unsigned scale100 =
          std::min(100u, std::min(box.getSize().x * 100 / size.x, box.getSize().y * 100 / size.y));
        const Extent dst(std::max(1u, size.x * scale100 / 100), std::max(1u, size.y * scale100 / 100));
        const Position pos = box.getOrigin() + (Position(box.getSize()) - Position(dst)) / 2;
        icon->draw(Rect(pos, dst), Rect(Position(0, 0), size));
    }
} // namespace

std::vector<Row> StockRows(const GamePlayer& player)
{
    const GlobalGameSettings& ggs = player.getGameWorld().getGGS();
    const auto isUnusedWare = makeIsUnusedWare(ggs);
    const auto isUnusedJob = makeIsUnusedJob(ggs);
    const Inventory& inventory = player.getInventory();
    std::vector<Row> rows;
    for(const GoodType ware : wareOrder)
    {
        if(isUnusedWare(ware))
            continue;
        const unsigned amount = inventory[ware];
        rows.push_back({rttr::enumCast(ware), LOADER.getWareTex(convertShieldToNation(ware, player.nation)),
                        _(WARE_NAMES[ware]), std::to_string(amount), amount ? COLOR_YELLOW : COLOR_RED});
    }
    for(const Job job : jobOrder)
    {
        if(isUnusedJob(job))
            continue;
        const unsigned amount = inventory[job];
        rows.push_back({JobRowBase + rttr::enumCast(job), LOADER.getJobTex(job), _(JOB_NAMES[job]),
                        std::to_string(amount), amount ? COLOR_YELLOW : COLOR_RED});
    }
    return rows;
}

std::vector<Row> BuildingRows(const GamePlayer& player)
{
    const auto isUnused = makeIsUnusedBuilding(player.getGameWorld().getGGS());
    const BuildingRegister& reg = player.getBuildingRegister();
    const BuildingCount count = reg.getBuildingNums();
    const auto productivity = reg.calcProductivities();
    std::vector<Row> rows;
    for(const BuildingType type : buildingOrder)
    {
        if(isUnused(type))
            continue;
        const unsigned built = count.buildings[type];
        const unsigned sites = count.buildingSites[type];
        std::string value = std::to_string(built);
        if(sites)
            value += " (+" + std::to_string(sites) + ")";
        unsigned color = built ? COLOR_YELLOW : COLOR_GREY;
        if(built && HasProductivity(type))
        {
            value += "  " + std::to_string(productivity[type]) + "%";
            color = PercentColor(productivity[type]);
        }
        rows.push_back({rttr::enumCast(type), LOADER.getNationIcon(player.nation, type), _(BUILDING_NAMES[type]),
                        std::move(value), color});
    }
    return rows;
}

bool HasOwnPage(const Tab tab)
{
    return tab == Tab::Buildings || tab == Tab::Stock;
}

std::string TabName(const Tab tab)
{
    switch(tab)
    {
        case Tab::Buildings: return _("Buildings");
        case Tab::Stock: return _("Stock");
        case Tab::Statistics: return _("Statistics");
        case Tab::Post: return _("Post office");
        case Tab::Settings: return _("Menu");
    }
    return {};
}

std::string FooterText(const Tab tab)
{
    if(!HasOwnPage(tab))
        return _("A open   B close   LB/RB page");
    return tab == Tab::Buildings ? _("A go there   B close   LB/RB page") : _("B close   LB/RB page");
}

namespace {
    std::vector<std::string> Wrap(const glFont& font, const std::string& text, const unsigned width)
    {
        if(text.empty())
            return {};
        const auto w = static_cast<unsigned short>(std::max(16u, width));
        return font.getWrapInfo(text, w, w).createSingleStrings(text);
    }
} // namespace

PanelText LayoutText(const ControllerPanelLayout& layout, const Tab tab, const glFont& font)
{
    PanelText out;
    const auto neighbour = [tab](const int dir) {
        return static_cast<Tab>((static_cast<unsigned>(tab) + 5 + dir) % 5);
    };
    out.tabCentre = TabName(tab);
    // Each end gets what the centred name leaves on its side, minus a gap; "LB"/"RB" alone always stay.
    const unsigned width = layout.tabs.getSize().x;
    const unsigned centre = font.getWidth(out.tabCentre);
    const unsigned side = width > centre + 16 ? (width - centre) / 2 - 8 : 0;
    const std::string left = "LB " + TabName(neighbour(-1));
    const std::string right = TabName(neighbour(+1)) + " RB";
    out.tabLeft = font.getWidth(left) <= side ? left : "LB";
    out.tabRight = font.getWidth(right) <= side ? right : "RB";
    // The centre never runs into the ends, however narrow the panel (it is cut instead).
    const unsigned ends = 2 * std::max(font.getWidth(out.tabLeft), font.getWidth(out.tabRight)) + 16;
    out.tabCentreWidth = width > ends ? width - ends : 0;
    // Wrapped lines beyond their box are dropped rather than drawn over the rows or below the panel.
    const unsigned lineHeight = font.getHeight();
    const auto keep = [lineHeight](std::vector<std::string> lines, const unsigned height) {
        lines.resize(std::min<size_t>(lines.size(), height / lineHeight));
        return lines;
    };
    if(!HasOwnPage(tab))
    {
        const unsigned height = layout.content.getSize().y > 8 ? layout.content.getSize().y - 8 : 0;
        out.body = keep(Wrap(font, LegacyText(tab), layout.content.getSize().x), height);
    }
    out.footer = keep(Wrap(font, FooterText(tab), layout.footer.getSize().x), layout.footer.getSize().y);
    return out;
}

std::string LegacyText(const Tab tab)
{
    switch(tab)
    {
        case Tab::Statistics: return _("A opens the statistics window.");
        case Tab::Post: return _("A opens your messages and the diary.");
        case Tab::Settings: return _("A opens the menu: map display, saving and leaving the game.");
        default: return {};
    }
}

void draw(const ControllerPanelLayout& layout, const ControllerPanelNavigation& nav, const std::vector<Row>& rows,
          const unsigned seatColor)
{
    const glFont& font = *NormalFont;
    Window::drawRectangle(layout.panel, 0xE0201810);
    Window::drawRectangle(Rect(layout.panel.getOrigin(), Extent(layout.panel.getSize().x, 2)), seatColor);

    // Tabs: the current one in the middle, its neighbours at the ends while their names fit.
    const Tab tab = nav.GetTab();
    const PanelText text = LayoutText(layout, tab, font);
    const Rect& tabs = layout.tabs;
    const int midY = tabs.top + static_cast<int>(tabs.getSize().y) / 2;
    font.draw(DrawPoint(tabs.left, midY), text.tabLeft, FontStyle::LEFT | FontStyle::VCENTER, COLOR_GREY);
    font.draw(DrawPoint(tabs.right, midY), text.tabRight, FontStyle::RIGHT | FontStyle::VCENTER, COLOR_GREY);
    font.draw(DrawPoint(tabs.left + static_cast<int>(tabs.getSize().x) / 2, midY), text.tabCentre,
              FontStyle::CENTER | FontStyle::VCENTER, COLOR_YELLOW, static_cast<unsigned short>(text.tabCentreWidth));
    Window::drawRectangle(Rect(DrawPoint(tabs.left, tabs.bottom - 2), Extent(tabs.getSize().x, 1)), COLOR_GREY);

    const Rect& content = layout.content;
    const auto drawFooter = [&] {
        const int lineHeight = font.getHeight();
        const int height = static_cast<int>(text.footer.size()) * lineHeight;
        int y = layout.footer.top + (static_cast<int>(layout.footer.getSize().y) - height) / 2;
        for(const std::string& line : text.footer)
        {
            font.draw(DrawPoint(layout.footer.left, y), line, FontStyle{}, COLOR_GREY,
                      static_cast<unsigned short>(layout.footer.getSize().x));
            y += lineHeight;
        }
    };
    if(!HasOwnPage(tab))
    {
        int y = content.top + 8;
        for(const std::string& line : text.body)
        {
            font.draw(DrawPoint(content.left, y), line, FontStyle{}, COLOR_WHITE,
                      static_cast<unsigned short>(content.getSize().x));
            y += font.getHeight();
        }
    } else
    {
        const auto& page = nav.GetPage(tab);
        const unsigned visible = VisibleRows(layout);
        // A transient tiny resize cell has no room for rows; draw only the frame.
        if(content.getSize().x <= RowHeight + 6 || content.getSize().y < RowHeight)
            return;
        const unsigned end = std::min<unsigned>(page.firstVisibleRow + visible, rows.size());
        DrawPoint pos(content.left, content.top + 4);
        for(unsigned i = page.firstVisibleRow; i < end; ++i)
        {
            const Row& row = rows[i];
            const Rect rowRect(pos, Extent(content.getSize().x - 6, RowHeight));
            if(page.selectedId && *page.selectedId == row.id)
            {
                Window::drawRectangle(rowRect, (seatColor & 0x00FFFFFF) | 0x60000000);
                Window::drawRectangle(Rect(pos, Extent(2, RowHeight)), seatColor);
            }
            DrawIcon(row.icon, Rect(pos + DrawPoint(4, 2), Extent(RowHeight - 4, RowHeight - 4)));
            const int textY = pos.y + static_cast<int>(RowHeight) / 2;
            const unsigned valueWidth = font.getWidth(row.value);
            const unsigned nameRoom =
              rowRect.getSize().x > RowHeight + valueWidth + 16 ? rowRect.getSize().x - RowHeight - valueWidth - 16 : 0;
            font.draw(DrawPoint(pos.x + static_cast<int>(RowHeight) + 4, textY), row.name,
                      FontStyle::LEFT | FontStyle::VCENTER, COLOR_WHITE, static_cast<unsigned short>(nameRoom));
            font.draw(DrawPoint(rowRect.right - 4, textY), row.value, FontStyle::RIGHT | FontStyle::VCENTER,
                      row.valueColor);
            pos.y += static_cast<int>(RowHeight + RowGap);
        }
        // A scroll bar, so a long list never looks like it ended.
        if(rows.size() > visible)
        {
            const unsigned h = content.getSize().y;
            const unsigned barH = std::min(h, std::max(8u, h * visible / static_cast<unsigned>(rows.size())));
            const unsigned barY = (h - barH) * page.firstVisibleRow / static_cast<unsigned>(rows.size() - visible);
            Window::drawRectangle(Rect(DrawPoint(content.right - 3, content.top), Extent(3, h)), 0x60FFFFFF);
            Window::drawRectangle(
              Rect(DrawPoint(content.right - 3, content.top + static_cast<int>(barY)), Extent(3, barH)), COLOR_YELLOW);
        }
    }
    drawFooter();
}

} // namespace panel
