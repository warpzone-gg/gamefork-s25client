// Copyright (C) 2026 s25coop contributors
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "dskFrontEndModArchive.h"
#include "Loader.h"
#include "WindowManager.h"
#include "controls/ctrlButton.h"
#include "controls/ctrlComboBox.h"
#include "controls/ctrlList.h"
#include "controls/ctrlMultiline.h"
#include "controls/ctrlTable.h"
#include "controls/ctrlText.h"
#include "controls/ctrlTextButton.h"
#include "driver/KeyEvent.h"
#include "dskFrontEndCampaigns.h"
#include "dskFrontEndMaps.h"
#include "frontend/CampaignCatalog.h"
#include "frontend/MapCatalog.h"
#include "frontend/ScenarioCatalog.h"
#include "helpers/containerUtils.h"
#include "helpers/format.hpp"
#include "mygettext/mygettext.h"
#include "warpzone/Mods.h"
#include "s25util/colors.h"
#include <boost/filesystem/operations.hpp>
#include <algorithm>
#include <array>

namespace {
namespace mods = warpzone::mods;
constexpr unsigned nameColumn = 3;
const std::array<const char*, 4> categories = {{"", mods::categoryMap, mods::categoryScenario, mods::categoryCampaign}};

const mods::ActiveMod* findActive(const mods::ActiveSet& set, const std::string& name)
{
    const auto it = helpers::findIf(set.mods, [&name](const mods::ActiveMod& m) { return m.name == name; });
    return it == set.mods.end() ? nullptr : &*it;
}

std::string categoryLabel(const std::string& category)
{
    if(category == mods::categoryMap)
        return _("Map");
    if(category == mods::categoryScenario)
        return _("Scenario");
    return _("Campaign");
}
} // namespace

dskFrontEndModArchive::dskFrontEndModArchive(const std::string& category, const ServerType type)
    : dskFrontEndPage(_("Get more maps & campaigns")), type_(type)
{
    auto* combo = addComboBox(ID_Category, DrawPoint(0, 0), Extent(1, 1), TextureColor::Grey, NormalFont, 150);
    for(const auto* label : {_("Everything"), _("Maps"), _("Scenarios"), _("Campaigns")})
        combo->addItem(label);
    const auto it = std::find(categories.begin(), categories.end(), category);
    combo->setSelection(it == categories.end() ? 0 : static_cast<unsigned>(it - categories.begin()));
    addTable(ID_Mods, DrawPoint(0, 0), Extent(300, 200), TextureColor::Green2, NormalFont,
             {{_("Name"), 55, ctrlTable::SortType::String},
              {_("Type"), 22, ctrlTable::SortType::String},
              {_("Installed"), 23, ctrlTable::SortType::String},
              {}});
    auto* table = getCtrl<ctrlTable>(ID_Mods);
    for(unsigned i = 1; i <= 3; ++i)
        table->getCtrl<ctrlButton>(i)->setEnabled(false);
    table->getCtrl<ctrlButton>(4)->setVisible(false);
    addTextButton(ID_Install, DrawPoint(0, 0), Extent(1, 1), TextureColor::Green2, _("Install"), NormalFont);
    addTextButton(ID_Play, DrawPoint(0, 0), Extent(1, 1), TextureColor::Green2, _("Play"), NormalFont);
    addTextButton(ID_Refresh, DrawPoint(0, 0), Extent(1, 1), TextureColor::Grey, _("Refresh"), NormalFont);
    addText(ID_CategoryLabel, DrawPoint(0, 0), _("Show"), COLOR_YELLOW, FontStyle{}, NormalFont);
    addText(ID_Status, DrawPoint(0, 0), "", COLOR_YELLOW, FontStyle{}, NormalFont);
    for(unsigned id = ID_Title; id <= ID_Version; ++id)
        addText(id, DrawPoint(0, 0), "", COLOR_YELLOW, FontStyle{}, NormalFont);
    addMultiline(ID_Description, DrawPoint(0, 0), Extent(300, 100), TextureColor::Grey, NormalFont);
    addTimer(ID_Timer, std::chrono::milliseconds(100));
    SetEntryFocus(ID_Mods);
    RequestList();
    Layout();
}

