// Copyright (C) 2005 - 2026 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "Debug.h"
#include "GameManager.h"
#include "QuickStartGame.h"
#include "RTTR_AssertError.h"
#include "RTTR_Version.h"
#include "RttrConfig.h"
#include "Settings.h"
#include "SignalHandler.h"
#include "WindowManager.h"
#include "commands.h"
#include "drivers/AudioDriverWrapper.h"
#include "drivers/VideoDriverWrapper.h"
#include "files.h"
#include "helpers/format.hpp"
#include "mygettext/mygettext.h"
#include "ogl/glAllocator.h"
#include "warpzone/Accounts.h"
#include "warpzone/Replays.h"
#include "warpzone/Standby.h"
#include "warpzone/Warp.h"
#include "warpzone/WarpSwitch.h"
#include "warpzone/WarpzoneBridge.h"
#include "world/ViewportLayout.h"
#include "libsiedler2/libsiedler2.h"
#include "s25util/LocaleHelper.h"
#include "s25util/Log.h"
#include "s25util/StringConversion.h"
#include "s25util/System.h"
#include "s25util/error.h"
#include <boost/filesystem.hpp>
#include <boost/nowide/args.hpp>
#include <boost/nowide/iostream.hpp>
#include <boost/program_options.hpp>
#include <algorithm>
#include <array>
#include <cstdlib>
#include <ctime>
#include <iostream>
#include <limits>
#include <vector>
#if RTTR_HAS_VLD
#    include <vld.h>
#endif

#ifdef _WIN32
#    include <boost/nowide/convert.hpp>
#    include <windows.h>
#    include <s25clientResources.h>
#    if defined _DEBUG && defined _MSC_VER && defined RTTR_HWETRANS
#        include <eh.h>
#    endif
#endif
#ifndef _MSC_VER
#    include <csignal>
#endif
#ifdef __ANDROID__
#    include <SDL.h> // For the sdl android entry point function (SDL_main)
#endif

namespace bfs = boost::filesystem;
namespace bnw = boost::nowide;
namespace po = boost::program_options;

/// Calls a setGlobalInstance function for the (previously) singleton type T
/// on construction and destruction
template<class T>
class SetGlobalInstanceWrapper : public T
{
    using Setter = void (*)(T*);
    Setter setter_;

public:
    template<typename... Args>
    SetGlobalInstanceWrapper(Setter setter, Args&&... args) : T(std::forward<Args>(args)...), setter_(setter)
    {
        setter_(static_cast<T*>(this));
    }
    ~SetGlobalInstanceWrapper() noexcept { setter_(nullptr); }
};

// Throw this to terminate gracefully
struct RttrExitException : std::exception
{
    int code;
    RttrExitException(int code) : code(code) {}
};

