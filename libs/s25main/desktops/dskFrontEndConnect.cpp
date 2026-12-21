// Copyright (C) 2026 s25coop contributors
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "dskFrontEndConnect.h"
#include "Loader.h"
#include "Settings.h"
#include "WindowManager.h"
#include "controls/ctrlButton.h"
#include "controls/ctrlCheck.h"
#include "controls/ctrlConnectionProgress.h"
#include "controls/ctrlEdit.h"
#include "controls/ctrlText.h"
#include "input/MenuPadInput.h"
#include "network/CoopMemberInfo.h"
#include "network/GameClient.h"
#include "ogl/glFont.h"
#include "warpzone/WarpzoneBridge.h"
#include "s25util/StringConversion.h"
#include "s25util/colors.h"
#include <array>
#include <chrono>

dskFrontEndConnect::JoinState::JoinState()
    : host(SETTINGS.server.lastIP), port(std::to_string(SETTINGS.server.localPort)), ipv6(SETTINGS.server.ipv6)
{}

dskFrontEndConnect::dskFrontEndConnect(std::shared_ptr<JoinState> state)
    : dskFrontEndPage(_("Join Game")), state_(std::move(state))
{
    const std::array<std::string, 3> labels{_("IP Address of Host:"), _("Server-Port:"), _("Password (if needed):")};
    for(unsigned i = 0; i < labels.size(); ++i)
    {
        const unsigned id = ID_Host + i;
        addText(ID_LabelStart + id, DrawPoint(0, 0), labels[i], COLOR_YELLOW, FontStyle{}, NormalFont);
        auto* edit = addEdit(id, DrawPoint(0, 0), Extent(1, 1), TextureColor::Green2, NormalFont, 0, id == ID_Password,
                             false, false);
        edit->SetControllerKeyboardEnabled();
    }
    getCtrl<ctrlEdit>(ID_Host)->setText(state_->host);
    getCtrl<ctrlEdit>(ID_Port)->setText(state_->port);
    getCtrl<ctrlEdit>(ID_Port)->setType(EditType::Number);
    addCheckBox(ID_Ipv6, DrawPoint(0, 0), Extent(1, 1), TextureColor::Grey, _("Use IPv6:"), NormalFont)
      ->setChecked(state_->ipv6);
    addCheckBox(ID_Coop, DrawPoint(0, 0), Extent(1, 1), TextureColor::Grey, _("Play the host's tribe together"),
                NormalFont)
      ->setChecked(state_->coop);
    getCtrl<ctrlCheck>(ID_Coop)->setTooltip(_("Join as a co-player of the host instead of taking a slot of your own. "
                                              "The host must allow co-players."));
    addTextButton(ID_Connect, DrawPoint(0, 0), Extent(1, 1), TextureColor::Green2, _("Connect"), NormalFont);
    addText(ID_Status, DrawPoint(0, 0), "", COLOR_RED, FontStyle{}, NormalFont);
    addCtrl(std::make_unique<ctrlConnectionProgress>(this, ID_Connection, [this](ClientError error) {
        this->getCtrl<ctrlButton>(ID_Connect)->setEnabled();
        setStatus(clientErrorToStr(error), COLOR_RED);
        Layout();
        WINDOWMANAGER.GetPadInput().ClearFocus();
    }));
    // Initial setText calls must not notify before the status control exists.
    for(const unsigned id : {ID_Host, ID_Port, ID_Password})
        getCtrl<ctrlEdit>(id)->setNotify();
    if(!state_->warpzone.empty())
    {
        setTitle(_("Warpzone room"));
        auto& bridge = warpzone::Bridge::get();
        // A launcher join (--warpzone-join) is already under way; anything else asks for the room now.
        if(bridge.GetStatus().state != warpzone::State::Opening && bridge.GetStatus().state != warpzone::State::Joined)
        {
            if(state_->warpzoneByCode)
                bridge.JoinCode(state_->warpzone, SETTINGS.lobby.name);
            else
                bridge.Join(state_->warpzone, SETTINGS.lobby.name, state_->warpzoneCode);
        }
        addTimer(ID_WzTimer, std::chrono::milliseconds(100));
        setStatus(_("Joining the Warpzone room..."), COLOR_YELLOW);
    }
    Layout();
}

