// Copyright (C) 2005 - 2026 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "VideoSDL2.h"
#include "RTTR_Assert.h"
#include "driver/Interface.h"
#include "driver/VideoDriverLoaderInterface.h"
#include "driver/VideoInterface.h"
#include "enum_cast.hpp"
#include "helpers/LSANUtils.h"
#include "helpers/containerUtils.h"
#include "icon.h"
#include "openglCfg.hpp"
#include <s25util/utf8.h>
#include <boost/nowide/iostream.hpp>
#include <SDL.h>
#include <SDL_hints.h>
#include <SDL_video.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#if defined(__linux__)
#    include <dlfcn.h>
#    include <unistd.h>
#endif
#include <memory>

#ifdef _WIN32
#    include <boost/nowide/convert.hpp>
#    ifndef WIN32_LEAN_AND_MEAN
#        define WIN32_LEAN_AND_MEAN
#    endif
#    include <windows.h> // Avoid "Windows headers require the default packing option" due to SDL2
#    include <SDL_syswm.h>
#endif // _WIN32
#if RTTR_OGL_GL4ES
#    include <gl4esinit.h>
#endif

namespace {

/// Check that the (SDL) call returns success or print the error
/// Can be used in conditions: if(CHECK_SDL(SDL_Foo()))
bool CHECK_SDL(int sdlResult)
{
    if(sdlResult >= 0)
        return true;
    VideoSDL2::printError();
    return false;
}

template<typename T>
struct SDLMemoryDeleter
{
    void operator()(T* p) const { SDL_free(p); }
};

template<typename T>
using SDL_memory = std::unique_ptr<T, SDLMemoryDeleter<T>>;

/// SDL-Knopf -> PadButton. Die beiden Aufzaehlungen sind heute wertgleich
/// (SDL_gamecontroller.h:301-320 gegen driver/PadEvent.h), aber ein expliziter switch bleibt
/// auch dann richtig, wenn eine der beiden Seiten umsortiert wird.
bool toPadButton(const Uint8 sdlButton, PadButton& out)
{
    switch(sdlButton)
    {
        case SDL_CONTROLLER_BUTTON_A: out = PadButton::A; return true;
        case SDL_CONTROLLER_BUTTON_B: out = PadButton::B; return true;
        case SDL_CONTROLLER_BUTTON_X: out = PadButton::X; return true;
        case SDL_CONTROLLER_BUTTON_Y: out = PadButton::Y; return true;
        case SDL_CONTROLLER_BUTTON_BACK: out = PadButton::Back; return true;
        case SDL_CONTROLLER_BUTTON_GUIDE: out = PadButton::Guide; return true;
        case SDL_CONTROLLER_BUTTON_START: out = PadButton::Start; return true;
        case SDL_CONTROLLER_BUTTON_LEFTSTICK: out = PadButton::LeftStick; return true;
        case SDL_CONTROLLER_BUTTON_RIGHTSTICK: out = PadButton::RightStick; return true;
        case SDL_CONTROLLER_BUTTON_LEFTSHOULDER: out = PadButton::LeftShoulder; return true;
        case SDL_CONTROLLER_BUTTON_RIGHTSHOULDER: out = PadButton::RightShoulder; return true;
        case SDL_CONTROLLER_BUTTON_DPAD_UP: out = PadButton::DpadUp; return true;
        case SDL_CONTROLLER_BUTTON_DPAD_DOWN: out = PadButton::DpadDown; return true;
        case SDL_CONTROLLER_BUTTON_DPAD_LEFT: out = PadButton::DpadLeft; return true;
        case SDL_CONTROLLER_BUTTON_DPAD_RIGHT: out = PadButton::DpadRight; return true;
        // MISC1 und die Paddles gibt es in SDL 2.0.8 noch nicht, in spaeteren Versionen schon.
        default: return false;
    }
}

/// SDL-Achse -> PadAxis.
bool toPadAxis(const Uint8 sdlAxis, PadAxis& out)
{
    switch(sdlAxis)
    {
        case SDL_CONTROLLER_AXIS_LEFTX: out = PadAxis::LeftX; return true;
        case SDL_CONTROLLER_AXIS_LEFTY: out = PadAxis::LeftY; return true;
        case SDL_CONTROLLER_AXIS_RIGHTX: out = PadAxis::RightX; return true;
        case SDL_CONTROLLER_AXIS_RIGHTY: out = PadAxis::RightY; return true;
        case SDL_CONTROLLER_AXIS_TRIGGERLEFT: out = PadAxis::TriggerLeft; return true;
        case SDL_CONTROLLER_AXIS_TRIGGERRIGHT: out = PadAxis::TriggerRight; return true;
        default: return false;
    }
}

/// Sint16 -> [-1,1], Trigger entsprechend auf [0,1]. Geteilt wird durch 32767 und danach
/// geklemmt, damit -32768 nicht auf -1.000031 laeuft.
/// Die Y-Achse wird bewusst NICHT gespiegelt: SDL liefert "Stick nach oben" als negativen Wert
/// (SDL_gamecontroller.h:249-252), und in Bildschirmkoordinaten zeigt -y ebenfalls nach oben.
/// Obergrenze der ungeholten Pad-Warteschlange. Grosszuegig: waehrend einer Partie wird sie
/// jeden Frame geleert und bleibt weit darunter; die Grenze greift nur ausserhalb.
constexpr size_t maxQueuedPadEvents = 4096;

float normalizePadAxis(const Sint16 value)
{
    const float f = static_cast<float>(value) / 32767.f;
    return f < -1.f ? -1.f : (f > 1.f ? 1.f : f);
}

void setSpecialKeys(KeyEvent& ke, const SDL_Keymod mod)
{
    ke.ctrl = (mod & KMOD_CTRL);
    ke.shift = (mod & KMOD_SHIFT);
    ke.alt = (mod & KMOD_ALT);
}
void setSpecialKeys(KeyEvent& ke)
{
    setSpecialKeys(ke, SDL_GetModState());
}
} // namespace

