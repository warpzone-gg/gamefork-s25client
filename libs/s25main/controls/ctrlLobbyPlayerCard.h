// Copyright (C) 2026 s25coop contributors
//
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "controls/ctrlTextButton.h"
#include "input/LobbyPlayerCardModel.h"
#include <functional>

/// A local seat editor or a read-only roster card. The lobby owns network acceptance.
class ctrlLobbyPlayerCard final : public ctrlTextButton
{
public:
    ctrlLobbyPlayerCard(Window* parent, unsigned id, DrawPoint pos, const Extent& size, const glFont* font,
                        LobbyPlayerCardModel model, bool readOnly = false);
    LobbyPlayerCardModel& GetModel() { return model_; }
    const LobbyPlayerCardModel& GetModel() const { return model_; }
    void SetJoined(bool joined) { joined_ = joined; }
    bool IsJoined() const { return joined_; }
    void SetCursorColor(std::optional<unsigned> color) { cursorColor_ = color; }
    std::optional<unsigned> GetCursorColor() const { return cursorColor_; }
    bool IsReadOnly() const { return readOnly_; }
    /// A read-only card that can still be chosen (A or a click), e.g. for the host to remove that player.
    void SetActivatable(bool activatable) { activatable_ = activatable; }
    bool CanActivate() const override { return (!readOnly_ || activatable_) && ctrlTextButton::CanActivate(); }
    bool msgLeftDown(const MouseCoords& mc) override;
    bool msgLeftUp(const MouseCoords& mc) override;
    /// A right click selects the row under the mouse and calls this (the owner steps that row backwards).
    void SetOnRightClick(std::function<void()> onRightClick) { onRightClick_ = std::move(onRightClick); }
    bool msgRightUp(const MouseCoords& mc) override;
    // Cards use explicit D-pad row input. Analog travel must not escape into another owner's controls.
    bool CanStepValue(const Position& dir) const override { return !readOnly_ && dir != Position(0, 0); }

protected:
    void drawContent() const override;

private:
    /// Rows drawn: four, five with the Profile row.
    unsigned NumRows() const;
    /// Select the row under the mouse (a joined editable card only).
    bool SelectRowAt(const MouseCoords& mc);

    LobbyPlayerCardModel model_;
    bool joined_ = false;
    bool readOnly_;
    bool activatable_ = false;
    std::optional<unsigned> cursorColor_;
    std::function<void()> onRightClick_;
};
