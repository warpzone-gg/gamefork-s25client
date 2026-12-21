// Copyright (C) 2026 s25coop contributors
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "dskFrontEndMissions.h"
#include "Loader.h"
#include "Settings.h"
#include "WindowManager.h"
#include "controls/ctrlButton.h"
#include "controls/ctrlMapSelection.h"
#include "controls/ctrlMultiline.h"
#include "controls/ctrlPreviewMinimap.h"
#include "controls/ctrlTable.h"
#include "controls/ctrlText.h"
#include "controls/ctrlTextButton.h"
#include "desktops/dskFrontEndHost.h"
#include "driver/KeyEvent.h"
#include "frontend/MapCatalog.h"
#include "helpers/format.hpp"
#include "ingameWindows/iwConnecting.h"
#include "ingameWindows/iwMsgbox.h"
#include "network/CreateServerInfo.h"
#include "network/GameClient.h"
#include "ogl/glFont.h"
#include "libsiedler2/ArchivItem_Map.h"
#include "libsiedler2/ErrorCodes.h"
#include "libsiedler2/prototypen.h"
#include <boost/filesystem/operations.hpp>
#include <limits>
#include <stdexcept>

dskFrontEndMissions::dskFrontEndMissions(boost::filesystem::path folder, const ServerType type)
    : dskFrontEndPage(_("Choose mission")), type_(type), folder_(std::move(folder))
{
    auto* table =
      addTable(ID_Missions, DrawPoint(0, 0), Extent(300, 200), TextureColor::Green2, NormalFont,
               {{_("Mission"), 70, ctrlTable::SortType::String}, {_("Progress"), 30, ctrlTable::SortType::String}, {}});
    for(unsigned id = 1; id <= 3; ++id)
        table->getCtrl<ctrlButton>(id)->setEnabled(false);
    table->getCtrl<ctrlButton>(3)->setVisible(false);
    addTextButton(ID_Start, DrawPoint(0, 0), Extent(1, 1), TextureColor::Green2, _("Continue"), LargeFont);
    addTextButton(ID_Refresh, DrawPoint(0, 0), Extent(1, 1), TextureColor::Grey, _("Refresh"), NormalFont);
    addTextButton(ID_OwnTribes, DrawPoint(0, 0), Extent(1, 1), TextureColor::Grey, _("One tribe together"), NormalFont,
                  _("This mission can also be played with a tribe for each player: goals and progress are shared"));
    addMultiline(ID_Description, DrawPoint(0, 0), Extent(300, 100), TextureColor::Grey, NormalFont);
    addPreviewMinimap(ID_Preview, DrawPoint(0, 0), Extent(1, 1), nullptr);
    addText(ID_Info, DrawPoint(0, 0), "", COLOR_YELLOW, FontStyle{}, NormalFont);
    addText(ID_State, DrawPoint(0, 0), "", COLOR_YELLOW, FontStyle{}, NormalFont);
    SetEntryFocus(ID_Missions);
    refresh();
    Layout();
}

boost::filesystem::path dskFrontEndMissions::GetSelectedPath() const
{
    const auto* table = getCtrl<ctrlTable>(ID_Missions);
    const auto selection = table->getSelection();
    return selection ? boost::filesystem::path(table->getItemText(*selection, 2)) : boost::filesystem::path{};
}