IVideoDriver* CreateVideoInstance(VideoDriverLoaderInterface* CallBack)
{
    return new VideoSDL2(CallBack);
}

void FreeVideoInstance(IVideoDriver* driver)
{
    delete driver;
}

const char* GetDriverName()
{
#if RTTR_OGL_GL4ES
    return "(SDL2) OpenGL-ES gl4es via SDL2-Library";
#else
    return "(SDL2) OpenGL via SDL2-Library";
#endif
}

VideoSDL2::VideoSDL2(VideoDriverLoaderInterface* CallBack) : VideoDriver(CallBack), window(nullptr), context(nullptr) {}

VideoSDL2::~VideoSDL2()
{
    cleanUp();
}

const char* VideoSDL2::getName() const
{
    return GetDriverName();
}

bool VideoSDL2::initialize()
{
    initialized = false;
    rttr::ScopedLeakDisabler _;
    // Do not emulate mouse events using touch
    SDL_SetHint(SDL_HINT_TOUCH_MOUSE_EVENTS, "0");
    if(CHECK_SDL(SDL_InitSubSystem(SDL_INIT_VIDEO)))
        initialized = true;

    // Bewusst NACH dem Video-Subsystem und bewusst ohne Einfluss auf `initialized`: ein Rechner
    // ohne Joystick-Treiber darf das Spiel nicht am Starten hindern.
    if(initialized)
        InitGamepads();

    return initialized;
}

void VideoSDL2::InitGamepads()
{
    rttr::ScopedLeakDisabler _;
    // SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS steht per Default auf "0" und bleibt so: ein Pad
    // soll nur wirken, wenn das Fenster den Fokus hat. Alle Gamecontroller-Hints muessten VOR
    // dem InitSubSystem gesetzt werden (SDL_hints.h:424) - wir setzen keinen.
    if(SDL_InitSubSystem(SDL_INIT_GAMECONTROLLER) < 0)
    {
        printError(std::string("Gamepad support disabled: ") + SDL_GetError());
        gamepadsInitialized_ = false;
        return;
    }
    gamepadsInitialized_ = true;
    // KEINE eigene Schleife ueber SDL_NumJoysticks(): SDL legt fuer bereits gesteckte Pads
    // SDL_CONTROLLERDEVICEADDED in die Queue, und die wird im ersten messageLoop() ganz normal
    // abgearbeitet. Eine Erstenumeration hier waere eine zweite, abweichende Codebahn fuer
    // denselben Vorgang.
}

void VideoSDL2::CleanUpGamepads()
{
    for(const Gamepad& pad : gamepads_)
    {
        if(pad.handle)
            SDL_GameControllerClose(pad.handle);
    }
    gamepads_.clear();
    padEvents_.clear();
    if(gamepadsInitialized_)
    {
        SDL_QuitSubSystem(SDL_INIT_GAMECONTROLLER);
        gamepadsInitialized_ = false;
    }
    // nextPadId_ wird bewusst NICHT zurueckgesetzt: die Zusicherung "eine Kennung wird in dieser
    // Programmlaufzeit nie wiederverwendet" gilt ueber ein destroyScreen/createScreen hinweg.
}

