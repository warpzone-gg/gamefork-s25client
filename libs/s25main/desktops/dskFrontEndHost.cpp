// Copyright (C) 2026 s25coop contributors
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "dskFrontEndHost.h"
#include "Loader.h"
#include "Settings.h"
#include "WindowManager.h"
#include "controls/ctrlButton.h"
#include "controls/ctrlCheck.h"
#include "controls/ctrlConnectionProgress.h"
#include "controls/ctrlEdit.h"
#include "controls/ctrlText.h"
#include "desktops/dskFrontEndCampaigns.h"
#include "desktops/dskFrontEndLoad.h"
#include "desktops/dskFrontEndMaps.h"
#include "frontend/CampaignCatalog.h"
#include "frontend/SaveCatalog.h"
#include "input/MenuPadInput.h"
#include "network/CreateServerInfo.h"
#include "network/GameClient.h"
#include "network/GameServer.h"
#include "warpzone/Standby.h"
#include "warpzone/Warp.h"
#include "ogl/glFont.h"
#include "liblobby/LobbyClient.h"
#include "s25util/StringConversion.h"
#include "s25util/colors.h"
#include <array>
#include <exception>

namespace {
const char* proxyError()
{
    return _("You can't create a game while a proxy server is active\nDisable the use of a proxy server first!");
}
} // namespace

dskFrontEndHost::dskFrontEndHost(const ServerType type) : dskFrontEndPage(_("Create Game")), type_(type)
{
    UseTiles(Extent(5, 2), Extent(340, 130));
    addItem(ID_Campaigns, _("Campaigns"));
    addItem(ID_Maps, _("Maps & scenarios"));
    addItem(ID_Saves, _("Load game"));
    Layout();
}

dskFrontEndHost::dskFrontEndHost(const ServerType type, MapDescription map, const std::string& name,
                                 std::optional<CampaignStart> campaign)
    : dskFrontEndPage(_("Create Game")), type_(type), map_(std::move(map)), campaign_(std::move(campaign))
{
    const std::array<std::string, 3> labels{_("Game's Name:"), _("Server-Port:"), _("Password (if needed):")};
    for(unsigned i = 0; i < labels.size(); ++i)
    {
        const unsigned id = ID_Name + i;
        addText(ID_LabelStart + id, DrawPoint(0, 0), labels[i], COLOR_YELLOW, FontStyle{}, NormalFont);
        auto* edit = addEdit(id, DrawPoint(0, 0), Extent(1, 1), TextureColor::Green2, NormalFont, 0, id == ID_Password);
        edit->SetControllerKeyboardEnabled();
    }
    getCtrl<ctrlEdit>(ID_Name)->setText(name);
    getCtrl<ctrlEdit>(ID_Port)->setText(SETTINGS.server.localPort);
    getCtrl<ctrlEdit>(ID_Port)->setType(EditType::Number);
    addCheckBox(ID_Ipv6, DrawPoint(0, 0), Extent(1, 1), TextureColor::Grey, _("Use IPv6:"), NormalFont)
      ->setChecked(SETTINGS.server.ipv6);
    addTextButton(ID_Start, DrawPoint(0, 0), Extent(1, 1), TextureColor::Green2, _("Create Game"), NormalFont);
    addText(ID_Status, DrawPoint(0, 0), "", COLOR_RED, FontStyle{}, NormalFont);
    addCtrl(std::make_unique<ctrlConnectionProgress>(this, ID_Connection, [this](ClientError error) {
        this->getCtrl<ctrlButton>(ID_Start)->setEnabled();
        setStatus(clientErrorToStr(error));
        Layout();
        WINDOWMANAGER.GetPadInput().ClearFocus();
    }));
    for(const unsigned id : {ID_Name, ID_Port, ID_Password})
        getCtrl<ctrlEdit>(id)->setNotify();
    autoHost_ = warpzone::warp::TakeAutoHost();
    Layout();
}

