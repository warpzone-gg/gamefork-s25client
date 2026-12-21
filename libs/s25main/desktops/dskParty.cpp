// Copyright (C) 2026 s25coop contributors
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "dskParty.h"
#include "GameLobby.h"
#include "GameLobbyController.h"
#include "GlobalGameSettings.h"
#include "JoinPlayerInfo.h"
#include "Loader.h"
#include "Settings.h"
#include "WindowManager.h"
#include "controls/ctrlButton.h"
#include "controls/ctrlChat.h"
#include "controls/ctrlEdit.h"
#include "controls/ctrlLobbyPlayerCard.h"
#include "controls/ctrlText.h"
#include "controls/ctrlTextButton.h"
#include "coop/CoopLobby.h"
#include "desktops/dskGameLoader.h"
#include "driver/KeyEvent.h"
#include "frontend/MenuRoutes.h"
#include "frontend/PlayerProfiles.h"
#include "helpers/MaxEnumValue.h"
#include "helpers/containerUtils.h"
#include "helpers/format.hpp"
#include "ingameWindows/iwAddons.h"
#include "ingameWindows/iwControllerKeyboard.h"
#include "ingameWindows/iwMsgbox.h"
#include "input/LocalViewColor.h"
#include "input/MenuPadInput.h"
#include "input/PadRouter.h"
#include "lua/LuaInterfaceSettings.h"
#include "network/ClientError.h"
#include "network/GameClient.h"
#include "ogl/FontStyle.h"
#include "warpzone/Accounts.h"
#include "warpzone/Achievements.h"
#include "warpzone/Standby.h"
#include "warpzone/Warp.h"
#include "warpzone/WarpzoneBridge.h"
#include "gameTypes/GameSettingTypes.h"
#include "gameTypes/ServerType.h"
#include "gameData/const_gui_ids.h"
#include "s25util/Log.h"
#include "s25util/MyTime.h"
#include "s25util/Socket.h"
#include <algorithm>
#include <array>
#include <mygettext/mygettext.h>
#include <optional>
#ifndef _WIN32
#    include <arpa/inet.h>
#    include <unistd.h>
#endif

namespace {
enum
{
    ID_mbLeave = 1,
    ID_mbError,
    ID_mbInfo,
    ID_mbEconomy,
    ID_mbPeaceful,
    ID_mbRemove,
    ID_mbKnock,
    ID_mbRoomVisibility,
    ID_mbRemoveAccount,
};

/// One step through the values of an enum, wrapping at both ends.
template<class T>
T stepEnum(const T value, const bool forward, const unsigned count)
{
    const auto index = static_cast<unsigned>(value);
    return static_cast<T>(forward ? (index + 1) % count : (index + count - 1) % count);
}

std::string goalName(const GameObjective goal)
{
    switch(goal)
    {
        case GameObjective::None: return _("None");
        case GameObjective::Conquer3_4: return _("Conquer 3/4 of map");
        case GameObjective::TotalDomination: return _("Total domination");
        case GameObjective::EconomyMode: return _("Economy mode");
        default: return _("Tournament"); // only offered in an online lobby game
    }
}

std::string goodsName(const StartWares wares)
{
    switch(wares)
    {
        case StartWares::VLow: return _("Very Low");
        case StartWares::Low: return _("Low");
        case StartWares::Normal: return _("Normal");
        case StartWares::ALot: return _("A lot");
        case StartWares::Minimal: return _("Minimal");
        case StartWares::MinimalPlus: return _("Minimal+");
    }
    return "";
}

std::string explorationName(const Exploration exploration)
{
    switch(exploration)
    {
        case Exploration::Disabled: return _("Off (all visible)");
        case Exploration::Classic: return _("Classic (Settlers 2)");
        case Exploration::FogOfWar: return _("Fog of War");
        case Exploration::FogOfWarExplored: return _("FoW - all explored");
    }
    return "";
}

std::string speedName(const GameSpeed speed)
{
    switch(speed)
    {
        case GameSpeed::VerySlow: return _("Very slow");
        case GameSpeed::Slow: return _("Slow");
        case GameSpeed::Normal: return _("Normal");
        case GameSpeed::Fast: return _("Fast");
        case GameSpeed::VeryFast: return _("Very fast");
    }
    return "";
}

std::string opponentsName(const dskParty::Opponents opponents)
{
    switch(opponents)
    {
        case dskParty::Opponents::Easy: return _("Computer (easy)");
        case dskParty::Opponents::Medium: return _("Computer (medium)");
        case dskParty::Opponents::Hard: return _("Computer (hard)");
        case dskParty::Opponents::Strong: return _("Computer (strong)");
        case dskParty::Opponents::None: return _("None (closed)");
    }
    return "";
}

const char* onOff(const bool on)
{
    return on ? _("On") : _("Off");
}

/// The IPv4 address other computers on this network reach this one at: the one of the interface the default
/// route leaves through. Connecting a UDP socket only picks the route, no packet is sent. Empty when offline.
std::string localNetworkAddress()
{
    const SOCKET sock = socket(AF_INET, SOCK_DGRAM, 0);
    if(sock == INVALID_SOCKET)
        return "";
    sockaddr_in target{};
    target.sin_family = AF_INET;
    target.sin_port = htons(9);
    inet_pton(AF_INET, "192.0.2.1", &target.sin_addr); // TEST-NET-1: routed like the internet, never answered
    std::string result;
    sockaddr_in own{};
    socklen_t length = sizeof(own);
    if(connect(sock, reinterpret_cast<const sockaddr*>(&target), sizeof(target)) == 0
       && getsockname(sock, reinterpret_cast<sockaddr*>(&own), &length) == 0 && own.sin_addr.s_addr != 0)
    {
        std::array<char, INET_ADDRSTRLEN> text{};
        if(inet_ntop(AF_INET, &own.sin_addr, text.data(), text.size()))
            result = text.data();
    }
    closesocket(sock);
    return result;
}
} // namespace

bool dskParty::IsFor(const ServerType serverType)
{
    const auto lobby = GAMECLIENT.getGameLobby();
    if(frontend::GetMenuStyle() != frontend::MenuStyle::FrontEnd || !lobby || GAMECLIENT.isAIBattleModeOn())
        return false;
    if(serverType == ServerType::Local)
        return lobby->isHost();
    // Network games (F7d, F7e): every host and every joined player, co-players of somebody else's tribe included.
    return true;
}

dskParty::dskParty(std::shared_ptr<GameLobby> gameLobby, const unsigned playerId, const ServerType serverType,
                   std::unique_ptr<ILobbyClient> lobbyClient)
    : dskFrontEndPage(_("Party")), gameLobby_(std::move(gameLobby)), localPlayerId_(playerId), serverType_(serverType),
      lobbyClient_(std::move(lobbyClient)), online_(serverType != ServerType::Local), host_(gameLobby_->isHost()),
      ordinary_(!gameLobby_->isSavegame() && !GAMECLIENT.IsHostingCampaign())
{
    lobbyController_ = std::make_unique<GameLobbyController>(gameLobby_, GAMECLIENT.getMainPlayer());
    // The mission script sets up the slots exactly as in the classic lobby: init now, "ready" on activation.
    if(!GAMECLIENT.getLuaFilePath().empty())
    {
        lua_ = std::make_unique<LuaInterfaceSettings>(*lobbyController_, GAMECLIENT);
        std::string error;
        if(!lua_->loadScript(GAMECLIENT.getLuaFilePath()))
            error = _("Lua script was found but failed to load. Map might not work as expected!");
        else if(!lua_->checkScriptVersion())
            error = _("Lua script uses a different version and cannot be used. Map might not work as expected!");
        else if(!lua_->eventSettingsInit(!online_, gameLobby_->isSavegame()))
        {
            LOG.write(_("Lua was disabled by the script itself\n"));
            lua_.reset();
        }
        if(!error.empty())
        {
            WINDOWMANAGER.showAfterSwitch(std::make_unique<iwMsgbox>(_("Error"), error, this, MsgboxButton::Ok,
                                                                     MsgboxIcon::ExclamationRed, ID_mbInfo));
            lua_.reset();
        }
        if(!lua_ && host_)
            lobbyController_->removeLuaScript();
    }
    if(gameLobby_->isSavegame() && host_)
    {
        // The saved tribes stay as they were, but every one of them needs somebody to play it: the party shares
        // the host's tribe and nobody can take another seat here. A tribe a further local player played in its
        // own slot (an idle AI since saving) and one a network player left (a free slot, which the server would
        // refuse to start with) get a real AI, so they keep playing instead of standing still.
        const auto formerLocal = frontend::LocalSeats::FormerLocalPlayers(*gameLobby_, localPlayerId_);
        // Online a past human's tribe stays open for whoever joins; one nobody took gets its AI at Start.
        for(unsigned i = 0; i < gameLobby_->getNumPlayers(); ++i)
        {
            if((!online_ && gameLobby_->getPlayer(i).ps == PlayerState::Free) || helpers::contains(formerLocal, i))
                lobbyController_->setPlayerState(i, PlayerState::AI, AI::Info(AI::Type::Default, AI::Level::Easy));
        }
    } else if(!online_) // a network game keeps its open slots for the players who join
    {
        for(unsigned i = 0; i < gameLobby_->getNumPlayers(); ++i)
        {
            // ROADMAP 13g: a co-op campaign's tribe slots stay closed until a player sits down there
            if(helpers::contains(GAMECLIENT.IsHostingCampaign() ? GAMECLIENT.GetCoopTribeSlots() :
                                                                    std::vector<unsigned>{},
                                 i))
                lobbyController_->closeSlot(i);
            else if(!gameLobby_->getPlayer(i).isHost)
                lobbyController_->setPlayerState(i, PlayerState::AI, AI::Info(AI::Type::Default, AI::Level::Easy));
        }
    }

    rules_ = gameLobby_->getSettings();
    addText(ID_Map, DrawPoint(0, 0), GAMECLIENT.getMapTitle(), COLOR_YELLOW, FontStyle::CENTER, LargeFont);
    addText(ID_Mode, DrawPoint(0, 0), "", COLOR_YELLOW, FontStyle::CENTER, NormalFont);
    addText(ID_Hint, DrawPoint(0, 0), _("More players: press A on a free seat."), COLOR_YELLOW, FontStyle::CENTER,
            NormalFont)
      ->setVisible(!online_);
    // Own tribes where the map has room for more than the host; the joined party may still need one tribe
    // together (SeatJoinedParty). Online every computer has its tribe (or plays its leader's), and the further
    // players in front of its screen play that tribe with it in splitscreen (F7e2): shared views, no slots.
    // ROADMAP 13g: a campaign mission's co-op variant has slots for further human tribes: a tribe for each player
    if(GAMECLIENT.IsHostingCampaign() && !online_ && !gameLobby_->isSavegame())
        coopSlots_ = GAMECLIENT.GetCoopTribeSlots();
    together_ = online_ || !CanOwnTribes();
    if(online_)
        CreateNetCards();
    CreateSeats();
    UpdateModeText();
    addTextButton(ID_Start, DrawPoint(0, 0), Extent(1, 1), TextureColor::Green2, host_ ? _("Start game") : _("Ready"),
                  LargeFont);
    if(ordinary_)
    {
        addTextButton(ID_Rules, DrawPoint(0, 0), Extent(1, 1), TextureColor::Grey, _("Rules"), LargeFont);
        constexpr std::array<const char*, 10> labels = {
          gettext_noop("Tribes:"),      gettext_noop("Goals:"),           gettext_noop("Goods at start:"),
          gettext_noop("Exploration:"), gettext_noop("Speed:"),           gettext_noop("Computer players:"),
          gettext_noop("Lock teams:"),  gettext_noop("Shared team view"), gettext_noop("Random start locations"),
          gettext_noop("Addons:")};
        for(unsigned i = 0; i < labels.size(); ++i)
        {
            addText(ID_RuleLabel + i, DrawPoint(0, 0), _(labels[i]), COLOR_YELLOW, FontStyle::VCENTER, NormalFont)
              ->setVisible(false);
            addTextButton(ID_Rule + i, DrawPoint(0, 0), Extent(1, 1), TextureColor::Grey, "", NormalFont)
              ->setVisible(false);
        }
        addTextButton(ID_RulesDone, DrawPoint(0, 0), Extent(1, 1), TextureColor::Green2, _("Done"), NormalFont)
          ->setVisible(false);
        UpdateRules();
    }
    if(online_)
    {
        addText(ID_Address, DrawPoint(0, 0), JoinText(), COLOR_WHITE, FontStyle::CENTER, NormalFont);
        addChatCtrl(ID_Chat, DrawPoint(0, 0), Extent(100, 60), TextureColor::Grey, NormalFont);
        addEdit(ID_ChatEdit, DrawPoint(0, 0), Extent(1, 1), TextureColor::Grey, NormalFont, 200)
          ->SetControllerKeyboardEnabled();
        addTextButton(ID_ChatSend, DrawPoint(0, 0), Extent(1, 1), TextureColor::Grey, _("Send"), NormalFont);
        addTextButton(ID_Coop, DrawPoint(0, 0), Extent(1, 1), TextureColor::Grey, "", NormalFont,
                      host_ ? _("Let others join a tribe and play it together with its player") :
                              _("Give up your own slot and play the chosen player's tribe together with them"))
          ->setVisible(false);
        addTextButton(ID_Warpzone, DrawPoint(0, 0), Extent(1, 1), TextureColor::Grey, _("Open Warpzone room"),
                      NormalFont,
                      _("List this game on Warpzone: others join from their Internet page without port "
                        "forwarding, you let them in"))
          ->setVisible(WarpzoneHostable());
        addTextButton(ID_WzSpectators, DrawPoint(0, 0), Extent(1, 1), TextureColor::Grey, SpectatorsText(), NormalFont,
                      _("Let others watch this game from their Internet page, 10 seconds behind. They see "
                        "everything, but cannot play or chat. Not for games loaded from a save"))
          ->setVisible(false);
        // Started from the launcher's Host button: the room opens by itself.
        if(warpzone::Bridge::get().TakeHostOnArrival() && WarpzoneHostable())
        {
            hostOnArrival_ = true;
            OnChoose(ID_Warpzone);
            hostOnArrival_ = false;
        }
        // The Internet lobby lists the game only while its session knows we are in it.
        if(serverType_ == ServerType::Lobby && lobbyClient_ && lobbyClient_->isLoggedIn())
            lobbyClient_->sendServerJoinRequest();
        UpdateCoop();
    }
    addEdit(ID_ProfileName, DrawPoint(0, 0), Extent(1, 1), TextureColor::Grey, NormalFont,
            frontend::PlayerProfiles::MaxNameLength, false, false, true)
      ->setVisible(false);
    SetEntryFocus(ID_Start);
    if(GAMECLIENT.IsCoopMember())
        BecomeCoPlayer();
    Layout();
    GAMECLIENT.setInterface(this);
}

