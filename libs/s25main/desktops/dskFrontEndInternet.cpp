// Copyright (C) 2026 s25coop contributors
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "dskFrontEndInternet.h"
#include "dskFrontEndWatch.h"
#include "Loader.h"
#include "RTTR_Version.h"
#include "Settings.h"
#include "WindowManager.h"
#include "controls/ctrlButton.h"
#include "controls/ctrlChat.h"
#include "controls/ctrlCheck.h"
#include "controls/ctrlEdit.h"
#include "controls/ctrlTable.h"
#include "controls/ctrlText.h"
#include "desktops/dskFrontEndConnect.h"
#include "desktops/dskFrontEndHost.h"
#include "desktops/dskLobby.h"
#include "helpers/containerUtils.h"
#include "ingameWindows/iwMsgbox.h"
#include "input/MenuPadInput.h"
#include "mygettext/mygettext.h"
#include "ogl/glFont.h"
#include "liblobby/LobbyClient.h"
#include "s25util/StringConversion.h"
#include "s25util/colors.h"
#include "s25util/md5.hpp"
#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <set>

namespace {
bool storedHash(const std::string& password)
{
    return password.size() == 36 && password.compare(0, 4, "md5:") == 0;
}

std::string endpoint(const LobbyServerInfo& server)
{
    // Include the endpoint: a reused lobby id must not retarget a selected row.
    return std::to_string(server.getId()) + ":" + server.getHost() + ":" + std::to_string(server.getPort());
}
} // namespace

dskFrontEndInternet::dskFrontEndInternet() : dskFrontEndPage(_("Internet Lobby")), loggedIn_(LOBBYCLIENT.isLoggedIn())
{
    addText(ID_UserLabel, DrawPoint(0, 0), _("Username:"), COLOR_YELLOW, FontStyle{}, NormalFont);
    addText(ID_PasswordLabel, DrawPoint(0, 0), _("Password:"), COLOR_YELLOW, FontStyle{}, NormalFont);
    auto* user = addEdit(ID_User, DrawPoint(0, 0), Extent(1, 1), TextureColor::Green2, NormalFont, 30);
    auto* password = addEdit(ID_Password, DrawPoint(0, 0), Extent(1, 1), TextureColor::Green2, NormalFont, 0, true);
    user->SetControllerKeyboardEnabled();
    password->SetControllerKeyboardEnabled();
    user->setText(SETTINGS.lobby.name);
    savedPasswordHash_ = storedHash(SETTINGS.lobby.password) ? SETTINGS.lobby.password.substr(4) : "";
    password->setText(savedPasswordHash_.empty() ? SETTINGS.lobby.password : savedPasswordHash_);
    addCheckBox(ID_SavePassword, DrawPoint(0, 0), Extent(1, 1), TextureColor::Grey, _("Save Password?"), NormalFont)
      ->setChecked(SETTINGS.lobby.savePassword);
    addCheckBox(ID_Ipv6, DrawPoint(0, 0), Extent(1, 1), TextureColor::Grey, _("Use IPv6:"), NormalFont)
      ->setChecked(SETTINGS.server.ipv6);
    for(const auto& item : std::array<std::pair<unsigned, std::string>, 7>{{{ID_Login, _("Connect")},
                                                                            {ID_Register, _("Register")},
                                                                            {ID_Join, _("Join Game")},
                                                                            {ID_Refresh, _("Refresh")},
                                                                            {ID_Host, _("Create Game")},
                                                                            {ID_Logout, _("Disconnect")},
                                                                            {ID_Send, _("Send")}}})
    {
        addTextButton(item.first, DrawPoint(0, 0), Extent(1, 1), TextureColor::Green2, item.second, NormalFont);
    }
    using sort = ctrlTable::SortType;
    auto* servers = addTable(ID_Servers, DrawPoint(0, 0), Extent(500, 200), TextureColor::Grey, NormalFont,
                             {{_("Server"), 35, sort::String},
                              {_("Map"), 35, sort::String},
                              {_("Player"), 12, sort::String},
                              {_("Version"), 18, sort::String}});
    for(unsigned id = 1; id <= servers->getNumColumns(); ++id)
        servers->getCtrl<ctrlButton>(id)->setEnabled(false);
    addChatCtrl(ID_Chat, DrawPoint(0, 0), Extent(500, 100), TextureColor::Grey, NormalFont);
    addEdit(ID_Message, DrawPoint(0, 0), Extent(1, 1), TextureColor::Green2, NormalFont, 400)
      ->SetControllerKeyboardEnabled();
    addText(ID_Status, DrawPoint(0, 0), "", COLOR_YELLOW, FontStyle{}, NormalFont);
    addTimer(ID_Timer, std::chrono::seconds(5));
    // Warpzone rooms sit in the same table as the lobby's games; they need no lobby login.
    wzAvailable_ = warpzone::Bridge::get().GetStatus().state != warpzone::State::Unavailable;
    auto* code = addEdit(ID_WzCode, DrawPoint(0, 0), Extent(1, 1), TextureColor::Green2, NormalFont, 6);
    code->SetControllerKeyboardEnabled();
    addTextButton(ID_WzJoinCode, DrawPoint(0, 0), Extent(1, 1), TextureColor::Green2, _("Join Warpzone code"),
                  NormalFont);
    addTimer(ID_WzTimer, std::chrono::milliseconds(250));
    addTextButton(ID_WzWatch, DrawPoint(0, 0), Extent(1, 1), TextureColor::Green2, _("Watch"), NormalFont,
                  _("Watch the selected Warpzone game without playing, a little behind the players"));
    if(wzAvailable_)
        warpzone::Bridge::get().RequestRooms();
    user->setNotify();
    password->setNotify();
    LOBBYCLIENT.setProgramVersion(rttr::version::getReadableVersion());
    LOBBYCLIENT.addListener(this);
    if(loggedIn_)
    {
        if(LOBBYCLIENT.isIngame())
            LOBBYCLIENT.sendLeaveServer();
        LC_ServerList(LOBBYCLIENT.getServerList());
        LOBBYCLIENT.sendServerListRequest();
    }
    UpdateMode();
}