void dskFrontEndMissions::refresh()
{
    const auto previous = GetSelectedPath();
    auto* table = getCtrl<ctrlTable>(ID_Missions);
    table->deleteAllItems();
    campaign_.reset();
    failure_.clear();
    deleteCtrl(ID_ContinentMap);
    auto* description = getCtrl<ctrlMultiline>(ID_Description);
    description->clear();
    try
    {
        campaign_ = frontend::ReadCampaign(folder_);
        const auto& campaign = campaign_->description;
        setTitle(campaign.name);
        description->addString(campaign.author + " — " + _(campaign.difficulty), COLOR_YELLOW);
        description->addString(campaign.longDescription, COLOR_YELLOW);
        const auto status = SETTINGS.campaigns.getMissionsStatus(campaign);
        std::optional<unsigned> chosen, firstPlayable;
        for(unsigned i = 0; i < campaign.getNumMaps(); ++i)
        {
            const auto map = frontend::ReadMapEntry(campaign.getMapFilePath(i));
            table->addRow({helpers::format("%1%. %2%", i + 1, map.name),
                           status[i].conquered ? _("Completed") : (status[i].playable ? _("Available") : _("Locked")),
                           map.path.string()});
            if(map.path == previous)
                chosen = i;
            if(!firstPlayable && status[i].playable)
                firstPlayable = i;
        }
        AddContinentMap();
        table->setSelection(chosen ? chosen : (firstPlayable ? firstPlayable : std::optional<unsigned>(0)));
    } catch(const std::runtime_error& error)
    {
        campaign_.reset();
        table->deleteAllItems();
        failure_ = helpers::format(_("Campaign unavailable: %1%"), error.what());
    }
    // A recreated continent map (or one that is gone now) needs its place on the page.
    Layout();
}

void dskFrontEndMissions::AddContinentMap()
{
    const auto& campaign = campaign_->description;
    if(!campaign.selectionMapData)
        return;
    try
    {
        auto* map = addMapSelection(ID_ContinentMap, DrawPoint(0, 0), Extent(1, 1), *campaign.selectionMapData);
        map->setMissionsStatus(SETTINGS.campaigns.getMissionsStatus(campaign));
    } catch(const std::runtime_error&)
    {
        // The map is presentation only: missing or mismatched artwork keeps the list and the minimap.
        deleteCtrl(ID_ContinentMap);
    }
}

void dskFrontEndMissions::SyncContinentMap()
{
    auto* map = getCtrl<ctrlMapSelection>(ID_ContinentMap);
    if(!map)
        return;
    // Progress (dark/flagged continents) is set when Refresh builds the map; this only moves the marker.
    const auto selection = getCtrl<ctrlTable>(ID_Missions)->getSelection();
    // setSelection keeps the old marker for a locked mission; a locked choice shows no marker at all.
    map->setSelection(std::numeric_limits<size_t>::max());
    if(selection)
        map->setSelection(*selection);
}

boost::filesystem::path dskFrontEndMissions::GetCoopScript() const
{
    // Local games only for now: online, joiners would get the extra slots and nobody closes the empty ones
    if(type_ != ServerType::Local)
        return {};
    const auto selection = getCtrl<ctrlTable>(ID_Missions)->getSelection();
    if(!campaign_ || !selection || *selection >= campaign_->description.getNumMaps())
        return {};
    const auto lua = campaign_->description.getLuaFilePath(*selection);
    if(lua.empty())
        return {};
    const auto coop = lua.parent_path() / "coop" / lua.filename();
    boost::system::error_code ec;
    return boost::filesystem::is_regular_file(coop, ec) ? coop : boost::filesystem::path{};
}

void dskFrontEndMissions::UpdateDetails()
{
    SyncContinentMap();
    {
        auto* tribes = getCtrl<ctrlTextButton>(ID_OwnTribes);
        const bool available = !GetCoopScript().empty();
        tribes->setVisible(available && !layoutUnavailable_);
        tribes->setText(ownTribes_ ? _("A tribe for each player") : _("One tribe together"));
    }
    previewReady_ = false;
    getCtrl<ctrlButton>(ID_Start)->setEnabled(false);
    getCtrl<ctrlPreviewMinimap>(ID_Preview)->setMap(nullptr);
    getCtrl<ctrlText>(ID_Info)->setText("");
    auto* state = getCtrl<ctrlText>(ID_State);
    state->setText(failure_);
    const auto selection = getCtrl<ctrlTable>(ID_Missions)->getSelection();
    if(!campaign_ || !selection)
        return;
    try
    {
        const auto& campaign = campaign_->description;
        const auto map = frontend::ReadMapEntry(GetSelectedPath());
        libsiedler2::Archiv archive;
        if(const int error = libsiedler2::loader::loadMAP(map.path, archive))
            throw std::runtime_error(libsiedler2::getErrorString(error));
        const auto* data = dynamic_cast<const libsiedler2::ArchivItem_Map*>(archive[0]);
        if(!data)
            throw std::runtime_error(_("Unexpected dynamic type of map"));
        getCtrl<ctrlPreviewMinimap>(ID_Preview)->setMap(data);
        getCtrl<ctrlText>(ID_Info)->setText(
          helpers::format(_("%1% × %2% — %3% tribes"), map.width, map.height, map.players));
        previewReady_ = true;
        const auto status = SETTINGS.campaigns.getMissionsStatus(campaign).at(*selection);
        state->setText(status.conquered ? _("Completed") : (status.playable ? _("Available") : _("Locked")));
        getCtrl<ctrlButton>(ID_Start)->setEnabled(status.playable);
    } catch(const std::runtime_error& error)
    {
        state->setText(helpers::format(_("Mission unavailable: %1%"), error.what()));
    }
}

