// Copyright (C) 2026 s25coop contributors
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "Settings.h"
#include "warpzone/CommonSettings.h"
#include "rttr/test/Fixture.hpp"
#include "rttr/test/TmpFolder.hpp"
#include <boost/filesystem/operations.hpp>
#include <boost/nowide/cstdlib.hpp>
#include <boost/nowide/fstream.hpp>
#include <boost/test/unit_test.hpp>

namespace wzc = warpzone::common;

namespace {
/// Settings is a singleton: the tests change SETTINGS and put the touched groups back afterwards.
struct RestoreSettings
{
    decltype(Settings::global) global = SETTINGS.global;
    decltype(Settings::video) video = SETTINGS.video;
    decltype(Settings::sound) sound = SETTINGS.sound;
    decltype(Settings::language) language = SETTINGS.language;
    ~RestoreSettings()
    {
        SETTINGS.global = global;
        SETTINGS.video = video;
        SETTINGS.sound = sound;
        SETTINGS.language = language;
    }
};
} // namespace

BOOST_AUTO_TEST_SUITE(WarpzoneCommonSettings)

BOOST_AUTO_TEST_CASE(ParsesLauncherFile)
{
    const auto v = wzc::parse(R"({ "display": "fullscreen", "resolution": [1920, 1080], "vsync": false,
        "volume": { "master": 0.5, "music": 0.8, "effects": 1.0 }, "language": "zh-Hans", "future": {"x": 1} })");
    BOOST_TEST_REQUIRE(v.has_value());
    BOOST_TEST((v->display == DisplayMode::Fullscreen));
    BOOST_TEST_REQUIRE(v->resolution.has_value());
    BOOST_TEST(v->resolution->width == 1920u);
    BOOST_TEST(v->resolution->height == 1080u);
    BOOST_TEST(!v->desktopResolution);
    BOOST_TEST((v->vsync == false));
    BOOST_TEST(*v->musicGain == 0.16f, boost::test_tools::tolerance(1e-5f));
    BOOST_TEST(*v->effectsGain == 0.25f, boost::test_tools::tolerance(1e-5f));
    BOOST_TEST(*v->language == "zh_CN");

    const auto d = wzc::parse(R"({"display":"borderless","resolution":"desktop","vsync":true,"language":"auto"})");
    BOOST_TEST_REQUIRE(d.has_value());
    BOOST_TEST((d->display == DisplayMode::BorderlessWindow));
    BOOST_TEST(d->desktopResolution);
    BOOST_TEST(!d->resolution.has_value());
    BOOST_TEST(*d->vsync);
    BOOST_TEST(*d->language == "");
    BOOST_TEST(!d->musicGain.has_value());

    // Bad values are ignored, broken JSON gives nothing
    const auto bad = wzc::parse(R"({"display":"huge","resolution":[10,10],"volume":{"music":"loud"},"language":"x;y"})");
    BOOST_TEST_REQUIRE(bad.has_value());
    BOOST_TEST(!bad->display.has_value());
    BOOST_TEST(!bad->resolution.has_value());
    BOOST_TEST(!bad->musicGain.has_value());
    BOOST_TEST(!bad->language.has_value());
    BOOST_TEST(!wzc::parse("{ not json").has_value());

    BOOST_TEST(*wzc::toRttrLanguage("pt-BR") == "pt_BR");
    BOOST_TEST(*wzc::toRttrLanguage("de") == "de");
    BOOST_TEST(*wzc::toRttrLanguage("en") == "en_GB");

    // Only languages we ship: region dropped when only the language exists, unknown ones ignored
    rttr::test::TmpFolder langs;
    boost::nowide::ofstream(langs.get() / "rttr-de.mo") << "x";
    boost::nowide::ofstream(langs.get() / "rttr-pt_BR.mo") << "x";
    BOOST_TEST(*wzc::toShippedLanguage("de_DE", langs.get()) == "de");
    BOOST_TEST(*wzc::toShippedLanguage("pt_BR", langs.get()) == "pt_BR");
    BOOST_TEST(*wzc::toShippedLanguage("", langs.get()) == "");
    BOOST_TEST(!wzc::toShippedLanguage("xx_YY", langs.get()).has_value());
    BOOST_TEST(wzc::toRttrVolume(1.f) == 255u);
    BOOST_TEST(wzc::toRttrVolume(0.64f) == 163u);
}

