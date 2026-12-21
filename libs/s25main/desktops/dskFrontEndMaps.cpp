// Copyright (C) 2026 s25coop contributors
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "dskFrontEndMaps.h"
#include "Loader.h"
#include "RttrConfig.h"
#include "Settings.h"
#include "WindowManager.h"
#include "controls/ctrlButton.h"
#include "controls/ctrlComboBox.h"
#include "controls/ctrlList.h"
#include "controls/ctrlPreviewMinimap.h"
#include "controls/ctrlTable.h"
#include "controls/ctrlText.h"
#include "controls/ctrlTextButton.h"
#include "desktops/dskFrontEndHost.h"
#include "driver/KeyEvent.h"
#include "dskFrontEndMissions.h"
#include "dskFrontEndModArchive.h"
#include "files.h"
#include "helpers/containerUtils.h"
#include "helpers/format.hpp"
#include "ingameWindows/iwConnecting.h"
#include "ingameWindows/iwMsgbox.h"
#include "network/CreateServerInfo.h"
#include "network/GameClient.h"
#include "gameData/MaxPlayers.h"
#include "libsiedler2/ArchivItem_Map.h"
#include "libsiedler2/ErrorCodes.h"
#include "libsiedler2/prototypen.h"
#include "s25util/colors.h"
#include "warpzone/Mods.h"
#include <algorithm>
#include <array>
#include <stdexcept>

namespace {
constexpr unsigned pathColumn = 2;
// Same nine categories as Classic; All also includes the installation's optional WORLDS directory.
const std::array<const char*, 9> folders = {{s25::folders::mapsOld, s25::folders::mapsNew, s25::folders::mapsOwn,
                                             s25::folders::mapsContinents, s25::folders::mapsCampaign,
                                             s25::folders::mapsRttr, s25::folders::mapsOther, s25::folders::mapsSea,
                                             s25::folders::mapsPlayed}};
} // namespace

dskFrontEndMaps::dskFrontEndMaps(std::shared_ptr<BrowseState> state, const ServerType type)
    : dskFrontEndPage(_("Maps & scenarios")), type_(type), state_(std::move(state))
{
    auto* category = addComboBox(ID_Category, DrawPoint(0, 0), Extent(1, 1), TextureColor::Grey, NormalFont, 150);
    for(const auto* label : {_("All maps"), _("Old maps"), _("New maps"), _("Own maps"), _("Continents"), _("Campaign"),
                             _("RTTR"), _("Other"), _("Sea"), _("Played"), _("Scenarios"), _("Mods")})
        category->addItem(label);
    category->setSelection(state_->category);
    auto* players = addComboBox(ID_PlayerFilter, DrawPoint(0, 0), Extent(1, 1), TextureColor::Grey, NormalFont, 150);
    players->addItem(_("All tribe counts"));
    for(unsigned count = 1; count <= MAX_PLAYERS; ++count)
        players->addItem(helpers::format(_("%1% tribes"), count));
    players->setSelection(state_->players);
    addTable(ID_Maps, DrawPoint(0, 0), Extent(300, 200), TextureColor::Green2, NormalFont,
             {{_("Name"), 75, ctrlTable::SortType::String}, {_("Player"), 25, ctrlTable::SortType::Number}, {}});
    auto* table = getCtrl<ctrlTable>(ID_Maps);
    // Identity is stored in a hidden column; preserve the catalog's deterministic name/path ordering.
    table->getCtrl<ctrlButton>(1)->setEnabled(false);
    table->getCtrl<ctrlButton>(2)->setEnabled(false);
    table->getCtrl<ctrlButton>(3)->setVisible(false);
    addTextButton(ID_Continue, DrawPoint(0, 0), Extent(1, 1), TextureColor::Green2, _("Continue"), LargeFont);
    addTextButton(ID_Refresh, DrawPoint(0, 0), Extent(1, 1), TextureColor::Grey, _("Refresh"), NormalFont);
    addTextButton(ID_GetMore, DrawPoint(0, 0), Extent(1, 1), TextureColor::Grey, _("Get more"), NormalFont,
                  _("Maps and scenarios from the Warpzone mod archive"));
    addText(ID_CategoryLabel, DrawPoint(0, 0), _("Category"), COLOR_YELLOW, FontStyle{}, NormalFont);
    addText(ID_PlayerLabel, DrawPoint(0, 0), _("Map tribes (not controllers)"), COLOR_YELLOW, FontStyle{}, NormalFont);
    addText(ID_Status, DrawPoint(0, 0), "", COLOR_YELLOW, FontStyle{}, NormalFont);
    addPreviewMinimap(ID_Preview, DrawPoint(0, 0), Extent(1, 1), nullptr);
    for(unsigned id = ID_MapName; id <= ID_MapState; ++id)
        addText(id, DrawPoint(0, 0), "", COLOR_YELLOW, FontStyle{}, NormalFont);
    SetEntryFocus(ID_Maps);
    // Clearing the table notifies selection handlers, which can reset the shared browser state.
    const auto preferredMap = state_->map;
    refresh(preferredMap);
    Layout();
}