void dskFrontEndConnect::msgTimer(const unsigned id)
{
    if(id == ID_WzTimer)
        PollWarpzone();
}

void dskFrontEndConnect::PollWarpzone()
{
    if(wzConnected_)
        return;
    const auto status = warpzone::Bridge::get().GetStatus();
    if(status.revision == wzRevision_)
        return;
    wzRevision_ = status.revision;
    switch(status.state)
    {
        case warpzone::State::Knocking: setStatus(_("Waiting for the host to let you in..."), COLOR_YELLOW); break;
        case warpzone::State::Opening: setStatus(_("Joining the Warpzone room..."), COLOR_YELLOW); break;
        case warpzone::State::Failed: setStatus(_(status.error), COLOR_RED); break;
        case warpzone::State::Unavailable: setStatus(_("Warpzone is not available in this build."), COLOR_RED); break;
        case warpzone::State::Joined:
            if(status.localPort)
            {
                wzConnected_ = true;
                OnChoose(ID_Connect);
            }
            break;
        default: break;
    }
}

Window* dskFrontEndConnect::GetPadEntryCtrl(unsigned /*slot*/)
{
    if(auto* connection = getCtrl<ctrlConnectionProgress>(ID_Connection); connection && connection->IsConnecting())
        return connection->getCtrl<Window>(ctrlConnectionProgress::ID_Abort);
    if(!state_->warpzone.empty())
        return getCtrl<Window>(ID_Password);

    return getCtrl<ctrlEdit>(ID_Host);
}

void dskFrontEndConnect::OnLayout()
{
    auto* connection = getCtrl<ctrlConnectionProgress>(ID_Connection);
    const bool connecting = connection->IsConnecting();
    connection->setPos(GetFrame().content.getOrigin());
    connection->resize(GetFrame().content.getSize());
    for(unsigned id = ID_Host; id <= ID_Status; ++id)
        getCtrl<Window>(id)->setVisible(!connecting);
    for(unsigned id = ID_Host; id <= ID_Password; ++id)
        getCtrl<Window>(ID_LabelStart + id)->setVisible(!connecting);
    if(connecting)
        return;
    if(!state_->warpzone.empty())
    {
        // A Warpzone room needs no address: the game's password (if it has one), whether to play the host's
        // tribe together, the status and Connect for another try.
        for(const unsigned id : {ID_Host, ID_Port, ID_Ipv6})
            getCtrl<Window>(id)->setVisible(false);
        for(const unsigned id : {ID_Host, ID_Port})
            getCtrl<Window>(ID_LabelStart + id)->setVisible(false);
        const std::array<unsigned, 4> rows{ID_Password, ID_Coop, ID_Status, ID_Connect};
        const auto rects = frontend::LayoutList(GetFrame().content, rows.size(), 54, 680);
        for(unsigned i = 0; i < rows.size(); ++i)
        {
            auto* control = getCtrl<Window>(rows[i]);
            control->setPos(rects[i].getOrigin());
            control->resize(rects[i].getSize());
        }
        auto* label = getCtrl<ctrlText>(ID_LabelStart + ID_Password);
        label->setPos(rects[0].getOrigin());
        label->setMaxWidth(static_cast<unsigned short>(rects[0].getSize().x));
        const auto height = NormalFont->getHeight() + 4u;
        auto* password = getCtrl<Window>(ID_Password);
        password->setPos(rects[0].getOrigin() + DrawPoint(0, height));
        password->resize(
          Extent(rects[0].getSize().x, rects[0].getSize().y > height ? rects[0].getSize().y - height : 1));
        getCtrl<ctrlText>(ID_Status)->setMaxWidth(static_cast<unsigned short>(rects[2].getSize().x));
        return;
    }
    const std::array<unsigned, 7> rows{ID_Host, ID_Port, ID_Password, ID_Ipv6, ID_Coop, ID_Status, ID_Connect};
    const auto rects = frontend::LayoutList(GetFrame().content, rows.size(), 54, 680);
    for(unsigned i = 0; i < rows.size(); ++i)
    {
        auto* control = getCtrl<Window>(rows[i]);
        const auto& rect = rects[i];
        control->setPos(rect.getOrigin());
        control->resize(rect.getSize());
        if(auto* label = getCtrl<ctrlText>(ID_LabelStart + rows[i]))
        {
            label->setPos(rect.getOrigin());
            label->setMaxWidth(static_cast<unsigned short>(rect.getSize().x));
            const auto height = NormalFont->getHeight() + 4u;
            control->setPos(rect.getOrigin() + DrawPoint(0, height));
            control->resize(Extent(rect.getSize().x, rect.getSize().y > height ? rect.getSize().y - height : 1));
        }
    }
    getCtrl<ctrlText>(ID_Status)->setMaxWidth(static_cast<unsigned short>(rects[5].getSize().x));
}

