// Copyright (C) 2026 s25coop contributors
//
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "Desktop.h"
#include "network/ClientInterface.h"
#include <boost/filesystem/path.hpp>

/// s25coop (ROADMAP B11b): starts a Warpzone replay once the desktop before it is gone. Seeking back in a Warpzone
/// replay starts it over (its only keyframe is the start), and the running game's world must be gone before the
/// new one is made: there is one world at a time. Switches to the loader, or back to Home with the reason.
class dskWzReplayStart : public Desktop, public ClientInterface
{
public:
    dskWzReplayStart(boost::filesystem::path file, unsigned seekGF);
    ~dskWzReplayStart() override;

    void setActive(bool activate) override;
    void CI_GameLoading(std::shared_ptr<Game> game) override;

    /// Stops the replay being played and plays it again up to seekGF (GAMECLIENT must play a Warpzone replay)
    static void Restart(unsigned seekGF);

private:
    void msgTimer(unsigned ctrl_id) override;

    const boost::filesystem::path file_;
    const unsigned seekGF_;
    bool started_ = false;
};
