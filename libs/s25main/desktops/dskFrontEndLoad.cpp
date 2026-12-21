// Copyright (C) 2026 s25coop contributors
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "dskFrontEndLoad.h"
#include "Loader.h"
#include "controls/ctrlTextButton.h"
#include "RttrConfig.h"
#include "Settings.h"
#include "WindowManager.h"
#include "controls/ctrlButton.h"
#include "controls/ctrlTable.h"
#include "controls/ctrlText.h"
#include "desktops/dskFrontEndHost.h"
#include "driver/KeyEvent.h"
#include "files.h"
#include "frontend/SavePreview.h"
#include "helpers/containerUtils.h"
#include "helpers/format.hpp"
#include "ingameWindows/iwConnecting.h"
#include "ingameWindows/iwMsgbox.h"
#include "network/CreateServerInfo.h"
#include "network/GameClient.h"
#include "warpzone/Warp.h"
#include "s25util/colors.h"
#include <boost/filesystem.hpp>
#include <algorithm>
#include <ctime>

namespace {
constexpr unsigned pathColumn = 2;
constexpr const char* cloudPrefix = "cloud:";
std::string saveDate(const s25util::time64_t time)
{
    return s25util::Time::formatTime("%d.%m.%Y - %H:%i", time);
}
} // namespace

dskFrontEndLoad::dskFrontEndLoad(const boost::filesystem::path& preferred, const ServerType type)
    : dskFrontEndPage(_("Load game")), type_(type), resumeOnce_(preferred)
{
    addTable(ID_Saves, DrawPoint(0, 0), Extent(300, 200), TextureColor::Green2, NormalFont,
             {{_("Filename"), 55, ctrlTable::SortType::String}, {_("Time"), 45, ctrlTable::SortType::Date}, {}});
    // Keep exact timestamp order from the catalog. Minute-formatted date strings lose that ordering;
    // the table's sort buttons also do not notify a parent when selection's identity changes.
    auto* table = getCtrl<ctrlTable>(ID_Saves);
    table->getCtrl<ctrlButton>(1)->setEnabled(false);
    table->getCtrl<ctrlButton>(2)->setEnabled(false);
    table->getCtrl<ctrlButton>(3)->setVisible(false);
    addTextButton(ID_Load, DrawPoint(0, 0), Extent(1, 1), TextureColor::Green2, _("Load game"), LargeFont);
    addTextButton(ID_Refresh, DrawPoint(0, 0), Extent(1, 1), TextureColor::Grey, _("Refresh"), NormalFont);
    for(unsigned id = ID_Status; id <= ID_Coop; ++id)
        addText(id, DrawPoint(0, 0), "", COLOR_YELLOW, FontStyle{}, NormalFont);
    getCtrl<ctrlText>(ID_Preview)->setText(_("No preview stored"));
    getCtrl<ctrlText>(ID_Coop)->setText(_("Joined players share the saved human tribe."));
    SetEntryFocus(ID_Saves);
    refresh(preferred);
    Layout();
}

void dskFrontEndLoad::setActive(const bool activate)
{
    dskFrontEndPage::setActive(activate);
    if(activate && WINDOWMANAGER.getCurrentDesktop() == this && !resumeOnce_.empty())
    {
        const auto requested = std::move(resumeOnce_);
        resumeOnce_.clear();
        if(GetSelectedPath() == requested)
            LoadSelected();
        else
        {
            warpzone::warp::ClearAutoStart();
            WINDOWMANAGER.show(std::make_unique<iwMsgbox>(_("Error"), _("The specified file couldn't be loaded!"),
                                                          nullptr, MsgboxButton::Ok, MsgboxIcon::ExclamationRed));
        }
    }
}

Window* dskFrontEndLoad::GetPadEntryCtrl(const unsigned slot)
{
    if(auto* entry = dskFrontEndPage::GetPadEntryCtrl(slot))
        return entry;
    return getCtrl<Window>(ID_Refresh);
}

boost::filesystem::path dskFrontEndLoad::GetSelectedPath() const
{
    const auto* table = getCtrl<ctrlTable>(ID_Saves);
    const auto& selection = table->getSelection();
    return selection ? boost::filesystem::path(table->getItemText(*selection, pathColumn)) : boost::filesystem::path{};
}

