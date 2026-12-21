// Copyright (C) 2005 - 2026 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "GameManager.h"
#include "GlobalVars.h"
#include "Loader.h"
#include "RTTR_Assert.h"
#include "RttrConfig.h"
#include "Settings.h"
#include "SteamDeckUi.h"
#include "WindowManager.h"
#include "desktops/dskCampaignVictory.h"
#include "desktops/dskLobby.h"
#include "desktops/dskSplash.h"
#include "driver/VideoInterface.h"
#include "drivers/AudioDriverWrapper.h"
#include "drivers/VideoDriverWrapper.h"
#include "files.h"
#include "frontend/MenuRoutes.h"
#include "languages.h"
#include "network/GameClient.h"
#include "network/GameServer.h"
#include "ogl/glArchivItem_Bitmap.h"
#include "warpzone/Accounts.h"
#include "warpzone/CommonSettings.h"
#include "warpzone/Standby.h"
#include "warpzone/WarpSwitch.h"
#include "ogl/FontStyle.h"
#include "ogl/IRenderer.h"
#include "ogl/glFont.h"
#include "s25util/colors.h"
#include "liblobby/LobbyClient.h"
#include "libsiedler2/Archiv.h"
#include "s25util/Log.h"
#include "s25util/error.h"
#include <boost/pointer_cast.hpp>

GameManager::GameManager(Log& log, Settings& settings, VideoDriverWrapper& videoDriver, AudioDriverWrapper& audioDriver,
                         WindowManager& windowManager)
    : log_(log), settings_(settings), videoDriver_(videoDriver), audioDriver_(audioDriver),
      windowManager_(windowManager)
{
    resetAverageGFPS();
}

/**
 *  Spiel starten
 */
bool GameManager::start()
{
    // Einstellungen laden
    settings_.load();
    // Warpzone launcher's "settings for all games" (display, resolution, vsync, volumes, language): a value the
    // launcher changed since last time wins over the game's own choice.
    if(warpzone::common::applyFromLauncher(settings_))
    {
        LANGUAGES.setLanguage(settings_.language.language);
        settings_.save();
    }

    /// Videotreiber laden
    if(!videoDriver_.loadDriver(settings_.driver.video))
    {
        s25util::error(_("Video driver couldn't be loaded!"));
        return false;
    }

    // Fenster erstellen
    const auto screenSize = (settings_.video.displayMode == DisplayMode::Fullscreen) ? settings_.video.fullscreenSize :
                                                                                       settings_.video.windowedSize;
    if(!videoDriver_.createScreen(screenSize, settings_.video.displayMode))
        return false;
    videoDriver_.setTargetFramerate(settings_.video.framerate);
    videoDriver_.setMouseWarping(settings_.global.smartCursor);
    // MUSS vor setGuiScalePercent stehen: bei "automatisch" (guiScale == 0) entscheidet die
    // Referenzhoehe, welcher Prozentwert die Automatik ueberhaupt liefert.
    videoDriver_.setUiReferenceHeight(deck::UiReferenceHeight(settings_.video.tvMode, settings_.video.steamDeckUi));
    videoDriver_.setGuiScalePercent(settings_.video.guiScale);

    /// Audiodriver laden
    if(!audioDriver_.loadDriver(settings_.driver.audio))
    {
        s25util::warning(_("Audio driver couldn't be loaded!"));
        // return false;
    }

    /// Lautstärken gleich mit setzen
    audioDriver_.setMasterEffectVolume(settings_.sound.effectsVolume); //-V807
    audioDriver_.setMusicVolume(settings_.sound.musicVolume);

    // Treibereinstellungen abspeichern
    settings_.save();

    log_.write(_("\nStarting the game\n"));
    return showSplashscreen();
}

/**
 *  Spiel beenden.
 */
void GameManager::stop()
{
    GAMECLIENT.stop();
    GAMESERVER.stop();
    LOBBYCLIENT.stop();
    // Global Einstellungen speichern
    settings_.save();

    // Fenster beenden
    videoDriver_.destroyScreen();
}

/**
 *  Hauptschleife.
 */