namespace {
void waitForEnter()
{
    static bool waited = false;
    if(waited)
        return;
    waited = true;
    bnw::cerr << "\n\nPress ENTER to close this window . . .\n";
    bnw::cin.clear();
    bnw::cin.ignore(std::numeric_limits<std::streamsize>::max(), '\n');
    bnw::cin.get();
}

std::string getProgramDescription()
{
    std::stringstream s;
    s << rttr::version::getTitle() << " v" << rttr::version::getVersion() << "-" << rttr::version::getRevision() << "\n"
      << "Compiled with " << System::getCompilerName() << " for " << System::getOSName();
    return s.str();
}

///////////////////////////////////////////////////////////////////////////////

#if defined _WIN32 && defined _DEBUG && defined _MSC_VER && defined RTTR_HWETRANS
/**
 *  Exception-Handler, wird bei einer C-Exception ausgeführt, falls dies mit RTTR_HWETRANS und
 *  im Projekt mit den Compilerflags (/EHa) aktiviert ist.
 *
 *  @param[in] exception_type    Typ der Exception (siehe GetExceptionCode)
 *  @param[in] exception_pointer Genaue Beschreibung der Exception (siehe GetExceptionInformation)
 */
void cExceptionHandler(unsigned exception_type, _EXCEPTION_POINTERS* exception_pointer)
{
    fatal_error("C-Exception caught\n");
}
#endif // _WIN32 && _DEBUG && RTTR_HWETRANS

bool askForDebugData()
{
#ifdef _WIN32
    std::string msg = gettext_noop("RttR crashed. Would you like to send debug information to RttR to help "
                                   "us avoiding this crash in the future? Thank you very much!");
    std::string errorTxt = gettext_noop("Error");
    try
    {
        msg = _(msg);
        errorTxt = _(errorTxt);
    } catch(...)
    {}
    std::wstring title = boost::nowide::widen(_(errorTxt));
    std::wstring text = boost::nowide::widen(_(msg));
    return (MessageBoxW(nullptr, text.c_str(), title.c_str(), MB_YESNO | MB_ICONERROR | MB_TASKMODAL | MB_SETFOREGROUND)
            == IDYES);
#else
    return false;
#endif
}
bool shouldSendDebugData()
{
    return (SETTINGS.global.submitDebugData == SubmitDebugData::Yes) || askForDebugData();
}

void showCrashMessage()
{
    std::string text = gettext_noop("RttR crashed. Please restart the application!");
    std::string errorTxt = gettext_noop("Error");
    try
    {
        text = _(text);
        errorTxt = _(errorTxt);
    } catch(...)
    {}
#ifdef _WIN32
    MessageBoxW(nullptr, boost::nowide::widen(text).c_str(), boost::nowide::widen(errorTxt).c_str(),
                MB_OK | MB_ICONERROR | MB_TASKMODAL | MB_SETFOREGROUND);
#else
    RTTR_UNUSED(errorTxt);
    bnw::cerr << text << std::endl;
#endif
}

[[noreturn]] void terminateProgramm()
{
#ifdef _DEBUG
    abort();
#else
    throw RttrExitException(1);
#endif
}

void handleException(void* pCtx = nullptr) noexcept
{
    const auto stacktrace = DebugInfo::getStackTrace(pCtx);
    try
    {
        LogTarget target = (LOG.getFileWriter()) ? LogTarget::FileAndStderr : LogTarget::Stderr;
        LOG.write("RttR crashed. Backtrace:\n", target);
        // Don't let locale mess up addresses
        s25util::ClassicImbuedStream<std::stringstream> ss;
        for(void* p : stacktrace)
            ss << p << "\n";
        LOG.write("%1%", target) % ss.str();
        if(shouldSendDebugData())
        {
            DebugInfo di;
            di.sendReplay();
            di.sendStackTrace(stacktrace);
        }
    } catch(...)
    { //-V565
      // Could not write stacktrace or send debug data. Ignore errors
    }

    showCrashMessage();
}

#ifdef _MSC_VER
LONG WINAPI exceptionHandler(LPEXCEPTION_POINTERS info)
{
    handleException(info->ContextRecord);
    terminateProgramm();
    return EXCEPTION_EXECUTE_HANDLER;
}
#else
[[noreturn]] void exceptionHandler(int /*sig*/)
{
    handleException();
    terminateProgramm();
}
#endif

void installSignalHandlers()
{
#ifdef _WIN32
    SetConsoleCtrlHandler(consoleSignalHandler, TRUE);
#else
    struct sigaction sa;
    sa.sa_handler = consoleSignalHandler;
    sa.sa_flags = 0; // SA_RESTART would not allow to interrupt connect call;
    sigemptyset(&sa.sa_mask);

    sigaction(SIGINT, &sa, nullptr);
    sigaction(SIGPIPE, &sa, nullptr);
    sigaction(SIGALRM, &sa, nullptr);
#endif

#ifdef _MSC_VER
    SetUnhandledExceptionFilter(exceptionHandler);
#    ifdef _DEBUG
#        ifdef RTTR_HWETRANS
    _set_se_translator(cExceptionHandler);
#        endif // RTTR_HWETRANS
#        ifdef RTTR_CRTDBG
    // Enable Memory-Leak-Detection
    _CrtSetDbgFlag(_CRTDBG_ALLOC_MEM_DF | _CRTDBG_LEAK_CHECK_DF /*| _CRTDBG_CHECK_EVERY_1024_DF*/);
#        endif //  RTTR_CRTDBG
#    endif     // _DEBUG

#else
    signal(SIGSEGV, exceptionHandler);
#endif // _MSC_VER
}

/**
 *  Exit-Handler, wird bei @p exit ausgeführt.
 */
void exitHandler()
{
    Socket::shutdown();
}

void setAppSymbol()
{
#ifdef _WIN32
    // set console window icon
    SendMessage(GetConsoleWindow(), WM_SETICON, ICON_BIG,
                (LPARAM)LoadIcon(GetModuleHandle(nullptr), MAKEINTRESOURCE(IDI_SYMBOL)));
    SendMessage(GetConsoleWindow(), WM_SETICON, ICON_SMALL,
                (LPARAM)LoadIcon(GetModuleHandle(nullptr), MAKEINTRESOURCE(IDI_SYMBOL)));
#endif // _WIN32
}

bool migrateFilesAndDirectories()
{
    struct MigrationEntry
    {
        std::string oldName, newName;
        bool isFolder;
    };
    const std::string sharedLibext =
#ifdef _WIN32
      "dll";
#elif defined(__APPLE__)
      "dylib";
#else
      "so";
#endif

    // Mapping from old files or directories to new ones
    // Handled in order so multiple renamings are possible
    // Empty newName = Delete
    const std::vector<MigrationEntry> migrations = {
#ifdef _WIN32
      {"~/Siedler II.5 RttR", s25::folders::config, true},
#elif defined(__APPLE__)
      {"~/.s25rttr", s25::folders::config, true},
#endif
      {std::string(s25::folders::assetsUserOverrides).append("/SOUND.LST"), "", false},
      {std::string(s25::folders::driver).append("/video/libvideoSDL.").append(sharedLibext), "", false},
    };

    try
    {
        for(const MigrationEntry& entry : migrations)
        {
            const bfs::path oldName = RTTRCONFIG.expandPath(entry.oldName);
            if(!exists(oldName))
                continue;
            if(entry.isFolder && !is_directory(oldName))
                throw std::runtime_error(helpers::format("Expected folder but %1% is not a folder", oldName));
            else if(!entry.isFolder && !is_regular_file(oldName))
                throw std::runtime_error(helpers::format("Expected file but %1% is not a file", oldName));
            if(entry.newName.empty())
            {
                LOG.write("Removing %1% which is no longer needed\n", LogTarget::Stdout) % oldName;
                boost::system::error_code ec;
                if(!remove(oldName, ec))
                    throw std::runtime_error(helpers::format("Failed to delete %1%: %2%", oldName, ec.message()));
            } else
            {
                const bfs::path newName = RTTRCONFIG.expandPath(entry.newName);
                if(exists(newName))
                {
                    throw std::runtime_error(helpers::format(
                      "Old and new %1% found. Please delete the one you don't want to keep!\nOld: %2%\nNew: %3%",
                      is_directory(oldName) ? "directory" : "file", oldName, newName));
                }
                LOG.write("Filepath of %1% has changed to %2%. Renaming...\n", LogTarget::Stdout) % oldName % newName;
                boost::system::error_code ec;
                rename(oldName, newName, ec);
                if(ec)
                {
                    throw std::runtime_error(helpers::format("Renaming %1% to %2% failed\nError: %3%\nRename it "
                                                             "yourself and/or make sure the directory is writable!",
                                                             oldName, newName, ec.message()));
                }
            }
        }
    } catch(const std::exception& e)
    {
        LOG.write("ERROR: Migration of folders and files to new locations failed: %1%\n", LogTarget::Stderr) % e.what();
        return false;
    }
    return true;
}

bool initDirectories()
{
    // Note: Do not use logger yet. Filepath may not exist
    const auto curPath = bfs::current_path();
    LOG.write("Starting in %1%\n", LogTarget::Stdout) % curPath;

    if(!migrateFilesAndDirectories())
        return false;

    // Create all required/useful folders
    const std::array<std::string, 10> dirs = {{s25::folders::config, s25::folders::logs, s25::folders::mapsOwn,
                                               s25::folders::mapsPlayed, s25::folders::replays, s25::folders::save,
                                               s25::folders::assetsUserOverrides, s25::folders::screenshots,
                                               s25::folders::playlists, s25::folders::addonPresets}};

    for(const std::string& rawDir : dirs)
    {
        const bfs::path dir = RTTRCONFIG.expandPath(rawDir);
        boost::system::error_code ec;
        bfs::create_directories(dir, ec);
        if(ec != boost::system::errc::success)
        {
            // This writes to the log. If the log folder or file could not be created, an exception is thrown
            // Make sure we catch that
            try
            {
                s25util::error(std::string("Directory ") + dir.string() + " could not be created.");
                s25util::error("Failed to start the game");
            } catch(const std::runtime_error& error)
            {
                LOG.write("Additional error: %1%\n", LogTarget::Stderr) % error.what();
            }
            return false;
        }
    }
    LOG.write("Directory for user data (config etc.): %1%\n", LogTarget::Stdout)
      % RTTRCONFIG.expandPath(s25::folders::config);

    // Write this to file too, after folders are created
    LOG.setLogFilepath(RTTRCONFIG.expandPath(s25::folders::logs));
    try
    {
        LOG.open();
        LOG.write("%1%\n\n", LogTarget::File) % getProgramDescription();
        LOG.write("Starting in %1%\n", LogTarget::File) % curPath;
    } catch(const std::exception& e)
    {
        LOG.write("Error initializing log: %1%\nSystem reports: %2%\n", LogTarget::Stderr) % e.what()
          % LOG.getLastError();
        return false;
    }
    return true;
}

bool initGame(GameManager& gameManager)
{
    libsiedler2::setAllocator(new GlAllocator());

    // Socketzeug initialisieren
    if(!Socket::initialize())
    {
        s25util::error("Could not init sockets!");
        s25util::error("Failed to start the game");
        return false;
    }

    // Spiel starten
    if(!gameManager.start())
    {
        s25util::error("Failed to start the game");
        return false;
    }
    return true;
}

int runProgram(po::variables_map& options, int argc_, char** argv_)
{
    LOG.write("%1%\n\n", LogTarget::Stdout) % getProgramDescription();
    if(!LocaleHelper::init())
        return 1;
    if(!RTTRCONFIG.init())
        return 1;
    setAppSymbol();
    installSignalHandlers();
    // Exit-Handler initialisieren
    atexit(&exitHandler);
    if(!initDirectories())
        return 1;

    // Zufallsgenerator initialisieren (Achtung: nur für Animations-Offsets interessant, für alles andere
    // (spielentscheidende) wird unser Generator verwendet)
    srand(static_cast<unsigned>(std::time(nullptr)));

    if(options.count("convert-sounds"))
    {
        try
        {
            convertAndSaveSounds(RTTRCONFIG, RTTRCONFIG.expandPath("<RTTR_USERDATA>/convertedSoundeffects"));
            return 0;
        } catch(const std::runtime_error& e)
        {
            bnw::cerr << "Error: " << e.what() << "\n";
            return 1;
        }
    }

    // Die Kommandozeile wird geprueft, BEVOR Fenster, OpenGL und Audio hochfahren: eine falsche
    // Angabe soll nicht erst den halben Spielstart kosten, und der Fehler ist so auch auf einem
    // Rechner ohne Grafikausgabe nachweisbar (tests/s25client/CMakeLists.txt).
    std::vector<std::string> aiPlayers;
    if(options.count("ai"))
        aiPlayers = options["ai"].as<std::vector<std::string>>();
    const unsigned numLocalPlayers = options["local-players"].as<unsigned>();

    if(numLocalPlayers == 0)
    {
        bnw::cerr << "Error: --local-players must be at least 1\n";
        return 1;
    }
    // Befund 3: frueh klemmen statt spaet abschneiden. Ohne diese Schranke nahm
    // GameClient::SetupLocalPlayers ALLE angeforderten Slots unter lokale Kontrolle, waehrend
    // dskGameInterface::CreateViews bei MAX_VIEWPORTS wortlos abbrach: die ueberzaehligen
    // Spieler waeren lokal gesteuert gewesen, haetten aber weder Ansicht noch Eingabegeraet
    // noch KI bekommen - stumme Geisterslots.
    if(numLocalPlayers > MAX_VIEWPORTS)
    {
        bnw::cerr << "Error: --local-players must not exceed " << MAX_VIEWPORTS
                  << ", there is one split-screen view per local player\n";
        return 1;
    }
    // F3: --local-players und --ai schliessen sich aus. Frueher hat --ai stillschweigend
    // gewonnen und die Partie startete als reine KI-Partie.
    if(numLocalPlayers > 1 && !aiPlayers.empty())
    {
        bnw::cerr << "Error: --local-players cannot be combined with --ai\n";
        return 1;
    }

    SetGlobalInstanceWrapper<GameManager> gameManager(setGlobalGameManager, LOG, SETTINGS, VIDEODRIVER, AUDIODRIVER,
                                                      WINDOWMANAGER);
    try
    {
        // Warpzone seamless switch: when this start is one (a hand-off), the window is created hidden.
        warpzone::standby::open(std::vector<std::string>(argv_, argv_ + argc_));
        const bool initialized = initGame(gameManager);
        warpzone::standby::ConsumeHidden();
        if(!initialized)
            return 2;
        warpzone::standby::Declare();
        // Warpzone rooms: sign in in the background and read the launcher's join/host arguments
        // (--warpzone-join <room>, --warpzone-code <code>, --warpzone-host). Stopped on every way out.
        warpzone::Bridge::get().start(rttr::version::getVersion(), std::vector<std::string>(argv_, argv_ + argc_));
        // The party page's profiles are this machine's Warpzone accounts (one per seat).
        warpzone::accounts::Enable();
        // Warp mode: --warpzone-warp, or the launcher's "Start games in warp mode" for a start without arguments.
        warpzone::warp::ReadLaunch(std::vector<std::string>(argv_, argv_ + argc_));
        // Save data per account: the launcher's player (--warpzone-players), else the machine's current one.
        warpzone::accounts::OpenSaveScope(warpzone::warp::LaunchPlayers().empty() ? std::string() :
                                                                                    warpzone::warp::LaunchPlayers()[0]);
        // Campaign progress of the account, fetched while the title screen shows.
        warpzone::accounts::StartProgressFetch();
        warpzone::accounts::ResumeReplayUploads(); // replays an earlier session could not send (B11c)
        struct StopBridge
        {
            ~StopBridge()
            {
                warpzone::accounts::shutdown();
                warpzone::Bridge::get().stop();
            }
        } stopBridge;

        if(options.count("map"))
        {
            if(!quickStartGame(options["map"].as<std::string>(), aiPlayers, numLocalPlayers,
                               options.count("share-player") > 0))
                return 1;
        }
        // A Warpzone replay the launcher opens (--warpzone-replay <file>, ROADMAP B11b)
        else if(const auto wzReplay = warpzone::replays::LaunchFile(std::vector<std::string>(argv_, argv_ + argc_));
                !wzReplay.empty())
        {
            if(!quickStartGame(wzReplay, {}, 1, false))
                return 1;
        }

        // Hauptschleife

        while(gameManager.run())
        {
#ifndef _WIN32
            killme = false;
#endif // !_WIN32
        }

        // A switch to another game still under way is called off (it must not take over a game that is gone).
        warpzone::switching::Cancel("the game was closed");
        // Spiel beenden
        gameManager.stop();
        // Unload the audio driver explicitly as doing so during static destruction crashes with sdl2-compat
        // (fred01/s25client 6a55c9abf; SteamOS and newer distros ship SDL2 as sdl2-compat over SDL3)
        AUDIODRIVER.unloadDriver();
        libsiedler2::setAllocator(nullptr);
    } catch(const RTTR_AssertError& error)
    {
        // Write to log file, but don't throw any errors if this fails too
        try
        {
            LOG.writeToFile(error.what());
        } catch(...)
        { //-V565
        }
        return 42;
    }
    return 0;
}
} // namespace

