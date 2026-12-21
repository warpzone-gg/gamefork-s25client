// Copyright (C) 2005 - 2021 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "iwPlayReplay.h"
#include "ListDir.h"
#include "Loader.h"
#include "Replay.h"
#include "RttrConfig.h"
#include "WindowManager.h"
#include "controls/ctrlTable.h"
#include "controls/ctrlTextButton.h"
#include "desktops/dskGameLoader.h"
#include "frontend/MenuRoutes.h"
#include "drivers/VideoDriverWrapper.h"
#include "files.h"
#include "helpers/toString.h"
#include "iwMsgbox.h"
#include "network/GameClient.h"
#include "ogl/glArchivItem_Bitmap.h"
#include "gameData/const_gui_ids.h"
#include "s25util/Log.h"
#include "warpzone/Replays.h"
#include <optional>
#include <set>
#include <utility>
#include <boost/filesystem.hpp>

namespace bfs = boost::filesystem;

namespace {
class SwitchOnStart : public ClientInterface
{
public:
    SwitchOnStart() { GAMECLIENT.setInterface(this); }
    ~SwitchOnStart() override { GAMECLIENT.removeInterface(this); }

    void CI_GameLoading(std::shared_ptr<Game> game) override
    {
        loaderScheduled = true;
        WINDOWMANAGER.switchTo(std::make_unique<dskGameLoader>(std::move(game)));
    }
    bool loaderScheduled = false;
};

std::vector<bfs::path> getReplays()
{
    return listDir(RTTRCONFIG.expandPath(s25::folders::replays), "rpl");
}

/// s25coop (ROADMAP B11b): the Warpzone replays recorded beside them
std::vector<bfs::path> GetWzReplays()
{
    return listDir(RTTRCONFIG.expandPath(s25::folders::replays), std::string(warpzone::replays::fileExtension).substr(1));
}

/// Table rows of the account's replays that are not here: "wzcloud:<id>" in the path column
constexpr const char* cloudPrefix = "wzcloud:";

bool IsWzReplay(const bfs::path& path)
{
    return path.extension() == warpzone::replays::fileExtension;
}

/// Header and length of a Warpzone replay
struct WzReplayRow
{
    /// false: this build cannot open it at all (no libwarpzone, a newer file format): not shown, never deleted
    bool readable = false;
    /// nullopt: opened, but not a replay of this game (invalid)
    std::optional<warpzone::replays::HeaderInfo> header;
    uint64_t endTick = 0;
};
WzReplayRow ReadWzReplay(const bfs::path& path)
{
    WzReplayRow row;
    auto player = warpzone::replays::Player::open(path, {});
    if(!player)
        return row;
    row.readable = true;
    row.header = warpzone::replays::ParseHeader(player->Header());
    row.endTick = player->GetInfo().endTick;
    return row;
}
} // namespace

iwPlayReplay::iwPlayReplay()
    : IngameWindow(CGI_PLAYREPLAY, IngameWindow::posLastOrCenter, Extent(600, 330), _("Play Replay"),
                   LOADER.getImageN("resource", 41))
{
    using SRT = ctrlTable::SortType;
    addTable(0, DrawPoint(20, 30), Extent(560, 220), TextureColor::Green2, NormalFont,
             ctrlTable::Columns{{("Filename"), 300, SRT::String},
                                {_("Stocktaking date"), 220, SRT::Date},
                                {_("Player"), 360, SRT::String},
                                {_("Length"), 120, SRT::Time},
                                {}});

    addTextButton(2, DrawPoint(20, 260), Extent(100, 22), TextureColor::Red1, _("Clear"), NormalFont);
    addTextButton(5, DrawPoint(130, 260), Extent(160, 22), TextureColor::Red1, "Delete Invalid", NormalFont,
                  _("Removes all replays that cannot be loaded with the current game version"));
    addTextButton(3, DrawPoint(20, 290), Extent(160, 22), TextureColor::Red1, _("Delete selected"), NormalFont);
    addTextButton(4, DrawPoint(190, 290), Extent(190, 22), TextureColor::Red1, _("Back"), NormalFont);
    addTextButton(1, DrawPoint(390, 290), Extent(190, 22), TextureColor::Green2, _("Start"), NormalFont);

    populateTable();

    // Nach Zeit Sortieren
    getCtrl<ctrlTable>(0)->sortRows(1, TableSortDir::Descending);

    listStarted_ = warpzone::accounts::StartReplayList();
}

