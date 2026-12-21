// Copyright (C) 2005 - 2025 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "iwOptionsWindow.h"
#include "Loader.h"
#include "MusicPlayer.h"
#include "RTTR_Version.h"
#include "Settings.h"
#include "SoundManager.h"
#include "WindowManager.h"
#include "controls/ctrlCheck.h"
#include "controls/ctrlImageButton.h"
#include "controls/ctrlProgress.h"
#include "drivers/VideoDriverWrapper.h"
#include "drivers/AudioDriverWrapper.h"
#include "iwEndgame.h"
#include "iwMusicPlayer.h"
#include "iwSave.h"
#include "iwSettings.h"
#include "iwSurrender.h"
#include "iwTextfile.h"
#include "ogl/FontStyle.h"
#include "gameData/const_gui_ids.h"

namespace {
enum
{
    ID_imgSoldier,
    ID_txtRttr,
    ID_txtVersion,
    ID_txtCopyright,
    ID_btKeyboardLayout,
    ID_txtKeyboardLayout,
    ID_btReadme,
    ID_txtReadme,
    ID_btLoad,
    ID_txtLoad,
    ID_btSave,
    ID_txtSave,
    ID_btSoundEffects,
    ID_btMusic,
    ID_pgEffectVol,
    ID_pgMusicVol,
    ID_btMusicPlayer,
    ID_btAdvanced,
    ID_btSurrender,
    ID_btEndGame,
    ID_cpBirdSounds
};

using Offset = DrawPoint;
constexpr auto windowSize = Extent(300, 525);
constexpr auto imageButtonSize = Extent(35, 35);
constexpr auto optionSizeSmall = Extent(160, 22);
constexpr auto optionSizeBig = Extent(168, 24);
constexpr auto optionOffset = Offset(65, 6);
constexpr auto textOffset = Offset(50, 24);
constexpr auto centerPosition = windowSize.x / 2;
constexpr auto textSpacing = 17;
constexpr auto generalSpacing = 5;
constexpr auto leftMargin = 35;
/// Height of the soldier and the name/version/copyright lines on top.
constexpr unsigned headerHeight = 26 + 3 * textSpacing + 2 * textSpacing;
constexpr unsigned compactTop = 30;

/// A 640x480 screen (PortMaster handhelds) has no room for 525 rows: the window drops its header (soldier,
/// version, copyright) instead of hanging its title bar above the screen.
bool IsCompact()
{
    return VIDEODRIVER.getRenderSize().y < windowSize.y;
}
Extent WindowSize()
{
    return IsCompact() ? Extent(windowSize.x, windowSize.y - (10 + headerHeight - compactTop)) : windowSize;
}
} // namespace

