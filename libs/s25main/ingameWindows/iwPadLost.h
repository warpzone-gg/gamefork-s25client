// Copyright (C) 2026 s25coop contributors
//
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "IngameWindow.h"
#include <functional>

/// A player's controller is gone in the middle of a game (ROADMAP item 10, B7 "resilient"). The host's game
/// pauses; plugging it in again or pressing a button on any free controller gives that player their view back
/// and the game continues. "Continue without it" goes on at once (the view stays, the tribe plays on); "The
/// computer plays for them" (only when the lost players have a tribe of their own) lets the AI play that tribe
/// until a controller is back on the seat.
class iwPadLost : public IngameWindow
{
public:
    /// playerNames: everyone waiting; host: this machine pauses the game (else only the notice).
    /// onAI: hand the lost players' tribes to the computer; the button only shows while SetNames says it may.
    iwPadLost(const std::string& playerNames, bool host, std::function<void()> onContinue,
              std::function<void()> onAI = {});
    ~iwPadLost() override;
    /// The open one, if any (closed when the controller is back).
    static iwPadLost* Current();
    /// Another player is waiting too (or one less).
    void SetNames(const std::string& playerNames, bool aiPossible = false);
    void msgButtonClick(unsigned ctrl_id) override;

private:
    std::function<void()> onContinue_;
    std::function<void()> onAI_;
    bool host_;
};