void iwPlayReplay::msgPaintBefore()
{
    IngameWindow::msgPaintBefore();
    if(!listStarted_ && !listDone_ && warpzone::accounts::Active() && !warpzone::accounts::SaveAccount().empty())
        listStarted_ = warpzone::accounts::StartReplayList(); // refused before: once more
    if(listStarted_ && !listDone_)
    {
        if(auto result = warpzone::accounts::TakeResult(warpzone::accounts::Job::ReplayList))
        {
            // A list of another account (asked for before a seat-1 switch) is not this window's
            if(result->accountId == warpzone::accounts::SaveAccount())
            {
                listDone_ = true;
                if(result->ok)
                {
                    cloudReplays_ = warpzone::accounts::ParseCloudReplays(result->name);
                    populateTable();
                } else
                    LOG.write("Warpzone replays: the account's list is not available: %1%\n") % result->error;
            }
        }
    }
    if(!downloading_.empty())
    {
        auto result = warpzone::accounts::TakeResult(warpzone::accounts::Job::ReplayDownload);
        // One of a closed window still running when this one asked: not ours, ours comes after it
        if(result && result->name == downloading_)
        {
            const std::string id = std::exchange(downloading_, std::string());
            getCtrl<ctrlTextButton>(1)->setText(_("Start"));
            if(result->ok)
            {
                populateTable();
                StartReplayFile(result->accountId);
            } else
            {
                LOG.write("Warpzone replays: download of %1% failed: %2%\n") % id % result->error;
                WINDOWMANAGER.show(std::make_unique<iwMsgbox>(_("Error while playing replay!"),
                                                              _("The replay could not be downloaded."), this,
                                                              MsgboxButton::Ok, MsgboxIcon::ExclamationRed));
            }
        }
    }
}