void VideoSDL2::OnGamepadAdded(const int deviceIdx)
{
    // `which` ist hier ein GERAETEINDEX, keine Instanz-ID (SDL_events.h:388-392). Er gilt nur in
    // genau diesem Moment und taugt ausschliesslich als Argument fuer SDL_IsGameController und
    // SDL_GameControllerOpen.
    if(!SDL_IsGameController(deviceIdx))
        return; // Joystick ohne Mapping - dafuer kaeme ohnehin kein Controller-Ereignis
    SDL_GameController* const handle = SDL_GameControllerOpen(deviceIdx);
    if(!handle)
    {
        printError();
        return;
    }
    const SDL_JoystickID instanceId = SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(handle));
    // Ein bereits gefuehrtes Geraet nicht doppelt aufnehmen: das ergaebe zwei Connected-Ereignisse
    // fuer dasselbe Pad und im PadRouter zwei belegte Slots.
    for(const Gamepad& pad : gamepads_)
    {
        if(pad.instanceId == instanceId)
        {
            SDL_GameControllerClose(handle);
            return;
        }
    }
    Gamepad pad;
    pad.handle = handle;
    pad.instanceId = instanceId;
    pad.id = nextPadId_++;
    gamepads_.push_back(pad);
    padEvents_.push_back(PadEvent::Connected(pad.id));
}

void VideoSDL2::OnGamepadRemoved(const SDL_JoystickID instanceId)
{
    // Hier ist `which` dagegen eine INSTANZ-ID (SDL_events.h:388-392).
    for(auto it = gamepads_.begin(); it != gamepads_.end(); ++it)
    {
        if(it->instanceId != instanceId)
            continue;
        if(it->handle)
            SDL_GameControllerClose(it->handle);
        // Gedrueckte Knoepfe muessen hier NICHT kuenstlich losgelassen werden: der PadRouter
        // laesst beim Disconnected alles los, was er als gedrueckt fuehrt
        // (input/PadRouter.cpp, ReleaseAll). Das gehoert dorthin, weil nur dort der
        // Druckzustand gefuehrt wird.
        padEvents_.push_back(PadEvent::Disconnected(it->id));
        gamepads_.erase(it);
        return;
    }
}

PadDeviceId VideoSDL2::GetPadDeviceId(const SDL_JoystickID instanceId) const
{
    for(const Gamepad& pad : gamepads_)
    {
        if(pad.instanceId == instanceId)
            return pad.id;
    }
    return InvalidPadDevice;
}

void VideoSDL2::EnqueuePadEvent(const PadEvent& ev)
{
    padEvents_.push_back(ev);
    if(padEvents_.size() < maxQueuedPadEvents)
        return;
    size_t toDrop = padEvents_.size() / 2;
    const auto isDropped = [&toDrop](const PadEvent& e) {
        if(e.type == PadEvent::Type::Connected || e.type == PadEvent::Type::Disconnected)
            return false; // Der Geraetebestand ueberlebt immer
        if(toDrop == 0)
            return false;
        --toDrop;
        return true;
    };
    // remove_if wertet das Praedikat genau einmal je Element und von vorn nach hinten aus - so
    // trifft es die AELTESTEN Achsen- und Knopfereignisse.
    padEvents_.erase(std::remove_if(padEvents_.begin(), padEvents_.end(), isDropped), padEvents_.end());
}

void VideoSDL2::FetchPadEvents(std::vector<PadEvent>& out)
{
    out.clear();
    out.swap(padEvents_);
}

void VideoSDL2::cleanUp()
{
    if(!initialized)
        return;

    if(context)
        SDL_GL_DeleteContext(context);
    if(window)
        SDL_DestroyWindow(window);
    // Vor SDL_Quit(): das naehme die Subsysteme zwar mit, gamepads_ bliebe aber mit toten
    // Zeigern zurueck. cleanUp() laeuft auch aus destroyScreen(), also nicht nur beim Ende.
    CleanUpGamepads();
    SDL_QuitSubSystem(SDL_INIT_VIDEO);
    initialized = false;
}

void VideoSDL2::updateCurrentSizes()
{
    int w, h, w2, h2;
    SDL_GetWindowSize(window, &w, &h);
    SDL_GL_GetDrawableSize(window, &w2, &h2);
    setNewSize(VideoMode(w, h), Extent(w2, h2));
}

static VideoMode getDesktopSize(SDL_Window* window, VideoMode fallback)
{
    const int display = window ? std::max(0, SDL_GetWindowDisplayIndex(window)) : 0;
    SDL_DisplayMode dskSize;
    if(CHECK_SDL(SDL_GetDesktopDisplayMode(display, &dskSize)))
        return VideoMode(dskSize.w, dskSize.h);
    return fallback;
}