Window* dskFrontEndMaps::GetPadEntryCtrl(const unsigned slot)
{
    if(auto* entry = dskFrontEndPage::GetPadEntryCtrl(slot))
        return entry;
    return getCtrl<Window>(ID_Category);
}

boost::filesystem::path dskFrontEndMaps::GetSelectedPath() const
{
    const auto* table = getCtrl<ctrlTable>(ID_Maps);
    const auto& selection = table->getSelection();
    return selection ? boost::filesystem::path(table->getItemText(*selection, pathColumn)) : boost::filesystem::path{};
}

boost::filesystem::path dskFrontEndMaps::GetSelectedScenarioFolder() const
{
    const auto selection = getCtrl<ctrlTable>(ID_Maps)->getSelection();
    return selection && *selection < scenarios_.entries.size() ? scenarios_.entries[*selection].folder :
                                                                 boost::filesystem::path{};
}

void dskFrontEndMaps::refresh(const boost::filesystem::path& preferred)
{
    const auto preferredScenario = state_->scenario;
    const unsigned category = *getCtrl<ctrlComboBox>(ID_Category)->getSelection();
    const unsigned count = *getCtrl<ctrlComboBox>(ID_PlayerFilter)->getSelection();
    std::vector<boost::filesystem::path> sources;
    for(unsigned i = 0; i < folders.size(); ++i)
    {
        if(category == 0 || category == i + 1)
            sources.push_back(RTTRCONFIG.expandPath(folders[i]));
    }
    if(category == 0 || category == 3)
        sources.push_back(RTTRCONFIG.expandPath("WORLDS"));
    if(category == 0 || category == modCategory)
    {
        for(const auto& folder : warpzone::mods::mapFolders(warpzone::mods::active()))
            sources.push_back(folder);
    }
    const auto filter = count ? std::optional<unsigned>(count) : std::nullopt;
    scenarios_ = {};
    if(category == scenarioCategory)
    {
        scenarios_ = frontend::ScanScenarios(frontend::InstalledCampaignSources(), filter);
        catalog_ = {};
        for(const auto& scenario : scenarios_.entries)
            catalog_.entries.push_back(scenario.maps.front());
        for(const auto& failure : scenarios_.failures)
            catalog_.failures.push_back({failure.path, failure.reason});
    } else
        catalog_ = frontend::ScanMaps(sources, filter);
    state_->category = category;
    state_->players = count;
    auto* table = getCtrl<ctrlTable>(ID_Maps);
    table->deleteAllItems();
    std::optional<unsigned> chosen;
    for(const auto& map : catalog_.entries)
    {
        const unsigned row = table->getNumRows();
        const bool scenario = row < scenarios_.entries.size();
        if(map.path == preferred && (!scenario || scenarios_.entries[row].folder == preferredScenario))
            chosen = row;
        table->addRow({scenario ? scenarios_.entries[row].description.name : map.name, std::to_string(map.players),
                       map.path.string()});
    }
    if(!chosen && table->getNumRows())
        chosen = 0;
    table->setSelection(chosen);
    UpdateStatus();
    UpdateDetails();
}

void dskFrontEndMaps::UpdateStatus()
{
    const bool scenarios = state_->category == scenarioCategory;
    getCtrl<ctrlText>(ID_Status)->setText(
      catalog_.entries.empty() ?
        (scenarios ? _("No matching scenarios") : _("No matching maps")) :
        helpers::format(scenarios ? _("%1% scenarios") : _("%1% maps"), catalog_.entries.size()));
    if(!catalog_.failures.empty())
        getCtrl<ctrlText>(ID_Status)->setText(
          helpers::format(scenarios ? _("%1% scenarios; %2% unavailable files") : _("%1% maps; %2% unavailable files"),
                          catalog_.entries.size(), catalog_.failures.size()));
}

