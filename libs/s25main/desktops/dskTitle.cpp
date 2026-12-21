// Copyright (C) 2026 s25coop contributors
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "dskTitle.h"
#include "Loader.h"
#include "RTTR_Version.h"
#include "WindowManager.h"
#include "controls/ctrlButton.h"
#include "desktops/dskFrontEndConnect.h"
#include "desktops/dskFrontEndHost.h"
#include "desktops/dskFrontEndLoad.h"
#include "desktops/dskHome.h"
#include "gameTypes/MapDescription.h"
#include "frontend/MenuRoutes.h"
#include "helpers/containerUtils.h"
#include "input/KeyGlyph.h"
#include "input/MenuPadInput.h"
#include "mygettext/mygettext.h"
#include "ogl/FontStyle.h"
#include "ogl/glFont.h"
#include "RttrConfig.h"
#include "Settings.h"
#include "ingameWindows/iwConnecting.h"
#include "network/CreateServerInfo.h"
#include "network/GameClient.h"
#include "warpzone/Accounts.h"
#include "warpzone/Standby.h"
#include "warpzone/Warp.h"
#include "warpzone/WarpzoneBridge.h"
#include "s25util/colors.h"
#include <algorithm>
#include <chrono>

namespace {
constexpr Extent startButtonSize(300, 48);
constexpr unsigned hintHeight = 40;

PadDeviceId DeviceInSlot0()
{
    const PadRouter& router = WINDOWMANAGER.GetPadInput().GetRouter();
    for(const PadDeviceId device : router.GetDevices())
    {
        if(router.GetSlot(device) == 0)
            return device;
    }
    return InvalidPadDevice;
}
} // namespace

dskTitle::dskTitle() : dskFrontEndPage(rttr::version::getTitle())
{
    ShowLivingBackground();
    // Back on the title after the launcher's Host button: a later game must not open a room by itself.
    warpzone::Bridge::get().SetHostOnArrival(false);
    addTextButton(ID_Start, DrawPoint(0, 0), startButtonSize, TextureColor::Green2, _("Start"), LargeFont);
    Layout();
}

std::unique_ptr<Desktop> dskTitle::create()
{
    return dskFrontEndPage::create([] { return std::make_unique<dskTitle>(); });
}

unsigned dskTitle::GetNumPadSlots() const
{
    return MenuPadInput::MaxSlots;
}

void dskTitle::msgPaintBefore()
{
    dskFrontEndPage::msgPaintBefore();
    LayoutCards();
    auto& bridge = warpzone::Bridge::get();
    // Warp mode: every controller that is here plays; continue where this group left off. Waits (a few seconds
    // at most) for the account's synced state, which may come from another device. Online (the launcher's
    // Join/Host with warp, or a game switch's room) the warp start replaces the Join/Host pages.
    if(!warpPending_ && warpzone::warp::TakeLaunchRequest())
    {
        warpPending_ = true;
        warpSince_ = std::chrono::steady_clock::now();
        if(warpzone::warp::LaunchRole() != warpzone::warp::OnlineRole::None)
            bridge.TakeLaunch();
    }
    // Started by the Warpzone launcher's Join or Host button: go straight there (B comes back here).
    switch(bridge.TakeLaunch())
    {
        case warpzone::Launch::Join:
        {
            auto state = std::make_shared<dskFrontEndConnect::JoinState>();
            state->warpzone = bridge.GetLaunchTarget();
            state->warpzoneByCode = bridge.LaunchByCode();
            open([state] { return std::make_unique<dskFrontEndConnect>(state); });
            return;
        }
        case warpzone::Launch::Host:
            bridge.SetHostOnArrival(true);
            open([] { return std::make_unique<dskFrontEndHost>(ServerType::Direct); });
            return;
        case warpzone::Launch::None: break;
    }
    MenuPadInput& pads = WINDOWMANAGER.GetPadInput();
    const PadRouter& router = pads.GetRouter();
    // An unplugged controller may join again when it comes back.
    seen_.erase(std::remove_if(seen_.begin(), seen_.end(), [&router](PadDeviceId d) { return !router.HasDevice(d); }),
                seen_.end());
    // The press that gave a controller its slot was swallowed (MenuPadInput's pick-up press); that press
    // IS the join. Only once per controller and page, so leaving with B sticks.
    for(const PadDeviceId device : router.GetDevices())
    {
        if(router.GetSlot(device) == PadRouter::NoSlot || helpers::contains(seen_, device))
            continue;
        seen_.push_back(device);
        pads.GetParty().Join(device);
    }
    if(warpPending_
       && (warpzone::accounts::SyncReady() || std::chrono::steady_clock::now() - warpSince_ > std::chrono::seconds(8))
       && warpzone::standby::MayLoad())
    {
        warpPending_ = false;
        // Nobody pressed anything yet in this run: seat every connected controller in order.
        PadRouter& padRouter = pads.GetRouter();
        unsigned slot = 0;
        for(const PadDeviceId device : padRouter.GetDevices())
        {
            if(padRouter.GetSlot(device) == PadRouter::NoSlot)
            {
                while(slot < padRouter.GetNumSlots()
                      && helpers::containsIf(padRouter.GetDevices(),
                                              [&](PadDeviceId d) { return padRouter.GetSlot(d) == slot; }))
                    ++slot;
                if(slot >= padRouter.GetNumSlots() || !padRouter.AssignSlot(device, slot))
                    continue;
            }
            if(!helpers::contains(seen_, device))
            {
                seen_.push_back(device);
                pads.GetParty().Join(device);
            }
        }
        if(warpzone::warp::LaunchRole() != warpzone::warp::OnlineRole::None)
        {
            StartOnlineWarp();
            return;
        }
        const auto target = warpzone::warp::ResumeTarget();
        if(target.empty())
        {
            // No match to continue: a new one with the players' last settings (or the default map).
            const auto game = warpzone::warp::NewGameSettings();
            const auto path = RTTRCONFIG.expandPath(game.map);
            const CreateServerInfo csi(ServerType::Local, SETTINGS.server.localPort, path.stem().string());
            if(!game.map.empty() && GAMECLIENT.hostGame(csi, NewGameMap(game)))
            {
                warpzone::warp::RequestAutoStart();
                frontend::SetMenuStyle(frontend::MenuStyle::FrontEnd);
                WINDOWMANAGER.show(std::make_unique<iwConnecting>(csi.type, nullptr));
                return;
            }
            warpzone::standby::Fail("no game to start");
            WINDOWMANAGER.switchTo(dskHome::create());
            return;
        }
        warpzone::warp::RequestAutoStart();
        frontend::SetMenuStyle(frontend::MenuStyle::FrontEnd); // as Home would: the party page, not the old lobby
        open([target] { return std::make_unique<dskFrontEndLoad>(target); });
    }
}