BOOST_FIXTURE_TEST_CASE(LauncherChangeWinsPlayerChoiceStays, RestoreSettings)
{
    Settings& s = SETTINGS;
    s.video.displayMode = DisplayMode::Windowed;
    s.video.framerate = 0;
    s.sound.musicVolume = 30;
    s.sound.effectsVolume = 75;
    s.language.language = "de";

    const auto launcher = *wzc::parse(
      R"({"display":"borderless","resolution":"desktop","vsync":true,"volume":{"master":1,"music":0.8,"effects":1},"language":"auto"})");
    bool lang = false;
    // First start with the launcher: everything is taken
    auto record = wzc::apply(s, launcher, "", &lang);
    BOOST_TEST((s.video.displayMode == DisplayMode::BorderlessWindow));
    BOOST_TEST(s.sound.musicVolume == 163u);
    BOOST_TEST(s.sound.effectsVolume == 255u);
    BOOST_TEST(s.language.language == "");
    BOOST_TEST(lang);

    // The player picks windowed and German in the game: the next start with the same launcher file keeps that
    s.video.displayMode = DisplayMode::Windowed;
    s.language.language = "de";
    s.sound.musicVolume = 10;
    const auto again = wzc::apply(s, launcher, record, &lang);
    BOOST_TEST(again == record);
    BOOST_TEST((s.video.displayMode == DisplayMode::Windowed));
    BOOST_TEST(s.language.language == "de");
    BOOST_TEST(s.sound.musicVolume == 10u);
    BOOST_TEST(!lang);

    // The launcher's music volume changes: only that is taken
    auto louder = launcher;
    louder.musicGain = 1.f;
    louder.vsync = false;
    record = wzc::apply(s, louder, record, &lang);
    BOOST_TEST(s.sound.musicVolume == 255u);
    BOOST_TEST(s.video.framerate == -1);
    BOOST_TEST((s.video.displayMode == DisplayMode::Windowed));
    BOOST_TEST(s.language.language == "de");

    // Silent music in the launcher switches music off; a frame cap the player set survives vsync=false
    louder.musicGain = 0.f;
    s.video.framerate = 60;
    louder.vsync = true;
    record = wzc::apply(s, louder, record, &lang);
    BOOST_TEST(s.video.framerate == 0);
    BOOST_TEST(!s.sound.musicEnabled);
    s.video.framerate = 60;
    louder.vsync = false;
    record = wzc::apply(s, louder, record, &lang);
    BOOST_TEST(s.video.framerate == 60);

    // Launcher switches to fullscreen at the desktop size: borderless, no mode switch to a small fullscreen size
    auto full = louder;
    full.display = DisplayMode::Fullscreen;
    record = wzc::apply(s, full, record, &lang);
    BOOST_TEST((s.video.displayMode == DisplayMode::BorderlessWindow));
    // ...but a fullscreen the player picks in the game afterwards stays
    s.video.displayMode = DisplayMode::Fullscreen;
    wzc::apply(s, full, record, &lang);
    BOOST_TEST((s.video.displayMode == DisplayMode::Fullscreen));
}

BOOST_FIXTURE_TEST_CASE(ReadsFileFromWarpzoneHome, RestoreSettings)
{
    rttr::test::TmpFolder tmp;
    boost::nowide::setenv("WARPZONE_HOME", tmp.get().string().c_str(), 1);
    boost::nowide::unsetenv("WARPZONE_SETTINGS");
    Settings& s = SETTINGS;
    s.global.warpzoneApplied.clear();
    s.video.displayMode = DisplayMode::Windowed;
    BOOST_TEST(wzc::findFile().empty());
    BOOST_TEST(!wzc::applyFromLauncher(s));
    {
        boost::nowide::ofstream out(tmp.get() / "settings.json");
        out << R"({"display":"fullscreen","resolution":[1280,800]})";
    }
    BOOST_TEST(wzc::findFile() == tmp.get() / "settings.json");
    BOOST_TEST(wzc::applyFromLauncher(s));
    BOOST_TEST((s.video.displayMode == DisplayMode::Fullscreen));
    BOOST_TEST(s.video.fullscreenSize.width == 1280u);
    BOOST_TEST(s.global.warpzoneApplied == "display=fullscreen;resolution=1280x800");
    // Nothing new the second time
    BOOST_TEST(!wzc::applyFromLauncher(s));
    rttr::test::resetWarpzoneHome();
}

BOOST_AUTO_TEST_SUITE_END()