void dskFrontEndHost::msgPaintBefore()
{
    dskFrontEndPage::msgPaintBefore();
    if(!autoHost_ || !map_ || WINDOWMANAGER.IsSwitchPending())
        return;
    autoHost_ = false;
    start();
    // Another game on this computer may use the port (a seamless switch runs two at once): try the next ones.
    for(unsigned i = 1; i <= 20 && getCtrl<ctrlButton>(ID_Start)->getEnabled(); ++i)
    {
        getCtrl<ctrlEdit>(ID_Port)->setText(std::to_string(SETTINGS.server.localPort + i));
        start();
    }
    if(getCtrl<ctrlButton>(ID_Start)->getEnabled())
        warpzone::standby::Fail("the game could not be hosted");
}

Window* dskFrontEndHost::GetPadEntryCtrl(const unsigned slot)
{
    if(auto* connection = getCtrl<ctrlConnectionProgress>(ID_Connection); connection && connection->IsConnecting())
        return connection->getCtrl<Window>(ctrlConnectionProgress::ID_Abort);

    return map_ ? getCtrl<Window>(ID_Name) : dskFrontEndPage::GetPadEntryCtrl(slot);
}

void dskFrontEndHost::setStatus(const std::string& text)
{
    getCtrl<ctrlText>(ID_Status)->setText(text);
}

void dskFrontEndHost::OnLayout()
{
    if(!map_)
        return;
    auto* connection = getCtrl<ctrlConnectionProgress>(ID_Connection);
    const bool connecting = connection->IsConnecting();
    connection->setPos(GetFrame().content.getOrigin());
    connection->resize(GetFrame().content.getSize());
    for(unsigned id = ID_Name; id <= ID_Status; ++id)
        getCtrl<Window>(id)->setVisible(!connecting);
    for(unsigned id = ID_Name; id <= ID_Password; ++id)
        getCtrl<Window>(ID_LabelStart + id)->setVisible(!connecting);
    if(connecting)
        return;
    const auto& area = GetFrame().content;
    layoutUnavailable_ = area.getSize().x < 480 || area.getSize().y < 250;
    for(unsigned id = ID_Name; id < ID_Status; ++id)
        getCtrl<Window>(id)->setVisible(!layoutUnavailable_);
    for(unsigned id = ID_Name; id <= ID_Password; ++id)
        getCtrl<Window>(ID_LabelStart + id)->setVisible(!layoutUnavailable_);
    auto* status = getCtrl<ctrlText>(ID_Status);
    status->setPos(area.getOrigin());
    status->setMaxWidth(area.getSize().x);
    if(layoutUnavailable_)
    {
        setStatus(_("Reduce the UI scale or enlarge the window."));
        return;
    }
    const std::array<unsigned, 6> rows{ID_Name, ID_Port, ID_Password, ID_Ipv6, ID_Status, ID_Start};
    const auto rects = frontend::LayoutList(area, rows.size(), 54, 680);
    for(unsigned i = 0; i < rows.size(); ++i)
    {
        auto* control = getCtrl<Window>(rows[i]);
        const auto& rect = rects[i];
        control->setPos(rect.getOrigin());
        control->resize(rect.getSize());
        if(auto* label = getCtrl<ctrlText>(ID_LabelStart + rows[i]))
        {
            label->setPos(rect.getOrigin());
            label->setMaxWidth(rect.getSize().x);
            const unsigned height = NormalFont->getHeight() + 4u;
            control->setPos(rect.getOrigin() + DrawPoint(0, height));
            control->resize(Extent(rect.getSize().x, rect.getSize().y > height ? rect.getSize().y - height : 1));
        }
    }
}

void dskFrontEndHost::msgEditChange(unsigned /*id*/)
{
    setStatus("");
}

void dskFrontEndHost::msgEditEnter(const unsigned id)
{
    if(id == ID_Name || id == ID_Port)
    {
        getCtrl<ctrlEdit>(id)->setFocus(false);
        getCtrl<ctrlEdit>(id + 1)->setFocus();
    } else if(id == ID_Password)
        OnChoose(ID_Start);
}