MapDescription dskTitle::NewGameMap(const warpzone::warp::NewGame& game)
{
    std::optional<boost::filesystem::path> lua;
    if(!game.lua.empty())
        lua = RTTRCONFIG.expandPath(game.lua);
    return MapDescription(RTTRCONFIG.expandPath(game.map), MapType::OldMap, lua);
}

void dskTitle::StartOnlineWarp()
{
    using warpzone::warp::OnlineRole;
    frontend::SetMenuStyle(frontend::MenuStyle::FrontEnd);
    warpzone::warp::SetOnlineWarp(true);
    if(warpzone::warp::LaunchRole() == OnlineRole::Join)
    {
        // A standby learns the room from the host first (warpzone::standby fills it in).
        if(warpzone::warp::LaunchRoom().empty())
        {
            if(!warpzone::standby::Active())
            {
                // Nobody will tell us the room: the menus.
                warpzone::warp::SetOnlineWarp(false);
                WINDOWMANAGER.switchTo(dskHome::create());
                return;
            }
            warpPending_ = true;
            return;
        }
        auto state = std::make_shared<dskFrontEndConnect::JoinState>();
        state->warpzone = warpzone::warp::LaunchRoom();
        state->warpzoneByCode = warpzone::warp::LaunchRoomIsCode();
        state->warpzoneCode = warpzone::warp::LaunchRoomCode();
        open([state] { return std::make_unique<dskFrontEndConnect>(state); });
        return;
    }
    // Host: the players' match of last time (its save), else a new one with their last settings; the room opens
    // by itself once the game is hosted and the match starts when the guests are in.
    warpzone::Bridge::get().SetHostOnArrival(true);
    warpzone::warp::RequestAutoHost();
    if(const auto target = warpzone::warp::ResumeTarget(true); !target.empty())
    {
        open([target] { return std::make_unique<dskFrontEndLoad>(target, ServerType::Direct); });
        return;
    }
    const auto game = warpzone::warp::NewGameSettings();
    if(game.map.empty())
    {
        // No map to start with: the players choose (as the launcher's Host button without warp).
        warpzone::warp::TakeAutoHost();
        open([] { return std::make_unique<dskFrontEndHost>(ServerType::Direct); });
        return;
    }
    open([map = NewGameMap(game)] {
        return std::make_unique<dskFrontEndHost>(ServerType::Direct, map, map.map_path.stem().string());
    });
}

bool dskTitle::Msg_PadCommand(const unsigned slot, const PadButton button)
{
    MenuPadInput& pads = WINDOWMANAGER.GetPadInput();
    Party& party = pads.GetParty();
    const PadDeviceId device = pads.GetActingDevice();
    if(button == PadButton::A || button == PadButton::Start)
    {
        if(!party.Contains(device))
        {
            party.Join(device);
            return true;
        }
        if(button == PadButton::Start)
        {
            msgButtonClick(ID_Start);
            return true;
        }
        return false; // a member's A clicks the focused button (Start)
    }
    if(button == PadButton::B)
    {
        if(party.Leave(device))
            return true;
        return dskFrontEndPage::Msg_PadCommand(slot, button);
    }
    return false;
}

void dskTitle::OnChoose(const unsigned ctrl_id)
{
    if(ctrl_id == ID_Start)
        WINDOWMANAGER.switchTo(dskHome::create());
}