std::string dskFrontEndModArchive::Category() const
{
    const auto selection = getCtrl<ctrlComboBox>(ID_Category)->getSelection();
    return categories[selection && *selection < categories.size() ? *selection : 0];
}

Window* dskFrontEndModArchive::GetPadEntryCtrl(const unsigned slot)
{
    if(auto* entry = dskFrontEndPage::GetPadEntryCtrl(slot))
        return entry;
    return getCtrl<Window>(ID_Category);
}

const mods::ArchiveEntry* dskFrontEndModArchive::GetSelected() const
{
    const auto* table = getCtrl<ctrlTable>(ID_Mods);
    const auto& selection = table->getSelection();
    if(!selection)
        return nullptr;
    const std::string name = table->getItemText(*selection, nameColumn);
    const auto it = helpers::findIf(entries_, [&name](const mods::ArchiveEntry& e) { return e.name == name; });
    return it == entries_.end() ? nullptr : &*it;
}

bool dskFrontEndModArchive::IsActive(const std::string& name)
{
    return findActive(mods::active(), name) != nullptr;
}

boost::filesystem::path dskFrontEndModArchive::PlayTarget(const std::string& name)
{
    const auto set = mods::active();
    const auto* mod = findActive(set, name);
    if(!mod)
        return {};
    if(mod->category == mods::categoryMap)
    {
        const auto maps = frontend::ScanMaps({mod->files}, std::nullopt);
        return maps.entries.empty() ? boost::filesystem::path{} : maps.entries.front().path;
    }
    const auto campaigns = mod->category == mods::categoryScenario ? frontend::ScanScenarios({mod->files}, std::nullopt) :
                                                                     frontend::ScanCampaigns({mod->files});
    return campaigns.entries.empty() ? boost::filesystem::path{} : campaigns.entries.front().folder;
}

void dskFrontEndModArchive::RequestList()
{
    if(!archive_.Available())
        status_ = _("The mod archive needs the Warpzone version of the game.");
    else if(archive_.Busy())
        listPending_ = true;
    else if(archive_.Start(mods::Archive::Job::List, Category()))
        status_ = _("Asking the Warpzone mod archive...");
    UpdateDetails();
}

void dskFrontEndModArchive::FillTable(const std::string& preferred)
{
    auto* table = getCtrl<ctrlTable>(ID_Mods);
    table->deleteAllItems();
    std::optional<unsigned> chosen;
    for(const auto& entry : entries_)
    {
        if(entry.name == preferred)
            chosen = table->getNumRows();
        table->addRow(
          {entry.title, categoryLabel(entry.category), IsActive(entry.name) ? _("Yes") : "", entry.name});
    }
    if(!chosen && table->getNumRows())
        chosen = 0;
    table->setSelection(chosen);
    UpdateDetails();
}

void dskFrontEndModArchive::Poll()
{
    auto result = archive_.Take();
    if(!result)
        return;
    const auto* selected = GetSelected();
    std::string preferred = selected ? selected->name : "";
    if(result->job == mods::Archive::Job::List)
    {
        if(result->error.empty())
        {
            entries_ = std::move(result->entries);
            status_ = entries_.empty() ? _("Nothing in the mod archive for this yet.") :
                                         helpers::format(_("%1% in the mod archive"), entries_.size());
        } else
            status_ = helpers::format(_("The mod archive could not be reached: %1%"), result->error);
    } else
    {
        preferred = result->arg;
        const auto it =
          helpers::findIf(entries_, [&result](const mods::ArchiveEntry& e) { return e.name == result->arg; });
        const std::string title = it == entries_.end() ? result->arg : it->title;
        if(!result->error.empty())
            status_ = helpers::format(result->job == mods::Archive::Job::Add ? _("Could not install %1%: %2%") :
                                                                                _("Could not remove %1%: %2%"),
                                      title, result->error);
        else
            status_ = helpers::format(result->job == mods::Archive::Job::Add ? _("%1% installed: press Play.") :
                                                                                _("%1% removed."),
                                      title);
    }
    FillTable(preferred);
    // The filter changed meanwhile, or this list is of another one
    if(listPending_ || (result->job == mods::Archive::Job::List && result->arg != Category()))
    {
        listPending_ = false;
        RequestList();
    }
}