bool VideoSDL2::createScreen(const std::string& title, const VideoMode size, DisplayMode displayMode)
{
    if(!initialized)
        return false;

    // GL-Attributes
    CHECK_SDL(SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, RTTR_OGL_MAJOR));
    CHECK_SDL(SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, RTTR_OGL_MINOR));
    SDL_GLprofile profile;
    if(RTTR_OGL_ES || RTTR_OGL_GL4ES)
        profile = SDL_GL_CONTEXT_PROFILE_ES;
    else if(RTTR_OGL_COMPAT)
        profile = SDL_GL_CONTEXT_PROFILE_COMPATIBILITY;
    else
        profile = SDL_GL_CONTEXT_PROFILE_CORE;

    CHECK_SDL(SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, profile));

    CHECK_SDL(SDL_GL_SetAttribute(SDL_GL_RED_SIZE, 8));
    CHECK_SDL(SDL_GL_SetAttribute(SDL_GL_GREEN_SIZE, 8));
    CHECK_SDL(SDL_GL_SetAttribute(SDL_GL_BLUE_SIZE, 8));
    CHECK_SDL(SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1));

    const int wndPos = SDL_WINDOWPOS_CENTERED;
    unsigned commonFlags = SDL_WINDOW_OPENGL;
    // Warpzone seamless switch: this game starts in standby behind the one being left and shows itself later.
    if(const char* hidden = getenv("S25COOP_START_HIDDEN"); hidden && std::string(hidden) == "1")
    {
        commonFlags |= SDL_WINDOW_HIDDEN;
        inputEnabled_ = false;
    }
    // TODO: Fix GUI scaling with High DPI support enabled.
    // See https://github.com/Return-To-The-Roots/s25client/issues/1621
    // commonFlags |= SDL_WINDOW_ALLOW_HIGHDPI;

    unsigned windowTypeFlag = 0;
    auto requestedSize = size;
    if(displayMode == DisplayMode::Fullscreen)
    {
        windowTypeFlag = SDL_WINDOW_FULLSCREEN;
        requestedSize = findClosestVideoMode(size);
    } else if(displayMode == DisplayMode::BorderlessWindow)
    {
        windowTypeFlag = SDL_WINDOW_BORDERLESS;
        requestedSize = getDesktopSize(nullptr, size);
    } else if(displayMode.resizeable)
        windowTypeFlag = SDL_WINDOW_RESIZABLE;

    window = SDL_CreateWindow(title.c_str(), wndPos, wndPos, requestedSize.width, requestedSize.height,
                              commonFlags | windowTypeFlag);

    if(!window)
    {
        printError();
        // Fallback to borderless fullscreen if unable to set resolution
        if(displayMode == DisplayMode::Fullscreen)
            return createScreen(title, size, DisplayMode::BorderlessWindow);
        // No borderless -> Resizable window as last fallback to at least show something
        if(displayMode == DisplayMode::BorderlessWindow)
            return createScreen(title, size, DisplayMode::Windowed);
        printError();
        return false;
    }

    updateCurrentDisplayMode();
    updateCurrentSizes();

    if(displayMode != DisplayMode::Fullscreen)
        moveWindowToCenter();

    SDL_Surface* iconSurf =
      SDL_CreateRGBSurfaceFrom(image.data(), 48, 48, 32, 48 * 4, 0xFF000000, 0x00FF0000, 0x0000FF00, 0x000000FF);
    if(iconSurf)
    {
        SDL_SetWindowIcon(window, iconSurf);
        SDL_FreeSurface(iconSurf);
    } else
        printError();

    context = SDL_GL_CreateContext(window);
    InstallXErrorHandler();

#ifdef _WIN32
    SetWindowTextW(GetConsoleWindow(), boost::nowide::widen(title).c_str());
#endif

    std::fill(keyboard.begin(), keyboard.end(), false);

    SDL_ShowCursor(0);

    return true;
}