dskParty::~dskParty()
{
    GAMECLIENT.removeInterface(this);
}

bool dskParty::CanOwnTribes() const
{
    return (ordinary_ || !coopSlots_.empty()) && !online_ && gameLobby_->getNumPlayers() >= 2;
}

void dskParty::CreateSeats()
{
    for(unsigned id = ID_Seat; id <= ID_SeatLast; ++id)
        deleteCtrl(id);
    shownSeats_ = ~0u; // new cards: lay them out (UpdateCards)
    seats_.Build(*gameLobby_, *lobbyController_, WINDOWMANAGER.GetPadInput().GetRouter(), localPlayerId_, together_,
                 MAX_LOCAL_SEATS, coopSlots_);
    ForgetStaleProfiles();
    // Online the cards are the network's tribes; the local seats only show in the mode line.
    for(unsigned i = 0; i < seats_.size() && !online_; ++i)
    {
        auto* card = addCtrl(std::make_unique<ctrlLobbyPlayerCard>(
          this, ID_Seat + i, DrawPoint(0, 0), Extent(1, 1), NormalFont, LobbyPlayerCardModel(i, CardSnapshot(i))));
        card->setVisible(!rulesOpen_);
        // The mouse: a right click on the Profile row steps back (a left click steps on), so "+ Link code" is
        // reachable without a controller.
        card->SetOnRightClick([this, i] {
            if(i < seats_.size() && seats_[i].taken
               && getCtrl<ctrlLobbyPlayerCard>(ID_Seat + i)->GetModel().GetRow() == LobbyPlayerCardModel::Row::Profile)
                ApplyCardValue(i, false);
        });
    }
    UpdateCards();
}

void dskParty::setActive(const bool activate)
{
    dskFrontEndPage::setActive(activate);
    if(!activate || activated_)
        return;
    activated_ = true;
    if(lua_ && host_)
    {
        try
        {
            lua_->eventSettingsReady();
        } catch(const LuaExecutionError&)
        {
            WINDOWMANAGER.show(std::make_unique<iwMsgbox>(
              _("Error"), _("Lua script was found but failed to load. Map might not work as expected!"), this,
              MsgboxButton::Ok, MsgboxIcon::ExclamationRed, ID_mbInfo));
            lua_.reset();
        }
    }
    SeatJoinedParty();
    // The profiles are this machine's Warpzone accounts; pending names are claimed in the background.
    if(!online_)
    {
        SyncAccounts();
        warpzone::accounts::StartReconcile();
    }
    // The host's seat starts with the account the save data belongs to (the launcher's player, the last seat 1),
    // else the profile it had last time.
    if(!online_ && !seats_.empty() && seats_[0].taken)
    {
        const auto* scope = SETTINGS.profiles.FindAccount(warpzone::accounts::SaveAccount());
        if(const auto index = SETTINGS.profiles.IndexOf(scope ? scope->name : SETTINGS.profiles.GetLastHost()))
            ChooseProfile(0, *index + 1);
    }
}

void dskParty::SeatJoinedParty()
{
    auto& input = WINDOWMANAGER.GetPadInput();
    auto& router = input.GetRouter();
    std::vector<PadDeviceId> members;
    for(const auto device : input.GetParty().Members())
    {
        if(router.HasDevice(device))
            members.push_back(device);
    }
    if(members.empty())
        return;
    // More joined players than the map has tribes for: they play one tribe together instead of leaving some out.
    // Online the seats are shared views from the start; the first member plays this computer's card.
    if(!online_ && !together_ && seats_.PartyNeedsMoreSeats(members) && members.size() > 1u)
    {
        seats_.StandAll(); // a --local-players seat gets its slot's computer player back
        together_ = true;
        CreateSeats();
        UpdateModeText();
        UpdateRules();
        Layout();
    }
    if(seats_.empty())
    {
        router.AssignSlot(members.front(), 0);
        return;
    }
    if(seats_.PartyNeedsMoreSeats(members))
    {
        WINDOWMANAGER.show(std::make_unique<iwMsgbox>(
          _("Not enough seats"), helpers::format(_("At most %1% players can play on one screen."), seats_.size()), this,
          MsgboxButton::Ok, MsgboxIcon::ExclamationRed, ID_mbInfo));
        members.resize(seats_.size());
    }
    // Home has a single navigation slot; the party needs one per seat before the guests are bound.
    router.SetNumSlots(GetNumPadSlots());
    seats_.SeatParty(members);
    UpdateCards();
}

LobbyPlayerCardModel::Snapshot dskParty::CardSnapshot(const unsigned seat) const
{
    const auto& player = gameLobby_->getPlayer(seats_[seat].playerId);
    LobbyPlayerCardModel::Snapshot snapshot{{player.color, player.nation, player.team, together_}, {}, {}};
    for(unsigned id = 0; id < gameLobby_->getNumPlayers(); ++id)
    {
        const auto& other = gameLobby_->getPlayer(id);
        if(id != seats_[seat].playerId && other.isUsed())
            snapshot.takenColors.push_back(other.color);
    }
    std::string reason;
    if(!seats_[seat].taken)
        reason = _("Press A to join");
    else if(gameLobby_->isSavegame())
        reason = _("Saved game");
    else if(together_ && seat != 0)
        reason = _("Shared tribe: host chooses");
    else if(seat != 0 && (player.ps != PlayerState::AI || player.aiInfo.type != AI::Type::Dummy))
        reason = _("Seat unavailable"); // own tribe: until the server confirms the seat's slot
    constexpr std::array ownKeys = {"ownColor", "ownNation", "ownTeam"};
    constexpr std::array aiKeys = {"aiColor", "aiNation", "aiTeam"};
    for(unsigned row = 0; row < ownKeys.size(); ++row)
    {
        snapshot.lockReasons[row] = reason;
        if(reason.empty() && lua_ && !lua_->isChangeAllowed(seat == 0 ? ownKeys[row] : aiKeys[row], true))
            snapshot.lockReasons[row] = _("Fixed by map script");
    }
    // Changing the seat mode stands everybody up, so only the host chooses it for the group.
    auto& modeLock = snapshot.lockReasons[static_cast<unsigned>(LobbyPlayerCardModel::Row::SharedTribe)];
    if(!CanOwnTribes())
        modeLock = _("One tribe required");
    else if(seat != 0)
        modeLock = _("Host chooses seat mode");
    // A profile is the player's, not the tribe's: every seat somebody sits on picks its own.
    snapshot.hasProfileRow = true;
    snapshot.numProfiles = SETTINGS.profiles.size();
    snapshot.hasLinkEntry = warpzone::accounts::Active();
    snapshot.values.profile = SeatProfileValue(seat);
    if(seatOnNew_[seat])
        snapshot.profileLabel = _("+ New");
    else if(seatOnLink_[seat])
    {
        snapshot.profileLabel = warpzone::accounts::Running() == warpzone::accounts::Job::Link && linkSeat_ == seat ?
                                  _("Linking...") :
                                  _("+ Link code");
    } else if(seatProfile_[seat].empty())
        snapshot.profileLabel = _("(none)");
    else
    {
        snapshot.profileLabel = seatProfile_[seat];
        const auto* profile = SETTINGS.profiles.find(seatProfile_[seat]);
        if(profile && profile->nameConflict)
            snapshot.profileLabel += std::string(" ") + _("(name taken)");
    }
    snapshot.lockReasons[static_cast<unsigned>(LobbyPlayerCardModel::Row::Profile)] =
      seats_[seat].taken ? std::string() : std::string(_("Press A to join"));
    return snapshot;
}

void dskParty::ForgetStaleProfiles()
{
    // A profile belongs to the player on the seat: standing up, another controller on it or a rebuild with fewer
    // seats takes it away, so it is neither shown for somebody else nor counted as "in use".
    for(unsigned i = 0; i < seatProfile_.size(); ++i)
    {
        if(i >= seats_.size() || !seats_[i].taken || seats_[i].device != seatProfileDevice_[i])
        {
            seatProfile_[i].clear();
            seatOnNew_[i] = false;
            seatOnLink_[i] = false;
        }
    }
}

void dskParty::UpdateCards()
{
    ForgetStaleProfiles();
    // A seat was taken or left: one more or one less card (not while the page is still being built)
    if(!online_ && ShownSeats() != shownSeats_ && getCtrl<Window>(ID_Start))
        Layout();
    if(online_)
    {
        UpdateModeText(); // the local seats have no cards online, only their line
        return;
    }
    const bool sharedCursors = together_ && seats_.NumTaken() > 1;
    unsigned viewIndex = 0;
    for(unsigned i = 0; i < seats_.size(); ++i)
    {
        auto* card = getCtrl<ctrlLobbyPlayerCard>(ID_Seat + i);
        const auto& seat = seats_[i];
        card->GetModel().UpdateSnapshot(CardSnapshot(i));
        card->SetJoined(seat.taken);
        card->SetCursorColor(sharedCursors && seat.taken ? std::optional<unsigned>(
                               LocalViewColor(viewIndex, card->GetModel().GetSnapshot().values.color, true)) :
                                                           std::nullopt);
        if(seat.taken)
            ++viewIndex;
        std::string text;
        if(i == 0)
            text = helpers::format(_("Player %1%: host"), i + 1);
        else if(!seat.taken)
            text = helpers::format(_("Player %1%: press A to join"), i + 1);
        else
            text = helpers::format(_("Player %1%"), i + 1);
        if(seat.taken && !seatProfile_[i].empty())
            text = helpers::format(_("Player %1%: %2%"), i + 1, seatProfile_[i]);
        if(card->getText() != text)
            card->setText(text);
    }
}

void dskParty::CreateNetCards()
{
    for(unsigned i = 0; i < gameLobby_->getNumPlayers() && i < MAX_PLAYERS; ++i)
    {
        addCtrl(std::make_unique<ctrlLobbyPlayerCard>(this, ID_Net + i, DrawPoint(0, 0), Extent(1, 1), NormalFont,
                                                      LobbyPlayerCardModel(i, NetCardSnapshot(i)),
                                                      i != localPlayerId_ || GAMECLIENT.IsCoopMember()));
    }
    UpdateNetCards();
}

LobbyPlayerCardModel::Snapshot dskParty::NetCardSnapshot(const unsigned playerId) const
{
    const auto& player = gameLobby_->getPlayer(playerId);
    LobbyPlayerCardModel::Snapshot snapshot{{player.color, player.nation, player.team, false}, {}, {}};
    for(unsigned id = 0; id < gameLobby_->getNumPlayers(); ++id)
    {
        const auto& other = gameLobby_->getPlayer(id);
        if(id != playerId && other.isUsed())
            snapshot.takenColors.push_back(other.color);
    }
    std::string reason;
    if(playerId != localPlayerId_)
    {
        if(player.ps != PlayerState::Occupied)
            reason = _("Host chooses");
        else
            reason = host_ ? _("A: remove this player") : _("Chosen by that player");
    } else if(GAMECLIENT.IsCoopMember())
        reason = _("Chosen by that player"); // a co-player plays the tribe its player set up
    else if(gameLobby_->isSavegame())
        reason = _("Saved game"); // the server would accept a change the saved world does not have
    constexpr std::array ownKeys = {"ownColor", "ownNation", "ownTeam"};
    for(unsigned row = 0; row < ownKeys.size(); ++row)
    {
        snapshot.lockReasons[row] = reason;
        if(reason.empty() && lua_ && !lua_->isChangeAllowed(ownKeys[row], true))
            snapshot.lockReasons[row] = _("Fixed by map script");
    }
    snapshot.lockReasons[static_cast<unsigned>(LobbyPlayerCardModel::Row::SharedTribe)] =
      ordinary_ ? _("Online: a tribe for each player") : _("One tribe required");
    return snapshot;
}

