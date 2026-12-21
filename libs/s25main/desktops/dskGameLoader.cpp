// Copyright (C) 2005 - 2021 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "dskGameLoader.h"
#include "Game.h"
#include "Loader.h"
#include "WindowManager.h"
#include "controls/ctrlMultiline.h"
#include "controls/ctrlText.h"
#include "controls/ctrlTimer.h"
#include "dskDirectIP.h"
#include "dskGameInterface.h"
#include "dskLobby.h"
#include "files.h"
#include "frontend/MenuRoutes.h"
#include "ingameWindows/iwMsgbox.h"
#include "network/GameClient.h"
#include "ogl/FontStyle.h"
#include "gameTypes/TextureColor.h"
#include "liblobby/LobbyClient.h"
#include <memory>
#include <utility>

/**
 *  Konstruktor von @p dskGameLoader.
 *  Startet das Spiel und lädt alles Notwendige.
 */
dskGameLoader::dskGameLoader(std::shared_ptr<Game> game)
    : dskFrontEndPage(_("Loading game"), frontend::GetMenuStyle() == frontend::MenuStyle::FrontEnd),
      frontEnd_(frontend::GetMenuStyle() == frontend::MenuStyle::FrontEnd), loader_(LOADER, std::move(game))
{
    WINDOWMANAGER.setCursor(Cursor::None);

    using namespace std::chrono_literals;
    addTimer(ID_Timer, 50ms);

    if(frontEnd_)
    {
        addText(ID_MapTitle, DrawPoint(0, 0), GAMECLIENT.getMapTitle(), COLOR_YELLOW, FontStyle{}, LargeFont);
        addText(ID_Status, DrawPoint(0, 0), _("Preparing map..."), COLOR_GREEN, FontStyle{}, NormalFont);
        auto* tip = addMultiline(ID_Tip, DrawPoint(0, 0), Extent(1, 1), TextureColor::Grey, NormalFont);
        tip->showBackground(false);
        tip->setScrollBarAllowed(false);
        tip->addString(_("Tip: connect your headquarters to a woodcutter, sawmill and forester with roads to keep "
                         "building supplies coming."),
                       COLOR_WHITE);
        auto* controls = addMultiline(ID_Controls, DrawPoint(0, 0), Extent(1, 1), TextureColor::Grey, NormalFont);
        controls->showBackground(false);
        controls->setScrollBarAllowed(false);
        controls->addString(_("In game: left stick moves your cursor; right stick moves the camera. A opens the "
                              "object or actions at the cursor. Back opens your system menu."),
                            COLOR_WHITE);
        Layout();
    } else
    {
        // Classic keeps its original artwork and accumulating loading messages.
        getCtrl<Window>(ID_txtTitle)->setVisible(false);
        background = LOADER.getImageN(ResourceId(LOAD_SCREENS[rand() % LOAD_SCREENS.size()]), 0);
        setScale(true);
        addText(ID_MapTitle, DrawPoint(800 / 2, 600 - 50), "", COLOR_YELLOW, FontStyle::CENTER, LargeFont);
        for(unsigned i = 0; i < 8; ++i)
            addText(ID_Status + i, DrawPoint(30, 30 + i * 20), "", COLOR_GREEN, FontStyle{}, LargeFont);
    }

    LOBBYCLIENT.addListener(this);
    GAMECLIENT.setInterface(this);
}

dskGameLoader::~dskGameLoader()
{
    WINDOWMANAGER.setCursor();
    LOBBYCLIENT.removeListener(this);
    GAMECLIENT.removeInterface(this);
}

void dskGameLoader::OnLayout()
{
    if(!frontEnd_ || !getCtrl<Window>(ID_Controls))
        return;
    const Rect& area = GetFrame().content;
    const bool enoughRoom = area.getSize().x >= 240 && area.getSize().y >= 180;
    for(const unsigned id : {ID_MapTitle, ID_Status, ID_Tip, ID_Controls})
        getCtrl<Window>(id)->setVisible(enoughRoom);
    if(!enoughRoom)
        return;
    const auto width = static_cast<unsigned short>(area.getSize().x);
    auto* title = getCtrl<ctrlText>(ID_MapTitle);
    title->setPos(area.getOrigin());
    title->setMaxWidth(width);
    auto* status = getCtrl<ctrlText>(ID_Status);
    status->setPos(area.getOrigin() + DrawPoint(0, 36));
    status->setMaxWidth(width);
    const unsigned blockHeight = (area.getSize().y - 80) / 2;
    auto* tip = getCtrl<ctrlMultiline>(ID_Tip);
    tip->setPos(area.getOrigin() + DrawPoint(0, 80));
    tip->resize(Extent(width, blockHeight));
    auto* controls = getCtrl<ctrlMultiline>(ID_Controls);
    controls->setPos(area.getOrigin() + DrawPoint(0, static_cast<int>(80 + blockHeight)));
    controls->resize(Extent(width, blockHeight));
}

