// Copyright (C) 2026 s25coop contributors
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "iwWarpMenu.h"
#include "GameManager.h"
#include "GlobalVars.h"
#include "Loader.h"
#include "RttrConfig.h"
#include "WindowManager.h"
#include "controls/ctrlButton.h"
#include "controls/ctrlText.h"
#include "desktops/dskHome.h"
#include "driver/KeyEvent.h"
#include "drivers/VideoDriverWrapper.h"
#include "files.h"
#include "frontend/MenuRoutes.h"
#include "helpers/format.hpp"
#include "input/KeyGlyph.h"
#include "network/GameClient.h"
#include "ogl/FontStyle.h"
#include "ogl/glArchivItem_Bitmap.h"
#include "ogl/glFont.h"
#include "warpzone/Accounts.h"
#include "warpzone/WarpSwitch.h"
#include "gameData/const_gui_ids.h"
#include "s25util/Log.h"
#include "s25util/colors.h"
#include <boost/filesystem.hpp>
#include <cmath>
#include <thread>

namespace {
constexpr unsigned width = 460;
constexpr unsigned margin = 20;
constexpr unsigned lineHeight = 18;
constexpr unsigned tileHeight = 20;
constexpr unsigned buttonHeight = 26;
constexpr unsigned buttonStep = buttonHeight + 6;
constexpr unsigned buttonWidth = 270;
constexpr unsigned capsX = margin + buttonWidth + 14;
constexpr unsigned numActions = 5;
constexpr unsigned maxTiles = 16;

struct ActionCaps
{
    PadButton button;
    const char* key;
    bool hold;
};
/// Row i = iwWarpMenu::ID_Resume + i: the kit's bindings (crates/kit/src/warp.rs), the same in every game.
constexpr ActionCaps caps[numActions] = {{PadButton::A, "Esc", false},
                                         {PadButton::Y, "M", false},
                                         {PadButton::X, "G", false},
                                         {PadButton::RightShoulder, "P", false},
                                         {PadButton::B, "Q", true}};

char32_t lower(char32_t c)
{
    return (c >= 'A' && c <= 'Z') ? c - 'A' + 'a' : c;
}
} // namespace

iwWarpMenu::iwWarpMenu(const std::string& summary, const std::vector<SeatTile>& seats, const bool remoteSeats)
    : IngameWindow(CGI_WARPMENU, IngameWindow::posCenter, Extent(width, 120), _("Warp"),
                   LOADER.getImageN("resource", 41)),
      bindings_(warpzone::warp::MenuBindings())
{
    // Opening and leaving the game concern the screen, not one seat.
    setOwner(SHARED_WINDOW_OWNER);
    now_ = VIDEODRIVER.getTickCount();
    unsigned y = 30;
    addText(ID_Summary, DrawPoint(width / 2, y), summary, COLOR_YELLOW, FontStyle::CENTER, NormalFont);
    y += lineHeight + 8;
    tilesY_ = y;
    for(unsigned i = 0; i < seats.size() && i < maxTiles; ++i)
    {
        // A colour square, the name, and on the right what controls the seat.
        seatColors_.push_back(seats[i].color);
        addText(ID_Tile + 2 * i, DrawPoint(margin + 20, y + 2), seats[i].name, COLOR_WHITE, FontStyle{}, NormalFont);
        addText(ID_Tile + 2 * i + 1, DrawPoint(width - margin, y + 2), seats[i].control, COLOR_ORANGE, FontStyle::RIGHT,
                NormalFont);
        y += tileHeight;
    }
    y += 12;
    buttonsY_ = y;
    const Extent size(buttonWidth, buttonHeight);
    const bool online = warpzone::switching::Online() || remoteSeats;
    // Online only the host switches; the guests follow it.
    const bool guest = online && warpzone::switching::IsGuest();
    const std::string onlineOnly = _("Not in an online match: everybody would be left behind.");
    addTextButton(ID_Resume, DrawPoint(margin, y), size, TextureColor::Green2, Label("resume", _("Resume")),
                  NormalFont);
    addTextButton(ID_Mode, DrawPoint(margin, y + buttonStep), size, TextureColor::Grey, Label("mode", _("Change mode")),
                  NormalFont, online ? onlineOnly : std::string(_("Choose another campaign, map or settings.")))
      ->setEnabled(!online);
    addTextButton(ID_Switch, DrawPoint(margin, y + 2 * buttonStep), size, TextureColor::Grey,
                  Label("switch", _("Switch game")), NormalFont,
                  guest ? _("The host switches games; you follow.") : std::string())
      ->setEnabled(warpzone::accounts::Active() && !guest && !warpzone::switching::Busy());
    addTextButton(ID_Players, DrawPoint(margin, y + 3 * buttonStep), size, TextureColor::Grey,
                  Label("players", _("Players")), NormalFont,
                  online ? onlineOnly : std::string(_("Players join or leave, then the game continues.")))
      ->setEnabled(!online);
    addTextButton(ID_Quit, DrawPoint(margin, y + 4 * buttonStep), size, TextureColor::Red1,
                  Label("quit", _("Quit to menu")), NormalFont, _("Hold to quit to the menu."));
    addText(ID_Status, DrawPoint(width / 2, y + numActions * buttonStep + 4), "", COLOR_YELLOW, FontStyle::CENTER,
            NormalFont);
    gamesY_ = y + numActions * buttonStep + 24;
    resize(Extent(width, y + numActions * buttonStep + 40));
}

