// Copyright (C) 2026 s25coop contributors
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "CommonSettings.h"
#include "RttrConfig.h"
#include "Settings.h"
#include "files.h"
#include "s25util/System.h"
#include "s25util/Log.h"
#include <boost/filesystem/operations.hpp>
#include <boost/nowide/fstream.hpp>
#include <boost/property_tree/json_parser.hpp>
#include <boost/property_tree/ptree.hpp>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <map>
#include <sstream>
#include <vector>

namespace warpzone::common {
namespace {
    namespace bfs = boost::filesystem;
    namespace pt = boost::property_tree;

    std::string env(const char* name)
    {
        // nowide underneath: non-ASCII user folders on Windows stay intact
        return System::getEnvVar(name);
    }

    std::optional<float> number(const pt::ptree& tree, const char* path)
    {
        const auto v = tree.get_optional<float>(path);
        if(!v || !std::isfinite(*v))
            return std::nullopt;
        return std::clamp(*v, 0.f, 1.f);
    }

    /// "key=value;key=value" <-> map. Values never hold ';' or '=' (we write them ourselves).
    std::map<std::string, std::string> splitRecord(const std::string& record)
    {
        std::map<std::string, std::string> result;
        std::istringstream in(record);
        std::string item;
        while(std::getline(in, item, ';'))
        {
            const auto eq = item.find('=');
            if(eq != std::string::npos)
                result[item.substr(0, eq)] = item.substr(eq + 1);
        }
        return result;
    }