dskFrontEndInternet::~dskFrontEndInternet()
{
    LOBBYCLIENT.removeListener(this);
    if(!LOBBYCLIENT.isLoggedIn())
        LOBBYCLIENT.stop();
}

Window* dskFrontEndInternet::GetPadEntryCtrl(unsigned /*slot*/)
{
    if(!loggedIn_ && WarpzoneShown() && !endpoints_.empty())
        return getCtrl<Window>(ID_Servers);
    return getCtrl<Window>(loggedIn_ ? (endpoints_.empty() ? ID_Refresh : ID_Servers) : ID_User);
}

bool dskFrontEndInternet::WarpzoneShown() const
{
    return wzAvailable_ && !layoutUnavailable_;
}

void dskFrontEndInternet::setStatus(const std::string& text)
{
    status_ = text;
    getCtrl<ctrlText>(ID_Status)->setText(layoutUnavailable_ ? _("Reduce the UI scale or enlarge the window.") :
                                                               status_);
}

void dskFrontEndInternet::UpdateMode()
{
    Layout();
    WINDOWMANAGER.GetPadInput().ClearFocus();
}

void dskFrontEndInternet::OnLayout()
{
    const auto& area = GetFrame().content;
    layoutUnavailable_ = area.getSize().x < 480 || area.getSize().y < 250;
    for(unsigned id = ID_User; id <= ID_Send; ++id)
        getCtrl<Window>(id)->setVisible(!layoutUnavailable_ && ((id <= ID_Register) != loggedIn_));
    // Without the lobby the table still lists Warpzone rooms.
    for(const unsigned id : {ID_Servers, ID_Join})
        getCtrl<Window>(id)->setVisible(!layoutUnavailable_ && (loggedIn_ || wzAvailable_));
    for(const unsigned id : {ID_WzCode, ID_WzJoinCode, ID_WzWatch})
        getCtrl<Window>(id)->setVisible(WarpzoneShown());
    for(const unsigned id : {ID_UserLabel, ID_PasswordLabel})
        getCtrl<Window>(id)->setVisible(!layoutUnavailable_ && !loggedIn_);
    auto* status = getCtrl<ctrlText>(ID_Status);
    status->setPos(area.getOrigin());
    status->setMaxWidth(area.getSize().x);
    setStatus(status_);
    if(layoutUnavailable_)
        return;
    auto place = [this](unsigned id, const Rect& rect) {
        auto* control = this->getCtrl<Window>(id);
        control->setPos(rect.getOrigin());
        control->resize(rect.getSize());
    };
    const unsigned gap = frontend::itemGap;
    // The Warpzone code row: an edit for the 6 characters and its join button.
    // ... and the Watch button for the selected room at its end.
    auto placeCodeRow = [&](const Rect& row) {
        const unsigned buttonWidth = std::min(260u, row.getSize().x / 3);
        const unsigned watchWidth = std::min(160u, row.getSize().x / 4);
        const unsigned editWidth = row.getSize().x > buttonWidth + watchWidth + 2 * gap ?
                                     row.getSize().x - buttonWidth - watchWidth - 2 * gap :
                                     1;
        place(ID_WzCode, Rect(row.getOrigin(), Extent(editWidth, row.getSize().y)));
        place(ID_WzJoinCode, Rect(row.getOrigin() + DrawPoint(editWidth + gap, 0), Extent(buttonWidth, row.getSize().y)));
        place(ID_WzWatch, Rect(row.getOrigin() + DrawPoint(row.getSize().x - watchWidth, 0),
                               Extent(watchWidth, row.getSize().y)));
    };
    if(!loggedIn_)
    {
        constexpr std::array<unsigned, 7> rows{ID_User,  ID_Password, ID_SavePassword, ID_Ipv6,
                                               ID_Login, ID_Register, ID_Status};
        Rect loginArea = area;
        if(wzAvailable_)
        {
            // Lobby login on the left, Warpzone rooms (no login needed) on the right.
            const unsigned half = (area.getSize().x - gap) / 2;
            loginArea = Rect(area.getOrigin(), Extent(half, area.getSize().y));
            const Rect right(area.getOrigin() + DrawPoint(half + gap, 0), Extent(half, area.getSize().y));
            const unsigned tableHeight = right.getSize().y > 2 * (32 + gap) ? right.getSize().y - 2 * (32 + gap) : 1;
            place(ID_Servers, Rect(right.getOrigin(), Extent(half, tableHeight)));
            place(ID_Join, Rect(right.getOrigin() + DrawPoint(0, tableHeight + gap), Extent(half, 32)));
            placeCodeRow(Rect(right.getOrigin() + DrawPoint(0, tableHeight + 2 * gap + 32), Extent(half, 32)));
        }
        const auto rects = frontend::LayoutList(loginArea, rows.size(), 54, 680);
        for(unsigned i = 0; i < rows.size(); ++i)
            place(rows[i], rects[i]);
        for(const unsigned id : {ID_User, ID_Password})
        {
            auto* label = getCtrl<ctrlText>(id == ID_User ? ID_UserLabel : ID_PasswordLabel);
            const auto rect = getCtrl<Window>(id)->getBoundaryRect();
            label->setPos(rect.getOrigin());
            label->setMaxWidth(rect.getSize().x);
            const unsigned height = NormalFont->getHeight() + 4u;
            place(id, Rect(rect.getOrigin() + DrawPoint(0, height),
                           Extent(rect.getSize().x, rect.getSize().y > height ? rect.getSize().y - height : 1)));
        }
    } else
    {
        const unsigned codeRow = wzAvailable_ ? 32 + gap : 0;
        const unsigned tableHeight = (area.getSize().y - 156 - codeRow) * 2 / 3;
        place(ID_Servers, Rect(area.getOrigin(), Extent(area.getSize().x, tableHeight)));
        const unsigned width = (area.getSize().x - 3 * gap) / 4;
        for(unsigned i = 0; i < 4; ++i)
            place(ID_Join + i,
                  Rect(area.getOrigin() + DrawPoint(i * (width + gap), tableHeight + gap), Extent(width, 32)));
        if(wzAvailable_)
            placeCodeRow(Rect(area.getOrigin() + DrawPoint(0, tableHeight + gap + 40), Extent(area.getSize().x, 32)));
        const unsigned chatY = tableHeight + gap + 40 + codeRow;
        const unsigned chatHeight = area.getSize().y - chatY - 68;
        place(ID_Chat, Rect(area.getOrigin() + DrawPoint(0, chatY), Extent(area.getSize().x, chatHeight)));
        place(ID_Message,
              Rect(area.getOrigin() + DrawPoint(0, chatY + chatHeight + 4), Extent(area.getSize().x - 108, 28)));
        place(ID_Send,
              Rect(area.getOrigin() + DrawPoint(area.getSize().x - 100, chatY + chatHeight + 4), Extent(100, 28)));
        status->setPos(area.getOrigin() + DrawPoint(0, area.getSize().y - 24));
    }
    getCtrl<ctrlButton>(ID_Login)->setEnabled(!waiting_);
    UpdateJoin();
}