iwOptionsWindow::iwOptionsWindow(SoundManager& soundManager)
    : IngameWindow(CGI_OPTIONSWINDOW, IngameWindow::posLastOrCenter, WindowSize(), _("Game menu"),
                   LOADER.getImageN("resource", 41)),
      soundManager(soundManager)
{
    DrawPoint curPos = DrawPoint(centerPosition, IsCompact() ? compactTop : 10);
    if(!IsCompact())
    {
        // The soldier on top
        constexpr Offset soldierOffset(0, 26);
        addImage(ID_imgSoldier, curPos + soldierOffset, LOADER.getImageN("io", 30));
        curPos.y += textSpacing + soldierOffset.y;

        addText(ID_txtRttr, curPos, "Return To The Roots", COLOR_YELLOW, FontStyle::CENTER, NormalFont);
        curPos.y += textSpacing;

        addText(ID_txtVersion, curPos, rttr::version::getReadableVersion(), COLOR_YELLOW, FontStyle::CENTER,
                NormalFont);
        curPos.y += textSpacing;

        addFormattedText(ID_txtCopyright, curPos,
                         "\xC2\xA9"
                         "2005 - %s Settlers Freaks",
                         COLOR_YELLOW, FontStyle::CENTER, NormalFont)
          % rttr::version::getYear();
        curPos.y += textSpacing * 2;
    }
    curPos.x = leftMargin;

    addImageButton(ID_btKeyboardLayout, curPos, imageButtonSize, TextureColor::Green2, LOADER.getImageN("io", 79));
    addText(ID_txtKeyboardLayout, curPos + textOffset, _("Keyboard layout"), COLOR_YELLOW, FontStyle::BOTTOM,
            NormalFont);
    curPos.y += imageButtonSize.y + generalSpacing;

    addImageButton(ID_btReadme, curPos, imageButtonSize, TextureColor::Green2, LOADER.getImageN("io", 79));
    addText(ID_txtReadme, curPos + textOffset, _("Load 'ReadMe' file"), COLOR_YELLOW, FontStyle::BOTTOM, NormalFont);
    curPos.y += imageButtonSize.y + generalSpacing;

    // TODO: Implement
    // addImageButton(ID_btLoad, curPos, imageButtonSize, TextureColor::Green2, LOADER.getImageN("io", 48));
    // addText(ID_txtLoad, curPos + textOffset, _("Load game!"), COLOR_YELLOW, FontStyle::BOTTOM, NormalFont);
    // curPos.y += imageButtonSize.y + generalSpacing;

    curPos.y += 3 + imageButtonSize.y / 2; // TODO: Delete this row, if the Load button is implemented
    addImageButton(ID_btSave, curPos, imageButtonSize, TextureColor::Green2, LOADER.getImageN("io", 47));
    addText(ID_txtSave, curPos + textOffset, _("Save game!"), COLOR_YELLOW, FontStyle::BOTTOM, NormalFont);
    curPos.y += 3 + imageButtonSize.y / 2; // TODO: Delete this row, if the Load button is implemented
    curPos.y += imageButtonSize.y + generalSpacing;

    // Sound on/off + volume
    addImageButton(ID_btSoundEffects, curPos, imageButtonSize, TextureColor::Green2,
                   LOADER.getImageN("io", 114 + !SETTINGS.sound.effectsEnabled)); //-V807
    addProgress(ID_pgEffectVol, curPos + optionOffset, optionSizeSmall, TextureColor::Green2, 139, 138, 100)
      ->setPosition((SETTINGS.sound.effectsVolume * 100) / 255);
    curPos.y += imageButtonSize.y;
    curPos.x += optionOffset.x;

    addCheckBox(ID_cpBirdSounds, curPos, optionSizeSmall, TextureColor::Green2, _("Bird sounds"), NormalFont, false)
      ->setChecked(SETTINGS.sound.birdsEnabled);
    curPos.y += optionSizeSmall.y + generalSpacing * 3;
    curPos.x = leftMargin;

    // Music on/off + volume
    addImageButton(ID_btMusic, curPos, imageButtonSize, TextureColor::Green2,
                   LOADER.getImageN("io", 116 + !SETTINGS.sound.musicEnabled));
    addProgress(ID_pgMusicVol, curPos + optionOffset, optionSizeSmall, TextureColor::Green2, 139, 138, 100)
      ->setPosition((SETTINGS.sound.musicVolume * 100) / 255);
    curPos.y += imageButtonSize.y;
    curPos.x += optionOffset.x;

    addTextButton(ID_btMusicPlayer, curPos, optionSizeSmall, TextureColor::Green2, _("Music player"), NormalFont);
    curPos.y += optionSizeSmall.y + generalSpacing * 3;
    curPos.x = leftMargin;

    // Buttons at the bottom
    curPos.x = centerPosition - optionSizeBig.x / 2;
    addTextButton(ID_btAdvanced, curPos, optionSizeBig, TextureColor::Green2, _("Advanced"), NormalFont);
    curPos.y += optionSizeBig.y + generalSpacing;
    addTextButton(ID_btSurrender, curPos, optionSizeBig, TextureColor::Red1, _("Surrender"), NormalFont);
    curPos.y += optionSizeBig.y + generalSpacing;

    // "Spiel beenden" gibt es NUR fuer den Hauptsitzplatz.
    //
    // Der Unterschied zu "Aufgeben" darueber ist kein gradueller: iwSurrender erzeugt ein
    // GameCommand, und das bucht auf den Spieler, in dessen Namen gerade verarbeitet wird
    // (GameClient::addGC ueber den Fensterbesitz) - ein Sitzplatz gibt also SEIN Volk auf, die
    // Partie laeuft weiter. iwEndgame ruft GAMEMANAGER.showMenu() und wirft damit die PARTIE
    // weg, fuer alle vier Menschen vor dem Fernseher, ohne Spielerbezug und ohne Rueckweg.
    //
    // Bis zu dieser Phase war das fuer die Sitzplaetze 1 bis 3 unerreichbar - sie kamen an die
    // Knopfleiste gar nicht heran. Mit dem Padmenue sind es drei Knopfdruecke von JEDEM Pad aus
    // (Back -> Hauptauswahl -> Einstellungen), und der Bestaetigungsdialog gehoert absichtlich
    // dem BILDSCHIRM (iwEndgame: setOwner(SHARED_WINDOW_OWNER)), liegt also fuer jeden obenauf.
    // Vier Kinder am Fernseher, eines findet den Knopf - die Partie ist weg.
    //
    // Die Regel ist dieselbe wie bei den gemerkten Fenstereinstellungen (IngameWindow.cpp): was
    // den BILDSCHIRM betrifft und nicht einen Sitzplatz, gehoert dem Sitzplatz, dem auch Maus,
    // Tastatur und Knopfleiste gehoeren - der Hauptansicht. Besitzerlose Fenster
    // Der heutige Einzelspieler und der Tastaturweg sind BEIDE Besitzer 0 und behalten den Knopf
    // deshalb ueber die zweite Bedingung: msgKeyDown oeffnet in seiner ersten Zeile
    // ViewScope(primary().GetIndex()). Fuer sie aendert sich KEIN Bit. Der
    // SHARED_WINDOW_OWNER-Zweig ist im heutigen Baum unerreichbar - iwOptionsWindow entsteht nur
    // in dskGameInterface (unter ViewScope(primary())) und in iwMainMenu (unter der Klammer des
    // Hauptauswahlfensters, das nie besitzerlos ist) - und steht hier als Vorsicht.
    //
    // Was der Hauptspieler dadurch NICHT verliert: ALT+Q oeffnet denselben Dialog weiterhin
    // direkt (dskGameInterface::msgKeyDown), und der Siegdialog (iwVictory) ebenso.
    if(getOwner() == SHARED_WINDOW_OWNER || getOwner() == 0)
        addTextButton(ID_btEndGame, curPos, optionSizeBig, TextureColor::Red1, _("End game"), NormalFont);
}