void dskFrontEndMaps::UpdateDetails()
{
    previewReady_ = false;
    getCtrl<ctrlButton>(ID_Continue)->setEnabled(false);
    getCtrl<ctrlPreviewMinimap>(ID_Preview)->setMap(nullptr);
    const auto selected = GetSelectedPath();
    state_->map = selected;
    state_->scenario = GetSelectedScenarioFolder();
    const auto it =
      helpers::findIf(catalog_.entries, [&selected](const frontend::MapEntry& map) { return map.path == selected; });
    const bool found = it != catalog_.entries.end();
    for(unsigned id = ID_Preview; id <= ID_MapState; ++id)
        getCtrl<Window>(id)->setVisible(found);
    if(!found)
        return;
    getCtrl<ctrlText>(ID_MapName)->setText(it->name);
    getCtrl<ctrlText>(ID_Author)->setText(it->author);
    getCtrl<ctrlText>(ID_Info)->setText(
      helpers::format(_("%1% tribes — %2% × %3%"), it->players, it->width, it->height));
    getCtrl<ctrlText>(ID_Script)->setText(it->hasScript ? _("Map script present") : _("No map script"));
    try
    {
        // Browsing loads layers only for the selected map. Re-read even on Continue: a file may have
        // changed since the preview. A failed map stays selectable so Refresh can recover a repaired file.
        const auto fresh = frontend::ReadMapEntry(selected);
        const unsigned count = *getCtrl<ctrlComboBox>(ID_PlayerFilter)->getSelection();
        if(count && fresh.players != count)
            throw std::runtime_error(_("Map no longer matches the tribe filter"));
        libsiedler2::Archiv archive;
        if(const int error = libsiedler2::loader::loadMAP(selected, archive))
            throw std::runtime_error(libsiedler2::getErrorString(error));
        const auto* map = dynamic_cast<const libsiedler2::ArchivItem_Map*>(archive[0]);
        if(!map)
            throw std::runtime_error(_("Unexpected dynamic type of map"));
        getCtrl<ctrlPreviewMinimap>(ID_Preview)->setMap(map);
        getCtrl<ctrlText>(ID_MapName)->setText(fresh.name);
        getCtrl<ctrlText>(ID_Author)->setText(fresh.author);
        getCtrl<ctrlText>(ID_Info)->setText(
          helpers::format(_("%1% tribes — %2% × %3%"), fresh.players, fresh.width, fresh.height));
        getCtrl<ctrlText>(ID_Script)->setText(fresh.hasScript ? _("Map script present") : _("No map script"));
        getCtrl<ctrlText>(ID_MapState)->setText("");
        if(!state_->scenario.empty())
        {
            const auto& campaign = scenarios_.entries.at(*getCtrl<ctrlTable>(ID_Maps)->getSelection()).description;
            getCtrl<ctrlText>(ID_MapName)->setText(campaign.name);
            getCtrl<ctrlText>(ID_Author)->setText(campaign.author);
            getCtrl<ctrlText>(ID_Script)->setText(campaign.shortDescription);
            const auto status = SETTINGS.campaigns.getMissionsStatus(campaign).front();
            getCtrl<ctrlText>(ID_MapState)
              ->setText(status.conquered ? _("Completed") : (status.playable ? _("Available") : _("Locked")));
        }
        previewReady_ = true;
        getCtrl<ctrlButton>(ID_Continue)->setEnabled(true);
    } catch(const std::runtime_error& error)
    {
        getCtrl<ctrlText>(ID_MapState)->setText(helpers::format(_("Map unavailable: %1%"), error.what()));
    }
}