void dskFrontEndInternet::msgEditChange(unsigned /*id*/)
{
    setStatus("");
}

void dskFrontEndInternet::msgEditEnter(const unsigned id)
{
    if(id == ID_User)
    {
        getCtrl<ctrlEdit>(ID_User)->setFocus(false);
        getCtrl<ctrlEdit>(ID_Password)->setFocus();
    } else if(id == ID_Password)
        OnChoose(ID_Login);
    else if(id == ID_Message)
        OnChoose(ID_Send);
    else if(id == ID_WzCode)
        OnChoose(ID_WzJoinCode);
}

void dskFrontEndInternet::msgTimer(const unsigned id)
{
    auto& bridge = warpzone::Bridge::get();
    if(id == ID_WzTimer)
    {
        if(auto rooms = bridge.TakeRooms())
        {
            wzRooms_ = std::move(*rooms);
            RebuildTable();
        }
        return;
    }
    if(wzAvailable_)
        bridge.RequestRooms();
    if(loggedIn_ && LOBBYCLIENT.isLoggedIn() && !LOBBYCLIENT.isIngame())
        LOBBYCLIENT.sendServerListRequest();
}

void dskFrontEndInternet::login()
{
    if(waiting_)
        return;
    const auto user = getCtrl<ctrlEdit>(ID_User)->getText();
    auto password = getCtrl<ctrlEdit>(ID_Password)->getText();
    if(user.empty() || password.empty())
    {
        setStatus(_("Username and password are required."));
        return;
    }
    if(savedPasswordHash_.empty() || password != savedPasswordHash_)
        password = s25util::md5(password).toString();
    SETTINGS.lobby.name = user;
    SETTINGS.lobby.savePassword = getCtrl<ctrlCheck>(ID_SavePassword)->isChecked();
    SETTINGS.lobby.password = SETTINGS.lobby.savePassword ? "md5:" + password : "";
    SETTINGS.server.ipv6 = getCtrl<ctrlCheck>(ID_Ipv6)->isChecked();
    waiting_ = true;
    getCtrl<ctrlButton>(ID_Login)->setEnabled(false);
    setStatus(_("Connecting with Host..."));
    const auto port = validate::checkPort(LOADER.getTextN("client", 1));
    if(!port || !LOBBYCLIENT.login(LOADER.getTextN("client", 0), *port, user, password, SETTINGS.server.ipv6))
        LC_Status_Error(_("Connection failed!"));
}