void iwPlayReplay::populateTable()
{
    static bool loadedOnce = false;

    auto* table = getCtrl<ctrlTable>(0);
    int sortCol = table->getSortColumn();
    if(sortCol == -1)
        sortCol = 0;
    const auto sortDir = table->getSortDirection();
    table->deleteAllItems();

    unsigned numInvalid = 0;

    const std::vector<bfs::path> replays = getReplays();
    for(const auto& path : replays)
    {
        Replay replay;

        // Datei laden
        if(!replay.loadHeader(path))
        {
            // Show errors only first time this is loaded
            if(!loadedOnce)
            {
                LOG.write(_("Invalid Replay %1%! Reason: %2%\n")) % path
                  % (replay.getLastErrorMsg().empty() ? _("Unknown") : replay.getLastErrorMsg());
            }
            numInvalid++;
            continue;
        }

        // Zeitstamp benutzen
        std::string dateStr = s25util::Time::formatTime("%d.%m.%Y - %H:%i", replay.getSaveTime());

        // Spielernamen auslesen
        std::string tmpPlayers;
        for(const std::string& playerName : replay.getPlayerNames())
        {
            if(!tmpPlayers.empty())
                tmpPlayers += ", ";

            tmpPlayers += playerName;
        }

        // Dateiname noch rausextrahieren aus dem Pfad
        if(!path.has_filename())
            continue;
        std::string fileName = path.filename().string();
        std::string length = GAMECLIENT.formatGFTime(replay.getLastGF());

        // Und das Zeug zur Tabelle hinzufügen
        table->addRow({fileName, dateStr, tmpPlayers, length, path.string()});
    }

    std::optional<warpzone::accounts::ReplayIndex> index; // read once, when needed
    for(const auto& path : GetWzReplays())
    {
        const auto wz = ReadWzReplay(path);
        if(!wz.readable)
            continue;
        if(!wz.header)
        {
            if(!loadedOnce)
                LOG.write(_("Invalid Replay %1%! Reason: %2%\n")) % path % _("Unknown");
            numInvalid++;
            continue;
        }
        std::string players;
        for(const auto& name : wz.header->names)
            players += (players.empty() ? "" : ", ") + name.second;
        // A downloaded replay has no names in it (the server keeps them): the account's list has them
        if(players.empty() && !cloudReplays_.empty())
        {
            if(!index)
                index = warpzone::accounts::ReadReplayIndex(path.parent_path());
            const auto entry = index->find(path.filename().string());
            if(entry != index->end() && !entry->second.id.empty())
            {
                for(const auto& replay : cloudReplays_)
                    if(replay.id == entry->second.id)
                        players = replay.players;
            }
        }
        const std::string dateStr = s25util::Time::formatTime("%d.%m.%Y - %H:%i", wz.header->started);
        const unsigned lastGF = wz.endTick ? static_cast<unsigned>(wz.endTick - 1) : 0u;
        table->addRow({path.filename().string(), dateStr, players, GAMECLIENT.formatGFTime(lastGF), path.string()});
    }

    // s25coop (B11c): the account's replays that are not here (an uploaded file that was deleted here shows again)
    if(!cloudReplays_.empty())
    {
        const bfs::path folder = RTTRCONFIG.expandPath(s25::folders::replays);
        std::set<std::string> here;
        for(const auto& [name, entry] : warpzone::accounts::ReadReplayIndex(folder))
        {
            boost::system::error_code ec;
            if(!entry.id.empty() && bfs::exists(folder / name, ec))
                here.insert(entry.id);
        }
        for(const auto& replay : cloudReplays_)
        {
            if(here.count(replay.id))
                continue;
            const std::string dateStr = s25util::Time::formatTime("%d.%m.%Y - %H:%i", replay.created);
            const unsigned lastGF = replay.durationTicks ? static_cast<unsigned>(replay.durationTicks - 1) : 0u;
            table->addRow({_("(account)"), dateStr, replay.players, GAMECLIENT.formatGFTime(lastGF),
                           cloudPrefix + replay.id});
        }
    }

    // Erst einmal nach Dateiname sortieren
    table->sortRows(sortCol, sortDir);

    auto* btDelInvalid = getCtrl<ctrlTextButton>(5);
    if(numInvalid == 0)
        btDelInvalid->setVisible(false);
    else
    {
        btDelInvalid->setVisible(true);
        btDelInvalid->setText((boost::format(_("Delete Invalid (%u)")) % numInvalid).str());
    }
    loadedOnce = true;
}

void iwPlayReplay::msgButtonClick(const unsigned ctrl_id)
{
    switch(ctrl_id)
    {
        default: break;
        case 1: startReplay(); break;
        case 2:
            WINDOWMANAGER.show(std::make_unique<iwMsgbox>(_("Clear"), _("Are you sure to remove all replays?"), this,
                                                          MsgboxButton::YesNo, MsgboxIcon::QuestionRed, 1));
            break;
        case 3:
        {
            auto* table = getCtrl<ctrlTable>(0);
            if(table->getSelection())
                WINDOWMANAGER.show(std::make_unique<iwMsgbox>(_("Delete selected"),
                                                              _("Are you sure you want to remove the selected replay?"),
                                                              this, MsgboxButton::YesNo, MsgboxIcon::QuestionRed, 2));
            break;
        }
        case 4: close(); break;
        case 5:
            WINDOWMANAGER.show(std::make_unique<iwMsgbox>(_("Clear"), _("Are you sure to remove all invalid replays?"),
                                                          this, MsgboxButton::YesNo, MsgboxIcon::QuestionRed, 3));
            break;
    }
}

void iwPlayReplay::msgTableChooseItem(const unsigned /*ctrl_id*/, const unsigned /*selection*/)
{
    startReplay();
}