void dskFrontEndMaps::OnLayout()
{
    auto* table = getCtrl<ctrlTable>(ID_Maps);
    if(!table)
        return;
    const Rect& area = GetFrame().content;
    layoutUnavailable_ = area.getSize().x < 480 || area.getSize().y < 240;
    const bool found = !GetSelectedPath().empty();
    // Release each popup's region lock even when its control is about to become hidden.
    for(const unsigned id : {ID_Category, ID_PlayerFilter})
        getCtrl<ctrlComboBox>(id)->CancelInput();
    for(unsigned id = ID_Category; id <= ID_MapState; ++id)
        getCtrl<Window>(id)->setVisible(!layoutUnavailable_ && (id < ID_Preview || found));
    getCtrl<Window>(ID_Status)->setVisible(true);
    if(layoutUnavailable_)
    {
        getCtrl<ctrlText>(ID_Status)->setPos(area.getOrigin());
        getCtrl<ctrlText>(ID_Status)->setMaxWidth(area.getSize().x);
        getCtrl<ctrlText>(ID_Status)->setText(_("Reduce the UI scale or enlarge the window."));
        return;
    }
    UpdateStatus();
    const unsigned gap = frontend::pageMargin;
    const unsigned tableWidth = (area.getSize().x - gap) * 55 / 100;
    const unsigned detailWidth = area.getSize().x - tableWidth - gap;
    const int detailLeft = area.left + static_cast<int>(tableWidth + gap);
    const unsigned filterHeight = 60;
    const unsigned actionHeight = 36;
    const unsigned statusHeight = 28;
    const unsigned tableHeight = area.getSize().y - filterHeight - actionHeight - gap - statusHeight;
    for(const unsigned id : {ID_Category, ID_PlayerFilter})
    {
        auto* combo = getCtrl<ctrlComboBox>(id);
        combo->setPos(DrawPoint(id == ID_Category ? area.left : detailLeft, area.top + 24));
        combo->resize(Extent(id == ID_Category ? tableWidth : detailWidth, 28));
        auto* list = combo->getCtrl<ctrlList>(0);
        const auto room = static_cast<unsigned>(std::max(0, area.bottom - combo->getDrawRect().bottom));
        list->resize(Extent(list->getSize().x, std::min(list->getSize().y, room)));
    }
    getCtrl<ctrlText>(ID_CategoryLabel)->setPos(area.getOrigin());
    getCtrl<ctrlText>(ID_CategoryLabel)->setMaxWidth(tableWidth);
    getCtrl<ctrlText>(ID_PlayerLabel)->setPos(DrawPoint(detailLeft, area.top));
    getCtrl<ctrlText>(ID_PlayerLabel)->setMaxWidth(detailWidth);
    table->setPos(DrawPoint(area.left, area.top + static_cast<int>(filterHeight)));
    table->resize(Extent(tableWidth, tableHeight));
    const int actionsY = table->getPos().y + static_cast<int>(tableHeight + gap);
    const unsigned buttonWidth = (tableWidth - 2 * gap) / 3;
    for(const unsigned id : {ID_Continue, ID_Refresh, ID_GetMore})
    {
        const unsigned column = id == ID_Continue ? 0 : id == ID_Refresh ? 1 : 2;
        getCtrl<Window>(id)->setPos(
          DrawPoint(area.left + static_cast<int>(column * (buttonWidth + gap)), actionsY));
        getCtrl<Window>(id)->resize(Extent(buttonWidth, actionHeight));
        // Three buttons in a row: smaller fonts on small screens (640x480) and for long translations
        getCtrl<ctrlTextButton>(id)->FitFont(id == ID_Continue ? LargeFont : NormalFont);
    }
    getCtrl<ctrlText>(ID_Status)->setPos(DrawPoint(area.left, actionsY + static_cast<int>(actionHeight + 8)));
    getCtrl<ctrlText>(ID_Status)->setMaxWidth(tableWidth);
    const unsigned previewHeight = std::min(200u, area.getSize().y - filterHeight - 5 * 24u - 8u);
    getCtrl<Window>(ID_Preview)->setPos(DrawPoint(detailLeft, area.top + static_cast<int>(filterHeight)));
    getCtrl<Window>(ID_Preview)->resize(Extent(detailWidth, previewHeight));
    for(unsigned id = ID_MapName; id <= ID_MapState; ++id)
    {
        auto* text = getCtrl<ctrlText>(id);
        text->setPos(DrawPoint(detailLeft,
                               area.top + static_cast<int>(filterHeight + previewHeight + 8 + (id - ID_MapName) * 24)));
        text->setMaxWidth(detailWidth);
    }
}