    std::string joinRecord(const std::map<std::string, std::string>& record)
    {
        std::string result;
        for(const auto& [key, value] : record)
        {
            if(!result.empty())
                result += ';';
            result += key + '=' + value;
        }
        return result;
    }
} // namespace

bfs::path dataDir()
{
    if(const auto home = env("WARPZONE_HOME"); !home.empty())
        return home;
#if defined(_WIN32)
    if(const auto appData = env("APPDATA"); !appData.empty())
        return bfs::path(appData) / "warpzone";
#elif defined(__APPLE__)
    if(const auto home = env("HOME"); !home.empty())
        return bfs::path(home) / "Library" / "Application Support" / "warpzone";
#else
    if(const auto xdg = env("XDG_DATA_HOME"); !xdg.empty())
        return bfs::path(xdg) / "warpzone";
    if(const auto home = env("HOME"); !home.empty())
        return bfs::path(home) / ".local" / "share" / "warpzone";
#endif
    return {};
}

bfs::path findFile()
{
    bfs::path file;
    if(const auto explicitFile = env("WARPZONE_SETTINGS"); !explicitFile.empty())
        file = explicitFile;
    else if(const auto dir = dataDir(); !dir.empty())
        file = dir / "settings.json";
    boost::system::error_code ec;
    if(file.empty() || !bfs::is_regular_file(file, ec))
        return {};
    return file;
}

std::optional<std::string> toRttrLanguage(const std::string& tag)
{
    if(tag.empty() || tag == "auto")
        return "";
    if(tag == "en" || tag == "en-GB" || tag == "en-US")
        return "en_GB";
    if(tag == "zh-Hans" || tag == "zh-CN" || tag == "zh")
        return "zh_CN";
    if(tag == "zh-Hant" || tag == "zh-TW")
        return "zh_TW";
    std::string code = tag;
    std::replace(code.begin(), code.end(), '-', '_');
    // Only plain locale characters: the code goes to setlocale and into our settings record
    if(!std::all_of(code.begin(), code.end(), [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; }))
        return std::nullopt;
    return code;
}

std::optional<std::string> toShippedLanguage(const std::string& code, const bfs::path& languageDir)
{
    if(code.empty())
        return code;
    boost::system::error_code ec;
    const auto shipped = [&](const std::string& c) { return bfs::exists(languageDir / ("rttr-" + c + ".mo"), ec); };
    if(shipped(code))
        return code;
    // "de_DE" -> "de": the options pages match codes exactly
    const auto primary = code.substr(0, code.find('_'));
    if(primary != code && shipped(primary))
        return primary;
    return std::nullopt;
}

uint8_t toRttrVolume(float gain)
{
    return static_cast<uint8_t>(std::lround(std::clamp(gain, 0.f, 1.f) * 255.f));
}

std::optional<Values> parse(const std::string& json)
{
    pt::ptree tree;
    try
    {
        std::istringstream in(json);
        pt::read_json(in, tree);
    } catch(const pt::ptree_error&)
    {
        return std::nullopt;
    }
    Values values;
    if(const auto display = tree.get_optional<std::string>("display"))
    {
        if(*display == "borderless")
            values.display = DisplayMode::BorderlessWindow;
        else if(*display == "fullscreen")
            values.display = DisplayMode::Fullscreen;
        else if(*display == "windowed")
            values.display = DisplayMode::Windowed;
    }
    if(const auto resolution = tree.get_child_optional("resolution"))
    {
        if(resolution->empty())
            values.desktopResolution = resolution->data() == "desktop";
        else
        {
            std::vector<unsigned> wh;
            for(const auto& item : *resolution)
            {
                const auto v = item.second.get_value_optional<unsigned>();
                if(v)
                    wh.push_back(*v);
            }
            if(wh.size() == 2 && wh[0] >= 640 && wh[1] >= 480 && wh[0] <= 16384 && wh[1] <= 16384)
                values.resolution = VideoMode(wh[0], wh[1]);
        }
    }
    if(const auto vsync = tree.get_optional<std::string>("vsync"))
    {
        if(*vsync == "true")
            values.vsync = true;
        else if(*vsync == "false")
            values.vsync = false;
    }
    const float master = number(tree, "volume.master").value_or(1.f);
    if(const auto music = number(tree, "volume.music"))
        values.musicGain = (master * *music) * (master * *music);
    if(const auto effects = number(tree, "volume.effects"))
        values.effectsGain = (master * *effects) * (master * *effects);
    if(const auto language = tree.get_optional<std::string>("language"))
        values.language = toRttrLanguage(*language);
    return values;
}

std::string apply(Settings& settings, const Values& values, const std::string& lastApplied, bool* languageChanged)
{
    auto record = splitRecord(lastApplied);
    // Take `value` for `key` only when it differs from what was taken last time.
    const auto changed = [&record](const char* key, const std::string& value) {
        auto& last = record[key];
        if(last == value)
            return false;
        last = value;
        return true;
    };

    bool tookDisplay = false;
    if(values.display)
    {
        const char* names[] = {"windowed", "fullscreen", "borderless"};
        if(changed("display", names[*values.display]))
        {
            settings.video.displayMode.type = *values.display;
            tookDisplay = true;
        }
    }
    if(values.resolution)
    {
        const auto& r = *values.resolution;
        if(changed("resolution", std::to_string(r.width) + "x" + std::to_string(r.height)))
            settings.video.fullscreenSize = settings.video.windowedSize = r;
    } else if(values.desktopResolution && changed("resolution", "desktop"))
        tookDisplay = true; // borderless always covers the desktop; windowed keeps the game's own size
    // Fullscreen at the desktop resolution = borderless: the same picture without switching the monitor's mode
    // (the desktop size is unknown before the video driver runs; the default fullscreen size is only 800x600).
    if(tookDisplay && values.desktopResolution && values.display == DisplayMode::Fullscreen
       && settings.video.displayMode == DisplayMode::Fullscreen)
        settings.video.displayMode.type = DisplayMode::BorderlessWindow;
    if(values.vsync && changed("vsync", *values.vsync ? "1" : "0"))
    {
        if(*values.vsync)
            settings.video.framerate = 0; // HW vsync
        else if(settings.video.framerate == 0)
            settings.video.framerate = -1; // unlimited; a frame cap the player set stays
    }
    if(values.musicGain)
    {
        const auto volume = toRttrVolume(*values.musicGain);
        if(changed("music", std::to_string(volume)))
        {
            settings.sound.musicVolume = volume;
            settings.sound.musicEnabled = volume > 0;
        }
    }
    if(values.effectsGain)
    {
        const auto volume = toRttrVolume(*values.effectsGain);
        if(changed("effects", std::to_string(volume)))
        {
            settings.sound.effectsVolume = volume;
            settings.sound.effectsEnabled = volume > 0;
        }
    }
    bool langChanged = false;
    if(values.language && changed("language", values.language->empty() ? "auto" : *values.language))
    {
        settings.language.language = *values.language;
        langChanged = true;
    }
    if(languageChanged)
        *languageChanged = langChanged;
    return joinRecord(record);
}

bool applyFromLauncher(Settings& settings)
{
    const auto file = findFile();
    if(file.empty())
        return false;
    boost::nowide::ifstream in(file);
    std::stringstream content;
    content << in.rdbuf();
    auto values = parse(content.str());
    if(!values)
    {
        LOG.write("Warpzone settings %1% unreadable, ignored\n") % file;
        return false;
    }
    if(values && values->language)
        values->language = toShippedLanguage(*values->language, RTTRCONFIG.expandPath(s25::folders::languages));
    const auto before = settings.global.warpzoneApplied;
    bool languageChanged = false;
    settings.global.warpzoneApplied = apply(settings, *values, before, &languageChanged);
    if(settings.global.warpzoneApplied != before)
        LOG.write("Took Warpzone launcher settings: %1%\n") % settings.global.warpzoneApplied;
    return languageChanged || settings.global.warpzoneApplied != before;
}

} // namespace warpzone::common