std::string dskParty::NetCardText(const unsigned playerId) const
{
    const auto& player = gameLobby_->getPlayer(playerId);
    switch(player.ps)
    {
        case PlayerState::Free: return _("Open: waiting for a player");
        case PlayerState::Locked: return _("Closed");
        case PlayerState::AI: return helpers::format(_("Computer: %1%"), player.name);
        case PlayerState::Occupied: break;
    }
    // Co-players share the tribe of the player they joined; they are named on that card.
    std::string coPlayers;
    for(const CoopMemberInfo& member : GAMECLIENT.GetCoopMembers())
    {
        if(member.leader == playerId)
            coPlayers += " + " + member.name;
    }
    if(playerId == localPlayerId_ && !GAMECLIENT.IsCoopMember())
        return helpers::format(_("%1% (you)"), player.name) + coPlayers;
    // Network players: whether they are ready is what the host waits for; the ping says how well they are connected.
    return helpers::format(_("%1%: %2%, %3% ms"), player.name, player.isReady ? _("ready") : _("not ready"),
                           player.ping)
           + coPlayers;
}

void dskParty::UpdateNetCards()
{
    if(!online_)
        return;
    for(unsigned i = 0; i < gameLobby_->getNumPlayers() && i < MAX_PLAYERS; ++i)
    {
        auto* card = getCtrl<ctrlLobbyPlayerCard>(ID_Net + i);
        card->GetModel().UpdateSnapshot(NetCardSnapshot(i));
        card->SetJoined(gameLobby_->getPlayer(i).isUsed());
        card->SetActivatable(host_ && i != localPlayerId_ && gameLobby_->getPlayer(i).ps == PlayerState::Occupied);
        const std::string text = NetCardText(i);
        if(card->getText() != text)
            card->setText(text);
    }
}

std::string dskParty::JoinText() const
{
    if(!host_)
    {
        for(unsigned id = 0; id < gameLobby_->getNumPlayers(); ++id)
        {
            if(gameLobby_->getPlayer(id).isHost)
                return helpers::format(_("Hosted by %1%"), gameLobby_->getPlayer(id).name);
        }
        return "";
    }
    if(WarpzoneHostable())
    {
        const auto wz = warpzone::Bridge::get().GetStatus();
        if(wz.state == warpzone::State::Hosting)
            return (wz.code.empty() ?
                      _("Warpzone room open: others find it on their Internet page, you let them in") :
                      helpers::format(
                        _("Warpzone room open: others join from their Internet page or with the code %1%"), wz.code))
                   + (wz.peers ? helpers::format(_(", %1% connected"), wz.peers) : std::string())
                   + (wz.relayed ? _(" (relayed)") : std::string());
        if(wz.state == warpzone::State::Opening)
            return _("Opening the Warpzone room...");
        if(wz.state == warpzone::State::Failed && !wz.error.empty())
            return helpers::format(_("Warpzone: %1%"), _(wz.error));
    }
    const unsigned port = GAMECLIENT.GetServerPort();
    const std::string address = localNetworkAddress();
    if(serverType_ == ServerType::Lobby)
        return helpers::format(_("Others join through the Internet lobby: \"%1%\""), GAMECLIENT.getGameName());
    if(address.empty())
        return helpers::format(_("Others join with this computer's address, port %1%"), port);
    if(serverType_ == ServerType::LAN)
        return helpers::format(_("Others find this game under LAN, or join with %1%, port %2%"), address, port);
    // Over the internet they need the router's public address and a forwarded port; at home this one works.
    return helpers::format(_("Others join with %1%, port %2% (from the internet: your public address)"), address, port);
}

std::string dskParty::NotReady() const
{
    std::string names;
    for(unsigned id = 0; id < gameLobby_->getNumPlayers(); ++id)
    {
        const auto& player = gameLobby_->getPlayer(id);
        if(id != localPlayerId_ && player.ps == PlayerState::Occupied && !player.isReady)
            names += (names.empty() ? "" : ", ") + player.name;
    }
    return names;
}

bool dskParty::HandleNetCardInput(const PadButton button)
{
    auto* card = getCtrl<ctrlLobbyPlayerCard>(ID_Net + localPlayerId_);
    auto& focus = WINDOWMANAGER.GetPadInput().GetFocus(0);
    if(!card || focus.GetFocused() != card || GAMECLIENT.IsCoopMember())
        return false;
    auto& model = card->GetModel();
    switch(button)
    {
        case PadButton::DpadUp:
            if(model.GetRow() == LobbyPlayerCardModel::Row::Color)
                return false;
            model.MoveRow(false);
            return true;
        case PadButton::DpadDown:
            // The mode row is fixed online; down from the team leaves the card.
            if(model.GetRow() == LobbyPlayerCardModel::Row::Team)
                return false;
            model.MoveRow(true);
            return true;
        case PadButton::DpadLeft:
        case PadButton::DpadRight:
        {
            if(countdown_)
                return true;
            model.UpdateSnapshot(NetCardSnapshot(localPlayerId_));
            if(const auto proposal = model.ProposeValue(button == PadButton::DpadRight))
                ApplyValue(model, localPlayerId_, *proposal);
            return true;
        }
        default: return false;
    }
}

void dskParty::sendChat()
{
    auto* edit = getCtrl<ctrlEdit>(ID_ChatEdit);
    if(!edit->getText().empty())
        GAMECLIENT.commandChat(edit->getText(), ChatDestination::All);
    edit->setText("");
}

void dskParty::msgEditEnter(const unsigned ctrl_id)
{
    if(ctrl_id == ID_ChatEdit)
        sendChat();
}

void dskParty::OnLayout()
{
    const auto area = GetFrame().content;
    const int width = static_cast<int>(area.getSize().x);
    const int centerX = area.left + width / 2;
    getCtrl<ctrlText>(ID_Map)->setPos(DrawPoint(centerX, area.top));
    getCtrl<ctrlText>(ID_Mode)->setPos(DrawPoint(centerX, area.top + 30));
    getCtrl<ctrlText>(ID_Mode)->setMaxWidth(area.getSize().x); // online it also names the players on this screen
    getCtrl<ctrlText>(ID_Hint)->setPos(DrawPoint(centerX, area.bottom - 70));
    // Online the cards start below the join line, and the chat takes the room above the Start row.
    const int cardsTop = area.top + (online_ ? 74 : 56);
    auto* start = getCtrl<Window>(ID_Start);
    const unsigned startWidth = std::min(320u, area.getSize().x);
    start->resize(Extent(startWidth, 40));
    start->setPos(DrawPoint(centerX - static_cast<int>(startWidth / 2), area.bottom - 44));
    if(ordinary_)
    {
        // Rules sits left of Start; Start keeps the centre, where B, A and the mouse expect it.
        const unsigned rulesWidth = std::min(200u, area.getSize().x / 4);
        auto* rules = getCtrl<Window>(ID_Rules);
        rules->resize(Extent(rulesWidth, 40));
        rules->setPos(DrawPoint(start->getPos().x - static_cast<int>(rulesWidth) - 16, area.bottom - 44));
        // The drawer: one row per rule below the texts, label left and value right, Done last.
        const unsigned numRules = ID_RuleLast - ID_Rule + 1;
        const Rect drawer(DrawPoint(area.left, cardsTop),
                          Extent(area.getSize().x, std::max(0, area.bottom - cardsTop)));
        const auto rows = frontend::LayoutList(drawer, numRules + 1, 40, 760);
        for(unsigned i = 0; i < numRules; ++i)
        {
            const auto& row = rows[i];
            const unsigned half = row.getSize().x / 2;
            auto* label = getCtrl<ctrlText>(ID_RuleLabel + i);
            label->setPos(DrawPoint(row.left, row.top + static_cast<int>(row.getSize().y / 2)));
            label->setMaxWidth(half);
            auto* value = getCtrl<Window>(ID_Rule + i);
            value->setPos(DrawPoint(row.left + static_cast<int>(half), row.top));
            value->resize(Extent(row.getSize().x - half, row.getSize().y));
        }
        auto* done = getCtrl<Window>(ID_RulesDone);
        done->setPos(rows.back().getOrigin());
        done->resize(rows.back().getSize());
    }
    if(online_)
    {
        getCtrl<ctrlText>(ID_Address)->setPos(DrawPoint(centerX, area.top + 50));
        getCtrl<ctrlText>(ID_Address)->setMaxWidth(area.getSize().x);
        const int sendWidth = 100;
        const int editTop = area.bottom - 44 - 8 - 28;
        const int chatHeight = std::clamp(static_cast<int>(area.getSize().y) / 4, 60, 160);
        const int chatTop = editTop - 4 - chatHeight;
        auto* chat = getCtrl<Window>(ID_Chat);
        chat->setPos(DrawPoint(area.left, chatTop));
        chat->resize(Extent(area.getSize().x, chatHeight));
        // The host's Warpzone button sits left of Send in the chat row.
        const int wzWidth = WarpzoneHostable() ? std::min(240, width / 3) : 0;
        auto* edit = getCtrl<Window>(ID_ChatEdit);
        edit->setPos(DrawPoint(area.left, editTop));
        // B11e2: the spectators switch left of it while the room is open
        auto* watchers = getCtrl<Window>(ID_WzSpectators);
        const int watchWidth = watchers && watchers->isVisible() ? wzWidth : 0;
        edit->resize(Extent(
          std::max(1, width - sendWidth - 8 - (wzWidth ? wzWidth + 8 : 0) - (watchWidth ? watchWidth + 8 : 0)), 28));
        if(auto* wz = getCtrl<Window>(ID_Warpzone))
        {
            wz->setPos(DrawPoint(area.right - sendWidth - 8 - wzWidth, editTop));
            wz->resize(Extent(std::max(1, wzWidth), 28));
        }
        if(watchers)
        {
            watchers->setPos(DrawPoint(area.right - sendWidth - 16 - wzWidth - watchWidth, editTop));
            watchers->resize(Extent(std::max(1, watchWidth), 28));
        }
        if(auto* coop = getCtrl<Window>(ID_Coop))
        {
            // Right of Start, mirroring Rules on its left.
            const unsigned coopWidth = std::min(260u, area.getSize().x / 4);
            coop->resize(Extent(coopWidth, 40));
            coop->setPos(
              DrawPoint(centerX + static_cast<int>(std::min(320u, area.getSize().x) / 2) + 16, area.bottom - 44));
        }
        auto* send = getCtrl<Window>(ID_ChatSend);
        send->setPos(DrawPoint(area.right - sendWidth, editTop));
        send->resize(Extent(sendWidth, 28));
        // A card needs about 110 pixels for its rows; eight tribes go four across.
        const unsigned numCards = std::min(gameLobby_->getNumPlayers(), MAX_PLAYERS);
        const Rect cardArea(DrawPoint(area.left, cardsTop),
                            Extent(area.getSize().x, std::max(0, chatTop - 8 - cardsTop)));
        const auto grid = frontend::LayoutTiles(cardArea, numCards, Extent(5, 2), Extent(300, 120));
        for(unsigned i = 0; i < numCards; ++i)
        {
            auto* card = getCtrl<Window>(ID_Net + i);
            card->setPos(grid.tiles[i].getOrigin());
            card->resize(grid.tiles[i].getSize());
        }
        return;
    }
    if(seats_.empty())
        return;
    // Cards fill the room between the texts and the Start row: four across when wide, else two by two.
    const Rect cardArea(DrawPoint(area.left, cardsTop),
                        Extent(area.getSize().x, std::max(0, area.bottom - 80 - cardsTop)));
    shownSeats_ = ShownSeats();
    const auto grid = frontend::LayoutTiles(cardArea, shownSeats_, Extent(3, 2), Extent(300, 200));
    for(unsigned i = 0; i < seats_.size(); ++i)
    {
        auto* card = getCtrl<Window>(ID_Seat + i);
        card->setVisible(!rulesOpen_ && i < shownSeats_);
        if(i >= shownSeats_)
            continue;
        card->setPos(grid.tiles[i].getOrigin());
        card->resize(grid.tiles[i].getSize());
    }
}

unsigned dskParty::ShownSeats() const
{
    // ROADMAP 13f: together there are MAX_LOCAL_SEATS seats, but only the taken ones and one free card show (at
    // least four), so two players on the Deck get big cards
    if(!together_)
        return seats_.size();
    return std::min(seats_.size(), std::max(4u, seats_.NumTaken() + 1));
}

unsigned dskParty::GetNumPadSlots() const
{
    return seats_.empty() ? 1u : seats_.size();
}