bool dskGameLoader::loadTextures()
{
    loader_.initTextures();
    return loader_.loadTextures();
}

std::unique_ptr<dskGameInterface> dskGameLoader::CreateGameInterface()
{
    return std::make_unique<dskGameInterface>(loader_.getGame(), GAMECLIENT.getNWFInfo(), GAMECLIENT.getPlayerId());
}

void dskGameLoader::setStatus(const std::string& text)
{
    if(failed_)
        return;
    getCtrl<ctrlText>(frontEnd_ ? static_cast<unsigned>(ID_Status) : ID_MapTitle + position)->setText(text);
}

void dskGameLoader::msgMsgBoxResult(const unsigned msgbox_id, const MsgboxResult /*mbr*/)
{
    if(msgbox_id == 0) // Verbindung zu Server verloren?
    {
        GAMECLIENT.stop();

        if(LOBBYCLIENT.isLoggedIn()) // steht die Lobbyverbindung noch?
            WINDOWMANAGER.switchTo(std::make_unique<dskLobby>());
        else if(loader_.getGame()->world_.isSinglePlayer())
            WINDOWMANAGER.switchTo(frontend::SinglePlayerMenu());
        else
            WINDOWMANAGER.switchTo(std::make_unique<dskDirectIP>());
    }
}

void dskGameLoader::msgTimer(const unsigned /*ctrl_id*/)
{
    auto* timer = getCtrl<ctrlTimer>(ID_Timer);
    timer->stop();
    if(failed_)
        return;
    try
    {
        AdvanceLoading();
    } catch(const std::runtime_error& e)
    {
        showErrorMsg(e.what());
    }
}

void dskGameLoader::AdvanceLoading()
{
    using namespace std::chrono_literals;
    const auto interval = 50ms;

    switch(position)
    {
        case 0: // Kartename anzeigen
            getCtrl<ctrlText>(ID_MapTitle)->setText(GAMECLIENT.getMapTitle());
            if(frontEnd_)
                setStatus(_("Map loaded"));
            break;

        case 1: // Karte geladen
            setStatus(frontEnd_ ? _("Preparing tribes...") : _("Map was loaded and pinned at the wall..."));
            break;

        case 2: // Nationen ermitteln
            loader_.initNations();

            setStatus(frontEnd_ ? _("Loading game resources...") : _("Tribal chiefs assembled around the table..."));
            break;

        case 3: // Objekte laden
        {
            if(!loadTextures())
            {
                showErrorMsg(_("Failed to load game resources"));
                return; // Don't restart timer!
            }

            setStatus(frontEnd_ ? _("Creating game views...") : _("Game crate was picked and spread out..."));
            break;
        }
        case 4: // Welt erstellen
            // Views (and postboxes) must exist before gameLoaded permits mission onStart.
            gameInterface = CreateGameInterface();
            if(failed_)
                return;
            // TODO: richtige Messages senden, um das zu laden /*GetMap()->generateOpenGL();*/

            // We are done, wait for others
            GAMECLIENT.gameLoaded();

            setStatus(frontEnd_ ? _("Waiting for the other players...") : _("World was put together and glued..."));
            break;

        case 5: // nochmal text anzeigen
            if(!frontEnd_)
            {
                setStatus(_("And let's go!"));
                getCtrl<ctrlText>(ID_MapTitle + position)->setTextColor(COLOR_RED);
            }
            return;
    }

    if(failed_)
        return;
    ++position;
    getCtrl<ctrlTimer>(ID_Timer)->start(interval);
}

void dskGameLoader::showErrorMsg(const std::string& error)
{
    if(failed_)
        return;
    failed_ = true;
    if(frontEnd_)
        getCtrl<ctrlText>(ID_Status)->setText(_("Loading failed"));
    WINDOWMANAGER.setCursor();
    auto wnd = std::make_unique<iwMsgbox>(_("Error"), error, this, MsgboxButton::Ok, MsgboxIcon::ExclamationRed, 0);
    if(isActive())
        WINDOWMANAGER.show(std::move(wnd));
    else
        WINDOWMANAGER.showAfterSwitch(std::move(wnd));
    getCtrl<ctrlTimer>(ID_Timer)->stop();
}

/**
 *  (Lobby-)Status: Benutzerdefinierter Fehler (kann auch Conn-Loss o.ä sein)
 */
void dskGameLoader::LC_Status_Error(const std::string& error)
{
    showErrorMsg(error);
}

void dskGameLoader::CI_GameStarted()
{
    if(failed_)
        return;
    RTTR_Assert(gameInterface);
    WINDOWMANAGER.switchTo(std::move(gameInterface));
}

void dskGameLoader::CI_Error(const ClientError ce)
{
    showErrorMsg(clientErrorToStr(ce));
}
