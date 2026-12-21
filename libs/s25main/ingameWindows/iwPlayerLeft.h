// Copyright (C) 2026 s25coop contributors
//
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "IngameWindow.h"
#include <functional>

/// A remote player's connection is gone in the middle of an online game (ROADMAP item 10, B7 "resilient"). The
/// host's game pauses and the host chooses: the tribe idles, or the computer plays it. Several players leaving
/// are listed together; the choice is for all of them.
class iwPlayerLeft : public IngameWindow
{
public:
    iwPlayerLeft(const std::string& playerNames, std::function<void()> onIdle, std::function<void()> onAI);
    ~iwPlayerLeft() override;
    /// The open one, if any.
    static iwPlayerLeft* Current();
    void SetNames(const std::string& playerNames);
    void msgButtonClick(unsigned ctrl_id) override;

private:
    std::function<void()> onIdle_;
    std::function<void()> onAI_;
};