bool dskParty::HandleCardInput(const unsigned slot, const PadButton button)
{
    auto& input = WINDOWMANAGER.GetPadInput();
    auto& focus = input.GetFocus(slot);
    const unsigned seat = slot == 0 ? 0 : seats_.SeatOfDevice(input.GetActingDevice());
    if(seat >= seats_.size())
    {
        // A controller without a seat may only look for a free seat and take it.
        const auto* target = dynamic_cast<const ctrlLobbyPlayerCard*>(focus.GetFocused());
        if(button == PadButton::A)
        {
            if(target)
                OnSeatPressed(target->GetModel().GetSeatId(), slot);
            return true;
        }
        unsigned index = target ? target->GetModel().GetSeatId() : 1u;
        if(button == PadButton::DpadLeft || button == PadButton::DpadUp || button == PadButton::LeftShoulder)
            index = index > 1 ? index - 1 : 1;
        else if(button == PadButton::DpadRight || button == PadButton::DpadDown || button == PadButton::RightShoulder)
            index = std::min(index + 1, std::max(2u, ShownSeats()) - 1);
        focus.FocusCtrl(getCtrl<Window>(ID_Seat + index));
        return true;
    }
    auto* card = getCtrl<ctrlLobbyPlayerCard>(ID_Seat + seat);
    // The host moves freely between its card and Start; only on its card do the D-pad rows apply.
    if(slot == 0 && focus.GetFocused() != card)
        return false;
    if(slot != 0)
        focus.FocusCtrl(card);
    switch(button)
    {
        case PadButton::DpadUp:
            if(slot == 0 && card->GetModel().GetRow() == LobbyPlayerCardModel::Row::Color)
                return false;
            card->GetModel().MoveRow(false);
            break;
        case PadButton::DpadDown:
            if(slot == 0 && card->GetModel().GetRow() == LobbyPlayerCardModel::Row::Profile)
            {
                // Down from the last row reaches Start, wherever the grid put the host's card.
                focus.FocusCtrl(getCtrl<Window>(ID_Start));
                break;
            }
            card->GetModel().MoveRow(true);
            break;
        case PadButton::DpadLeft: ApplyCardValue(seat, false); break;
        case PadButton::DpadRight: ApplyCardValue(seat, true); break;
        case PadButton::A:
            if(card->GetModel().GetRow() == LobbyPlayerCardModel::Row::Profile)
            {
                NameProfile(seat, WINDOWMANAGER.GetPadInput().GetActingDevice());
            }
            break;
        default: return slot != 0; // a guest never reaches the host's controls
    }
    return true;
}

void dskParty::ApplyCardValue(const unsigned seat, const bool forward)
{
    if(countdown_)
        return;
    auto& model = getCtrl<ctrlLobbyPlayerCard>(ID_Seat + seat)->GetModel();
    // Authority is read again right before sending; the card changes only with the server's broadcast.
    model.UpdateSnapshot(CardSnapshot(seat));
    const auto proposal = model.ProposeValue(forward);
    if(!proposal)
        return;
    if(model.GetRow() == LobbyPlayerCardModel::Row::Profile)
    {
        // A profile another seat already uses is skipped: one player, one seat.
        const unsigned count = SETTINGS.profiles.size() + (warpzone::accounts::Active() ? 3 : 2);
        unsigned value = proposal->profile;
        for(unsigned tried = 0; tried < count; ++tried)
        {
            const bool used = value >= 1 && value <= SETTINGS.profiles.size()
                              && helpers::contains(seatProfile_, SETTINGS.profiles.get()[value - 1].name);
            if(!used)
                break;
            value = (value + (forward ? 1 : count - 1)) % count;
        }
        ChooseProfile(seat, value);
        return;
    }
    ApplyValue(model, seats_[seat].playerId, *proposal);
    if(model.GetRow() == LobbyPlayerCardModel::Row::Color || model.GetRow() == LobbyPlayerCardModel::Row::Nation)
        RememberInProfile(seat, *proposal);
}

unsigned dskParty::SeatProfileValue(const unsigned seat) const
{
    if(seatOnNew_[seat])
        return SETTINGS.profiles.size() + 1;
    if(seatOnLink_[seat])
        return SETTINGS.profiles.size() + 2;
    const auto index = SETTINGS.profiles.IndexOf(seatProfile_[seat]);
    return index ? *index + 1 : 0;
}

void dskParty::ChooseProfile(const unsigned seat, const unsigned value)
{
    if(seat >= seats_.size() || !seats_[seat].taken || countdown_)
        return;
    const auto& profiles = SETTINGS.profiles;
    seatProfileDevice_[seat] = seats_[seat].device;
    seatOnNew_[seat] = value == profiles.size() + 1;
    seatOnLink_[seat] = warpzone::accounts::Active() && value == profiles.size() + 2;
    seatProfile_[seat] = value >= 1 && value <= profiles.size() ? profiles.get()[value - 1].name : std::string();
    if(seat == 0 && profiles.GetLastHost() != seatProfile_[0])
    {
        // The host's seat starts with it next time.
        SETTINGS.profiles.SetLastHost(seatProfile_[0]);
        SETTINGS.save();
    }
    if(const auto* profile = profiles.find(seatProfile_[seat]))
    {
        warpzone::accounts::Touch(profile->accountId);
        // Only what the card itself would let this seat change; a taken colour stays as it is.
        const auto snapshot = CardSnapshot(seat);
        const unsigned playerId = seats_[seat].playerId;
        using Row = LobbyPlayerCardModel::Row;
        if(snapshot.lockReasons[static_cast<unsigned>(Row::Color)].empty() && profile->color != snapshot.values.color
           && !helpers::contains(snapshot.takenColors, profile->color))
            lobbyController_->setColor(playerId, profile->color);
        if(snapshot.lockReasons[static_cast<unsigned>(Row::Nation)].empty()
           && profile->nation != snapshot.values.nation)
            lobbyController_->setNation(playerId, profile->nation);
    }
    UpdateCards();
}

void dskParty::NameProfile(const unsigned seat, const PadDeviceId owner)
{
    if(seat >= seats_.size() || !seats_[seat].taken || countdown_ || WINDOWMANAGER.getTopMostWindow())
        return;
    auto* edit = getCtrl<ctrlEdit>(ID_ProfileName);
    // "+ Link code" asks for a code made on another device (one link at a time).
    profileLinking_ = seatOnLink_[seat];
    if(profileLinking_ && warpzone::accounts::Running() == warpzone::accounts::Job::Link)
        return;
    // "none" and "+ New" name a new profile; a picked one is renamed.
    profileOldName_ = seatOnNew_[seat] || profileLinking_ ? std::string() : seatProfile_[seat];
    const auto* oldProfile = SETTINGS.profiles.find(profileOldName_);
    profileOldAccount_ = oldProfile ? oldProfile->accountId : std::string();
    profileNaming_ = false; // the prefill below is not an answer
    edit->setText(profileOldName_);
    profileSeat_ = seat;
    profileDevice_ = seats_[seat].device;
    profileNaming_ = true;
    WINDOWMANAGER.show(std::make_unique<iwControllerKeyboard>(*edit, owner));
    // As ctrlEdit::Activate: later presses of this batch must not reach the page behind the keyboard.
    WINDOWMANAGER.GetPadInput().ClearFocus();
}

void dskParty::msgEditChange(const unsigned ctrl_id)
{
    if(ctrl_id != ID_ProfileName || !profileNaming_)
        return;
    profileNaming_ = false;
    const unsigned seat = profileSeat_;
    // Still the player who asked: not somebody who sat down meanwhile (a mouse keyboard outlives controllers).
    if(seat >= seats_.size() || !seats_[seat].taken || seats_[seat].device != profileDevice_ || countdown_)
        return;
    ForgetStaleProfiles();
    auto& profiles = SETTINGS.profiles;
    const std::string name = frontend::PlayerProfiles::CleanName(getCtrl<ctrlEdit>(ID_ProfileName)->getText());
    if(profileLinking_)
    {
        profileLinking_ = false;
        if(name.empty() || !seatOnLink_[seat])
            return;
        // The account of a link code (made in the launcher or another game) comes to this machine.
        if(warpzone::accounts::StartLink(name))
        {
            linkSeat_ = seat;
            linkDevice_ = seats_[seat].device;
        }
        UpdateCards();
        return;
    }
    std::string oldName = profileOldName_;
    // An account is followed by its id: a sync while the keyboard was open may have changed display names.
    if(!profileOldAccount_.empty())
    {
        const auto* account = profiles.FindAccount(profileOldAccount_);
        if(!account)
            return; // removed meanwhile
        oldName = account->name;
    }
    if(!oldName.empty() && !profiles.find(oldName))
        return; // removed meanwhile
    if(oldName.empty())
    {
        // A new profile from what the card shows now.
        if(name.empty())
            return;
        if(profiles.find(name))
        {
            if(helpers::contains(seatProfile_, name))
            {
                WINDOWMANAGER.show(std::make_unique<iwMsgbox>(
                  _("Profile"), helpers::format(_("Another player already uses the profile \"%1%\"."), name), this,
                  MsgboxButton::Ok, MsgboxIcon::ExclamationRed, ID_mbInfo));
                return;
            }
            // Typing an existing name picks that profile.
            ChooseProfile(seat, *profiles.IndexOf(name) + 1);
        } else
        {
            const auto& player = gameLobby_->getPlayer(seats_[seat].playerId);
            if(warpzone::accounts::Active())
            {
                // A new Warpzone account of this machine: works offline, its name is claimed once online.
                std::string error;
                const std::string id = warpzone::accounts::create(name, &error);
                if(id.empty())
                {
                    WINDOWMANAGER.show(std::make_unique<iwMsgbox>(
                      _("Profile"), helpers::format(_("Could not create the account: %1%"), error), this,
                      MsgboxButton::Ok, MsgboxIcon::ExclamationRed, ID_mbInfo));
                    return;
                }
                warpzone::accounts::StoreSettings(id, player.color, player.nation);
                seatOnNew_[seat] = false;
                SyncAccounts();
                if(const auto* created = profiles.FindAccount(id))
                    ChooseProfile(seat, *profiles.IndexOf(created->name) + 1);
                warpzone::accounts::StartReconcile();
                return;
            }
            if(!profiles.add(name, player.color, player.nation))
            {
                WINDOWMANAGER.show(std::make_unique<iwMsgbox>(
                  _("Profile"),
                  helpers::format(_("There is no room for more than %1% profiles. Remove one first (rename it to "
                                    "nothing)."),
                                  frontend::PlayerProfiles::MaxProfiles),
                  this, MsgboxButton::Ok, MsgboxIcon::ExclamationRed, ID_mbInfo));
                return;
            }
            seatOnNew_[seat] = false;
            seatProfile_[seat] = name;
            seatProfileDevice_[seat] = seats_[seat].device;
            if(seat == 0)
                profiles.SetLastHost(name);
        }
    } else if(name.empty())
    {
        if(const std::string id = profiles.find(oldName)->accountId; !id.empty())
        {
            // An account leaves this machine only (it lives on on its other devices); ask when that loses it.
            if(warpzone::accounts::IsPrimary(id))
            {
                WINDOWMANAGER.show(
                  std::make_unique<iwMsgbox>(_("Profile"), _("The main account of this computer cannot be removed."),
                                             this, MsgboxButton::Ok, MsgboxIcon::ExclamationRed, ID_mbInfo));
                return;
            }
            const std::string warning = warpzone::accounts::RemoveWarning(id);
            if(warning.empty())
                RemoveAccount(id);
            else
            {
                removeAccount_ = id;
                WINDOWMANAGER.show(std::make_unique<iwMsgbox>(
                  _("Profile"), warning + "\n\n" + _("Remove this account from this computer anyway?"), this,
                  MsgboxButton::YesNo, MsgboxIcon::QuestionRed, ID_mbRemoveAccount));
            }
            return;
        }
        // Renamed to nothing: the profile is removed, from every seat that had it.
        profiles.remove(oldName);
        for(auto& profile : seatProfile_)
        {
            if(profile == oldName)
                profile.clear();
        }
    } else if(name != oldName)
    {
        if(const std::string id = profiles.find(oldName)->accountId; !id.empty())
        {
            // Only a name not claimed yet (or taken by somebody else meanwhile) can change.
            std::string error;
            if(profiles.find(name) || !warpzone::accounts::Rename(id, name, &error))
            {
                WINDOWMANAGER.show(std::make_unique<iwMsgbox>(
                  _("Profile"),
                  profiles.find(name) ? helpers::format(_("There already is a profile called \"%1%\"."), name) :
                                        helpers::format(_("This account cannot be renamed: %1%"), error),
                  this, MsgboxButton::Ok, MsgboxIcon::ExclamationRed, ID_mbInfo));
                return;
            }
            SyncAccounts();
            warpzone::accounts::StartReconcile();
            return;
        }
        if(!profiles.Rename(oldName, name))
        {
            WINDOWMANAGER.show(std::make_unique<iwMsgbox>(
              _("Profile"), helpers::format(_("There already is a profile called \"%1%\"."), name), this,
              MsgboxButton::Ok, MsgboxIcon::ExclamationRed, ID_mbInfo));
            return;
        }
        for(auto& profile : seatProfile_)
        {
            if(profile == oldName)
                profile = name;
        }
    }
    SETTINGS.save();
    UpdateCards();
}