void dskFrontEndLoad::refresh(const boost::filesystem::path& preferred)
{
    catalog_ = frontend::ScanSaves(RTTRCONFIG.expandPath(s25::folders::save));
    auto* table = getCtrl<ctrlTable>(ID_Saves);
    table->deleteAllItems();
    std::optional<unsigned> chosen;
    for(const auto& save : catalog_.entries)
    {
        if(save.path == preferred)
            chosen = table->getNumRows();
        table->addRow({save.path.stem().string(), saveDate(save.savedAt), save.path.string()});
    }
    // Saves of the Warpzone account that are not here (or newer there): downloaded when loaded.
    const auto cloud = warpzone::accounts::CloudSaves();
    cloudPending_ = !cloud;
    if(cloud)
        cloud_ = *cloud;
    for(const auto& save : cloud_)
    {
        const std::string path = cloudPrefix + save.name;
        if(preferred.string() == path)
            chosen = table->getNumRows();
        table->addRow({save.title + " " + (save.newerThanLocal ? _("(account, newer)") : _("(account)")),
                       saveDate(save.updatedAt), path});
    }
    if(!chosen && table->getNumRows())
        chosen = 0;
    table->setSelection(chosen);
    getCtrl<ctrlText>(ID_Status)->setText(
      catalog_.entries.empty() ? _("No saved games") : helpers::format(_("%1% saved games"), catalog_.entries.size()));
    if(catalog_.rejected)
        getCtrl<ctrlText>(ID_Status)->setText(
          helpers::format(_("%1% saved games; %2% unavailable files"), catalog_.entries.size(), catalog_.rejected));
    if(!cloud_.empty())
        getCtrl<ctrlText>(ID_Status)->setText(getCtrl<ctrlText>(ID_Status)->getText() + "; "
                                              + helpers::format(_("%1% in your Warpzone account"), cloud_.size()));
    UpdateDetails();
}

void dskFrontEndLoad::UpdateDetails()
{
    preview_.reset();
    const auto selected = GetSelectedPath();
    const auto it = helpers::findIf(catalog_.entries,
                                     [&selected](const frontend::SaveEntry& save) { return save.path == selected; });
    const bool found = it != catalog_.entries.end();
    const auto* cloud = SelectedCloudSave();
    getCtrl<ctrlButton>(ID_Load)->setEnabled((found || cloud) && !downloading_);
    for(unsigned id = ID_Map; id <= ID_Coop; ++id)
        getCtrl<Window>(id)->setVisible(found);
    if(cloud)
    {
        for(unsigned id = ID_Map; id <= ID_GameTime; ++id)
            getCtrl<Window>(id)->setVisible(true);
        getCtrl<ctrlText>(ID_Map)->setText(cloud->map);
        getCtrl<ctrlText>(ID_Date)->setText(saveDate(cloud->updatedAt));
        getCtrl<ctrlText>(ID_GameTime)
          ->setText(downloading_ ? _("Downloading...") : _("In your Warpzone account: loading downloads it."));
    }
    if(!found)
        return;
    getCtrl<ctrlText>(ID_Map)->setText(it->map);
    getCtrl<ctrlText>(ID_Date)->setText(saveDate(it->savedAt));
    getCtrl<ctrlText>(ID_GameTime)
      ->setText(helpers::format(_("Game Time: %1%"), GAMECLIENT.formatGFTime(it->gameFrame)));
    getCtrl<ctrlText>(ID_Players)->setText(helpers::format(_("%1% human tribes, %2% AI tribes"), it->humans, it->ais));
    std::string names;
    for(const auto& player : it->players)
    {
        if(!names.empty())
            names += ", ";
        names += player;
    }
    getCtrl<ctrlText>(ID_Names)->setText(names);
    getCtrl<ctrlText>(ID_Coop)->setVisible(it->humans == 1);
    if(const auto pixels = frontend::ReadSavePreview(selected))
    {
        preview_ = std::make_unique<glArchivItem_Bitmap_Direct>();
        preview_->setInterpolateTexture(false);
        preview_->create(*pixels);
        getCtrl<ctrlText>(ID_Preview)->setVisible(false);
    }
}