void dskFrontEndModArchive::msgTimer(unsigned)
{
    Poll();
}

void dskFrontEndModArchive::UpdateDetails()
{
    const auto* entry = GetSelected();
    const bool busy = archive_.Busy();
    const bool active = entry && IsActive(entry->name);
    auto* install = getCtrl<ctrlTextButton>(ID_Install);
    install->setText(active ? _("Remove") : _("Install"));
    install->setEnabled(entry && !busy);
    getCtrl<ctrlButton>(ID_Play)->setEnabled(active && !busy);
    getCtrl<ctrlButton>(ID_Refresh)->setEnabled(!busy && archive_.Available());
    getCtrl<ctrlText>(ID_Status)->setText(status_);
    for(unsigned id = ID_Title; id <= ID_Description; ++id)
        getCtrl<Window>(id)->setVisible(entry && !layoutUnavailable_);
    auto* description = getCtrl<ctrlMultiline>(ID_Description);
    description->clear();
    if(!entry)
        return;
    getCtrl<ctrlText>(ID_Title)->setText(entry->title);
    getCtrl<ctrlText>(ID_Author)->setText(helpers::format(_("By %1%"), entry->author));
    getCtrl<ctrlText>(ID_Version)->setText(
      helpers::format(_("%1% %2%, downloaded %3% times"), categoryLabel(entry->category), entry->latest,
                      entry->downloads));
    description->addString(entry->description.empty() ? _("No description.") : entry->description, COLOR_YELLOW,
                           false);
}

void dskFrontEndModArchive::OnLayout()
{
    auto* table = getCtrl<ctrlTable>(ID_Mods);
    if(!table)
        return;
    const Rect& area = GetFrame().content;
    layoutUnavailable_ = area.getSize().x < 480 || area.getSize().y < 240;
    getCtrl<ctrlComboBox>(ID_Category)->CancelInput();
    for(unsigned id = ID_Category; id <= ID_Description; ++id)
        getCtrl<Window>(id)->setVisible(!layoutUnavailable_);
    getCtrl<Window>(ID_Status)->setVisible(true);
    auto* status = getCtrl<ctrlText>(ID_Status);
    if(layoutUnavailable_)
    {
        status->setPos(area.getOrigin());
        status->setMaxWidth(area.getSize().x);
        status->setText(_("Reduce the UI scale or enlarge the window."));
        return;
    }
    const unsigned gap = frontend::pageMargin;
    const unsigned tableWidth = (area.getSize().x - gap) * 55 / 100;
    const unsigned detailWidth = area.getSize().x - tableWidth - gap;
    const int detailLeft = area.left + static_cast<int>(tableWidth + gap);
    const unsigned filterHeight = 60;
    const unsigned actionHeight = 36;
    const unsigned statusHeight = 28;
    const unsigned tableHeight = area.getSize().y - filterHeight - actionHeight - gap - statusHeight;
    auto* combo = getCtrl<ctrlComboBox>(ID_Category);
    combo->setPos(DrawPoint(area.left, area.top + 24));
    combo->resize(Extent(tableWidth, 28));
    auto* list = combo->getCtrl<ctrlList>(0);
    const auto room = static_cast<unsigned>(std::max(0, area.bottom - combo->getDrawRect().bottom));
    list->resize(Extent(list->getSize().x, std::min(list->getSize().y, room)));
    getCtrl<ctrlText>(ID_CategoryLabel)->setPos(area.getOrigin());
    table->setPos(DrawPoint(area.left, area.top + static_cast<int>(filterHeight)));
    table->resize(Extent(tableWidth, tableHeight));
    const int actionsY = table->getPos().y + static_cast<int>(tableHeight + gap);
    const unsigned buttonWidth = (tableWidth - 2 * gap) / 3;
    for(unsigned id = ID_Install; id <= ID_Refresh; ++id)
    {
        getCtrl<Window>(id)->setPos(
          DrawPoint(area.left + static_cast<int>((id - ID_Install) * (buttonWidth + gap)), actionsY));
        getCtrl<Window>(id)->resize(Extent(buttonWidth, actionHeight));
        getCtrl<ctrlTextButton>(id)->FitFont(NormalFont);
    }
    status->setPos(DrawPoint(area.left, actionsY + static_cast<int>(actionHeight + 8)));
    status->setMaxWidth(area.getSize().x);
    for(unsigned id = ID_Title; id <= ID_Version; ++id)
    {
        auto* text = getCtrl<ctrlText>(id);
        text->setPos(DrawPoint(detailLeft, area.top + static_cast<int>(filterHeight + (id - ID_Title) * 24)));
        text->setMaxWidth(detailWidth);
    }
    auto* description = getCtrl<Window>(ID_Description);
    description->setPos(DrawPoint(detailLeft, area.top + static_cast<int>(filterHeight + 3 * 24 + 8)));
    description->resize(Extent(detailWidth, tableHeight > 3 * 24 + 8 ? tableHeight - 3 * 24 - 8 : 24));
    UpdateDetails();
}

