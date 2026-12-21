// Copyright (C) 2026 s25coop contributors
//
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "driver/VideoMode.h"
#include <boost/filesystem/path.hpp>
#include <cstdint>
#include <optional>
#include <string>

class Settings;

/// Warpzone's "settings for all games" (docs/launcher.md: <warpzone data>/settings.json, written by the launcher).
/// The game reads them at start. A value is taken only when it differs from the one taken last time, so a change
/// in the launcher wins at the next start, and a choice the player makes in the game's own options stays until the
/// launcher's value changes again. Works without libwarpzone: the file is plain JSON.
namespace warpzone::common {

struct Values
{
    std::optional<DisplayMode::Type> display;
    /// "desktop" -> desktopResolution; [w,h] -> resolution
    bool desktopResolution = false;
    std::optional<VideoMode> resolution;
    std::optional<bool> vsync;
    /// Amplitudes 0..1 through the shared perceptual curve: gain = (master*music)^2
    std::optional<float> musicGain, effectsGain;
    /// RTTR locale code ("" = system language), mapped from the launcher's BCP 47 tag ("auto" = "")
    std::optional<std::string> language;
};

/// The launcher's data folder: $WARPZONE_HOME, else ~/.local/share/warpzone or $XDG_DATA_HOME/warpzone,
/// %APPDATA%\warpzone, ~/Library/Application Support/warpzone. Empty when none of those is known.
boost::filesystem::path dataDir();

/// $WARPZONE_SETTINGS, else $WARPZONE_HOME/settings.json, else the launcher's data folder
/// (~/.local/share/warpzone or $XDG_DATA_HOME/warpzone, %APPDATA%\warpzone, ~/Library/Application Support/warpzone).
/// Empty when that file does not exist.
boost::filesystem::path findFile();

/// Parse the file's JSON; unknown keys and bad values are ignored (nothing is taken for them).
std::optional<Values> parse(const std::string& json);

/// BCP 47 tag -> RTTR locale code: "auto" -> "", "en" -> "en_GB", "zh-Hans" -> "zh_CN", "pt-BR" -> "pt_BR";
/// nullopt for a tag that is no locale code
std::optional<std::string> toRttrLanguage(const std::string& tag);

/// The code itself when rttr-<code>.mo is in languageDir, else its language part ("de_DE" -> "de"), else nullopt
std::optional<std::string> toShippedLanguage(const std::string& code, const boost::filesystem::path& languageDir);

/// RTTR volume (0..255, linear amplitude) for a gain
uint8_t toRttrVolume(float gain);

/// Apply the values that changed since `lastApplied` (Settings::global.warpzoneApplied) to `settings` and
/// return the new record. *languageChanged tells whether settings.language.language was set.
std::string apply(Settings& settings, const Values& values, const std::string& lastApplied, bool* languageChanged);

/// findFile + parse + apply to settings (record in settings.global.warpzoneApplied); logs what was taken.
/// True when a setting was taken (the caller saves the settings); false without a (readable) file or change.
bool applyFromLauncher(Settings& settings);

} // namespace warpzone::common