void dskFrontEndMissions::OnLayout()
{
    auto* table = getCtrl<ctrlTable>(ID_Missions);
    if(!table)
        return;
    const auto area = GetFrame().content;
    layoutUnavailable_ = area.getSize().x < 480 || area.getSize().y < 260;
    auto* continents = getCtrl<Window>(ID_ContinentMap);
    for(unsigned id = ID_Missions; id <= ID_Info; ++id)
        getCtrl<Window>(id)->setVisible(!layoutUnavailable_ && (id != ID_Preview || !continents));
    getCtrl<Window>(ID_OwnTribes)->setVisible(!layoutUnavailable_ && !GetCoopScript().empty());
    if(continents)
        continents->setVisible(!layoutUnavailable_);
    auto* state = getCtrl<ctrlText>(ID_State);
    state->setMaxWidth(area.getSize().x);
    if(layoutUnavailable_)
    {
        state->setPos(area.getOrigin());
        state->setText(_("Reduce the UI scale or enlarge the window."));
        return;
    }
    const unsigned leftWidth = (area.getSize().x - frontend::pageMargin) * 55 / 100;
    const unsigned rightWidth = area.getSize().x - leftWidth - frontend::pageMargin;
    const int right = area.left + static_cast<int>(leftWidth + frontend::pageMargin);
    table->setPos(area.getOrigin());
    table->resize(Extent(leftWidth, area.getSize().y - 56));
    for(unsigned id = ID_Start; id <= ID_OwnTribes; ++id)
    {
        getCtrl<Window>(id)->setPos(
          DrawPoint(area.left + static_cast<int>((id - ID_Start) * (leftWidth + 12) / 3), area.bottom - 36));
        getCtrl<Window>(id)->resize(Extent((leftWidth - 24) / 3, 36));
        getCtrl<ctrlTextButton>(id)->FitFont(id == ID_Start ? LargeFont : NormalFont);
    }
    // The original continent map is the page's picture, so it gets the room the minimap would have and more.
    const unsigned previewHeight =
      continents ? (area.getSize().y - 72) * 3 / 5 : std::min(180u, (area.getSize().y - 72) / 2);
    for(auto* picture : {getCtrl<Window>(ID_Preview), continents})
    {
        if(!picture)
            continue;
        picture->setPos(DrawPoint(right, area.top));
        picture->resize(Extent(rightWidth, previewHeight));
    }
    getCtrl<ctrlText>(ID_Info)->setPos(DrawPoint(right, area.top + static_cast<int>(previewHeight + 8)));
    getCtrl<ctrlText>(ID_Info)->setMaxWidth(rightWidth);
    state->setPos(DrawPoint(right, area.top + static_cast<int>(previewHeight + 32)));
    state->setMaxWidth(rightWidth);
    getCtrl<Window>(ID_Description)->setPos(DrawPoint(right, area.top + static_cast<int>(previewHeight + 64)));
    getCtrl<Window>(ID_Description)->resize(Extent(rightWidth, area.getSize().y - previewHeight - 64));
    UpdateDetails();
}