void dskFrontEndLoad::OnLayout()
{
    auto* table = getCtrl<ctrlTable>(ID_Saves);
    if(!table)
        return;
    const Rect& area = GetFrame().content;
    const unsigned gap = frontend::pageMargin;
    const unsigned tableWidth = (area.getSize().x - gap) * 55 / 100;
    const unsigned actionHeight = 36;
    const unsigned statusHeight = 28;
    const unsigned tableHeight = area.getSize().y - actionHeight - gap - statusHeight;
    table->setPos(area.getOrigin());
    table->resize(Extent(tableWidth, tableHeight));
    const int actionsY = area.top + static_cast<int>(tableHeight + gap);
    getCtrl<Window>(ID_Load)->setPos(DrawPoint(area.left, actionsY));
    getCtrl<Window>(ID_Load)->resize(Extent((tableWidth - gap) / 2, actionHeight));
    getCtrl<Window>(ID_Refresh)->setPos(DrawPoint(area.left + static_cast<int>((tableWidth + gap) / 2), actionsY));
    getCtrl<Window>(ID_Refresh)->resize(Extent((tableWidth - gap) / 2, actionHeight));
    getCtrl<ctrlTextButton>(ID_Load)->FitFont(LargeFont);
    getCtrl<ctrlTextButton>(ID_Refresh)->FitFont(NormalFont);
    getCtrl<Window>(ID_Status)->setPos(DrawPoint(area.left, actionsY + static_cast<int>(actionHeight + 8)));
    getCtrl<ctrlText>(ID_Status)->setMaxWidth(tableWidth);
    const int detailLeft = area.left + static_cast<int>(tableWidth + gap);
    const unsigned detailWidth = area.getSize().x - tableWidth - gap;
    for(unsigned id = ID_Map; id <= ID_Coop; ++id)
    {
        auto* text = getCtrl<ctrlText>(id);
        text->setPos(DrawPoint(detailLeft, area.top + static_cast<int>((id - ID_Map) * 36)));
        text->setMaxWidth(detailWidth);
    }
    const unsigned previewWidth = std::min(detailWidth, frontend::savePreviewWidth * 2);
    const unsigned availableHeight = area.getSize().y > 228 ? area.getSize().y - 228 : 0;
    const unsigned previewHeight =
      std::min(previewWidth * frontend::savePreviewHeight / frontend::savePreviewWidth, availableHeight);
    const unsigned fittedWidth = previewHeight * frontend::savePreviewWidth / frontend::savePreviewHeight;
    previewArea_ = Rect(DrawPoint(detailLeft, area.top + 180), Extent(fittedWidth, previewHeight));
    getCtrl<Window>(ID_Coop)->setPos(DrawPoint(detailLeft, previewArea_.bottom + 12));
}

void dskFrontEndLoad::drawImpl()
{
    dskFrontEndPage::drawImpl();
    if(preview_)
        preview_->drawFull(previewArea_);
}

void dskFrontEndLoad::OnChoose(const unsigned ctrl_id)
{
    if(ctrl_id == ID_Load)
        LoadSelected();
    else if(ctrl_id == ID_Refresh)
        refresh(GetSelectedPath());
}

const warpzone::accounts::CloudSave* dskFrontEndLoad::SelectedCloudSave() const
{
    const std::string selected = GetSelectedPath().string();
    if(selected.rfind(cloudPrefix, 0) != 0)
        return nullptr;
    const std::string name = selected.substr(std::string(cloudPrefix).size());
    const auto it = helpers::findIf(cloud_, [&name](const auto& save) { return save.name == name; });
    return it != cloud_.end() ? &*it : nullptr;
}

void dskFrontEndLoad::msgPaintBefore()
{
    dskFrontEndPage::msgPaintBefore();
    if(cloudPending_)
    {
        if(const auto cloud = warpzone::accounts::CloudSaves())
        {
            cloudPending_ = false;
            if(!cloud->empty())
                refresh(GetSelectedPath());
        }
    }
    if(downloading_)
        FinishDownload();
}