void dskFrontEndHost::OnChoose(const unsigned id)
{
    if(layoutUnavailable_ || (map_ && getCtrl<ctrlConnectionProgress>(ID_Connection)->IsConnecting()))
        return;
    if(id == ID_Start && map_)
    {
        start();
        return;
    }
    if(map_)
        return;
    if(id == ID_Campaigns)
    {
        open([type = type_, selection = std::make_shared<boost::filesystem::path>()] {
            return std::make_unique<dskFrontEndCampaigns>(selection, type);
        });
    } else if(id == ID_Maps)
    {
        open([type = type_, state = std::make_shared<dskFrontEndMaps::BrowseState>()] {
            return std::make_unique<dskFrontEndMaps>(state, type);
        });
    } else if(id == ID_Saves)
        open([type = type_] { return std::make_unique<dskFrontEndLoad>(boost::filesystem::path{}, type); });
}

void dskFrontEndHost::start()
{
    if(SETTINGS.proxy.type != ProxyType::None)
    {
        setStatus(proxyError());
        return;
    }
    if(type_ == ServerType::Lobby && !LOBBYCLIENT.isLoggedIn())
    {
        setStatus(_("Lost connection to lobby!"));
        return;
    }
    if(campaign_)
    {
        try
        {
            const auto fresh = frontend::ReadCampaign(campaign_->folder);
            const auto& description = fresh.description;
            if(description.uid != campaign_->uid || campaign_->mission >= description.getNumMaps()
               || description.getMapFilePath(campaign_->mission) != map_->map_path
               || description.getLuaFilePath(campaign_->mission) != map_->lua_path)
            {
                setStatus(_("Campaign changed. Refresh before choosing a mission."));
                return;
            }
            if(!SETTINGS.campaigns.isChapterPlayable(description, campaign_->mission))
            {
                setStatus(_("Locked"));
                return;
            }
        } catch(const std::runtime_error& error)
        {
            setStatus(error.what());
            return;
        }
    }
    const auto name = getCtrl<ctrlEdit>(ID_Name)->getText();
    if(name.empty())
    {
        setStatus(_("Please enter a name for the game"));
        return;
    }
    const auto port = validate::checkPort(getCtrl<ctrlEdit>(ID_Port)->getText());
    if(!port)
    {
        setStatus(_("Invalid port. The valid port-range is 1 to 65535!"));
        return;
    }
    if(map_->map_type == MapType::Savegame && !frontend::ReadSaveEntry(map_->map_path))
    {
        setStatus(_("The specified file couldn't be loaded!"));
        return;
    }
    const bool ipv6 = getCtrl<ctrlCheck>(ID_Ipv6)->isChecked();
    const CreateServerInfo info(type_, *port, name, getCtrl<ctrlEdit>(ID_Password)->getText(), ipv6,
                                SETTINGS.global.useUPNP);
    bool hosted = false;
    try
    {
        hosted = GAMECLIENT.hostGame(info, *map_);
    } catch(const std::exception&)
    {
        // The file can change again after metadata validation; partially started hosts must not survive a retry.
        GAMECLIENT.stop();
        GAMESERVER.stop();
    }
    if(!hosted)
    {
        setStatus(_("Hosting of game not possible"));
        return;
    }
    SETTINGS.server.ipv6 = ipv6;
    GAMECLIENT.SetHostingCampaign(campaign_.has_value());
    // A campaign has one human tribe and a save is usually one too: whoever joins plays it together with the host.
    if(campaign_ || map_->map_type == MapType::Savegame)
        GAMESERVER.SetAllowCoopMembers(true);
    getCtrl<ctrlButton>(ID_Start)->setEnabled(false);
    getCtrl<ctrlConnectionProgress>(ID_Connection)->start(type_);
    for(unsigned id = ID_Name; id <= ID_Password; ++id)
        getCtrl<ctrlEdit>(id)->setFocus(false);
    Layout();
    WINDOWMANAGER.GetPadInput().ClearFocus();
}

bool dskFrontEndHost::goBack()
{
    if(auto* connection = getCtrl<ctrlConnectionProgress>(ID_Connection); connection && connection->IsConnecting())
    {
        connection->Abort();
        return true;
    }
    return dskFrontEndPage::goBack();
}