void dskParty::RememberInProfile(const unsigned seat, const LobbyPlayerCardModel::Values& value)
{
    // The change reaches the lobby only with the server's echo; the card proposed exactly these values.
    const auto* profile = SETTINGS.profiles.find(seatProfile_[seat]);
    if(profile && (profile->color != value.color || profile->nation != value.nation))
    {
        warpzone::accounts::StoreSettings(profile->accountId, value.color, value.nation);
        SETTINGS.profiles.update(seatProfile_[seat], value.color, value.nation);
        SETTINGS.save();
    }
}

void dskParty::ApplyValue(const LobbyPlayerCardModel& model, const unsigned playerId,
                          const LobbyPlayerCardModel::Values& value)
{
    if(!host_)
    {
        // A joined player changes only their own tribe, through the server; as in the classic lobby the change is
        // shown at once and makes them not ready, so they confirm the game they will play.
        auto& player = gameLobby_->getPlayer(playerId);
        switch(model.GetRow())
        {
            case LobbyPlayerCardModel::Row::Color:
                player.color = value.color;
                GAMECLIENT.commandSetColor(value.color);
                break;
            case LobbyPlayerCardModel::Row::Nation:
                player.nation = value.nation;
                GAMECLIENT.commandSetNation(value.nation);
                break;
            case LobbyPlayerCardModel::Row::Team:
                player.team = value.team;
                GAMECLIENT.commandSetTeam(value.team);
                break;
            case LobbyPlayerCardModel::Row::SharedTribe:
            case LobbyPlayerCardModel::Row::Profile: return;
        }
        SetReady(false);
        UpdateNetCards();
        return;
    }
    switch(model.GetRow())
    {
        case LobbyPlayerCardModel::Row::Color: lobbyController_->setColor(playerId, value.color); break;
        case LobbyPlayerCardModel::Row::Nation: lobbyController_->setNation(playerId, value.nation); break;
        case LobbyPlayerCardModel::Row::Team: lobbyController_->setTeam(playerId, value.team); break;
        case LobbyPlayerCardModel::Row::SharedTribe:
            SetTogether(value.sharedTribe);
            // The host's controller stays on the mode row of its rebuilt card.
            if(auto* hostCard = getCtrl<ctrlLobbyPlayerCard>(ID_Seat))
                hostCard->GetModel().SelectRow(LobbyPlayerCardModel::Row::SharedTribe);
            break;
        case LobbyPlayerCardModel::Row::Profile: break; // ApplyCardValue handles it
    }
}

bool dskParty::FitsOwnTribes() const
{
    frontend::LocalSeats own;
    own.Build(*gameLobby_, *lobbyController_, WINDOWMANAGER.GetPadInput().GetRouter(), localPlayerId_, false,
              MAX_VIEWPORTS, coopSlots_);
    // Only the number of taken seats matters to the check, not which controllers they are.
    return !own.empty() && !own.PartyNeedsMoreSeats(std::vector<PadDeviceId>(seats_.NumTaken(), InvalidPadDevice));
}

void dskParty::SetTogether(const bool together)
{
    if(together == together_ || countdown_ || !CanOwnTribes())
        return;
    if(!together && !FitsOwnTribes())
    {
        WINDOWMANAGER.show(std::make_unique<iwMsgbox>(
          _("Not enough seats"), _("This map has no tribe of their own for every player. Play one tribe together."),
          this, MsgboxButton::Ok, MsgboxIcon::ExclamationRed, ID_mbInfo));
        return;
    }
    std::vector<PadDeviceId> guests;
    for(unsigned i = 1; i < seats_.size(); ++i)
    {
        if(seats_[i].taken && seats_[i].device != InvalidPadDevice)
            guests.push_back(seats_[i].device);
    }
    // Standing up in the old mode gives the slots back what was there before anybody sat down.
    seats_.StandAll();
    GAMECLIENT.SetSharedLocalViews(0);
    together_ = together;
    CreateSeats();
    auto& router = WINDOWMANAGER.GetPadInput().GetRouter();
    router.SetNumSlots(GetNumPadSlots());
    for(const PadDeviceId device : guests)
    {
        for(unsigned i = 1; i < seats_.size(); ++i)
        {
            if(!seats_[i].taken && seats_.IsJoinable(i))
            {
                seats_.Press(i, device, std::max(1u, router.GetSlot(device)));
                break;
            }
        }
    }
    UpdateCards();
    UpdateModeText();
    UpdateRules();
    Layout();
}

void dskParty::UpdateModeText()
{
    std::string text;
    if(online_ && GAMECLIENT.IsCoopMember())
        text = helpers::format(_("You play together with %1%"), gameLobby_->getPlayer(localPlayerId_).name);
    else if(!coopSlots_.empty() && !together_)
        text = _("Every player has a tribe of their own on the mission map. Goals and progress are shared.");
    else if(!ordinary_ && !gameLobby_->isSavegame())
        text = _("Everyone plays the campaign's tribe together.");
    else if(online_)
        text = _("Every player has a tribe of their own.");
    else if(gameLobby_->isSavegame())
        text = _("Everyone plays the saved tribe together.");
    else if(together_)
        text = _("Everyone plays one tribe together.");
    else
        text = _("Everyone plays a tribe of their own.");
    if(online_ && !seats_.empty())
        text += std::string(text.back() == '.' ? " " : ". ")
                + helpers::format(_("On this screen: %1% of %2% players (A joins, B leaves)."), seats_.NumTaken(),
                                  seats_.size());
    getCtrl<ctrlText>(ID_Mode)->setText(text);
}

bool dskParty::IsRuleAllowed(const Rule rule) const
{
    if(!host_)
        return rule == Rule::Options; // a joined player may look at the add-ons, nothing else
    if(countdown_)
        return false;
    switch(rule)
    {
        case Rule::Tribes: return CanOwnTribes();
        case Rule::Speed: return true;
        case Rule::Opponents: return !lua_ || lua_->isChangeAllowed("playerState");
        case Rule::Options: return true; // read-only when the script allows no addon, see StepRule
        default: return !lua_ || lua_->isChangeAllowed("general");
    }
}

void dskParty::UpdateRules()
{
    if(!ordinary_)
        return;
    const GlobalGameSettings& ggs = rules_;
    // MSVC cannot pick the const/non-const getCtrl overload through a captured this, so go through a reference
    Window& self = *this;
    const auto set = [this, &self](const Rule rule, const std::string& text) {
        auto* button = self.getCtrl<ctrlTextButton>(ID_Rule + static_cast<unsigned>(rule));
        if(button->getText() != text)
            button->setText(text);
        button->setEnabled(IsRuleAllowed(rule));
    };
    set(Rule::Tribes, together_ ? _("One tribe together") : _("Own tribes"));
    set(Rule::Goals, goalName(ggs.objective));
    set(Rule::Goods, goodsName(ggs.startWares));
    set(Rule::Exploration, explorationName(ggs.exploration));
    set(Rule::Speed, speedName(ggs.speed));
    const auto current = opponentsChosen_ ? std::optional<Opponents>(opponents_) : CurrentOpponents();
    set(Rule::Opponents, current ? opponentsName(*current) : _("As set by the map"));
    set(Rule::LockTeams, onOff(ggs.lockedTeams));
    set(Rule::TeamView, onOff(ggs.teamView));
    set(Rule::RandomStart, onOff(ggs.randomStartPosition));
    const bool addonsAllowed =
      host_ && (!lua_ || lua_->isChangeAllowed("addonsAll") || lua_->isChangeAllowed("addonsSome"));
    set(Rule::Options, addonsAllowed ? _("Change Settings...") : _("View Settings..."));
    // During the countdown the drawer would hide "Cancel start" and the chat.
    getCtrl<ctrlButton>(ID_Rules)->setEnabled(!countdown_);
}

void dskParty::StepRule(const Rule rule, const bool forward)
{
    if(!IsRuleAllowed(rule))
        return;
    GlobalGameSettings& ggs = rules_;
    switch(rule)
    {
        case Rule::Tribes: SetTogether(!together_); return;
        case Rule::Opponents:
            if(!opponentsChosen_)
                opponents_ = CurrentOpponents().value_or(Opponents::Easy);
            opponentsChosen_ = true;
            opponents_ = stepEnum(opponents_, forward, 5);
            if(opponents_ == Opponents::Strong && !AI::strongInLobby)
                opponents_ = stepEnum(opponents_, forward, 5);
            UpdateRules();
            return;
        case Rule::Options:
        {
            if(WINDOWMANAGER.findNonModalWindow(CGI_ADDONS, SHARED_WINDOW_OWNER))
                return;
            std::unique_ptr<iwAddons> window;
            if(host_ && (!lua_ || lua_->isChangeAllowed("addonsAll")))
                window = std::make_unique<iwAddons>(ggs, this, AddonChangeAllowed::All);
            else if(host_ && lua_->isChangeAllowed("addonsSome"))
                window =
                  std::make_unique<iwAddons>(ggs, this, AddonChangeAllowed::WhitelistOnly, lua_->getAllowedAddons());
            else
                window = std::make_unique<iwAddons>(ggs, this, AddonChangeAllowed::None);
            WINDOWMANAGER.show(std::move(window));
            return;
        }
        case Rule::Goals:
            // The tournament goals belong to the online lobby; locally the four ordinary ones cycle.
            ggs.objective = static_cast<GameObjective>(
              stepEnum(static_cast<unsigned>(std::min(ggs.objective, GameObjective::EconomyMode)), forward, 4));
            break;
        case Rule::Goods:
            ggs.startWares = stepEnum(ggs.startWares, forward, helpers::NumEnumValues_v<StartWares>);
            break;
        case Rule::Exploration:
            ggs.exploration = stepEnum(ggs.exploration, forward, helpers::NumEnumValues_v<Exploration>);
            break;
        case Rule::Speed: ggs.speed = stepEnum(ggs.speed, forward, helpers::NumEnumValues_v<GameSpeed>); break;
        case Rule::LockTeams: ggs.lockedTeams = !ggs.lockedTeams; break;
        case Rule::TeamView: ggs.teamView = !ggs.teamView; break;
        case Rule::RandomStart: ggs.randomStartPosition = !ggs.randomStartPosition; break;
    }
    SendRules();
}

void dskParty::SendRules()
{
    ++pendingRules_;
    lobbyController_->changeGlobalGameSettings(rules_);
    UpdateRules();
}

void dskParty::OpenRules(const bool open)
{
    if(!ordinary_ || open == rulesOpen_)
        return;
    rulesOpen_ = open;
    for(unsigned i = 0; i < seats_.size(); ++i)
    {
        if(auto* card = getCtrl<Window>(ID_Seat + i)) // none online
            card->setVisible(!open && i < shownSeats_);
    }
    getCtrl<Window>(ID_Start)->setVisible(!open && !coPlayer_); // a co-player has no Start or Ready
    getCtrl<Window>(ID_Rules)->setVisible(!open);
    getCtrl<Window>(ID_Hint)->setVisible(!open && !online_);
    if(online_)
    {
        for(unsigned id = ID_Net; id <= ID_ChatSend; ++id)
        {
            if(auto* control = getCtrl<Window>(id))
                control->setVisible(!open);
        }
        if(auto* wz = getCtrl<Window>(ID_Warpzone))
            wz->setVisible(!open && WarpzoneHostable());
        if(auto* watchers = getCtrl<Window>(ID_WzSpectators))
            watchers->setVisible(!open && WarpzoneRoomOpen());
    }
    for(unsigned i = 0; i <= ID_RuleLast - ID_Rule; ++i)
    {
        getCtrl<Window>(ID_RuleLabel + i)->setVisible(open);
        getCtrl<Window>(ID_Rule + i)->setVisible(open);
    }
    getCtrl<Window>(ID_RulesDone)->setVisible(open);
    UpdateRules();
    UpdateCoop();
    Layout();
    // The host's controller lands on the first rule, and back on Rules when the drawer closes.
    auto& focus = WINDOWMANAGER.GetPadInput().GetFocus(0);
    if(focus.isActive())
        focus.FocusCtrl(open ? FirstRule() : getCtrl<Window>(ID_Rules));
}

Window* dskParty::FirstRule()
{
    // Tribes is disabled on a one-tribe map; focus must not stay on the hidden Rules button.
    for(unsigned id = ID_Rule; id <= ID_RuleLast; ++id)
    {
        if(getCtrl<ctrlButton>(id)->getEnabled())
            return getCtrl<Window>(id);
    }
    return getCtrl<Window>(ID_RulesDone);
}

void dskParty::OnSeatPressed(const unsigned seat, const unsigned slot)
{
    // Start validated these seats; a join or stand-up after it would load a party nobody checked.
    if(countdown_)
        return;
    if(seats_.Press(seat, WINDOWMANAGER.GetPadInput().GetActingDevice(), slot))
        UpdateCards();
}