bool GameManager::run()
{
    // Nachrichtenschleife
    if(!videoDriver_.run())
        GLOBALVARS.notdone = false;

    LOBBYCLIENT.run();

    // Get this before the run so we know if we are currently skipping
    const unsigned targetSkipGF = GAMECLIENT.skiptogf;
    GAMECLIENT.run();
    GAMESERVER.run();
    warpzone::accounts::PollProgress();
    // Warp: a switch to another game under way, the guests following the host, a standby waiting to take over.
    warpzone::switching::Tick();
    warpzone::standby::Tick();

    if(targetSkipGF)
    {
        // if we skip drawing write a comment every 5k gf
        unsigned currentTime = videoDriver_.getTickCount();
        const unsigned curGF = GAMECLIENT.getGFNumber();
        if(targetSkipGF > curGF)
        {
            if(curGF % 5000 == 0)
            {
                if(lastSkipReport)
                {
                    // Elapsed time in ms
                    const auto timeDiff = static_cast<double>(currentTime - lastSkipReport->time);
                    const unsigned numGFPassed = curGF - lastSkipReport->gf;
                    log_.write(_("jumping to gf %i, now at gf %i, time for last 5k gf: %.3f s, avg gf time %.3f ms \n"))
                      % targetSkipGF % curGF % (timeDiff / 1000) % (timeDiff / numGFPassed);
                } else
                    log_.write(_("jumping to gf %i, now at gf %i \n")) % targetSkipGF % curGF;
                lastSkipReport = SkipReport{currentTime, curGF};
            } else if(!lastSkipReport)
                lastSkipReport = SkipReport{currentTime, curGF};
        } else
        {
            // Jump just completed
            RTTR_Assert(!GAMECLIENT.skiptogf);
            if(lastSkipReport)
            {
                const auto timeDiff = static_cast<double>(currentTime - lastSkipReport->time);
                const unsigned numGFPassed = curGF - lastSkipReport->gf;
                log_.write(_("jump to gf %i complete, time for last %i gf: %.3f s, avg gf time %.3f ms \n"))
                  % targetSkipGF % numGFPassed % (timeDiff / 1000) % (timeDiff / numGFPassed);
                lastSkipReport.reset();
            } else
            {
                log_.write(_("jump to gf %1% complete\n")) % targetSkipGF;
            }
        }
    } else
    {
        videoDriver_.clearScreen();
        windowManager_.draw();
        DrawWarpStatus();
        videoDriver_.swapBuffers();
    }
    gfCounter_.update();

    // Fenstermanager aufräumen
    if(!GLOBALVARS.notdone)
        windowManager_.cleanUp();

    return GLOBALVARS.notdone;
}

void GameManager::DrawWarpStatus()
{
    // "… is loading · 7 s" while the next game loads behind this one; "… is saving" after a take-over.
    std::string line = warpzone::switching::StatusLine();
    if(line.empty())
        line = warpzone::standby::StatusLine();
    if(line.empty() || !NormalFont)
        return;
    const DrawPoint pos(12, 12);
    const Extent size(NormalFont->getWidth(line) + 16, NormalFont->getHeight() + 8);
    VIDEODRIVER.getRenderer()->drawRect(Rect(pos, size), 0xC0000000);
    NormalFont->draw(pos + DrawPoint(8, 4), line, FontStyle{}, COLOR_YELLOW);
}

bool GameManager::showSplashscreen()
{
    libsiedler2::Archiv arSplash;
    if(!LOADER.load(arSplash, RTTRCONFIG.expandPath(s25::files::splash)))
        return false;
    auto image = boost::dynamic_pointer_cast<glArchivItem_Bitmap>(arSplash.release(0));
    if(!image)
    {
        s25util::error(_("Splash screen couldn't be loaded!"));
        return false;
    }
    windowManager_.switchTo(std::make_unique<dskSplash>(std::move(image)));
    return true;
}

/**
 *  zeigt das Hauptmenü.
 */
bool GameManager::showMenu()
{
    GAMECLIENT.stop();
    GAMESERVER.stop();

    // Campaign progress was changed by the game's script: keep it even if the game is not left normally later
    if(SETTINGS.campaigns.shouldShowVictoryScreen())
        SETTINGS.save();

    if(LOBBYCLIENT.isLoggedIn())
        // Lobby zeigen
        windowManager_.switchTo(std::make_unique<dskLobby>());
    else if(SETTINGS.campaigns.shouldShowVictoryScreen())
        WINDOWMANAGER.switchTo(std::make_unique<dskCampaignVictory>());
    else
        // Hauptmenü zeigen
        windowManager_.switchTo(frontend::MainMenu());

    return true;
}

void GameManager::resetAverageGFPS()
{
    gfCounter_ = FrameCounter(FrameCounter::clock::duration::max()); // Never update
}

static GameManager* globalGameManager = nullptr;

GameManager& getGlobalGameManager()
{
    return *globalGameManager;
}
void setGlobalGameManager(GameManager* gameManager)
{
    globalGameManager = gameManager;
}
