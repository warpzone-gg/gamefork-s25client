// Copyright (C) 2026 s25coop contributors
//
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "IngameWindow.h"
#include "driver/PadEvent.h"
#include "warpzone/Warp.h"
#include <memory>
#include <mutex>
#include <string>
#include <vector>

/// The warp menu (ROADMAP item 10, B6; the platform's docs/warpzone-game.md section 8, kit warp.rs): START or ESC
/// in a game that warp mode started. The same layout and keys as in every Warpzone game, drawn in this game's
/// style over the dimmed game: the mode summary on top, a tile per seat (players, computer players, free seats),
/// then the actions, each with its controller glyph and key:
///   Resume (A / Esc), Change mode (Y / M), Switch game (X / G), Players (RB / P), Quit to menu (hold B / Q, 0.8 s).
/// Switching, changing and quitting save first, so warp continues exactly here next time.
class iwWarpMenu : public IngameWindow
{
public:
    struct SeatTile
    {
        std::string name;
        unsigned color = 0;
        /// "keyboard and mouse", "controller 2", "Computer (easy)", "Free", ...
        std::string control;
    };
    enum class Action
    {
        Resume,
        ChangeMode,
        SwitchGame,
        Players,
        QuitToMenu
    };
    /// How long "Quit to menu" must be held.
    static constexpr unsigned holdMs = 800;

    /// remoteSeats: players on other computers share this game (leaving for the menus would leave them behind).
    iwWarpMenu(const std::string& summary, const std::vector<SeatTile>& seats, bool remoteSeats = false);

    void msgButtonClick(unsigned ctrl_id) override;
    void msgPaintBefore() override;
    void msgPaintAfter() override;
    bool msgKeyDown(const KeyEvent& ke) override;
    /// A controller button of local player `slot` while the menu is open (dskGameInterface routes them all here).
    /// Once the game list is shown, the D-pad picks a game and A switches to it.
    void OnPadButton(unsigned slot, PadButton button, bool down);

    /// Held "Quit to menu": 0..1, or a negative value while nothing is held (tests, the ring).
    float HoldProgress() const;
    /// Time passes (also called by msgPaintBefore with the driver's clock).
    void Tick(unsigned long now);

    enum
    {
        ID_Summary,
        ID_Resume,
        ID_Mode,
        ID_Switch,
        ID_Players,
        ID_Quit,
        ID_Status,
        ID_Tile,               // + seat index
        ID_Game = ID_Tile + 32 // + game index
    };

private:
    void Perform(Action action);
    void OpenSwitch();
    /// Save where we are ("<map> (Warp).sav"), so warp resumes here; empty = could not.
    std::string SaveHere();
    /// Leave for the menus (Change mode, Players), saving first.
    void LeaveFor(Action action);
    std::string Label(const char* action, const std::string& fallback) const;
    void StartHold(char32_t key, unsigned slot = 0);
    void CancelHold();

    std::vector<warpzone::warp::MenuBinding> bindings_;
    struct Scan
    {
        std::mutex mutex;
        bool done = false;
        std::vector<warpzone::warp::SwitchTarget> games;
    };
    std::shared_ptr<Scan> scan_;
    std::vector<warpzone::warp::SwitchTarget> games_;
    std::vector<unsigned> seatColors_;
    unsigned tilesY_ = 0;
    unsigned buttonsY_ = 0;
    unsigned gamesY_ = 0;
    /// The hold of "Quit to menu": by key (holdKey_ != 0) or by a pad's B (holdPad_).
    bool holding_ = false;
    char32_t holdKey_ = 0;
    bool holdPad_ = false;
    unsigned holdSlot_ = 0;
    /// The game the D-pad points at in the switch list, -1 = none.
    int selectedGame_ = -1;
    unsigned long holdStart_ = 0;
    unsigned long now_ = 0;
    bool left_ = false;
};
