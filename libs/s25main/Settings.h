// Copyright (C) 2005 - 2026 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "CampaignSettings.h"
#include "DrawPoint.h"
#include "driver/VideoInterface.h"
#include "driver/VideoMode.h"
#include "frontend/PlayerProfiles.h"
#include "gameData/const_gui_ids.h"
#include "s25util/ProxySettings.h"
#include "s25util/Singleton.h"
#include <boost/filesystem/path.hpp>
#include <array>
#include <cstdint>
#include <map>
#include <optional>
#include <string>

#undef interface

namespace validate {
std::optional<uint16_t> checkPort(const std::string& port);
bool checkPort(int port);
} // namespace validate

struct PersistentWindowSettings
{
    DrawPoint lastPos = DrawPoint::invalid();
    DrawPoint restorePos = DrawPoint::invalid();
    bool isOpen = false;
    bool isPinned = false;
    bool isMinimized = false;
};

enum class MapScrollMode
{
    ScrollSame,
    ScrollOpposite, // S2 Original
    GrabAndDrag
};

enum class SubmitDebugData : uint8_t
{
    AskAtStart = 0, // I.e. undecided
    Yes = 1,
    AlwaysAsk = 2
};
constexpr auto maxEnumValue(SubmitDebugData)
{
    return SubmitDebugData::AlwaysAsk;
}

/// Configuration class
class Settings : public Singleton<Settings, SingletonPolicies::WithLongevity>
{
public:
    static constexpr unsigned Longevity = 18;

    Settings();

    void load();
    void save();

    /// Per-account save data (Warpzone, 2026-11-06): interface, addons and campaigns ("the game's own
    /// options and progress") live in this file instead of CONFIG.INI; display, sound, drivers stay the
    /// machine's. Empty = everything in CONFIG.INI (tests, builds without Warpzone).
    void SetAccountFile(const boost::filesystem::path& file);
    const boost::filesystem::path& GetAccountFile() const { return accountFile_; }
    /// Read the account sections from the account file (defaults when it has none yet).
    void LoadAccount();
    /// Write the account sections to `file` (also used to hand old shared values to the first account).
    bool SaveAccountTo(const boost::filesystem::path& file) const;

protected:
    void loadDefaults();
    void loadIngameDefaults();

    void loadIngame();
    void saveIngame();

public:
    struct
    {
        SubmitDebugData submitDebugData;
        bool useUPNP, smartCursor, debugMode, showGFInfo;
        /// s25coop: newest version whose changelog the player has seen (shown again after an update)
        std::string coopChangelogSeen;
        /// s25coop: Warpzone launcher settings taken last time ("key=value;..."), see warpzone/CommonSettings.h
        std::string warpzoneApplied;
    } global;

    struct
    {
        VideoMode fullscreenSize, windowedSize;
        signed short framerate; // <0 for unlimited, 0 for HW Vsync
        DisplayMode displayMode;
        bool vbo;
        bool sharedTextures;
        unsigned guiScale; ///< UI scaling in percent; 0 indicates automatic selection
        /// First-run Deck automatic scale profile; stored settings, including false, win over detection.
        bool steamDeckUi;
        /// Fernsehmodus. Aus ohne Deck-Profil heisst: die Darstellung ist BIT-IDENTISCH zu der vor
        /// dieser Aenderung - weder die empfohlene GUI-Skalierung noch der Startzoom noch die
        /// Fensterklemme aendern sich. An heisst: die Bedienoberflaeche wird gegen eine logische
        /// Leinwand von tv::UI_REFERENCE_HEIGHT Zeilen skaliert, die Karte startet auf einem
        /// dazu passenden Zoom, und Fenster halten den Safe-Area-Rand ein.
        bool tvMode;
        /// Safe-Area-Rand je Seite in Prozent (0..tv::SAFE_AREA_PERCENT_MAX). Wirkt nur bei
        /// eingeschaltetem Fernsehmodus.
        unsigned tvSafeAreaPercent;
        /// s25coop "Graphics: HD": sprites and textures smoothed at twice the resolution (ogl/hdUpscale.h).
        /// Off = the original graphics, unchanged.
        bool hdGraphics;
    } video;

    struct
    {
        std::string language;
    } language;

    struct
    {
        std::string audio;
        std::string video;
    } driver;

    struct
    {
        bool musicEnabled;
        uint8_t musicVolume;
        bool effectsEnabled;
        uint8_t effectsVolume;
        bool birdsEnabled;
        std::string playlist; /// musicplayer playlist name
    } sound;

    struct
    {
        std::string name;
        unsigned portraitIndex;
        std::string password;
        bool savePassword;
    } lobby;

    struct
    {
        std::string lastIP; /// last entered ip or hostname
        uint16_t localPort;
        bool ipv6; /// listen/connect on ipv6 as default or not
    } server;

    ProxySettings proxy;

    struct
    {
        unsigned autosaveInterval;
        MapScrollMode mapScrollMode;
        bool enableWindowPinning;
        unsigned windowSnapDistance;
        /// Opt-in: controller Back opens the fixed side panel instead of the system menu ring.
        bool controllerPanel;
        /// How much on-screen help (in-game brief, menu footer): 0 = full, 1 = buttons only, 2 = off.
        /// The default for every seat; a seat changes its own copy from the system ring.
        unsigned helpLevel;
        /// Title and home show a small running AI game behind the menu (frontend/MenuShell) instead of the still
        /// picture
        bool livingMenu;
    } interface;

    struct
    {
        bool scaleStatistics;
        bool showNames;
        bool showProductivity;
        bool showBQ;
        bool minimapExtended;
    } ingame;

    struct
    {
        std::map<GUI_ID, PersistentWindowSettings> persistentSettings;
    } windows;

    struct
    {
        std::map<unsigned, unsigned> configuration;
    } addons;

    CampaignSettings campaigns;

    /// Player profiles of the party page (name, colour, nation)
    frontend::PlayerProfiles profiles;

    static const std::array<short, 13> SCREEN_REFRESH_RATES;

private:
    void LoadAccountDefaults();
    boost::filesystem::path accountFile_;

    static const int VERSION;
    static const std::array<std::string, 12> SECTION_NAMES;
};

#define SETTINGS Settings::inst()