void dskFrontEndMaps::OnChoose(const unsigned ctrl_id)
{
    if(ctrl_id == ID_Continue || ctrl_id == ID_Maps)
        StartSelected();
    else if(ctrl_id == ID_Refresh)
    {
        // The launcher may have switched mods on or off meanwhile
        warpzone::mods::reload();
        refresh(GetSelectedPath());
    } else if(ctrl_id == ID_GetMore && !WINDOWMANAGER.IsSwitchPending())
    {
        const std::string category =
          state_->category == scenarioCategory ? warpzone::mods::categoryScenario : warpzone::mods::categoryMap;
        open([category, type = type_] { return std::make_unique<dskFrontEndModArchive>(category, type); });
    }
}

void dskFrontEndMaps::msgComboSelectItem(unsigned, unsigned)
{
    refresh(GetSelectedPath());
}

void dskFrontEndMaps::msgTableSelectItem(unsigned, const std::optional<unsigned>&)
{
    UpdateDetails();
}

void dskFrontEndMaps::msgTableChooseItem(unsigned, unsigned)
{
    msgButtonClick(ID_Maps);
}

bool dskFrontEndMaps::Msg_PadCommand(const unsigned slot, const PadButton button)
{
    if(button == PadButton::B)
    {
        for(const unsigned id : {ID_Category, ID_PlayerFilter})
        {
            if(getCtrl<ctrlComboBox>(id)->CancelInput())
                return true;
        }
    }
    return dskFrontEndPage::Msg_PadCommand(slot, button);
}

bool dskFrontEndMaps::msgKeyDown(const KeyEvent& ke)
{
    for(const unsigned id : {ID_Category, ID_PlayerFilter})
    {
        auto* combo = getCtrl<ctrlComboBox>(id);
        if(!combo->IsListOpen())
            continue;
        if(ke.kt == KeyType::Escape)
            return combo->CancelInput();
        if(ke.kt == KeyType::Return)
            return combo->Activate();
        if(ke.kt == KeyType::Up || ke.kt == KeyType::Down)
        {
            combo->DoStepValue(Position(0, ke.kt == KeyType::Up ? -1 : 1));
            return true;
        }
    }
    if(dskFrontEndPage::msgKeyDown(ke))
        return true;
    if(ke.kt == KeyType::Return)
    {
        msgButtonClick(ID_Maps);
        return true;
    }
    return false;
}

void dskFrontEndMaps::StartSelected()
{
    if(layoutUnavailable_ || WINDOWMANAGER.IsSwitchPending() || WINDOWMANAGER.getTopMostWindow()
       || GetSelectedPath().empty() || getCtrl<ctrlComboBox>(ID_Category)->IsListOpen()
       || getCtrl<ctrlComboBox>(ID_PlayerFilter)->IsListOpen())
        return;
    if(!GetSelectedScenarioFolder().empty())
    {
        try
        {
            const auto folder = GetSelectedScenarioFolder();
            const auto fresh = frontend::ReadScenario(folder);
            const auto& old = scenarios_.entries.at(*getCtrl<ctrlTable>(ID_Maps)->getSelection()).description;
            if(fresh.description.uid != old.uid || fresh.description.getMapFilePath(0) != GetSelectedPath()
               || fresh.description.getLuaFilePath(0) != old.getLuaFilePath(0))
                throw std::runtime_error(_("Scenario changed. Refresh before choosing a mission."));
            open([folder, type = type_] { return std::make_unique<dskFrontEndMissions>(folder, type); });
        } catch(const std::runtime_error& error)
        {
            WINDOWMANAGER.show(std::make_unique<iwMsgbox>(_("Error"), error.what(), nullptr, MsgboxButton::Ok,
                                                          MsgboxIcon::ExclamationRed));
        }
        return;
    }
    UpdateDetails();
    if(previewReady_ && type_ != ServerType::Local)
    {
        open([type = type_, map = GetSelectedPath()] {
            return std::make_unique<dskFrontEndHost>(type, MapDescription(map, MapType::OldMap), _("Unlimited Play"));
        });
        return;
    }
    const CreateServerInfo csi(ServerType::Local, SETTINGS.server.localPort, _("Unlimited Play"));
    if(previewReady_ && GAMECLIENT.hostGame(csi, {GetSelectedPath(), MapType::OldMap}))
        WINDOWMANAGER.show(std::make_unique<iwConnecting>(csi.type, nullptr));
    else
        WINDOWMANAGER.show(std::make_unique<iwMsgbox>(_("Error"), _("The specified file couldn't be loaded!"), nullptr,
                                                      MsgboxButton::Ok, MsgboxIcon::ExclamationRed));
}