std::string iwWarpMenu::Label(const char* action, const std::string& fallback) const
{
    // The platform's words in the player's language; the keys are drawn next to the button.
    for(const auto& b : bindings_)
    {
        if(b.action == action && !b.label.empty())
            return b.label;
    }
    return fallback;
}

std::string iwWarpMenu::SaveHere()
{
    namespace bfs = boost::filesystem;
    if(GAMECLIENT.getState() != ClientState::Game)
        return {};
    std::string title = warpzone::accounts::SafeSaveTitle(GAMECLIENT.getMapTitle() + " (Warp)");
    if(title.empty())
        title = "Warp";
    const bfs::path path = RTTRCONFIG.expandPath(s25::folders::save) / (title + ".sav");
    return GAMECLIENT.saveToFile(path) ? path.string() : std::string();
}

void iwWarpMenu::OpenSwitch()
{
    if(scan_ || !games_.empty() || !getCtrl<ctrlButton>(ID_Switch)->getEnabled())
        return;
    getCtrl<ctrlText>(ID_Status)->setText(_("Looking for games everyone here can play..."));
    // The scan looks for game data on disk (the library says: off the frame loop). Detached, so closing the
    // menu meanwhile never waits for it; the result is simply dropped then.
    scan_ = std::make_shared<Scan>();
    std::thread([scan = scan_,
                 remote = warpzone::switching::Online() ? warpzone::switching::RemotePlayable() : std::string()] {
        auto games = warpzone::warp::SwitchableGames(remote);
        std::lock_guard<std::mutex> lock(scan->mutex);
        scan->games = std::move(games);
        scan->done = true;
    }).detach();
}

void iwWarpMenu::LeaveFor(const Action action)
{
    const bool campaign = GAMECLIENT.IsHostingCampaign();
    const std::string save = SaveHere();
    if(save.empty())
    {
        getCtrl<ctrlText>(ID_Status)->setText(_("Could not save the game, so it was not left."));
        return;
    }
    left_ = true;
    // The new menus: only their Home knows the way on (warp starts there anyway; a debug start may not).
    frontend::SetMenuStyle(frontend::MenuStyle::FrontEnd);
    dskHome::OpenOnArrival(action == Action::Players ? dskHome::Arrival::Players : dskHome::Arrival::ChangeMode,
                           campaign, save);
    GAMEMANAGER.showMenu();
}