void dskFrontEndMissions::OnChoose(const unsigned id)
{
    if(id == ID_Start)
        StartSelected();
    else if(id == ID_Refresh)
        refresh();
    else if(id == ID_OwnTribes)
    {
        ownTribes_ = !ownTribes_;
        UpdateDetails();
    }
    else if(id == ID_ContinentMap)
    {
        // A click or pad step on a continent picks its mission; the list stays the single source of the choice.
        if(const auto picked = getCtrl<ctrlMapSelection>(ID_ContinentMap)->getSelection())
        {
            getCtrl<ctrlTable>(ID_Missions)->setSelection(*picked);
            UpdateDetails();
        }
    }
}

void dskFrontEndMissions::msgTableSelectItem(unsigned, const std::optional<unsigned>&)
{
    UpdateDetails();
}

void dskFrontEndMissions::msgTableChooseItem(unsigned, unsigned)
{
    StartSelected();
}

bool dskFrontEndMissions::msgKeyDown(const KeyEvent& ke)
{
    if(dskFrontEndPage::msgKeyDown(ke))
        return true;
    if(ke.kt == KeyType::Return)
    {
        StartSelected();
        return true;
    }
    return false;
}

void dskFrontEndMissions::StartSelected()
{
    if(layoutUnavailable_ || WINDOWMANAGER.IsSwitchPending() || WINDOWMANAGER.getTopMostWindow() || !campaign_)
        return;
    const auto selection = getCtrl<ctrlTable>(ID_Missions)->getSelection();
    if(!selection)
        return;
    try
    {
        const auto fresh = frontend::ReadCampaign(folder_);
        const auto& old = campaign_->description;
        const auto& campaign = fresh.description;
        // A replaced/reordered description must not turn the highlighted mission into a different game.
        if(*selection >= campaign.getNumMaps() || campaign.uid != old.uid
           || campaign.getMapFilePath(*selection) != GetSelectedPath()
           || campaign.getLuaFilePath(*selection) != old.getLuaFilePath(*selection))
            throw std::runtime_error(_("Campaign changed. Refresh before choosing a mission."));
        UpdateDetails();
        if(!SETTINGS.campaigns.isChapterPlayable(campaign, *selection))
            return;
        if(!previewReady_)
            throw std::runtime_error(_("The specified file couldn't be loaded!"));
        // ROADMAP 13g: the mission's co-op variant gives every player a tribe of their own
        const auto coopScript = ownTribes_ ? GetCoopScript() : boost::filesystem::path{};
        const auto script = coopScript.empty() ? campaign.getLuaFilePath(*selection) : coopScript;
        if(type_ != ServerType::Local)
        {
            open([type = type_, map = GetSelectedPath(), lua = script,
                  name = campaign.name, start = dskFrontEndHost::CampaignStart{folder_, campaign.uid, *selection}] {
                return std::make_unique<dskFrontEndHost>(type, MapDescription(map, MapType::OldMap, lua), name, start);
            });
            return;
        }
        const CreateServerInfo csi(ServerType::Local, SETTINGS.server.localPort, campaign.name);
        if(!GAMECLIENT.hostGame(csi, {GetSelectedPath(), MapType::OldMap, script}))
            throw std::runtime_error(_("Hosting of game not possible"));
        // The existing local-seat bridge shares a campaign's human tribe with the Title party.
        GAMECLIENT.SetHostingCampaign(true);
        auto& connecting = WINDOWMANAGER.show(std::make_unique<iwConnecting>(csi.type, nullptr));
        onErrorConnection_ = connecting.onError.connect([this](ClientError error) {
            WINDOWMANAGER.show(std::make_unique<iwMsgbox>(_("Error"), clientErrorToStr(error), this, MsgboxButton::Ok,
                                                          MsgboxIcon::ExclamationRed));
        });
    } catch(const std::runtime_error& error)
    {
        WINDOWMANAGER.show(
          std::make_unique<iwMsgbox>(_("Error"), error.what(), this, MsgboxButton::Ok, MsgboxIcon::ExclamationRed));
    }
}