bool dskParty::Msg_PadCommand(const unsigned slot, const PadButton button)
{
    // A previous button of this batch may have opened a question; it owns the input now.
    if(WINDOWMANAGER.getTopMostWindow() || WINDOWMANAGER.IsSwitchPending())
        return true;
    if(rulesOpen_)
    {
        // The drawer is the host's; guests wait on their (hidden) cards meanwhile.
        if(slot != 0)
            return true;
        if(button == PadButton::B || button == PadButton::Start)
        {
            OpenRules(false);
            return true;
        }
        const auto* focused = WINDOWMANAGER.GetPadInput().GetFocus(0).GetFocused();
        const unsigned id = focused ? focused->getID() : 0u;
        if((button == PadButton::DpadLeft || button == PadButton::DpadRight) && id >= ID_Rule && id <= ID_RuleLast)
        {
            const auto rule = static_cast<Rule>(id - ID_Rule);
            if(rule != Rule::Options)
                StepRule(rule, button == PadButton::DpadRight);
            return true;
        }
        return false; // up/down/A: the page's ordinary focus and buttons
    }
    if(button == PadButton::Start)
    {
        // Starting acts for everybody, so it belongs to the host seat's controller like leaving does.
        if(slot != 0)
            return false;
        start();
        return true;
    }
    if(button == PadButton::B)
    {
        const unsigned mySeat = seats_.SeatOfDevice(WINDOWMANAGER.GetPadInput().GetActingDevice());
        if(mySeat > 0 && mySeat < seats_.size())
        {
            OnSeatPressed(mySeat, slot); // B on an own seat = stand up
            return true;
        }
        if(slot != 0)
            return false; // a controller without a seat must not end the game for all
        AskToLeave();
        return true;
    }
    if(online_ && slot != 0)
    {
        // Further players in front of this screen (F7e2): A takes a seat, B (above) leaves it. The page itself, its
        // cards, chat and Start belong to whoever controls this computer's player.
        if(button == PadButton::A
           && seats_.SeatOfDevice(WINDOWMANAGER.GetPadInput().GetActingDevice()) == seats_.size())
        {
            for(unsigned i = 1; i < seats_.size(); ++i)
            {
                if(!seats_[i].taken && seats_.IsJoinable(i))
                {
                    OnSeatPressed(i, slot);
                    break;
                }
            }
        }
        return true;
    }
    if(online_)
        return HandleNetCardInput(button);
    if(seats_.empty())
        return false;
    return HandleCardInput(slot, button);
}

bool dskParty::msgKeyDown(const KeyEvent& ke)
{
    if(ke.kt == KeyType::Escape)
    {
        if(rulesOpen_)
            OpenRules(false);
        else
            AskToLeave();
        return true;
    }
    return false;
}

Window* dskParty::GetPadEntryCtrl(const unsigned slot)
{
    if(rulesOpen_ && slot == 0)
        return FirstRule();
    if(slot == 0 || seats_.empty())
        return dskFrontEndPage::GetPadEntryCtrl(slot);
    if(online_)
        return nullptr; // a local guest online has no card to stand on; its A and B work anywhere
    const auto& router = WINDOWMANAGER.GetPadInput().GetRouter();
    for(unsigned i = 1; i < seats_.size(); ++i)
    {
        if(seats_[i].taken && seats_[i].device != InvalidPadDevice && router.GetSlot(seats_[i].device) == slot)
            return getCtrl<Window>(ID_Seat + i);
    }
    // A newcomer starts on the first free seat, where pressing A joins.
    for(unsigned i = 1; i < seats_.size(); ++i)
    {
        if(!seats_[i].taken && seats_.IsJoinable(i))
            return getCtrl<Window>(ID_Seat + i);
    }
    return getCtrl<Window>(ID_Seat + 1);
}

void dskParty::OnChoose(const unsigned ctrl_id)
{
    if(ctrl_id == ID_Start)
        start();
    else if(ctrl_id == ID_Rules)
        OpenRules(true);
    else if(ctrl_id == ID_RulesDone)
        OpenRules(false);
    else if(ctrl_id == ID_ChatSend)
        sendChat();
    else if(ctrl_id == ID_Warpzone && WarpzoneHostable())
    {
        auto& bridge = warpzone::Bridge::get();
        const auto state = bridge.GetStatus().state;
        if(state == warpzone::State::Hosting || state == warpzone::State::Opening)
            bridge.Leave();
        else if(hostOnArrival_ && warpzone::warp::OnlineWarp())
        {
            // Online warp: open, nobody has to be let in; listed for the launcher's Host button, unlisted for a
            // switch (the guests get its code with it).
            warpzone::Bridge::get().HostOpen(GAMECLIENT.GetServerPort(), 16, getCtrl<ctrlText>(ID_Map)->getText(),
                                             SETTINGS.lobby.name, warpzone::warp::WarpRoomVisibility());
        } else if(hostOnArrival_)
            OpenWarpzoneRoom("public"); // the launcher's Host button: as before, open to everyone
        else
        {
            // Who may see it (B9): everyone (they knock), or only this account's friends (they come straight in).
            auto box =
              std::make_unique<iwMsgbox>(_("Warpzone room"), _("Who may find this game on Warpzone?"), this,
                                         MsgboxButton::YesNoCancel, MsgboxIcon::QuestionGreen, ID_mbRoomVisibility);
            box->SetButtonText(0, _("Everyone"));
            box->SetButtonText(1, _("Friends only"));
            WINDOWMANAGER.show(std::move(box));
        }
        UpdateWarpzone();
    } else if(ctrl_id == ID_WzSpectators && WarpzoneRoomOpen())
    {
        auto& bridge = warpzone::Bridge::get();
        bridge.SetSpectatorsAllowed(!bridge.SpectatorsAllowed());
        getCtrl<ctrlTextButton>(ID_WzSpectators)->setText(SpectatorsText());
    } else if(ctrl_id == ID_Coop && host_)
    {
        if(!countdown_)
            lobbyController_->SetCoopMembersAllowed(!GAMECLIENT.AreCoopMembersAllowed());
    } else if(ctrl_id >= ID_Net && ctrl_id <= ID_NetLast && online_)
    {
        const unsigned playerId = ctrl_id - ID_Net;
        if(playerId == localPlayerId_ && !GAMECLIENT.IsCoopMember())
        {
            // A or a click on the own card: the next value of its selected row (the D-pad steps both ways).
            if(countdown_)
                return;
            auto& model = getCtrl<ctrlLobbyPlayerCard>(ctrl_id)->GetModel();
            model.UpdateSnapshot(NetCardSnapshot(playerId));
            if(const auto proposal = model.ProposeValue(true))
                ApplyValue(model, playerId, *proposal);
        } else if(host_ && !countdown_ && gameLobby_->getPlayer(playerId).ps == PlayerState::Occupied)
        {
            // Somebody who never gets ready would otherwise hold up the game for everyone.
            removeTarget_ = playerId;
            WINDOWMANAGER.show(std::make_unique<iwMsgbox>(
              _("Remove player"), helpers::format(_("Remove %1% from the game?"), gameLobby_->getPlayer(playerId).name),
              this, MsgboxButton::YesNo, MsgboxIcon::QuestionRed, ID_mbRemove));
        }
    } else if(ctrl_id == ID_Coop)
    {
        const auto leaders = coop::lobby::leaderCandidates(*gameLobby_, localPlayerId_);
        if(!leaders.empty() && GAMECLIENT.AreCoopMembersAllowed() && !GAMECLIENT.IsCoopSwitchPending())
        {
            GAMECLIENT.JoinCoopMember(static_cast<uint8_t>(leaders.front()));
            UpdateCoop(); // disabled until the server answered
        }
    } else if(ctrl_id >= ID_Rule && ctrl_id <= ID_RuleLast)
        StepRule(static_cast<Rule>(ctrl_id - ID_Rule), true); // A or a click: the next value
    else if(ctrl_id >= ID_Seat && ctrl_id <= ID_SeatLast)
    {
        // A mouse click carries no controller and is dropped by LocalSeats::Press: a seat without a controller
        // would be a player without input. A controller's A on a free card arrives here.
        const auto& input = WINDOWMANAGER.GetPadInput();
        const unsigned seat = ctrl_id - ID_Seat;
        const auto* card = getCtrl<ctrlLobbyPlayerCard>(ctrl_id);
        if(input.GetActingDevice() == InvalidPadDevice && seats_[seat].taken
           && card->GetModel().GetRow() == LobbyPlayerCardModel::Row::Profile)
        {
            // The mouse: a click steps to the next profile; on "+ New" it asks for the name, on "+ Link code"
            // for the code.
            if(seatOnNew_[seat] || seatOnLink_[seat])
                NameProfile(seat, InvalidPadDevice);
            else
                ApplyCardValue(seat, true);
        } else if(seats_.SeatOfDevice(input.GetActingDevice()) == seats_.size())
            OnSeatPressed(seat, input.GetActingSlot());
    }
}

void dskParty::SetReady(const bool ready)
{
    // A co-player has no readiness of its own: its player's counts.
    if(host_ || GAMECLIENT.IsCoopMember())
        return;
    auto& player = gameLobby_->getPlayer(localPlayerId_);
    if(player.isReady != ready)
    {
        player.isReady = ready;
        GAMECLIENT.commandSetReady(ready);
    }
    auto* button = getCtrl<ctrlTextButton>(ID_Start);
    const std::string text = ready ? _("Not Ready") : _("Ready");
    if(button->getText() != text)
        button->setText(text);
    UpdateNetCards();
}

void dskParty::UpdateCoop()
{
    auto* button = getCtrl<ctrlTextButton>(ID_Coop);
    if(!button)
        return;
    if(host_)
    {
        // The host decides whether others may join a tribe as co-players (several people, one tribe).
        button->setVisible(!rulesOpen_);
        button->setEnabled(!countdown_);
        const std::string text =
          GAMECLIENT.AreCoopMembersAllowed() ? _("Co-players: allowed") : _("Co-players: not allowed");
        if(button->getText() != text)
            button->setText(text);
        return;
    }
    // Like the classic lobby's co-player row: with the host's permission, play a player's tribe together with them.
    const auto leaders = coop::lobby::leaderCandidates(*gameLobby_, localPlayerId_);
    const bool show =
      GAMECLIENT.AreCoopMembersAllowed() && !GAMECLIENT.IsCoopMember() && !leaders.empty() && !rulesOpen_;
    button->setVisible(show);
    button->setEnabled(show && !GAMECLIENT.IsCoopSwitchPending());
    if(show)
    {
        const std::string text = helpers::format(_("Play %1%'s tribe"), gameLobby_->getPlayer(leaders.front()).name);
        if(button->getText() != text)
            button->setText(text);
    }
}

void dskParty::CI_CoopMembersChanged()
{
    // Our switch to co-play was accepted: from now on we act for the player we joined.
    if(online_ && GAMECLIENT.IsCoopMember() && !coPlayer_)
    {
        BecomeCoPlayer();
        Layout();
        return;
    }
    // ... or the other way round: our player's client left and we play its tribe on as that player (the hand-over)
    if(online_ && !GAMECLIENT.IsCoopMember() && coPlayer_)
    {
        coPlayer_ = false;
        localPlayerId_ = GAMECLIENT.getPlayerId();
        for(unsigned i = 0; i < MAX_PLAYERS; ++i)
            deleteCtrl(ID_Net + i);
        CreateNetCards();
        getCtrl<Window>(ID_Start)->setVisible(!rulesOpen_);
        UpdateModeText();
        UpdateCoop();
        Layout();
        return;
    }
    if(online_)
        UpdateNetCards();
    UpdateCoop();
}

void dskParty::BecomeCoPlayer()
{
    // A co-player plays its player's tribe (doc/coop/SharedPlayerSlot.md): no card of its own, no readiness, no
    // Start; the leader's card names it, and the chat and Leave stay.
    OpenRules(false); // the new cards belong under a closed drawer
    coPlayer_ = true;
    localPlayerId_ = GAMECLIENT.getPlayerId();
    for(unsigned i = 0; i < MAX_PLAYERS; ++i)
        deleteCtrl(ID_Net + i);
    CreateNetCards();
    getCtrl<Window>(ID_Start)->setVisible(false);
    SetEntryFocus(ID_ChatEdit);
    // Already on screen (the switch was accepted here): the controller must not stay on a hidden or deleted control.
    auto& focus = WINDOWMANAGER.GetPadInput().GetFocus(0);
    if(focus.GetRoot() == this)
    {
        const auto* focused = focus.GetFocused();
        if(!focused || !focused->isVisible() || (focused->getID() >= ID_Net && focused->getID() <= ID_NetLast))
            focus.FocusCtrl(getCtrl<Window>(ID_ChatEdit));
    }
    UpdateModeText();
    UpdateCoop();
}