/// Startet das Replay (aktuell ausgewählter Eintrag)
void iwPlayReplay::startReplay()
{
    // Mond malen
    LOADER.getImageN("resource", 33)->drawFull(VIDEODRIVER.getMousePos() - DrawPoint(0, 40));
    VIDEODRIVER.swapBuffers();

    auto* table = getCtrl<ctrlTable>(0);
    if(!table->getSelection() || !downloading_.empty())
        return;
    const std::string path = table->getItemText(*table->getSelection(), 4);
    if(path.rfind(cloudPrefix, 0) == 0)
    {
        // s25coop (B11c): fetched into REPLAYS first, then played like the others
        const std::string id = path.substr(std::string(cloudPrefix).size());
        if(warpzone::accounts::StartReplayDownload(id))
        {
            downloading_ = id;
            getCtrl<ctrlTextButton>(1)->setText(_("Downloading..."));
        } else
            WINDOWMANAGER.show(std::make_unique<iwMsgbox>(_("Error while playing replay!"),
                                                          _("The replay could not be downloaded."), this,
                                                          MsgboxButton::Ok, MsgboxIcon::ExclamationRed));
        return;
    }
    StartReplayFile(path);
}

void iwPlayReplay::StartReplayFile(const std::string& pathStr)
{
    SwitchOnStart switchOnStart;
    const bfs::path path = pathStr;
    if(IsWzReplay(path))
    {
        // A start that failed after the loader was scheduled must not leave it pending: go to the menu instead
        if(!GAMECLIENT.StartWzReplay(path))
        {
            auto box = std::make_unique<iwMsgbox>(_("Error while playing replay!"), GAMECLIENT.GetWzReplayError(),
                                                  nullptr, MsgboxButton::Ok, MsgboxIcon::ExclamationRed);
            if(switchOnStart.loaderScheduled)
            {
                WINDOWMANAGER.switchTo(frontend::MainMenu());
                WINDOWMANAGER.showAfterSwitch(std::move(box));
            } else
                WINDOWMANAGER.show(std::move(box));
        }
    } else if(!GAMECLIENT.startReplay(path))
        WINDOWMANAGER.show(std::make_unique<iwMsgbox>(_("Error while playing replay!"), _("Invalid Replay!"), this,
                                                      MsgboxButton::Ok, MsgboxIcon::ExclamationRed));
}

void iwPlayReplay::msgMsgBoxResult(const unsigned msgbox_id, const MsgboxResult mbr)
{
    // Sollen alle Replays gelöscht werden?
    if(msgbox_id == 1 && mbr == MsgboxResult::Yes)
    {
        std::vector<bfs::path> replays = getReplays();
        const std::vector<bfs::path> wzReplays = GetWzReplays();
        replays.insert(replays.end(), wzReplays.begin(), wzReplays.end());
        for(const auto& replay : replays)
        {
            boost::system::error_code ec;
            bfs::remove(replay, ec);
        }

        // Tabelle leeren
        getCtrl<ctrlTable>(0)->deleteAllItems();
    } else if(msgbox_id == 3 && mbr == MsgboxResult::Yes)
    {
        const std::vector<bfs::path> replays = getReplays();
        for(const auto& it : replays)
        {
            Replay replay;
            if(!replay.loadHeader(it))
            {
                replay.close();
                boost::system::error_code ec;
                bfs::remove(it, ec);
            }
        }
        for(const auto& it : GetWzReplays())
        {
            const auto wz = ReadWzReplay(it);
            if(wz.readable && !wz.header)
            {
                boost::system::error_code ec;
                bfs::remove(it, ec);
            }
        }

        populateTable();
    } else if(msgbox_id == 2 && mbr == MsgboxResult::Yes)
    {
        auto* table = getCtrl<ctrlTable>(0);
        if(table->getSelection() && table->getItemText(*table->getSelection(), 4).rfind(cloudPrefix, 0) != 0)
        {
            boost::system::error_code ec;
            bfs::remove(table->getItemText(*table->getSelection(), 4), ec);
            populateTable();
        }
    }
}