bool VideoSDL2::resizeScreen(VideoMode newSize, DisplayMode displayMode)
{
    if(!initialized)
        return false;

    bool centerWindow = false;

    if(displayMode_ != displayMode)
    {
        if(displayMode_ == DisplayMode::Fullscreen || displayMode == DisplayMode::Fullscreen)
        {
            if(!CHECK_SDL(
                 SDL_SetWindowFullscreen(window, (displayMode == DisplayMode::Fullscreen) ? SDL_WINDOW_FULLSCREEN : 0)))
            {
                if(displayMode == DisplayMode::Fullscreen)
                    displayMode = DisplayMode::BorderlessWindow;
            }
        }
        SDL_SetWindowResizable(window,
                               static_cast<SDL_bool>(displayMode == DisplayMode::Windowed && displayMode.resizeable));
        SDL_SetWindowBordered(window, static_cast<SDL_bool>(displayMode == DisplayMode::Windowed));

        updateCurrentDisplayMode();
        centerWindow = true;
    }
    if(displayMode_ == DisplayMode::BorderlessWindow)
        newSize = getDesktopSize(nullptr, newSize);
    if(newSize != getWindowSize())
    {
        if(displayMode_ == DisplayMode::Fullscreen)
        {
            auto const targetMode = findClosestVideoMode(newSize);
            SDL_DisplayMode target;
            target.w = targetMode.width;
            target.h = targetMode.height;
            target.format = 0;       // don't care
            target.refresh_rate = 0; // don't care
            target.driverdata = nullptr;
            // Explicitly change the window size to avoid a bug with SDL reporting the wrong size until alt+tab
            SDL_SetWindowSize(window, target.w, target.h);
            if(!CHECK_SDL(SDL_SetWindowDisplayMode(window, &target)))
                return false;
        } else
        {
            SDL_SetWindowSize(window, newSize.width, newSize.height);
            centerWindow = true;
        }
        updateCurrentSizes();
    }
    if(centerWindow)
        moveWindowToCenter();

    return true;
}

void VideoSDL2::printError()
{
    printError(SDL_GetError());
}

void VideoSDL2::printError(const std::string& msg)
{
    boost::nowide::cerr << msg << std::endl;
}

void VideoSDL2::showErrorMessage(const std::string& title, const std::string& message)
{
    // window==nullptr is okay too ("no parent")
#ifdef __linux__
    // When using window, SDL will try to use a system tool like "zenity" which isn't always installed on every distro
    // so rttr will crash. But without a window it will use an x11 backend that should be available on x11 AND wayland
    // for compatibility reasons
    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, title.c_str(), message.c_str(), nullptr);
#else
    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, title.c_str(), message.c_str(), window);
#endif
}

void VideoSDL2::handlePaste()
{
    if(!SDL_HasClipboardText())
        return;

    SDL_memory<char> text(SDL_GetClipboardText());
    if(!text || *text == '\0') // empty string indicates error
        printError(text ? SDL_GetError() : "Paste failed.");

    for(const char32_t c : s25util::utf8to32(text.get()))
        CallBack->msgKeyDown(KeyEvent(c));
}

void VideoSDL2::destroyScreen()
{
    cleanUp();
}

bool VideoSDL2::swapBuffers()
{
    SDL_GL_SwapWindow(window);
    return true;
}

namespace {
#if defined(__linux__)
/// Xlib's XErrorEvent, as far as needed (libX11 is only opened at runtime: SDL loads it dynamically too).
struct XErrorEventPrefix
{
    int type;
    void* display;
    unsigned long resourceid;
    unsigned long serial;
    unsigned char error_code;
    unsigned char request_code;
    unsigned char minor_code;
};

int onXError(void* /*display*/, XErrorEventPrefix* e)
{
    // Xlib's own handler prints and calls exit(), which hung in the threads' teardown (2026-11-08, GLXBadContextTag
    // on Xvfb): leave at once. A failed extension request (GLX) exits with 75, so s25coop.sh retries with EGL.
    const bool extension = e->request_code >= 128;
    fprintf(stderr, "X Error of failed request: error %u, request %u.%u%s\n", static_cast<unsigned>(e->error_code),
            static_cast<unsigned>(e->request_code), static_cast<unsigned>(e->minor_code),
            extension ? " (graphics extension, e.g. GLX)" : "");
    fflush(stderr);
    _exit(extension ? 75 : 1);
}
#endif
} // namespace

void VideoSDL2::InstallXErrorHandler()
{
#if defined(__linux__)
    const char* driver = SDL_GetCurrentVideoDriver();
    if(!driver || strcmp(driver, "x11") != 0)
        return;
    void* x11 = dlopen("libX11.so.6", RTLD_LAZY | RTLD_NOLOAD);
    if(!x11)
        return; // SDL did not load Xlib: nothing to handle
    using Handler = int (*)(void*, XErrorEventPrefix*);
    using SetHandler = Handler (*)(Handler);
    if(auto setHandler = reinterpret_cast<SetHandler>(dlsym(x11, "XSetErrorHandler")))
        setHandler(onXError);
#endif
}

void VideoSDL2::SetWindowVisible(const bool visible)
{
    inputEnabled_ = visible;
    if(!window)
        return;
    if(visible)
    {
        SDL_ShowWindow(window);
        SDL_RaiseWindow(window);
    } else
        SDL_HideWindow(window);
}