void dskFrontEndLoad::FinishDownload()
{
    const auto result = warpzone::accounts::TakeResult(warpzone::accounts::Job::Download);
    if(!result)
        return;
    if(result->name != downloadingSave_.name)
        return; // an old one nobody waited for
    downloading_ = false;
    namespace bfs = boost::filesystem;
    const auto& save = downloadingSave_;
    boost::system::error_code ec;
    std::string error = result->error;
    if(result->ok)
    {
        const bfs::path folder = RTTRCONFIG.expandPath(s25::folders::save);
        bfs::path target = folder / (save.title + ".sav");
        // Newer in the account: it replaces the local one of that name. Otherwise a local save stays.
        if(!save.newerThanLocal)
        {
            for(unsigned n = 2; bfs::exists(target); ++n)
                target = folder / (save.title + " (" + std::to_string(n) + ").sav");
        }
        bfs::copy_file(result->accountId, target, bfs::copy_options::overwrite_existing, ec);
        if(!ec)
        {
            // Older than this run, so the quit question does not offer it back to the account.
            const auto start = static_cast<std::time_t>(warpzone::accounts::SessionStart());
            const auto when = save.updatedAt > 0 ? std::min<std::time_t>(save.updatedAt, start - 1) : start - 1;
            bfs::last_write_time(target, when, ec);
            ec.clear();
            refresh(target);
            if(GetSelectedPath() == target)
            {
                LoadSelected();
                return;
            }
            error = _("The downloaded save cannot be read by this version.");
        } else
            error = ec.message();
    }
    UpdateDetails();
    warpzone::warp::ClearAutoStart();
    WINDOWMANAGER.show(std::make_unique<iwMsgbox>(_("Error"),
                                                  helpers::format(_("The save could not be downloaded: %1%"), error),
                                                  nullptr, MsgboxButton::Ok, MsgboxIcon::ExclamationRed));
}

void dskFrontEndLoad::msgTableSelectItem(unsigned, const std::optional<unsigned>&)
{
    UpdateDetails();
}

void dskFrontEndLoad::msgTableChooseItem(unsigned, unsigned)
{
    LoadSelected();
}

bool dskFrontEndLoad::msgKeyDown(const KeyEvent& ke)
{
    if(dskFrontEndPage::msgKeyDown(ke))
        return true;
    if(ke.kt == KeyType::Return)
    {
        LoadSelected();
        return true;
    }
    return false;
}

void dskFrontEndLoad::LoadSelected()
{
    if(WINDOWMANAGER.IsSwitchPending() || WINDOWMANAGER.getTopMostWindow())
        return;
    const auto selected = GetSelectedPath();
    if(selected.empty() || downloading_)
        return;
    if(const auto* cloud = SelectedCloudSave())
    {
        downloadingSave_ = *cloud;
        downloading_ = warpzone::accounts::StartDownload(cloud->name);
        UpdateDetails();
        return;
    }
    // Metadata may have disappeared or changed while the page was open. Failure stays on this page;
    // no map-picker switch, and a second A in this input batch cannot start another connection.
    const bool readable = frontend::ReadSaveEntry(selected).has_value();
    if(readable && type_ != ServerType::Local)
    {
        open([type = type_, selected] {
            return std::make_unique<dskFrontEndHost>(type, MapDescription(selected, MapType::Savegame),
                                                     selected.stem().string());
        });
        return;
    }
    const CreateServerInfo csi(ServerType::Local, SETTINGS.server.localPort, selected.stem().string());
    if(readable && GAMECLIENT.hostGame(csi, {selected, MapType::Savegame}))
    {
        WINDOWMANAGER.show(std::make_unique<iwConnecting>(csi.type, nullptr));
    } else
    {
        warpzone::warp::ClearAutoStart();
        refresh(selected);
        WINDOWMANAGER.show(std::make_unique<iwMsgbox>(_("Error"), _("The specified file couldn't be loaded!"), nullptr,
                                                      MsgboxButton::Ok, MsgboxIcon::ExclamationRed));
    }
}