void dskParty::start()
{
    if(coPlayer_)
        return;
    if(!host_)
    {
        SetReady(!gameLobby_->getPlayer(localPlayerId_).isReady);
        return;
    }
    if(countdown_)
    {
        // Online the countdown runs for seconds and someone may still be missing: the host can stop it.
        if(online_)
            lobbyController_->cancelCountdown();
        return;
    }
    OpenRules(false);
    if(online_)
    {
        const std::string waiting = NotReady();
        if(!waiting.empty())
        {
            WINDOWMANAGER.show(std::make_unique<iwMsgbox>(
              _("Not ready"), helpers::format(_("Waiting for these players to be ready: %1%"), waiting), this,
              MsgboxButton::Ok, MsgboxIcon::ExclamationRed, ID_mbInfo));
            return;
        }
    }
    if(ordinary_ && !CheckOptions())
        return;
    // Back from the warp menu's "Change mode" or "Players": this game is a warp game again.
    // Exactly this one start: a later, unrelated game from the menus is an ordinary one again.
    if(warpzone::warp::WarpReturn() && !online_)
    {
        warpzone::warp::SetWarpReturn(false);
        warpzone::warp::SetInWarpGame(true);
    }
    seats_.Sync();
    if(!seats_.PrepareForStart())
    {
        UpdateCards();
        WINDOWMANAGER.show(std::make_unique<iwMsgbox>(_("Error"), clientErrorToStr(ClientError::LocalPlayerSetup), this,
                                                      MsgboxButton::Ok, MsgboxIcon::ExclamationRed, ID_mbInfo));
        return;
    }
    auto& host = gameLobby_->getPlayer(localPlayerId_);
    if(!host.isReady)
    {
        host.isReady = true;
        GAMECLIENT.commandSetReady(true);
    }
    if(lua_)
        lua_->eventPlayerReady(localPlayerId_);
    if(ordinary_)
        ApplyOpponents();
    else if(online_)
        FillOpenSlots();
    countdown_ = true;
    UpdateRules();
    if(online_)
    {
        getCtrl<ctrlTextButton>(ID_Start)->setText(_("Cancel start"));
        UpdateCoop();
    }
    lobbyController_->startCountdown(5);
}

static_assert(static_cast<unsigned>(AI::Level::Easy) == static_cast<unsigned>(dskParty::Opponents::Easy)
              && static_cast<unsigned>(AI::Level::Hard) == static_cast<unsigned>(dskParty::Opponents::Hard)
              && static_cast<unsigned>(AI::Level::Strong) == static_cast<unsigned>(dskParty::Opponents::Strong));

std::vector<unsigned> dskParty::OpponentSlots() const
{
    std::vector<unsigned> ids;
    for(unsigned id = 0; id < gameLobby_->getNumPlayers(); ++id)
    {
        if(id == localPlayerId_)
            continue;
        const auto seat = std::find_if(seats_.get().begin(), seats_.get().end(),
                                       [id](const frontend::LocalSeats::Seat& s) { return s.playerId == id; });
        if(seat != seats_.get().end() && seat->taken)
            continue;
        const auto& player = gameLobby_->getPlayer(id);
        // Online an open slot nobody joined is the host's to fill or close at Start, like a computer player.
        if(online_ && player.ps == PlayerState::Free)
        {
            ids.push_back(id);
            continue;
        }
        const bool computer = player.ps == PlayerState::AI && player.aiInfo.type == AI::Type::Default;
        // A seat stood up a moment ago still shows its placeholder until the server echoes the restore, which
        // it handles before anything sent after it.
        const bool restoring = seat != seats_.get().end() && player.ps == PlayerState::AI
                               && player.aiInfo.type == AI::Type::Dummy && seat->savedPs == PlayerState::AI
                               && seat->savedAi.type == AI::Type::Default;
        if(computer || restoring)
            ids.push_back(id);
    }
    return ids;
}

std::optional<dskParty::Opponents> dskParty::CurrentOpponents() const
{
    std::optional<Opponents> current;
    for(const unsigned id : OpponentSlots())
    {
        const auto& player = gameLobby_->getPlayer(id);
        const auto level = player.aiInfo.type == AI::Type::Dummy ? AI::Level::Easy : player.aiInfo.level;
        const auto opponents =
          player.ps == PlayerState::Free ? Opponents::None : static_cast<Opponents>(static_cast<unsigned>(level));
        if(current && *current != opponents)
            return std::nullopt; // the map script set different levels
        current = opponents;
    }
    return current.value_or(Opponents::None);
}

void dskParty::ApplyOpponents()
{
    // Untouched, the computer players stay as the map (or its script) set them up; open network slots are closed,
    // since the server starts no game with one.
    const bool chosen = opponentsChosen_ && IsRuleAllowed(Rule::Opponents);
    if(!chosen && !online_)
        return;
    for(const unsigned id : OpponentSlots())
    {
        const auto& player = gameLobby_->getPlayer(id);
        const bool open = player.ps == PlayerState::Free;
        if(!chosen && !open)
            continue;
        if(!chosen || opponents_ == Opponents::None)
        {
            // Reopened if the server refuses the start (CI_CancelCountdown), or the seat could not be joined again.
            closedByOpponents_.push_back({id, open ? PlayerState::Free : PlayerState::AI,
                                          player.aiInfo.type == AI::Type::Dummy || open ?
                                            AI::Info(AI::Type::Default, AI::Level::Easy) :
                                            player.aiInfo});
            lobbyController_->closeSlot(id);
        } else if(open)
        {
            closedByOpponents_.push_back({id, PlayerState::Free, AI::Info(AI::Type::Default, AI::Level::Easy)});
            lobbyController_->setPlayerState(
              id, PlayerState::AI,
              AI::Info(AI::Type::Default, static_cast<AI::Level>(static_cast<unsigned>(opponents_))));
        } else
        {
            const auto level = static_cast<AI::Level>(static_cast<unsigned>(opponents_));
            if(player.aiInfo.type != AI::Type::Default || player.aiInfo.level != level)
                lobbyController_->setPlayerState(id, PlayerState::AI, AI::Info(AI::Type::Default, level));
        }
    }
}

void dskParty::FillOpenSlots()
{
    // A campaign or save has no rules drawer: a tribe nobody joined plays on as a computer player (the server starts
    // no game with an open slot, and a saved tribe cannot be closed). Opened again if the start is refused.
    for(unsigned id = 0; id < gameLobby_->getNumPlayers(); ++id)
    {
        if(gameLobby_->getPlayer(id).ps != PlayerState::Free)
            continue;
        closedByOpponents_.push_back({id, PlayerState::Free, AI::Info(AI::Type::Default, AI::Level::Easy)});
        lobbyController_->setPlayerState(id, PlayerState::AI, AI::Info(AI::Type::Default, AI::Level::Easy));
    }
}

bool dskParty::CheckOptions()
{
    if(forceOptions_)
        return true;
    const GlobalGameSettings& ggs = rules_;
    if(ggs.objective == GameObjective::EconomyMode && !ggs.isEnabled(AddonId::PEACEFULMODE))
    {
        WINDOWMANAGER.show(std::make_unique<iwMsgbox>(
          _("Economy mode"),
          _("You chose the economy mode. In economy mode the player or team that collects the most of certain goods "
            "wins (check the Economic progress window in game).\n\n"
            "Some players like to play this objective in peaceful mode. Would you like to adjust settings for a "
            "peaceful game?\n"
            "Choosing Yes will activate peaceful mode, ban catapults and disable buildings receiving coins by default. "
            "After clicking Yes you will be able to review the changes and then start the game by clicking the Start "
            "game button again.\n"
            "Choosing No will start the game without any changes."),
          this, MsgboxButton::YesNoCancel, MsgboxIcon::QuestionGreen, ID_mbEconomy));
        return false;
    }
    if(ggs.isEnabled(AddonId::PEACEFULMODE)
       && (ggs.objective == GameObjective::Conquer3_4 || ggs.objective == GameObjective::TotalDomination))
    {
        WINDOWMANAGER.show(std::make_unique<iwMsgbox>(
          _("Peaceful mode"),
          _("You chose a war based victory condition but peaceful mode is still active. Would you like to deactivate "
            "peaceful mode before you start? Choosing No will start the game, Yes will let you review the changes."),
          this, MsgboxButton::YesNoCancel, MsgboxIcon::QuestionRed, ID_mbPeaceful));
        return false;
    }
    return true;
}

bool dskParty::goBack()
{
    if(rulesOpen_)
    {
        OpenRules(false);
        return true;
    }
    return dskFrontEndPage::goBack();
}

bool dskParty::OnBackAtRoot()
{
    AskToLeave();
    return true;
}

void dskParty::AskToLeave()
{
    // Leaving stops the hosted game; focus starts on "No" so a reflexive B, A stays here.
    WINDOWMANAGER.show(std::make_unique<iwMsgbox>(_("Return"), _("Do you really want to leave this game?"), this,
                                                  MsgboxButton::YesNo, MsgboxIcon::QuestionRed, ID_mbLeave));
}

void dskParty::Leave()
{
    GAMECLIENT.stop();
    WINDOWMANAGER.switchTo(frontend::MainMenu());
}

void dskParty::msgPaintBefore()
{
    dskFrontEndPage::msgPaintBefore();
    // An unplugged controller frees its seat; the cards follow.
    if(seats_.Sync())
        UpdateCards();
    // Seat 1's account owns the save data (progress, savegames, options): switch when it picks another. Before a
    // warp start, so the game it opens is saved to the right account.
    if(!seats_.empty() && seats_[0].taken)
    {
        if(const auto* profile = SETTINGS.profiles.find(seatProfile_[0]))
            warpzone::accounts::FollowSeat1(profile->accountId);
    }
    // Warp mode opened this page: straight into the game.
    if(!autoStartChecked_)
    {
        autoStartChecked_ = true;
        if(warpzone::warp::TakeAutoStart() && host_ && !online_)
        {
            warpzone::warp::SetInWarpGame(true); // START/ESC in the game open the warp menu
            if(ordinary_)
            {
                // A new warp match: the computer players of the players' last one (or easy ones).
                opponents_ = static_cast<Opponents>(
                  std::min(warpzone::warp::NewGameSettings().aiLevel, static_cast<unsigned>(Opponents::None)));
                opponentsChosen_ = true;
            }
            start();
        }
        if(online_ && warpzone::warp::OnlineWarp())
        {
            onlineWarp_ = true;
            if(host_ && ordinary_)
            {
                // The computer players of the players' last new match (or easy ones).
                opponents_ = static_cast<Opponents>(
                  std::min(warpzone::warp::NewGameSettings().aiLevel, static_cast<unsigned>(Opponents::None)));
                opponentsChosen_ = true;
                UpdateRules();
            }
        }
    }
    if(onlineWarp_)
        UpdateOnlineWarp();
    UpdateWarpzone();
    UpdateAccounts();
}

void dskParty::SyncAccounts()
{
    auto& profiles = SETTINGS.profiles;
    // Names may change (a claimed or linked name): a seat keeps its account, not its old name.
    std::array<std::string, MAX_LOCAL_SEATS> ids;
    for(unsigned i = 0; i < seatProfile_.size(); ++i)
    {
        if(const auto* profile = profiles.find(seatProfile_[i]))
            ids[i] = profile->accountId;
    }
    if(!warpzone::accounts::SyncProfiles(profiles))
        return;
    for(unsigned i = 0; i < seatProfile_.size(); ++i)
    {
        if(ids[i].empty())
            continue;
        const auto* profile = profiles.FindAccount(ids[i]);
        seatProfile_[i] = profile ? profile->name : std::string();
    }
    SETTINGS.save();
    UpdateCards();
}

void dskParty::UpdateAccounts()
{
    // Only this page's calls: a download belongs to the load page.
    auto result = warpzone::accounts::TakeResult(warpzone::accounts::Job::Reconcile);
    if(!result)
        result = warpzone::accounts::TakeResult(warpzone::accounts::Job::Link);
    if(!result || online_)
        return;
    if(result->job == warpzone::accounts::Job::Reconcile)
    {
        // Names claimed (or found taken): show them as they are now.
        SyncAccounts();
        return;
    }
    if(result->job != warpzone::accounts::Job::Link)
        return;
    const unsigned seat = linkSeat_;
    if(!result->ok)
    {
        UpdateCards();
        WINDOWMANAGER.show(
          std::make_unique<iwMsgbox>(_("Profile"), helpers::format(_("The link code did not work: %1%"), result->error),
                                     this, MsgboxButton::Ok, MsgboxIcon::ExclamationRed, ID_mbInfo));
        return;
    }
    SyncAccounts();
    // The seat that entered the code gets the account, unless somebody else sits there now or has it already.
    const auto* linked = SETTINGS.profiles.FindAccount(result->accountId);
    if(linked && seat < seats_.size() && seats_[seat].taken && seats_[seat].device == linkDevice_ && seatOnLink_[seat]
       && !helpers::contains(seatProfile_, linked->name))
        ChooseProfile(seat, *SETTINGS.profiles.IndexOf(linked->name) + 1);
    else
        UpdateCards();
}

void dskParty::RemoveAccount(const std::string& id)
{
    auto& profiles = SETTINGS.profiles;
    const auto* profile = profiles.FindAccount(id);
    if(!profile)
        return;
    const std::string name = profile->name;
    std::string error;
    if(!warpzone::accounts::remove(id, &error))
    {
        WINDOWMANAGER.show(std::make_unique<iwMsgbox>(_("Profile"),
                                                      helpers::format(_("Could not remove the account: %1%"), error),
                                                      this, MsgboxButton::Ok, MsgboxIcon::ExclamationRed, ID_mbInfo));
        return;
    }
    for(auto& seatProfile : seatProfile_)
    {
        if(seatProfile == name)
            seatProfile.clear();
    }
    SyncAccounts();
}