namespace {
bool isInputEvent(const Uint32 type)
{
    switch(type)
    {
        case SDL_KEYDOWN:
        case SDL_KEYUP:
        case SDL_TEXTINPUT:
        case SDL_MOUSEBUTTONDOWN:
        case SDL_MOUSEBUTTONUP:
        case SDL_MOUSEWHEEL:
        case SDL_MOUSEMOTION:
        case SDL_FINGERDOWN:
        case SDL_FINGERUP:
        case SDL_FINGERMOTION:
        case SDL_MULTIGESTURE:
        case SDL_CONTROLLERBUTTONDOWN:
        case SDL_CONTROLLERBUTTONUP:
        case SDL_CONTROLLERAXISMOTION: return true;
        default: return false;
    }
}
} // namespace

bool VideoSDL2::messageLoop()
{
    SDL_Event ev;
    while(SDL_PollEvent(&ev))
    {
        // Hidden (standby behind another game): the players' input belongs to the game they see.
        if(!inputEnabled_ && isInputEvent(ev.type))
            continue;
        switch(ev.type)
        {
            default: break;

            case SDL_QUIT: return false;
            case SDL_WINDOWEVENT:
            {
                if(ev.window.event == SDL_WINDOWEVENT_RESIZED)
                {
                    updateCurrentDisplayMode();
                    VideoMode newSize(ev.window.data1, ev.window.data2);
                    if(newSize != getWindowSize())
                    {
                        updateCurrentSizes();
                        CallBack->windowResized();
                    }
                }
            }
            break;

            case SDL_KEYDOWN:
            {
                KeyEvent ke;

                switch(ev.key.keysym.sym)
                {
                    default:
                    {
                        // Die 12 F-Tasten
                        if(ev.key.keysym.sym >= SDLK_F1 && ev.key.keysym.sym <= SDLK_F12)
                            ke.kt = static_cast<KeyType>(rttr::enumCast(KeyType::F1) + ev.key.keysym.sym - SDLK_F1);
                    }
                    break;
                    case SDLK_RETURN: ke.kt = KeyType::Return; break;
                    case SDLK_SPACE: ke.kt = KeyType::Space; break;
                    case SDLK_LEFT: ke.kt = KeyType::Left; break;
                    case SDLK_RIGHT: ke.kt = KeyType::Right; break;
                    case SDLK_UP: ke.kt = KeyType::Up; break;
                    case SDLK_DOWN: ke.kt = KeyType::Down; break;
                    case SDLK_BACKSPACE: ke.kt = KeyType::Backspace; break;
                    case SDLK_DELETE: ke.kt = KeyType::Delete; break;
                    case SDLK_LSHIFT:
                    case SDLK_RSHIFT: ke.kt = KeyType::Shift; break;
                    case SDLK_TAB: ke.kt = KeyType::Tab; break;
                    case SDLK_HOME: ke.kt = KeyType::Home; break;
                    case SDLK_END: ke.kt = KeyType::End; break;
                    case SDLK_ESCAPE: ke.kt = KeyType::Escape; break;
                    case SDLK_PRINTSCREEN: ke.kt = KeyType::Print; break;
                    // case SDLK_BACKQUOTE: ev.key.keysym.scancode = '^'; break;
                    case SDLK_v:
                        if(SDL_GetModState() & KMOD_CTRL)
                        {
                            handlePaste();
                            continue;
                        }
                        break;
                }

                setSpecialKeys(ke, SDL_Keymod(ev.key.keysym.mod));

                if(ke.kt != KeyType::Invalid)
                    CallBack->msgKeyDown(ke);
                else if(ke.alt || ke.ctrl)
                {
                    // Handle shortcuts (CTRL+x, ALT+y)
                    // but not possible combinations (ALT+0054)
                    const SDL_Keycode keycode = ev.key.keysym.sym;
                    if(keycode >= 'a' && keycode <= 'z')
                    {
                        ke.kt = KeyType::Char;
                        ke.c = static_cast<char32_t>(keycode);
                        CallBack->msgKeyDown(ke);
                    }
                }
            }
            break;
            case SDL_TEXTINPUT:
            {
                const std::u32string text = s25util::utf8to32(ev.text.text);
                KeyEvent ke(0);
                setSpecialKeys(ke);
                for(char32_t c : text)
                {
                    ke.c = c;
                    CallBack->msgKeyDown(ke);
                }
                break;
            }
            case SDL_MOUSEBUTTONDOWN:
                mouse_xy.pos = getGuiScale().screenToView(Position(ev.button.x, ev.button.y));

                switch(ev.button.button)
                {
                    case SDL_BUTTON_LEFT:
                        mouse_xy.ldown = true;
                        CallBack->msgLeftDown(mouse_xy);
                        break;

                    case SDL_BUTTON_RIGHT:
                        mouse_xy.rdown = true;
                        CallBack->msgRightDown(mouse_xy);
                        break;

                    case SDL_BUTTON_MIDDLE:
                        mouse_xy.mdown = true;
                        CallBack->msgMiddleDown(mouse_xy);
                        break;
                }
                break;
            case SDL_MOUSEBUTTONUP:
                mouse_xy.pos = getGuiScale().screenToView(Position(ev.button.x, ev.button.y));

                switch(ev.button.button)
                {
                    case SDL_BUTTON_LEFT:
                        mouse_xy.ldown = false;
                        CallBack->msgLeftUp(mouse_xy);
                        break;

                    case SDL_BUTTON_RIGHT:
                        mouse_xy.rdown = false;
                        CallBack->msgRightUp(mouse_xy);
                        break;

                    case SDL_BUTTON_MIDDLE:
                        mouse_xy.mdown = false;
                        CallBack->msgMiddleUp(mouse_xy);
                        break;
                }
                break;
            case SDL_MOUSEWHEEL:
            {
                int y = ev.wheel.y;
                if(ev.wheel.direction == SDL_MOUSEWHEEL_FLIPPED)
                    y = -y;
                if(y > 0)
                    CallBack->msgWheelUp(mouse_xy);
                else if(y < 0)
                    CallBack->msgWheelDown(mouse_xy);
            }
            break;
            case SDL_MOUSEMOTION:
            {
                const auto newPos = getGuiScale().screenToView(Position(ev.motion.x, ev.motion.y));
                // Avoid duplicate events especially when warping the mouse
                if(newPos != mouse_xy.pos)
                {
                    mouse_xy.pos = newPos;
                    CallBack->msgMouseMove(mouse_xy);
                }
            }
            break;
            case SDL_FINGERDOWN:
            {
                VideoMode wnSize = getWindowSize();
                mouse_xy.pos = getGuiScale().screenToView(Position(static_cast<int>(ev.tfinger.x * wnSize.width),
                                                                   static_cast<int>(ev.tfinger.y * wnSize.height)));
                mouse_xy.ldown = true;
                mouse_xy.num_tfingers++;
                CallBack->msgLeftDown(mouse_xy);
                break;
            }
            case SDL_FINGERUP:
            {
                VideoMode wnSize = getWindowSize();
                mouse_xy.pos = getGuiScale().screenToView(Position(static_cast<int>(ev.tfinger.x * wnSize.width),
                                                                   static_cast<int>(ev.tfinger.y * wnSize.height)));
                mouse_xy.ldown = false;
                CallBack->msgLeftUp(mouse_xy);
                mouse_xy.num_tfingers--; // Dirty way to count leftUp as touch event without extra isTouch bool
                break;
            }
            case SDL_FINGERMOTION:
            {
                VideoMode wnSize = getWindowSize();
                const auto newPos = getGuiScale().screenToView(Position(
                  static_cast<int>(ev.tfinger.x * wnSize.width), static_cast<int>(ev.tfinger.y * wnSize.height)));

                if(newPos != mouse_xy.pos)
                {
                    mouse_xy.pos = newPos;
                    CallBack->msgMouseMove(mouse_xy);
                }
                break;
            }
            case SDL_MULTIGESTURE:
            {
                if(std::fabs(ev.mgesture.dDist) > 0.001)
                {
                    if(ev.mgesture.dDist > 0)
                        CallBack->msgWheelUp(mouse_xy);
                    else
                        CallBack->msgWheelDown(mouse_xy);
                }
                break;
            }

            // --- Gamepads -------------------------------------------------------------------
            // Bewusst KEIN CallBack->...: Pad-Ereignisse gehen nicht ueber das
            // VideoDriverLoaderInterface und damit nicht durch den WindowManager, sondern werden
            // hier gesammelt und von s25main mit FetchPadEvents abgeholt. Der Maus- und
            // Tastaturpfad bleibt dadurch strukturell voellig unberuehrt.
            case SDL_CONTROLLERDEVICEADDED: OnGamepadAdded(ev.cdevice.which); break;
            case SDL_CONTROLLERDEVICEREMOVED: OnGamepadRemoved(ev.cdevice.which); break;
            case SDL_CONTROLLERBUTTONDOWN:
            case SDL_CONTROLLERBUTTONUP:
            {
                PadButton button;
                if(!toPadButton(ev.cbutton.button, button))
                    break;
                const PadDeviceId device = GetPadDeviceId(ev.cbutton.which);
                if(device != InvalidPadDevice)
                    EnqueuePadEvent(PadEvent::Button(device, button, ev.cbutton.state == SDL_PRESSED));
                break;
            }
            case SDL_CONTROLLERAXISMOTION:
            {
                PadAxis axis;
                if(!toPadAxis(ev.caxis.axis, axis))
                    break;
                const PadDeviceId device = GetPadDeviceId(ev.caxis.which);
                if(device != InvalidPadDevice)
                    EnqueuePadEvent(PadEvent::Axis(device, axis, normalizePadAxis(ev.caxis.value)));
                break;
            }
        }
    }

    return true;
}

