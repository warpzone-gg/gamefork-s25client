// Copyright (C) 2026 s25coop contributors
//
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "dskFrontEndPage.h"
#include "warpzone/WarpzoneBridge.h"
#include "liblobby/LobbyInterface.h"
#include "liblobby/LobbyServerInfo.h"
#include <optional>

/// Internet login, server selection and public chat share one page; credentials never enter its trail.
class dskFrontEndInternet final : public dskFrontEndPage, public LobbyInterface
{
public:
    dskFrontEndInternet();
    ~dskFrontEndInternet() override;
    Window* GetPadEntryCtrl(unsigned slot) override;
    /// The Warpzone room id of the selected row, empty for a lobby game or no selection.
    std::string GetSelectedRoom() const { return selected_.rfind("wz:", 0) == 0 ? selected_.substr(3) : ""; }
    enum ControlIds
    {
        ID_User = ID_FIRST_FREE,
        ID_Password,
        ID_SavePassword,
        ID_Ipv6,
        ID_Login,
        ID_Register,
        ID_Servers,
        ID_Join,
        ID_Refresh,
        ID_Host,
        ID_Logout,
        ID_Chat,
        ID_Message,
        ID_Send,
        ID_Status,
        ID_Timer,
        ID_UserLabel,
        ID_PasswordLabel,
        /// Warpzone rooms (W3): a room code and its join button, below the table.
        ID_WzCode,
        ID_WzJoinCode,
        ID_WzTimer,
        /// B11e2: watch the selected Warpzone room's game (rooms whose host allows it)
        ID_WzWatch
    };
    void LC_LoggedIn(const std::string& email) override;
    void LC_Status_Waiting() override;
    void LC_Status_Error(const std::string& error) override;
    void LC_Status_ConnectionLost() override;
    void LC_Status_IncompleteMessage() override;
    void LC_ServerList(const LobbyServerList& servers) override;
    void LC_Chat(const std::string& player, const std::string& text) override;

private:
    void OnChoose(unsigned id) override;
    void OnLayout() override;
    void msgEditChange(unsigned id) override;
    void msgEditEnter(unsigned id) override;
    void msgTimer(unsigned id) override;
    void msgTableSelectItem(unsigned id, const std::optional<unsigned>& selection) override;
    void msgTableChooseItem(unsigned id, unsigned selection) override;
    void UpdateMode();
    /// Lobby games and Warpzone rooms in one table, each row labelled by where it comes from.
    void RebuildTable();
    bool WarpzoneShown() const;
    void JoinWarpzone(const std::string& target, bool byCode);
    void UpdateJoin();
    /// The selected row's Warpzone room, if it is one that is listed
    const warpzone::Room* SelectedRoom() const;
    void setStatus(const std::string& text);
    void login();
    void Join();
    bool loggedIn_ = false;
    bool waiting_ = false;
    bool layoutUnavailable_ = false;
    std::vector<std::string> endpoints_;
    std::string selected_;
    std::string status_;
    std::string savedPasswordHash_;
    std::vector<LobbyServerInfo> lobbyServers_;
    std::vector<warpzone::Room> wzRooms_;
    bool wzAvailable_ = false;
};