void dskTitle::OnLayout()
{
    const Rect& content = GetFrame().content;
    const Extent size = content.getSize();
    hintArea_ = Rect(content.getOrigin(), Extent(size.x, std::min(hintHeight, size.y)));
    const int startTop = content.bottom - static_cast<int>(startButtonSize.y);
    if(auto* start = getCtrl<Window>(ID_Start))
        start->setPos(DrawPoint(content.left + static_cast<int>(size.x - startButtonSize.x) / 2, startTop));
    const int cardsTop = hintArea_.bottom + static_cast<int>(frontend::itemGap);
    const int cardsBottom = startTop - static_cast<int>(frontend::itemGap);
    const Rect cardsArea(DrawPoint(content.left, cardsTop),
                         Extent(size.x, static_cast<unsigned>(std::max(0, cardsBottom - cardsTop))));
    cardsArea_ = cardsArea;
    cards_.clear();
    LayoutCards();
}

void dskTitle::LayoutCards()
{
    // P1, P2, ... from left to right - the order players join and the order of the strip. Up to six in a row,
    // then a second row (ROADMAP 13f: twelve controllers). Only the joined ones and one free card are shown, at
    // least four, so a TV with two players does not show ten empty cards.
    const unsigned joined = static_cast<unsigned>(WINDOWMANAGER.GetPadInput().GetParty().Members().size());
    const unsigned n = std::max(4u, std::min(Party::MaxMembers, joined + 1));
    if(n == cards_.size())
        return;
    const unsigned columns = std::min(n, 6u);
    const unsigned rows = (n + columns - 1) / columns;
    const unsigned gap = frontend::itemGap;
    const Extent area = cardsArea_.getSize();
    unsigned cardW = std::min(180u, area.x > (columns - 1) * gap ? (area.x - (columns - 1) * gap) / columns : 1u);
    const unsigned rowSpace = area.y > (rows - 1) * gap ? (area.y - (rows - 1) * gap) / rows : 1u;
    const unsigned cardH = std::max(1u, std::min(cardW * 4 / 3, rowSpace));
    cardW = std::max(1u, std::min(cardW, cardH * 3 / 4));
    const unsigned rowW = columns * cardW + (columns - 1) * gap;
    const unsigned allH = rows * cardH + (rows - 1) * gap;
    const DrawPoint origin = cardsArea_.getOrigin()
                             + DrawPoint(static_cast<int>(area.x > rowW ? (area.x - rowW) / 2 : 0),
                                         static_cast<int>(area.y > allH ? (area.y - allH) / 2 : 0));
    cards_.clear();
    for(unsigned i = 0; i < n; ++i)
    {
        const unsigned col = i % columns, row = i / columns;
        cards_.push_back(Rect(
          origin + DrawPoint(static_cast<int>(col * (cardW + gap)), static_cast<int>(row * (cardH + gap))),
          Extent(cardW, cardH)));
    }
}

std::vector<brief::KeyHint> dskTitle::FooterKeys(const FocusPath& /*focus*/) const
{
    using brief::KeyAction;
    if(!WINDOWMANAGER.GetPadInput().GetParty().Contains(DeviceInSlot0()))
        return {brief::KeyHint{PadButton::A, KeyAction::JoinParty}};
    return {brief::KeyHint{PadButton::A, KeyAction::Choose}, brief::KeyHint{PadButton::B, KeyAction::LeaveParty}};
}

void dskTitle::drawImpl()
{
    dskFrontEndPage::drawImpl();
    if(!NormalFont || !LargeFont)
        return;
    const std::string hint = _("Every player: press A to join");
    const DrawPoint hintMid((hintArea_.left + hintArea_.right) / 2, (hintArea_.top + hintArea_.bottom) / 2);
    // A band under the hint, so it stays readable over the living background
    const Extent band(NormalFont->getWidth(hint) + 24, NormalFont->getHeight() + 10);
    drawRectangle(Rect(hintMid - DrawPoint(band / 2u), band), 0x90000000);
    NormalFont->draw(hintMid, hint, FontStyle::CENTER | FontStyle::VCENTER, COLOR_YELLOW);
    const auto& members = WINDOWMANAGER.GetPadInput().GetParty().Members();
    for(unsigned i = 0; i < cards_.size(); ++i)
    {
        const Rect& card = cards_[i];
        const DrawPoint mid((card.left + card.right) / 2, (card.top + card.bottom) / 2);
        if(i < members.size())
        {
            brief::EmitKeyBadge(card, PLAYER_COLORS[i % PLAYER_COLORS.size()],
                                [](const Rect& r, unsigned c) { drawRectangle(r, c); });
            LargeFont->draw(mid, "P" + std::to_string(i + 1), FontStyle::CENTER | FontStyle::VCENTER, COLOR_WHITE);
        } else
        {
            drawRectangle(card, 0x90000000);
            NormalFont->draw(mid, _("Press A"), FontStyle::CENTER | FontStyle::VCENTER, COLOR_WHITE);
        }
    }
}