unsigned long VideoSDL2::getTickCount() const
{
    return SDL_GetTicks();
}

std::vector<VideoMode> VideoSDL2::listVideoModes() const
{
    int display = SDL_GetWindowDisplayIndex(window);
    if(display < 0)
        display = 0;
    std::vector<VideoMode> videoModes;
    for(int i = SDL_GetNumDisplayModes(display) - 1; i >= 0; --i)
    {
        SDL_DisplayMode mode;
        if(SDL_GetDisplayMode(display, i, &mode) != 0)
            printError();
        else
        {
            VideoMode vm(mode.w, mode.h);
            if(!helpers::contains(videoModes, vm))
                videoModes.push_back(vm);
        }
    }
    return videoModes;
}

OpenGL_Loader_Proc VideoSDL2::getLoaderFunction() const
{
#if RTTR_OGL_GL4ES
    return gl4es_GetProcAddress;
#else
    return SDL_GL_GetProcAddress;
#endif
}

void VideoSDL2::setMousePos(Position pos)
{
    const auto screenPos = getGuiScale().viewToScreen(pos);
    mouse_xy.pos = pos;
    SDL_WarpMouseInWindow(window, screenPos.x, screenPos.y);
}

KeyEvent VideoSDL2::getModKeyState() const
{
    KeyEvent ke;
    setSpecialKeys(ke);
    return ke;
}