void iwWarpMenu::Perform(const Action action)
{
    if(left_)
        return;
    const auto enabled = [this](unsigned id) { return getCtrl<ctrlButton>(id)->getEnabled(); };
    switch(action)
    {
        case Action::Resume: close(); return;
        case Action::ChangeMode:
            if(enabled(ID_Mode))
                LeaveFor(action);
            return;
        case Action::SwitchGame: OpenSwitch(); return;
        case Action::Players:
            if(enabled(ID_Players))
                LeaveFor(action);
            return;
        case Action::QuitToMenu:
            // Out anyway: the autosave is the fallback when this save fails.
            if(SaveHere().empty())
                LOG.write("Warp menu: could not save before leaving\n");
            left_ = true;
            GAMEMANAGER.showMenu();
            return;
    }
}

void iwWarpMenu::StartHold(const char32_t key, const unsigned slot)
{
    if(holding_)
        return; // key repeat or a second B: the hold that runs counts
    holding_ = true;
    holdKey_ = key;
    holdPad_ = key == 0;
    holdSlot_ = slot;
    holdStart_ = now_;
}

void iwWarpMenu::CancelHold()
{
    holding_ = false;
    holdKey_ = 0;
    holdPad_ = false;
}

float iwWarpMenu::HoldProgress() const
{
    if(!holding_)
        return -1.f;
    if(now_ < holdStart_)
        return 0.f;
    return std::min(1.f, static_cast<float>(now_ - holdStart_) / static_cast<float>(holdMs));
}

void iwWarpMenu::Tick(const unsigned long now)
{
    now_ = now;
    if(!holding_)
        return;
    if(holdKey_)
    {
        // The drivers send no key-up: ask whether the key is still down (-1 = cannot tell: let the hold run).
        const IVideoDriver* driver = VIDEODRIVER.getDriver();
        if(driver && driver->GetCharKeyState(holdKey_) == 0)
        {
            CancelHold();
            return;
        }
    }
    if(now_ >= holdStart_ && now_ - holdStart_ >= holdMs)
    {
        CancelHold();
        Perform(Action::QuitToMenu);
    }
}

void iwWarpMenu::msgPaintBefore()
{
    // The game behind is dimmed: the menu is what counts now (the platform's layout).
    drawRectangle(Rect(DrawPoint(0, 0), VIDEODRIVER.getRenderSize()), 0x90000000);
    IngameWindow::msgPaintBefore();
    Tick(VIDEODRIVER.getTickCount());
    if(!scan_ || left_)
        return;
    {
        std::lock_guard<std::mutex> lock(scan_->mutex);
        if(!scan_->done)
            return;
        games_ = std::move(scan_->games);
    }
    scan_.reset();
    if(!games_.empty() && getCtrl<Window>(ID_Game))
        return;
    if(games_.size() > 6)
        games_.resize(6);
    if(games_.empty())
    {
        getCtrl<ctrlText>(ID_Status)->setText(_("No other game everyone here can play."));
        return;
    }
    getCtrl<ctrlText>(ID_Status)->setText(_("Switch to:"));
    for(unsigned i = 0; i < games_.size(); ++i)
    {
        const std::string name = games_[i].installed ? games_[i].name : games_[i].name + " " + _("(will be installed)");
        addTextButton(ID_Game + i, DrawPoint(margin, gamesY_ + i * (buttonHeight + 4)),
                      Extent(width - 2 * margin, buttonHeight), TextureColor::Grey, name, NormalFont);
    }
    resize(Extent(width, gamesY_ + games_.size() * (buttonHeight + 4) + 16));
}

