// Copyright (C) 2026 s25coop contributors
//
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "dskFrontEndPage.h"
#include "gameTypes/ServerType.h"

/// The join form and live handshake share the full-screen frame; retries retain private inputs.
class dskFrontEndConnect : public dskFrontEndPage
{
public:
    struct JoinState
    {
        JoinState();
        std::string host;
        std::string port;
        bool ipv6;
        bool coop = false;
        ServerType serverType = ServerType::Direct;
        /// Join a Warpzone room (id, "id#secret" or with warpzoneByCode its code) instead of an address:
        /// the page waits for the room and then connects to the bridge's local port.
        std::string warpzone;
        bool warpzoneByCode = false;
        /// The room's code, sent along with its id (an unlisted room needs it).
        std::string warpzoneCode;
    };
    explicit dskFrontEndConnect(std::shared_ptr<JoinState> state = std::make_shared<JoinState>());
    Window* GetPadEntryCtrl(unsigned slot) override;
    bool goBack() override;
    enum ControlIds
    {
        ID_Host = ID_FIRST_FREE,
        ID_Port,
        ID_Password,
        ID_Ipv6,
        ID_Coop,
        ID_Connect,
        ID_Status,
        ID_Connection,
        ID_WzTimer,
        ID_LabelStart = 100
    };

private:
    void OnChoose(unsigned id) override;
    void OnLayout() override;
    void msgEditChange(unsigned id) override;
    void msgEditEnter(unsigned id) override;
    void msgCheckboxChange(unsigned id, bool checked) override;
    void msgTimer(unsigned id) override;
    void setStatus(const std::string& text, unsigned color);
    /// Warpzone: the room is joined (or failed); connect RTTR's client to the bridge once.
    void PollWarpzone();
    bool wzConnected_ = false;
    unsigned wzRevision_ = ~0u;
    std::shared_ptr<JoinState> state_;
};