int VideoSDL2::GetCharKeyState(const char32_t c) const
{
    if(c >= 0x80)
        return -1;
    // Keycodes of letters are the lower-case characters.
    const auto key = static_cast<SDL_Keycode>((c >= 'A' && c <= 'Z') ? c - 'A' + 'a' : c);
    const SDL_Scancode scancode = SDL_GetScancodeFromKey(key);
    if(scancode == SDL_SCANCODE_UNKNOWN)
        return -1;
    const Uint8* state = SDL_GetKeyboardState(nullptr);
    return state && state[scancode] ? 1 : 0;
}

void* VideoSDL2::getMapPointer() const
{
#ifdef WIN32
    SDL_SysWMinfo wmInfo;
    SDL_VERSION(&wmInfo.version);
    SDL_GetWindowWMInfo(window, &wmInfo);
    // return (void*)wmInfo.info.win.window;
    return (void*)wmInfo.info.win.window;
#else
    return nullptr;
#endif
}

void VideoSDL2::moveWindowToCenter()
{
    SDL_PumpEvents(); // Let window system run update events/initialization
    const int display = window ? std::max(0, SDL_GetWindowDisplayIndex(window)) : 0;

    SDL_Rect usableBounds;
    CHECK_SDL(SDL_GetDisplayUsableBounds(display, &usableBounds));
    int top, left, bottom, right;
    if(!CHECK_SDL(SDL_GetWindowBordersSize(window, &top, &left, &bottom, &right)))
        top = left = bottom = right = 0;
    auto wndOuterSize = getWindowSize();
    wndOuterSize.width += left + right;
    wndOuterSize.height += top + bottom;
    if(usableBounds.w < wndOuterSize.width || usableBounds.h < wndOuterSize.height)
    {
        SDL_SetWindowSize(window, usableBounds.w - left - right, usableBounds.h - top - bottom);
        updateCurrentSizes();
        wndOuterSize.width = usableBounds.w;
        wndOuterSize.height = usableBounds.h;
    }
    const int x = usableBounds.x + (usableBounds.w - wndOuterSize.width) / 2 + left;
    const int y = usableBounds.y + (usableBounds.h - wndOuterSize.height) / 2 + top;
    SDL_SetWindowPosition(window, x, y);
}

void VideoSDL2::updateCurrentDisplayMode()
{
    RTTR_Assert(window);
    const auto flags = SDL_GetWindowFlags(window);
    if(flags & SDL_WINDOW_FULLSCREEN)
        displayMode_ = DisplayMode::Fullscreen;
    else if((flags & SDL_WINDOW_BORDERLESS) != 0)
        displayMode_ = DisplayMode::BorderlessWindow;
    else
        displayMode_ = DisplayMode::Windowed;
    displayMode_.resizeable = (flags & SDL_WINDOW_RESIZABLE) != 0;
}