void iwWarpMenu::msgPaintAfter()
{
    IngameWindow::msgPaintAfter();
    if(isMinimized())
        return;
    const DrawPoint origin = getDrawPos();
    // The game the D-pad points at.
    if(selectedGame_ >= 0 && selectedGame_ < static_cast<int>(games_.size()))
    {
        const DrawPoint pt = origin + DrawPoint(margin - 3, gamesY_ + selectedGame_ * (buttonHeight + 4) - 3);
        const Extent ext(width - 2 * margin + 6, buttonHeight + 6);
        drawRectangle(Rect(pt, Extent(ext.x, 2)), COLOR_YELLOW);
        drawRectangle(Rect(pt + DrawPoint(0, ext.y - 2), Extent(ext.x, 2)), COLOR_YELLOW);
        drawRectangle(Rect(pt, Extent(2, ext.y)), COLOR_YELLOW);
        drawRectangle(Rect(pt + DrawPoint(ext.x - 2, 0), Extent(2, ext.y)), COLOR_YELLOW);
    }
    // Seat colours.
    for(unsigned i = 0; i < seatColors_.size(); ++i)
    {
        const DrawPoint pt = origin + DrawPoint(margin, tilesY_ + i * tileHeight + 3);
        drawRectangle(Rect(pt - DrawPoint(1, 1), Extent(14, 14)), COLOR_BLACK);
        drawRectangle(Rect(pt, Extent(12, 12)), seatColors_[i]);
    }
    // The caps of every action: controller glyph, key badge, and "hold" where it must be held.
    const auto drawRect = [](const Rect& r, unsigned color) { drawRectangle(r, color); };
    const glFont& font = *NormalFont;
    const int fontH = static_cast<int>(font.getHeight());
    for(unsigned i = 0; i < numActions; ++i)
    {
        const int rowTop = static_cast<int>(buttonsY_ + i * buttonStep);
        DrawPoint pt = origin + DrawPoint(capsX, rowTop + (static_cast<int>(buttonHeight) - fontH) / 2);
        const bool enabled = getCtrl<ctrlButton>(ID_Resume + i)->getEnabled();
        const unsigned textColor = enabled ? COLOR_WHITE : COLOR_GREY;
        brief::KeyHint hint;
        hint.input = brief::KeyInput::Button;
        hint.button = caps[i].button;
        const DrawPoint glyphCenter = pt + DrawPoint(10, fontH / 2);
        if(glArchivItem_Bitmap* glyph = brief::LoaderGlyph(brief::PadGlyphIndex(hint)))
        {
            glyph->drawFull(pt + DrawPoint(0, (fontH - static_cast<int>(glyph->getHeight())) / 2));
            pt.x += static_cast<int>(glyph->getWidth()) + 6;
        } else
        {
            static const char* const names[numActions] = {"A", "Y", "X", "RB", "B"};
            const unsigned w = font.getWidth(names[i]) + 2 * brief::keyTextPadding;
            brief::EmitKeyBadge(Rect(pt, Extent(w, fontH)), brief::KeyBadgeColor(hint), drawRect);
            font.draw(pt + DrawPoint(brief::keyTextPadding, 0), names[i], FontStyle{}, COLOR_WHITE);
            pt.x += static_cast<int>(w) + 6;
        }
        const std::string key = caps[i].key;
        const unsigned keyW = font.getWidth(key) + 2 * brief::keyTextPadding;
        brief::EmitKeyBadge(Rect(pt, Extent(keyW, fontH)), brief::neutralBadgeColor, drawRect);
        font.draw(pt + DrawPoint(brief::keyTextPadding, 0), key, FontStyle{}, textColor);
        pt.x += static_cast<int>(keyW) + 6;
        if(caps[i].hold)
            font.draw(pt, _("hold"), FontStyle{}, textColor);
        // The ring of a held action fills while it is held.
        if(caps[i].hold && holding_)
        {
            constexpr unsigned segments = 32;
            constexpr float radius = 13.f;
            const float progress = HoldProgress();
            const auto filled = static_cast<unsigned>(std::lround(progress * segments));
            constexpr float pi = 3.14159265f;
            for(unsigned s = 0; s < segments; ++s)
            {
                const float a0 = -pi / 2 + 2 * pi * s / segments;
                const float a1 = -pi / 2 + 2 * pi * (s + 1) / segments;
                const DrawPoint p0 = glyphCenter
                                     + DrawPoint(static_cast<int>(std::lround(radius * std::cos(a0))),
                                                 static_cast<int>(std::lround(radius * std::sin(a0))));
                const DrawPoint p1 = glyphCenter
                                     + DrawPoint(static_cast<int>(std::lround(radius * std::cos(a1))),
                                                 static_cast<int>(std::lround(radius * std::sin(a1))));
                drawLine(p0, p1, 3, s < filled ? COLOR_YELLOW : 0x80000000);
            }
        }
    }
}