void dskFrontEndModArchive::OnChoose(const unsigned ctrl_id)
{
    Poll();
    if(layoutUnavailable_ || WINDOWMANAGER.IsSwitchPending() || archive_.Busy())
        return;
    const auto* entry = GetSelected();
    if(ctrl_id == ID_Refresh)
    {
        mods::reload();
        RequestList();
    } else if(ctrl_id == ID_Install && entry)
    {
        const bool remove = IsActive(entry->name);
        if(archive_.Start(remove ? mods::Archive::Job::Remove : mods::Archive::Job::Add, entry->name))
        {
            status_ = helpers::format(remove ? _("Removing %1%...") : _("Downloading %1%..."), entry->title);
            UpdateDetails();
        }
    } else if((ctrl_id == ID_Play || ctrl_id == ID_Mods) && entry)
    {
        if(IsActive(entry->name))
            Play();
        else
            OnChoose(ID_Install);
    }
}

void dskFrontEndModArchive::Play()
{
    const auto* entry = GetSelected();
    if(!entry)
        return;
    const auto target = PlayTarget(entry->name);
    if(target.empty())
    {
        status_ = helpers::format(_("%1% has nothing this version can play."), entry->title);
        UpdateDetails();
        return;
    }
    const auto type = type_;
    if(entry->category == mods::categoryMap)
    {
        auto state = std::make_shared<dskFrontEndMaps::BrowseState>();
        state->category = dskFrontEndMaps::modCategory;
        state->map = target;
        open([state, type] { return std::make_unique<dskFrontEndMaps>(state, type); });
    } else if(entry->category == mods::categoryScenario)
    {
        auto state = std::make_shared<dskFrontEndMaps::BrowseState>();
        state->category = dskFrontEndMaps::scenarioCategory;
        state->scenario = target;
        try
        {
            state->map = frontend::ReadScenario(target).maps.front().path;
        } catch(const std::exception&)
        {}
        open([state, type] { return std::make_unique<dskFrontEndMaps>(state, type); });
    } else
    {
        auto selection = std::make_shared<boost::filesystem::path>(target);
        open([selection, type] { return std::make_unique<dskFrontEndCampaigns>(selection, type); });
    }
}

void dskFrontEndModArchive::msgComboSelectItem(unsigned, unsigned)
{
    RequestList();
}

void dskFrontEndModArchive::msgTableSelectItem(unsigned, const std::optional<unsigned>&)
{
    UpdateDetails();
}

void dskFrontEndModArchive::msgTableChooseItem(unsigned, unsigned)
{
    msgButtonClick(ID_Mods);
}

bool dskFrontEndModArchive::Msg_PadCommand(const unsigned slot, const PadButton button)
{
    if(button == PadButton::B && getCtrl<ctrlComboBox>(ID_Category)->CancelInput())
        return true;
    return dskFrontEndPage::Msg_PadCommand(slot, button);
}

bool dskFrontEndModArchive::msgKeyDown(const KeyEvent& ke)
{
    auto* combo = getCtrl<ctrlComboBox>(ID_Category);
    if(combo->IsListOpen())
    {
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
    return dskFrontEndPage::msgKeyDown(ke);
}