void iwOptionsWindow::msgButtonClick(const unsigned ctrl_id)
{
    switch(ctrl_id)
    {
        case ID_btEndGame:
            WINDOWMANAGER.toggleWindow(std::make_unique<iwEndgame>());
            close();
            break;
        case ID_btKeyboardLayout:
            WINDOWMANAGER.toggleWindow(std::make_unique<iwTextfile>("keyboardlayout.txt", _("Keyboard layout")));
            break;
        case ID_btReadme: WINDOWMANAGER.toggleWindow(std::make_unique<iwTextfile>("readme.txt", _("Readme!"))); break;
        case ID_btSave: WINDOWMANAGER.toggleWindow(std::make_unique<iwSave>()); break;

        case ID_btSoundEffects:
            SETTINGS.sound.effectsEnabled = !SETTINGS.sound.effectsEnabled; //-V807
            getCtrl<ctrlImageButton>(ID_btSoundEffects)
              ->setImage(LOADER.getTextureN("io", 114 + !SETTINGS.sound.effectsEnabled));

            if(!SETTINGS.sound.effectsEnabled)
                soundManager.stopAll();
            break;

        case ID_btMusic:
            SETTINGS.sound.musicEnabled = !SETTINGS.sound.musicEnabled;
            getCtrl<ctrlImageButton>(ID_btMusic)
              ->setImage(LOADER.getTextureN("io", 116 + !SETTINGS.sound.musicEnabled));
            if(SETTINGS.sound.musicEnabled)
                MUSICPLAYER.play();
            else
                MUSICPLAYER.stop();
            break;
        case ID_btMusicPlayer: WINDOWMANAGER.toggleWindow(std::make_unique<iwMusicPlayer>()); break;
        case ID_btSurrender:
            WINDOWMANAGER.replaceWindow(std::make_unique<iwSurrender>());
            close();
            break;
        case ID_btAdvanced:
            WINDOWMANAGER.replaceWindow(std::make_unique<iwSettings>());
            close();
            break;
    }
}

void iwOptionsWindow::msgProgressChange(const unsigned ctrl_id, const unsigned short position)
{
    switch(ctrl_id)
    {
        case ID_pgEffectVol:
            SETTINGS.sound.effectsVolume = static_cast<uint8_t>((position * 255) / 100);
            AUDIODRIVER.setMasterEffectVolume(SETTINGS.sound.effectsVolume);
            break;
        case ID_pgMusicVol:
            SETTINGS.sound.musicVolume = static_cast<uint8_t>((position * 255) / 100);
            AUDIODRIVER.setMusicVolume(SETTINGS.sound.musicVolume);
            break;
    }
}

void iwOptionsWindow::msgCheckboxChange(const unsigned ctrl_id, const bool checked)
{
    RTTR_Assert(ctrl_id == ID_cpBirdSounds);
    SETTINGS.sound.birdsEnabled = checked;
}
