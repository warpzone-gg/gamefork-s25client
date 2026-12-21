// Copyright (C) 2026 s25coop contributors
//
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "dskFrontEndPage.h"
#include "network/ClientInterface.h"
#include <chrono>

/// s25coop (ROADMAP B11e2): watch a Warpzone room's running game as a spectator. The page joins the room as a
/// spectator and feeds the host's (delayed) stream to GAMECLIENT until its first keyframe sets the game up; then the
/// loader follows and the game is shown like a replay. Back leaves the room.
class dskFrontEndWatch final : public dskFrontEndPage, public ClientInterface
{
public:
    explicit dskFrontEndWatch(std::string room);
    ~dskFrontEndWatch() override;
    bool goBack() override;
    void setActive(bool activate) override;
    void CI_GameLoading(std::shared_ptr<Game> game) override;

    enum ControlIds
    {
        ID_Status = ID_FIRST_FREE,
        ID_Timer
    };

private:
    void OnLayout() override;
    void msgTimer(unsigned id) override;
    void Fail(const std::string& reason);

    std::string room_;
    bool started_ = false;
    bool loading_ = false;
    bool failed_ = false;
    std::chrono::steady_clock::time_point since_ = std::chrono::steady_clock::now();
};