void dskFrontEndConnect::setStatus(const std::string& text, const unsigned color)
{
    auto* status = getCtrl<ctrlText>(ID_Status);
    status->setText(text);
    status->setTextColor(color);
}

void dskFrontEndConnect::msgEditChange(const unsigned id)
{
    if(id == ID_Host)
        state_->host = getCtrl<ctrlEdit>(id)->getText();
    else if(id == ID_Port)
        state_->port = getCtrl<ctrlEdit>(id)->getText();
    setStatus("", COLOR_RED);
}

void dskFrontEndConnect::msgEditEnter(const unsigned id)
{
    if(id == ID_Host || id == ID_Port)
    {
        getCtrl<ctrlEdit>(id)->setFocus(false);
        getCtrl<ctrlEdit>(id + 1)->setFocus();
    } else if(id == ID_Password)
        OnChoose(ID_Connect);
}

void dskFrontEndConnect::msgCheckboxChange(const unsigned id, const bool checked)
{
    if(id == ID_Ipv6)
        state_->ipv6 = checked;
    else if(id == ID_Coop)
        state_->coop = checked;
}

void dskFrontEndConnect::OnChoose(const unsigned id)
{
    if(id != ID_Connect || getCtrl<ctrlConnectionProgress>(ID_Connection)->IsConnecting())
        return;
    if(!state_->warpzone.empty())
    {
        // RTTR's own client connects to the bridge on this computer; the room carries the bytes.
        const auto status = warpzone::Bridge::get().GetStatus();
        if(status.state != warpzone::State::Joined || !status.localPort)
            return;
        if(!GAMECLIENT.connect("127.0.0.1", getCtrl<ctrlEdit>(ID_Password)->getText(), ServerType::Direct,
                               status.localPort, false, false, state_->coop ? COOP_LEADER_HOST : 0xFF))
        {
            setStatus(_("Connection failed!"), COLOR_RED);
            return;
        }
        getCtrl<ctrlButton>(ID_Connect)->setEnabled(false);
        getCtrl<ctrlConnectionProgress>(ID_Connection)->start(ServerType::Direct);
        getCtrl<ctrlEdit>(ID_Password)->setFocus(false);
        Layout();
        WINDOWMANAGER.GetPadInput().ClearFocus();
        return;
    }
    const auto port = validate::checkPort(getCtrl<ctrlEdit>(ID_Port)->getText());
    if(!port)
    {
        setStatus(_("Invalid port. The valid port-range is 1 to 65535!"), COLOR_RED);
        return;
    }
    const std::string host = getCtrl<ctrlEdit>(ID_Host)->getText();
    if(!GAMECLIENT.connect(host, getCtrl<ctrlEdit>(ID_Password)->getText(), state_->serverType, *port, false,
                           state_->ipv6, state_->coop ? COOP_LEADER_HOST : 0xFF))
    {
        setStatus(_("Connection failed!"), COLOR_RED);
        return;
    }
    SETTINGS.server.lastIP = host;
    SETTINGS.server.ipv6 = state_->ipv6;
    getCtrl<ctrlButton>(ID_Connect)->setEnabled(false);
    getCtrl<ctrlConnectionProgress>(ID_Connection)->start(state_->serverType);
    for(unsigned id = ID_Host; id <= ID_Password; ++id)
        getCtrl<ctrlEdit>(id)->setFocus(false);
    Layout();
    WINDOWMANAGER.GetPadInput().ClearFocus();
}

bool dskFrontEndConnect::goBack()
{
    if(auto* connection = getCtrl<ctrlConnectionProgress>(ID_Connection); connection && connection->IsConnecting())
    {
        connection->Abort();
        if(state_->warpzone.empty())
            return true;
    }
    if(!state_->warpzone.empty())
        warpzone::Bridge::get().Leave();
    return dskFrontEndPage::goBack();
}