void iwWarpMenu::msgButtonClick(const unsigned ctrl_id)
{
    switch(ctrl_id)
    {
        case ID_Resume: Perform(Action::Resume); return;
        case ID_Mode: Perform(Action::ChangeMode); return;
        case ID_Switch: Perform(Action::SwitchGame); return;
        case ID_Players: Perform(Action::Players); return;
        case ID_Quit:
            // A click is a deliberate choice of its own (the hold guards keys and buttons pressed by accident).
            Perform(Action::QuitToMenu);
            return;
        default: break;
    }
    if(ctrl_id >= ID_Game && ctrl_id < ID_Game + games_.size() && !left_)
    {
        std::string error;
        if(SaveHere().empty())
        {
            getCtrl<ctrlText>(ID_Status)->setText(_("Could not save the game, so it was not switched."));
            return;
        }
        // Seamless where the other game can: it loads behind this one, which plays on until it takes over.
        if(warpzone::switching::Begin(games_[ctrl_id - ID_Game].id, &error))
        {
            close();
            return;
        }
        getCtrl<ctrlText>(ID_Status)->setText(helpers::format(_("Could not switch: %1%"), error));
    }
}

void iwWarpMenu::OnPadButton(const unsigned slot, const PadButton button, const bool down)
{
    if(button == PadButton::B)
    {
        if(down)
            StartHold(0, slot);
        else if(holdPad_ && holdSlot_ == slot)
            CancelHold(); // only the controller that holds can let go
        return;
    }
    if(!down)
        return;
    // The switch list: the D-pad walks it, A takes the game it points at.
    const int numGames = static_cast<int>(games_.size());
    if(numGames > 0 && getCtrl<Window>(ID_Game))
    {
        if(button == PadButton::DpadDown || button == PadButton::DpadUp)
        {
            const int step = button == PadButton::DpadDown ? 1 : -1;
            selectedGame_ =
              selectedGame_ < 0 ? (step > 0 ? 0 : numGames - 1) : (selectedGame_ + step + numGames) % numGames;
            return;
        }
        if(button == PadButton::A && selectedGame_ >= 0)
        {
            msgButtonClick(ID_Game + selectedGame_);
            return;
        }
    }
    switch(button)
    {
        case PadButton::A: Perform(Action::Resume); break;
        case PadButton::Y: Perform(Action::ChangeMode); break;
        case PadButton::X: Perform(Action::SwitchGame); break;
        case PadButton::RightShoulder: Perform(Action::Players); break;
        default: break;
    }
}

bool iwWarpMenu::msgKeyDown(const KeyEvent& ke)
{
    // The keys of the warp menu in every Warpzone game. Esc resumes (closes the window, WindowManager), Enter too.
    if(ke.kt == KeyType::Return)
    {
        Perform(Action::Resume);
        return true;
    }
    if(ke.kt != KeyType::Char)
        return IngameWindow::msgKeyDown(ke);
    switch(lower(ke.c))
    {
        case 'm': Perform(Action::ChangeMode); break;
        case 'g': Perform(Action::SwitchGame); break;
        case 'p': Perform(Action::Players); break;
        case 'q': StartHold(ke.c); break;
        default: break;
    }
    // Every other letter too: the game's own shortcuts (M main selection, P pause...) stay behind the menu.
    return true;
}