/**
 *  Hauptfunktion von Siedler II.5 Return to the Roots
 *
 *  @param[in] argc Anzahl übergebener Argumente
 *  @param[in] argv Array der übergebenen Argumente
 *
 *  @return Exit Status, 0 bei Erfolg, > 0 bei Fehler
 */
// Exceptions handled by registred global handlers
// NOLINTNEXTLINE(bugprone-exception-escape)
int main(int argc, char** argv)
{
    bnw::args _(argc, argv);

    po::options_description desc("Allowed options");
    // clang-format off
    desc.add_options()
        ("help,h", "Show help")
        ("map,m", po::value<std::string>(),"Map to load")
        ("ai", po::value<std::vector<std::string>>(),"AI player(s) to add")
        ("local-players", po::value<unsigned>()->default_value(1),"Number of local human players (splitscreen, debug)")
        ("share-player", "With --local-players: all local players control the same player (couch coop)")
        ("version", "Show version information and exit")
        ("convert-sounds", "Convert sounds and exit")
        ;
    // clang-format on
    po::positional_options_description positionalOptions;
    positionalOptions.add("map", 1);

    po::variables_map options;
    try
    {
        // The Warpzone launcher passes --warpzone-* arguments (join, host, warp mode, players, some with a value);
        // they are the bridge's (warpzone::Bridge::Start gets the full command line), not ours. Everything else
        // is parsed as before, unknown options still being an error.
        std::vector<std::string> ours;
        for(int i = 1; i < argc; ++i)
        {
            const std::string arg = argv[i];
            if(arg.rfind("--warpzone-", 0) != 0)
            {
                ours.push_back(arg);
                continue;
            }
            // Only these take a value (the others, like --warpzone-warp or --warpzone-host, are flags).
            static const std::array<const char*, 7> withValue{
              "--warpzone-join",   "--warpzone-code",   "--warpzone-players", "--warpzone-handoff",
              "--warpzone-replay", "--warpzone-resume", "--warpzone-tick"};
            if(arg.find('=') == std::string::npos && i + 1 < argc
               && std::find_if(withValue.begin(), withValue.end(), [&arg](const char* o) { return arg == o; })
                    != withValue.end())
                ++i; // its value
        }
        const auto parsed = po::command_line_parser(ours).options(desc).positional(positionalOptions).run();
        po::store(parsed, options);
        // Catch the generic stdlib exception as hidden visibility messes up boost typeinfo on OSX
    } catch(const std::exception& e)
    {
        bnw::cerr << "Error: " << e.what() << "\n\n";
        bnw::cerr << desc << "\n";
        return 1;
    }
    po::notify(options);

    if(options.count("help"))
    {
        bnw::cout << desc << "\n";
        return 0;
    }
    if(options.count("version"))
    {
        bnw::cout << getProgramDescription() << std::endl;
        return 0;
    }

    int result;
    try
    {
        result = runProgram(options, argc, argv);
    } catch(const RttrExitException& e)
    {
        result = e.code;
    } catch(const std::exception& e)
    {
        bnw::cerr << "An exception occurred: " << e.what() << std::endl;
        handleException(nullptr);
        result = 1;
    } catch(...)
    {
        bnw::cerr << "An unknown exception occurred" << std::endl;
        handleException(nullptr);
        result = 1;
    }
    if(result)
        waitForEnter();

    return result;
}