void dskParty::UpdateOnlineWarp()
{
    if(coPlayer_ || countdown_)
        return;
    const auto now = std::chrono::steady_clock::now();
    if(!host_)
    {
        // A guest is ready as soon as it is in (again after the server reset it): the host starts the match.
        if(!gameLobby_->getPlayer(localPlayerId_).isReady && now - warpTriedAt_ > std::chrono::seconds(1))
        {
            warpTriedAt_ = now;
            SetReady(true);
        }
        return;
    }
    // The host starts once guests are in and all are ready: at once when every open seat is taken, else after
    // a few quiet seconds (a switch brings everybody within moments; a new match fills the rest with computers).
    unsigned guests = 0, open = 0;
    for(unsigned id = 0; id < gameLobby_->getNumPlayers(); ++id)
    {
        const auto& player = gameLobby_->getPlayer(id);
        if(id != localPlayerId_ && player.ps == PlayerState::Occupied)
            ++guests;
        else if(player.ps == PlayerState::Free)
            ++open;
    }
    const unsigned members = static_cast<unsigned>(GAMECLIENT.GetCoopMembers().size());
    if(guests + members != warpGuests_)
    {
        warpGuests_ = guests + members;
        warpGuestsSince_ = now;
    }
    if(warpGuests_ == 0 || !NotReady().empty())
        return;
    // In a seamless switch every guest's game loads in parallel and joins when it is done: give them longer.
    const auto quiet = warpzone::standby::Active() ? std::chrono::seconds(30) : std::chrono::seconds(4);
    if(open > 0 && now - warpGuestsSince_ < quiet)
        return;
    // Once, then again only after a pause and with no question open (a refused start must not repeat each frame).
    if(WINDOWMANAGER.getTopMostWindow() || now - warpTriedAt_ < std::chrono::seconds(5))
        return;
    warpTriedAt_ = now;
    warpzone::warp::SetInWarpGame(true);
    forceOptions_ = true; // the rules of the players' last match: no economy/peace questions
    start();
    forceOptions_ = false;
}

bool dskParty::WarpzoneHostable() const
{
    return online_ && host_ && serverType_ != ServerType::Local
           && warpzone::Bridge::get().GetStatus().state != warpzone::State::Unavailable;
}

bool dskParty::WarpzoneRoomOpen() const
{
    if(!WarpzoneHostable())
        return false;
    const auto state = warpzone::Bridge::get().GetStatus().state;
    return state == warpzone::State::Hosting || state == warpzone::State::Opening;
}

std::string dskParty::SpectatorsText() const
{
    const auto& bridge = warpzone::Bridge::get();
    if(!bridge.SpectatorsAllowed())
        return _("Spectators: no");
    const unsigned watching = bridge.GetStatus().spectators;
    return watching ? helpers::format(_("Spectators: yes (%1%)"), watching) : _("Spectators: yes");
}

void dskParty::OpenWarpzoneRoom(const std::string& visibility)
{
    if(!WarpzoneHostable())
        return;
    warpzone::Bridge::get().Host(GAMECLIENT.GetServerPort(), 16, getCtrl<ctrlText>(ID_Map)->getText(), true,
                                 SETTINGS.lobby.name, visibility);
    UpdateWarpzone();
}

void dskParty::UpdateWarpzone()
{
    if(!WarpzoneHostable())
        return;
    auto& bridge = warpzone::Bridge::get();
    const auto status = bridge.GetStatus();
    if(status.revision != wzRevision_)
    {
        wzRevision_ = status.revision;
        auto* button = getCtrl<ctrlTextButton>(ID_Warpzone);
        const bool open = status.state == warpzone::State::Hosting || status.state == warpzone::State::Opening;
        const std::string text = open ? _("Close Warpzone room") : _("Open Warpzone room");
        if(button->getText() != text)
            button->setText(text);
        auto* watchers = getCtrl<ctrlTextButton>(ID_WzSpectators);
        const bool showWatchers = open && getCtrl<Window>(ID_Warpzone)->isVisible();
        if(watchers->getText() != SpectatorsText())
            watchers->setText(SpectatorsText());
        if(watchers->isVisible() != showWatchers)
        {
            watchers->setVisible(showWatchers);
            Layout();
        }
        auto* address = getCtrl<ctrlText>(ID_Address);
        const std::string join = JoinText();
        if(address->getText() != join)
            address->setText(join);
    }
    // One guest at a time asks to come in; the next knock waits until this one is answered.
    if(wzKnock_.empty() && !countdown_)
    {
        if(const auto knock = bridge.TakeKnock())
        {
            wzKnock_ = knock->id;
            WINDOWMANAGER.show(std::make_unique<iwMsgbox>(
              _("Warpzone"), helpers::format(_("%1% wants to join this game. Let them in?"), knock->username), this,
              MsgboxButton::YesNo, MsgboxIcon::QuestionGreen, ID_mbKnock));
        }
    }
}

void dskParty::msgMsgBoxResult(const unsigned msgbox_id, const MsgboxResult mbr)
{
    if((msgbox_id == ID_mbLeave && mbr == MsgboxResult::Yes) || msgbox_id == ID_mbError)
        Leave();
    else if(msgbox_id == ID_mbRemoveAccount)
    {
        if(mbr == MsgboxResult::Yes && !countdown_)
            RemoveAccount(removeAccount_);
        removeAccount_.clear();
    } else if(msgbox_id == ID_mbRoomVisibility)
    {
        if(mbr == MsgboxResult::Yes)
            OpenWarpzoneRoom("public");
        else if(mbr == MsgboxResult::No)
            OpenWarpzoneRoom("friends");
    } else if(msgbox_id == ID_mbKnock)
    {
        warpzone::Bridge::get().AnswerKnock(wzKnock_, mbr == MsgboxResult::Yes);
        wzKnock_.clear();
    } else if(msgbox_id == ID_mbRemove && mbr == MsgboxResult::Yes)
    {
        // The slot may have changed while the question was open; only remove who was asked about.
        if(removeTarget_ < gameLobby_->getNumPlayers() && !countdown_
           && gameLobby_->getPlayer(removeTarget_).ps == PlayerState::Occupied)
            lobbyController_->setPlayerState(removeTarget_, PlayerState::Free, AI::Info()); // the server kicks
    } else if(msgbox_id == CGI_ADDONS && mbr == MsgboxResult::Yes)
    {
        // iwAddons wrote the host's rules in place; send them like every other rule.
        SendRules();
    } else if(msgbox_id == ID_mbEconomy || msgbox_id == ID_mbPeaceful)
    {
        auto& ggs = rules_;
        if(mbr == MsgboxResult::Yes)
        {
            // Yes = adjust and review, exactly as in the classic lobby; Start again starts.
            if(msgbox_id == ID_mbEconomy)
            {
                ggs.setSelection(AddonId::PEACEFULMODE, true);
                ggs.setSelection(AddonId::NO_COINS_DEFAULT, true);
                ggs.setSelection(AddonId::NO_ARMOR_DEFAULT, true);
                ggs.setSelection(AddonId::LIMIT_CATAPULTS, 2);
            } else
                ggs.setSelection(AddonId::PEACEFULMODE, false);
            SendRules();
        } else if(mbr == MsgboxResult::No)
        {
            forceOptions_ = true;
            start();
            forceOptions_ = false;
        }
    }
}

void dskParty::CI_GGSChanged(const GlobalGameSettings& /*ggs*/)
{
    if(pendingRules_ > 0)
        --pendingRules_;
    if(pendingRules_ == 0)
        rules_ = gameLobby_->getSettings();
    UpdateRules();
    // The rules changed: a joined player confirms again, as in the classic lobby.
    SetReady(false);
}

void dskParty::CI_Error(const ClientError ce)
{
    WINDOWMANAGER.show(std::make_unique<iwMsgbox>(_("Error"), clientErrorToStr(ce), this, MsgboxButton::Ok,
                                                  MsgboxIcon::ExclamationRed, ID_mbError));
}

void dskParty::CI_GameLoading(std::shared_ptr<Game> game)
{
    // Who earns achievements in this game (B10): the accounts of the seats played here.
    std::vector<std::pair<unsigned, std::string>> accounts;
    for(unsigned i = 0; i < seats_.size() && i < seatProfile_.size(); ++i)
    {
        if(!seats_[i].taken)
            continue;
        const auto* profile = SETTINGS.profiles.find(seatProfile_[i]);
        accounts.emplace_back(seats_[i].playerId,
                              profile && !profile->accountId.empty() ? profile->accountId : "primary");
    }
    warpzone::achievements::SetSeatAccounts(accounts);
    if(onlineWarp_)
        warpzone::warp::SetInWarpGame(true); // START/ESC open the warp menu, for guests too
    // Warp starts a new match with the same map and computers next time (unless it continues a save).
    // Not from a standby: if the switch is called off, the players' state must stay as it was.
    if(host_ && ordinary_ && warpzone::warp::InWarpGame() && !warpzone::standby::Active() && GAMECLIENT.GetHostedMap())
    {
        const auto& map = *GAMECLIENT.GetHostedMap();
        const auto level = CurrentOpponents();
        warpzone::warp::RememberNewGame(map.map_path.string(), map.lua_path ? map.lua_path->string() : std::string(),
                                        static_cast<unsigned>(level.value_or(opponents_)));
    }
    WINDOWMANAGER.switchTo(std::make_unique<dskGameLoader>(std::move(game)));
}

void dskParty::CI_PlayerDataChanged(unsigned /*playerId*/)
{
    UpdateCards();
    if(online_)
    {
        UpdateNetCards();
        UpdateModeText(); // a co-player's line names its player
    }
    UpdateRules();
}

void dskParty::CI_ReadyChanged(const unsigned playerId, const bool ready)
{
    // As in the classic lobby: the script hears of the other players' readiness; the host's is sent on Start.
    if(ready && lua_ && host_ && playerId != localPlayerId_)
        lua_->eventPlayerReady(playerId);
    if(online_)
    {
        UpdateNetCards();
        UpdateCoop();
    }
}

void dskParty::CI_NewPlayer(const unsigned playerId)
{
    // The constructor's AI slots come back as joins too; the mission script hears of them as in the lobby.
    if(lua_ && host_)
        lua_->eventPlayerJoined(playerId);
    UpdateCards();
    if(online_)
    {
        UpdateNetCards();
        UpdateCoop();
    }
}

void dskParty::CI_PlayerLeft(const unsigned playerId)
{
    if(lua_ && host_)
        lua_->eventPlayerLeft(playerId);
    UpdateCards();
    if(online_)
    {
        UpdateNetCards();
        UpdateCoop();
    }
}

void dskParty::CI_PlayersSwapped(const unsigned player1, const unsigned player2)
{
    if(player1 == localPlayerId_)
        localPlayerId_ = player2;
    else if(localPlayerId_ == player2)
        localPlayerId_ = player1;
    seats_.OnPlayersSwapped(player1, player2);
    UpdateCards();
    if(online_)
    {
        // Only our own card is editable, and it moved with us.
        for(unsigned i = 0; i < gameLobby_->getNumPlayers() && i < MAX_PLAYERS; ++i)
            deleteCtrl(ID_Net + i);
        CreateNetCards();
        UpdateModeText();
        Layout();
    }
}

void dskParty::CI_CancelCountdown(const bool error)
{
    countdown_ = false;
    // The start was refused: the tribes closed for it become computer players again, so their seats stay joinable.
    for(const auto& restore : closedByOpponents_)
        lobbyController_->setPlayerState(restore.id, restore.ps, restore.ai);
    closedByOpponents_.clear();
    UpdateRules();
    if(online_)
    {
        if(host_)
            getCtrl<ctrlTextButton>(ID_Start)->setText(_("Start game"));
        UpdateCoop();
        getCtrl<ctrlChat>(ID_Chat)->addMessage("", "", 0, _("Start aborted"), 0xFFFFCC00);
    }
    if(error)
    {
        WINDOWMANAGER.show(std::make_unique<iwMsgbox>(
          _("Error"),
          online_ ? _("Game can only be started as soon as everybody has a unique color,everyone is "
                      "ready and all free slots are closed.") :
                    _("The game could not be started."),
          this, MsgboxButton::Ok, MsgboxIcon::ExclamationRed, ID_mbInfo));
    }
}

void dskParty::CI_Chat(const unsigned playerId, const ChatDestination /*cd*/, const std::string& msg)
{
    if(!online_ || playerId >= gameLobby_->getNumPlayers())
        return;
    const auto& player = gameLobby_->getPlayer(playerId);
    getCtrl<ctrlChat>(ID_Chat)->addMessage(s25util::Time::formatTime("(%H:%i:%s)"), player.name, player.color, msg,
                                           COLOR_YELLOW);
}

void dskParty::CI_Countdown(const unsigned remainingTimeInSec)
{
    if(!online_)
        return;
    getCtrl<ctrlChat>(ID_Chat)->addMessage("", "", 0,
                                           remainingTimeInSec > 0 ?
                                             helpers::format(_("Starting in %1%..."), remainingTimeInSec) :
                                             std::string(_("Starting game, please wait")),
                                           0xFFFFBB00);
}

void dskParty::CI_PingChanged(unsigned /*playerId*/, unsigned short /*ping*/)
{
    if(online_)
    {
        UpdateNetCards();
        UpdateCoop();
    }
}