void dskFrontEndInternet::LC_LoggedIn(const std::string& /*email*/)
{
    loggedIn_ = true;
    waiting_ = false;
    getCtrl<ctrlEdit>(ID_Password)->setText("");
    lobbyServers_.clear();
    selected_.clear();
    RebuildTable();
    setStatus("");
    UpdateMode();
    LOBBYCLIENT.sendServerListRequest();
}

void dskFrontEndInternet::LC_Status_Waiting()
{
    setStatus(_("Waiting for Reply..."));
}

void dskFrontEndInternet::LC_Status_Error(const std::string& error)
{
    waiting_ = false;
    getCtrl<ctrlButton>(ID_Login)->setEnabled();
    setStatus(error);
}

void dskFrontEndInternet::LC_Status_ConnectionLost()
{
    loggedIn_ = false;
    waiting_ = false;
    lobbyServers_.clear();
    selected_.clear();
    RebuildTable();
    UpdateMode();
    setStatus(_("Lost connection to lobby!"));
}

void dskFrontEndInternet::LC_Status_IncompleteMessage()
{
    LC_Status_ConnectionLost();
}

void dskFrontEndInternet::LC_ServerList(const LobbyServerList& servers)
{
    if(!loggedIn_)
        return;
    lobbyServers_.assign(servers.begin(), servers.end());
    RebuildTable();
}

