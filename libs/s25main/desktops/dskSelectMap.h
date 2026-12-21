// Copyright (C) 2005 - 2021 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "Desktop.h"
#include "mapGenerator/MapSettings.h"
#include "network/CreateServerInfo.h"
#include "liblobby/LobbyInterface.h"
#include <boost/filesystem/path.hpp>
#include <boost/signals2/connection.hpp>
#include <set>
#include <string>
#include <vector>

namespace boost {
class thread;
}

namespace frontend {
struct MapCatalog;
}

class dskSelectMap final : public Desktop, public LobbyInterface
{
public:
    dskSelectMap(CreateServerInfo csi);
    ~dskSelectMap() override;

    /// Die Kartenauswahl erbt NICHT von dskMenuBase, liegt aber mitten auf dem Weg zur
    /// Splitscreenpartie. Ihre Tabelle ist eine Fokusstation (ctrlTable::CanFocus), deren
    /// Hoch/Runter das Control selbst als Wertaenderung verbraucht.
    bool WantsPadInput() const override { return true; }
    bool Msg_PadCommand(unsigned slot, PadButton button) override;

private:
    void drawImpl() override;

    void fillTable(const frontend::MapCatalog& catalog);

    void msgOptionGroupChange(unsigned ctrl_id, unsigned selection) override;
    void msgButtonClick(unsigned ctrl_id) override;
    void msgMsgBoxResult(unsigned msgbox_id, MsgboxResult mbr) override;
    void msgTableSelectItem(unsigned ctrl_id, const std::optional<unsigned>& selection) override;
    void msgTableChooseItem(unsigned ctrl_id, unsigned selection) override;

    void LC_Status_Error(const std::string& error) override;

    /**
     * Starts a new game with the currently selected map.
     */
    void startServer();

    /**
     * Go back to the previous menu.
     */
    void goBack() const;

    /**
     * Generates a new random map and selects the new map in the table (UI).
     */
    void createRandomMap();

    void onMapCreated(const boost::filesystem::path& mapPath);

    CreateServerInfo csi;
    rttr::mapGenerator::MapSettings rndMapSettings;
    boost::thread* mapGenThread;
    boost::filesystem::path newRandMapPath;
    std::string randMapGenError;
    IngameWindow* waitWnd;
    /// Mapping of s2 ids to landscape names
    std::map<uint8_t, std::string> landscapeNames;
    /// Maps that we already know are broken
    std::set<boost::filesystem::path> brokenMapPaths;
    boost::signals2::scoped_connection onErrorConnection_;
};