void dskFrontEndInternet::RebuildTable()
{
    const auto preferred = selected_;
    endpoints_.clear();
    auto* table = getCtrl<ctrlTable>(ID_Servers);
    table->deleteAllItems();
    std::optional<unsigned> chosen;
    // Warpzone rooms first: no port forwarding, the relay reaches every host.
    if(wzAvailable_)
    {
        for(const auto& room : wzRooms_)
        {
            const std::string key = "wz:" + room.id;
            if(key == preferred)
                chosen = table->getNumRows();
            endpoints_.push_back(key);
            table->addRow({"Warpzone: " + room.name + (room.friendsOnly ? " " + std::string(_("(friends)")) : ""),
                           room.map, std::to_string(room.players) + "/" + std::to_string(room.maxPlayers),
                           room.version});
        }
    }
    std::set<unsigned> ids;
    if(loggedIn_)
    {
        for(const auto& server : lobbyServers_)
        {
            if(server.getName().empty() || server.getHost().empty() || !server.getPort()
               || !ids.insert(server.getId()).second)
                continue;
            if(endpoint(server) == preferred)
                chosen = table->getNumRows();
            endpoints_.push_back(endpoint(server));
            table->addRow({(wzAvailable_ ? _("Lobby: ") : std::string()) + (server.hasPassword() ? "(pwd) " : "")
                             + server.getName(),
                           server.getMap(),
                           std::to_string(server.getCurPlayers()) + "/" + std::to_string(server.getMaxPlayers()),
                           server.getVersion()});
        }
    }
    if(preferred.empty() && !endpoints_.empty())
        chosen = 0;
    table->setSelection(chosen);
    selected_ = preferred.empty() && chosen ? endpoints_[*chosen] : preferred;
    UpdateJoin();
}

const warpzone::Room* dskFrontEndInternet::SelectedRoom() const
{
    const std::string id = GetSelectedRoom();
    if(id.empty())
        return nullptr;
    const auto room = helpers::findIf(wzRooms_, [&id](const auto& r) { return r.id == id; });
    return room == wzRooms_.end() ? nullptr : &*room;
}

void dskFrontEndInternet::UpdateJoin()
{
    const warpzone::Room* watchable = SelectedRoom();
    getCtrl<ctrlButton>(ID_WzWatch)->setEnabled(WarpzoneShown() && watchable && watchable->compatible
                                                && watchable->spectators);
    const auto selected = getCtrl<ctrlTable>(ID_Servers)->getSelection();
    bool compatible = false;
    if(selected && *selected < endpoints_.size() && endpoints_[*selected].rfind("wz:", 0) == 0)
    {
        const std::string id = endpoints_[*selected].substr(3);
        const auto room = helpers::findIf(wzRooms_, [&id](const auto& r) { return r.id == id; });
        compatible = room != wzRooms_.end() && room->compatible;
    } else if(selected && *selected < endpoints_.size())
    {
        const auto& servers = LOBBYCLIENT.getServerList();
        const auto found = helpers::findIf(
          servers, [this, selected](const auto& server) { return endpoint(server) == endpoints_[*selected]; });
        compatible = found != servers.end() && isServerVersionValid(*found);
    }
    getCtrl<ctrlButton>(ID_Join)->setEnabled((loggedIn_ || wzAvailable_) && compatible && !layoutUnavailable_);
}

void dskFrontEndInternet::msgTableSelectItem(const unsigned id, const std::optional<unsigned>& selection)
{
    if(id == ID_Servers && selection && *selection < endpoints_.size())
        selected_ = endpoints_[*selection];
    UpdateJoin();
}

void dskFrontEndInternet::msgTableChooseItem(const unsigned id, unsigned /*selection*/)
{
    if(id == ID_Servers)
        OnChoose(ID_Join);
}

void dskFrontEndInternet::JoinWarpzone(const std::string& target, const bool byCode)
{
    auto state = std::make_shared<dskFrontEndConnect::JoinState>();
    state->warpzone = target;
    state->warpzoneByCode = byCode;
    open([state] { return std::make_unique<dskFrontEndConnect>(state); });
}

void dskFrontEndInternet::Join()
{
    if(selected_.rfind("wz:", 0) == 0)
    {
        const std::string id = selected_.substr(3);
        const auto room = helpers::findIf(wzRooms_, [&id](const auto& r) { return r.id == id; });
        if(room == wzRooms_.end())
            setStatus(_("The selected game was not found anymore."));
        else if(!room->compatible)
            setStatus(_("You can't join that game with your version!"));
        else
            JoinWarpzone(room->id, false);
        return;
    }
    if(!LOBBYCLIENT.isLoggedIn())
    {
        LC_Status_ConnectionLost();
        return;
    }
    const auto& servers = LOBBYCLIENT.getServerList();
    const auto found = helpers::findIf(servers, [this](const auto& server) { return endpoint(server) == selected_; });
    if(found == servers.end())
    {
        setStatus(_("The selected game was not found anymore."));
        return;
    }
    if(!isServerVersionValid(*found))
    {
        setStatus(_("You can't join that game with your version!"));
        return;
    }
    auto state = std::make_shared<dskFrontEndConnect::JoinState>();
    state->host = found->getHost();
    state->port = std::to_string(found->getPort());
    state->ipv6 = SETTINGS.server.ipv6;
    state->serverType = ServerType::Lobby;
    open([state] { return std::make_unique<dskFrontEndConnect>(state); });
}

void dskFrontEndInternet::LC_Chat(const std::string& player, const std::string& text)
{
    if(!loggedIn_)
        return;
    if(player == "LobbyBot" && !text.empty() && text.front() == ' ')
    {
        const auto prefix = " " + LOBBYCLIENT.getUser();
        if(text.compare(0, prefix.size(), prefix) != 0)
            return;
        if(text.compare(prefix.size(), 2, ": ") == 0)
            setStatus(text.substr(prefix.size() + 2));
        else if(text.compare(prefix.size(), 2, ", ") == 0)
            getCtrl<ctrlChat>(ID_Chat)->addMessage("", player, ctrlChat::calcUniqueColor(player),
                                                   text.substr(prefix.size() + 2), COLOR_YELLOW);
        return;
    }
    getCtrl<ctrlChat>(ID_Chat)->addMessage("", player, ctrlChat::calcUniqueColor(player), text, COLOR_YELLOW);
}

void dskFrontEndInternet::OnChoose(const unsigned id)
{
    if(layoutUnavailable_)
        return;
    if(id == ID_WzJoinCode && wzAvailable_)
    {
        std::string code = getCtrl<ctrlEdit>(ID_WzCode)->getText();
        code.erase(std::remove(code.begin(), code.end(), ' '), code.end());
        std::transform(code.begin(), code.end(), code.begin(), [](unsigned char c) { return std::toupper(c); });
        if(code.size() != 6)
            setStatus(_("A Warpzone room code has 6 characters."));
        else
            JoinWarpzone(code, true);
        return;
    }
    if(id == ID_WzWatch && wzAvailable_)
    {
        const warpzone::Room* room = SelectedRoom();
        if(!room)
            setStatus(_("The selected game was not found anymore."));
        else if(!room->compatible)
            setStatus(_("You can't join that game with your version!"));
        else if(!room->spectators)
            setStatus(_("The host of that game does not let anybody watch."));
        else
        {
            const std::string target = room->id;
            open([target] { return std::make_unique<dskFrontEndWatch>(target); });
        }
        return;
    }
    if(id == ID_Join && !loggedIn_ && wzAvailable_)
    {
        Join();
        return;
    }
    if(id == ID_Login && !loggedIn_)
        login();
    else if(id == ID_Register && !loggedIn_)
        setStatus(_("Create an account at https://forum.siedler25.org."));
    else if(loggedIn_)
    {
        if(id == ID_Join)
            Join();
        else if(id == ID_Refresh)
            msgTimer(ID_Timer);
        else if(id == ID_Logout)
        {
            LOBBYCLIENT.stop();
            LC_Status_ConnectionLost();
            setStatus("");
        } else if(id == ID_Send && LOBBYCLIENT.isLoggedIn())
        {
            auto* edit = getCtrl<ctrlEdit>(ID_Message);
            if(!edit->getText().empty())
                LOBBYCLIENT.sendChat(edit->getText());
            edit->setText("");
        } else if(id == ID_Host)
        {
            if(SETTINGS.proxy.type != ProxyType::None)
                setStatus(_(
                  "You can't create a game while a proxy server is active\nDisable the use of a proxy server first!"));
            else
                open([] { return std::make_unique<dskFrontEndHost>(ServerType::Lobby); });
        }
    }
}
