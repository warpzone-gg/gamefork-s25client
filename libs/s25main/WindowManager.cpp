// Copyright (C) 2005 - 2026 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "WindowManager.h"
#include "CollisionDetection.h"
#include "Loader.h"
#include "Point.h"
#include "RttrConfig.h"
#include "Settings.h"
#include "Window.h"
#include "commonDefines.h"
#include "desktops/Desktop.h"
#include "driver/MouseCoords.h"
#include "driver/VideoInterface.h"
#include "drivers/ScreenResizeEvent.h"
#include "drivers/VideoDriverWrapper.h"
#include "files.h"
#include "frontend/MenuShell.h"
#include "helpers/pointerContainerUtils.h"
#include "helpers/reverse.h"
#include "ingameWindows/IngameWindow.h"
#include "input/InputMode.h"
#include "input/MenuPadInput.h"
#include "ogl/FontStyle.h"
#include "ogl/SoundEffectItem.h"
#include "ogl/glFont.h"
#include "ogl/saveBitmap.h"
#include "gameData/const_gui_ids.h"
#include "libsiedler2/PixelBufferBGRA.h"
#include "s25util/Log.h"
#include "s25util/MyTime.h"
#include <algorithm>
#include <type_traits>

namespace {
template<typename T, std::enable_if_t<std::is_integral_v<T>, int> = 0>
constexpr std::make_unsigned_t<T> square(T x)
{
    return x * x;
}
} // namespace

WindowManager::WindowManager()
    : curWindowOwner_(SHARED_WINDOW_OWNER), ownerObserver_(nullptr), cursor_(Cursor::Hand), disable_mouse(false),
      lastMousePos(Position::invalid()), curRenderSize(0, 0), lastLeftClickTime(0), lastLeftClickPos(0, 0),
      padInput_(std::make_unique<MenuPadInput>()), lastPadTick_(0), hasPadTick_(false)
{}

WindowManager::~WindowManager() = default;

void WindowManager::setWindowOwner(const unsigned ownerIdx)
{
    curWindowOwner_ = ownerIdx;
    if(ownerObserver_)
        ownerObserver_->OnWindowOwnerChanged(ownerIdx);
}

WindowManager::ScopedWindowOwner::ScopedWindowOwner(WindowManager& wm, const unsigned ownerIdx)
    : wm_(wm), previous_(wm.curWindowOwner_)
{
    wm_.setWindowOwner(ownerIdx);
}

WindowManager::ScopedWindowOwner::~ScopedWindowOwner()
{
    wm_.setWindowOwner(previous_);
}

void WindowManager::cleanUp()
{
    padInput_->reset();
    windows.clear();
    curDesktop.reset();
    nextdesktop.reset();
    frontend::MenuShell::StopRunning();
}

void WindowManager::setCursor(Cursor cursor)
{
    cursor_ = cursor;
}

void WindowManager::drawCursor()
{
    auto resId = static_cast<unsigned>(cursor_);
    switch(cursor_)
    {
        case Cursor::Hand:
        case Cursor::remove: resId += VIDEODRIVER.isLeftDown() ? 1 : 0; break;
        default: break;
    }
    if(resId)
        LOADER.getImageN("resource", resId)->drawFull(VIDEODRIVER.getMousePos());
}

/**
 *  Zeichenfunktion WindowManager-Klasse.
 *  Zeichnet Desktop und alle Fenster.
 */
void WindowManager::draw()
{
    // ist ein neuer Desktop eingetragen? Wenn ja, wechseln
    if(nextdesktop)
        doDesktopSwitch();

    if(!curDesktop)
        return;

    // Vor dem Zeichnen, damit dieser Frame schon zeigt, was das Pad gerade ausgeloest hat -
    // dieselbe Stellung, die dskGameInterface mit msgPaintBefore -> Run -> UpdateInput hat.
    PumpPadInput();
    // Ein Padknopf kann den Desktop gewechselt haben (Hauptmenue -> Einzelspieler). Der Wechsel
    // ist nur VORGEMERKT; ihn erst im naechsten Frame zu vollziehen hiesse, diesen Frame noch
    // den alten Desktop zu zeichnen - genau das, was WindowManager::Draw fuer den Mauspfad
    // oben schon vermeidet.
    if(nextdesktop)
    {
        doDesktopSwitch();
        if(!curDesktop)
            return;
    }

    curDesktop->msgPaintBefore();
    curDesktop->draw();
    curDesktop->msgPaintAfter();

    // First close all marked windows
    closeMarkedIngameWnds();
    for(auto& wnd : windows)
    {
        // Ein Fenster zeichnet nicht nur - hier feuern auch seine Timer (ctrlTimer -> msgTimer),
        // und daraus koennen Kommandos entstehen (TransmitSettingsIgwAdapter sendet aus einem
        // 2-Sekunden-Timer). Ohne diese Klammer buchte das auf den Hauptspieler, egal wem das
        // Fenster gehoert.
        const ScopedWindowOwner ownerScope(*this, wnd->getOwner());
        // If the window is not minimized, call paintAfter
        if(!wnd->isMinimized())
            wnd->msgPaintBefore();
        wnd->draw();
        // If the window is not minimized, call paintAfter
        if(!wnd->isMinimized())
            wnd->msgPaintAfter();
    }

    // Der Fokusrahmen der Padnavigation liegt UEBER allem, was er umrahmen kann - genau die
    // Stellung, die IngameWindow::msgPaintAfter ihm innerhalb eines Fensters gibt
    // (IngameWindow.cpp:520-530). Ohne benutztes Pad zeichnet DrawRings nichts.
    padInput_->DrawRings();

    drawToolTip();
    drawCursor();
}

namespace {
/// What the players use (B8): every pad event passes here once, in menus and in the game.
void feedInputMode(const std::vector<PadEvent>& events)
{
    for(const PadEvent& ev : events)
    {
        switch(ev.type)
        {
            case PadEvent::Type::Connected: input::PadConnected(); break;
            case PadEvent::Type::Disconnected: input::PadDisconnected(); break;
            case PadEvent::Type::Button:
                if(ev.down)
                    input::PadUsed();
                break;
            case PadEvent::Type::Axis:
                if(ev.value > 0.5f || ev.value < -0.5f) // a deliberate push, not stick drift
                    input::PadUsed();
                break;
        }
    }
}
} // namespace

void WindowManager::PumpPadInput()
{
    // NUR abholen, wenn der aktuelle Desktop es will. Waehrend einer Partie liefert
    // dskGameInterface hier false und holt selbst ab (dskGameInterface::UpdateInput); es gibt
    // damit keinen Frame, in dem zwei Stellen dieselbe Warteschlange leeren.
    if(!curDesktop || !curDesktop->WantsPadInput())
    {
        // Die Uhr wieder anhalten: sonst kaeme nach einer Stunde Partie der erste Menueframe
        // mit einer Stunde elapsedMs an, und die Wiederholrate der Fokusnavigation saehe einen
        // Sprung, den niemand ausgeloest hat.
        hasPadTick_ = false;
        return;
    }
    IVideoDriver* const driver = VIDEODRIVER.getDriver();
    if(!driver)
        return;

    const unsigned now = VIDEODRIVER.getTickCount();
    const unsigned elapsedMs = (hasPadTick_ && now >= lastPadTick_) ? now - lastPadTick_ : 0u;
    lastPadTick_ = now;
    hasPadTick_ = true;

    padEvents_.clear();
    driver->FetchPadEvents(padEvents_);
    feedInputMode(padEvents_);

    // Wurzel der Navigation: das oberste Fenster, das noch lebt - sonst der Desktop. Ohne diese
    // Zeile bliebe der Padpfad an jeder Nachrichtenbox und an iwConnecting stehen, also mitten
    // auf dem Weg von der Kartenauswahl in die Lobby.
    IngameWindow* topWnd = nullptr;
    for(auto it = windows.rbegin(); it != windows.rend(); ++it)
    {
        if(!(*it)->shouldBeClosed())
        {
            topWnd = it->get();
            break;
        }
    }
    padInput_->Pump(padEvents_, elapsedMs, curDesktop.get(), topWnd);
}

void WindowManager::NotifyPadDevices(const std::vector<PadEvent>& events)
{
    feedInputMode(events); // the game's frame: it fetched them
    PadRouter& router = padInput_->GetRouter();
    for(const PadEvent& ev : events)
    {
        if(ev.type == PadEvent::Type::Connected || ev.type == PadEvent::Type::Disconnected)
            router.OnEvent(ev);
    }
}

bool WindowManager::isDesktopActive() const
{
    if(curDesktop)
        return curDesktop->isActive();
    return false;
}

void WindowManager::relayKeyboardMessage(KeyboardMsgHandler msg, const KeyEvent& ke)
{
    // When there is no desktop, don't check it or any window
    if(!curDesktop)
        return;
    if(curDesktop->isActive())
    {
        // Desktop active -> relay msg to desktop
        CALL_MEMBER_FN(*curDesktop, msg)(ke);
        curDesktop->relayKeyboardMessage(msg, ke);
        return;
    }

    if(windows.empty())
        return; // No windows -> nothing to do

    // ESC or ALT+W closes the active window
    const auto escape = (ke.kt == KeyType::Escape);
    if(escape || (ke.c == 'w' && ke.alt))
    {
        // Find one which isn't yet marked for closing so multiple ESC in between draw calls can close multiple windows
        // ESC doesn't close pinned windows
        const auto itActiveWnd = std::find_if(windows.rbegin(), windows.rend(), [escape](const auto& wnd) {
            return !wnd->shouldBeClosed() && !(escape && wnd->isPinned());
        });
        if(itActiveWnd != windows.rend() && (*itActiveWnd)->getCloseBehavior() != CloseBehavior::Custom)
        {
            // BEFUND B: auch das SCHLIESSEN gehoert dem Besitzer. Close() ist bei den
            // Wirtschaftsfenstern kein blosses Vormerken, sondern die Stelle, an der die
            // aufgelaufenen Einstellungen gesendet werden (TransmitSettingsIgwAdapter::Close).
            // Ohne diese Klammer lief dieser Zweig - anders als der else-Zweig darunter -
            // ungeklammert, und der handelnde Spieler waere der Hauptspieler gewesen.
            // Einzelspieler: der Besitzer ist 0 oder SHARED_WINDOW_OWNER, also unveraendert.
            const ScopedWindowOwner ownerScope(*this, (*itActiveWnd)->getOwner());
            (*itActiveWnd)->close();
        }
    } else
    {
        // Ab hier handelt der Besitzer des Fensters, in das zugestellt wird - nicht der
        // Hauptspieler. Damit erbt auch jedes Fenster, das von hier aus geoeffnet wird, den
        // Besitzer des ausloesenden Fensters.
        IngameWindow& target = *windows.back();
        const ScopedWindowOwner ownerScope(*this, target.getOwner());
        if(!CALL_MEMBER_FN(target, msg)(ke)) // send to active window
        {
            // If not handled yet, relay to active window
            if(!target.relayKeyboardMessage(msg, ke))
            {
                // If message was not handled send to desktop
                CALL_MEMBER_FN(*curDesktop, msg)(ke);
                curDesktop->relayKeyboardMessage(msg, ke);
            }
        }
    }
}

void WindowManager::relayMouseMessage(MouseMsgHandler msg, const MouseCoords& mc, Window* window)
{
    if(!window)
        window = getActiveWindow();
    if(window)
    {
        // Dasselbe fuer den Mauspfad: der BESITZ des Fensters schlaegt die Geometrie. Ein
        // Fenster, das ueber dem Viewport eines anderen liegt, wirkt weiterhin fuer seinen
        // Besitzer. Ist das Ziel der Desktop, bleibt die Klammer, wie sie ist - dort entscheidet
        // der Desktop selbst, wem die Eingabe gehoert.
        std::optional<ScopedWindowOwner> ownerScope;
        if(const auto* iw = dynamic_cast<const IngameWindow*>(window))
            ownerScope.emplace(*this, iw->getOwner());
        // If no sub-window/control handled the message, let the window itself handle it
        if(!window->relayMouseMessage(msg, mc))
            CALL_MEMBER_FN(*window, msg)(mc);
    }
}

/**
 *  Öffnet ein IngameWindow und fügt es zur Fensterliste hinzu.
 */
IngameWindow& WindowManager::doShow(std::unique_ptr<IngameWindow> window, bool mouse)
{
    RTTR_Assert(window);
    RTTR_Assert(!helpers::contains(windows, window));
    // No desktop -> Out
    if(!curDesktop)
        throw std::runtime_error("No desktop active for window to be shown on");

    setToolTip(nullptr, "");

    // New modal window goes on top, non-modal window goes behind all modals
    const auto itInsert = window->isModal() ?
                            windows.end() :
                            helpers::findIf(windows, [](const auto& curWnd) { return curWnd->isModal(); });
    auto& result = **windows.emplace(itInsert, std::move(window));

    // Make the new window active (special cases handled in the function)
    setActiveWindow(result);

    // Maus deaktivieren, bis sie losgelassen wurde (Fix des Switch-Anschließend-Drück-Bugs)
    if(!VIDEODRIVER.isTouch())
        disable_mouse = mouse;
    return result;
}

IngameWindow* WindowManager::showAfterSwitch(std::unique_ptr<IngameWindow> window)
{
    RTTR_Assert(window);
    nextWnds.emplace_back(std::move(window));
    return nextWnds.back().get();
}

/**
 *  merkt einen Desktop zum Wechsel vor.
 *
 *  @param[in] desktop       Pointer zum neuen Desktop, auf dem gewechselt werden soll
 *  @param[in] data          Daten für den neuen Desktop
 */
Desktop* WindowManager::switchTo(std::unique_ptr<Desktop> desktop)
{
    nextdesktop = std::move(desktop);
    // Disable the mouse till the next desktop is shown to avoid e.g. double-switching
    disable_mouse = true;
    return nextdesktop.get();
}

IngameWindow* WindowManager::findWindowAtPos(const Position& pos) const
{
    // Fenster durchgehen ( von hinten nach vorn, da die vordersten ja zuerst geprüft werden müssen !! )
    for(const auto& window : helpers::reverse(windows))
    {
        // WAS NICHT GEZEICHNET WIRD, DARF DIE MAUS NICHT FANGEN (Befund K3, Phase 13).
        //
        // Der GEMESSENE Fehler: das Kreismenue eines Padspielers setzt das Fenster, dessen
        // Knoepfe es im Kreis zeigt, auf setVisible(false) und laesst es mit unveraendertem
        // Rechteck im Stapel stehen. Diese Schleife fragte die Sichtbarkeit nicht. Bei zwei
        // Sitzplaetzen liegt das unsichtbare Ringfenster mitten in der Karte, die der Mensch an
        // der Maus dort sieht. Sein Rechtsklick landete im Fenster - msgRightDown schliesst
        // das gefundene Fenster VOR jedem Weiterreichen -, kam auf der Karte nie an und riss
        // dem Padspieler nebenbei den Ring weg. Der Linksklick wurde nach derselben Kette
        // verschluckt.
        //
        // FUER DEN HEUTIGEN EINZELSPIELER AENDERT DAS NICHTS: ein unsichtbares IngameWindow
        // entsteht an genau EINER Stelle im ganzen Baum, naemlich beim Oeffnen des Rings
        // (dskGameInterface::OpenRing). Ohne Pad gibt es keinen Ring, also kein unsichtbares
        // Fenster - die Bedingung hier trifft dann nie zu.
        //
        // Im Fensterinneren gilt dieselbe Regel schon laenger: Window::relayMouseMessage prueft
        // visible_, IngameWindow::isMessageRelayAllowed prueft isVisible(). Nur dieser Einstieg
        // fragte nicht - und er ist der einzige, der ohne Weiterreichen schliesst.
        if(!window->isVisible())
            continue;
        // FensterRect für Kollisionsabfrage
        Rect windowRect = window->getDrawRect();

        // trifft die Maus auf ein Fenster?
        if(isPointInRect(pos, windowRect))
        {
            return window.get();
        }
        // Check also if we are in the locked area of a window (e.g. dropdown extends outside of window)
        if(window->isInLockedRegion(pos))
            return window.get();
    }
    return nullptr;
}

IngameWindow* WindowManager::findNonModalWindow(unsigned id, unsigned owner) const
{
    auto itWnd = helpers::findIf(windows, [id, owner](const auto& wnd) {
        return !wnd->shouldBeClosed() && !wnd->isModal() && wnd->getID() == id && wnd->getOwner() == owner;
    });
    return itWnd == windows.end() ? nullptr : itWnd->get();
}

std::vector<IngameWindow*> WindowManager::FindNonModalWindows(unsigned id) const
{
    std::vector<IngameWindow*> result;
    for(const auto& wnd : windows)
    {
        if(!wnd->shouldBeClosed() && !wnd->isModal() && wnd->getID() == id)
            result.push_back(wnd.get());
    }
    return result;
}

Window* WindowManager::findAndActivateWindow(const Position mousePos)
{
    Window* activeWindow = nullptr;
    if(!windows.empty())
    {
        if(windows.back()->isModal())
            activeWindow = windows.back().get();
        else
            activeWindow = findWindowAtPos(mousePos);
    }
    if(!activeWindow)
        activeWindow = curDesktop.get();
    if(activeWindow && !activeWindow->isActive())
        setActiveWindow(*activeWindow);
    return activeWindow;
}

Window* WindowManager::getActiveWindow() const
{
    if(isDesktopActive())
        return curDesktop.get();
    if(!windows.empty())
        return windows.back().get();
    return nullptr;
}

void WindowManager::msgLeftDown(MouseCoords mc)
{
    input::MouseClicked();
    // play click sound
    SoundEffectItem* sound = LOADER.getSoundN("sound", 112);
    if(sound)
        sound->play(255, false);

    Window* activeWindow = findAndActivateWindow(mc.pos);
    // Ignore mouse message, e.g. right after switching desktop, to avoid unwanted clicks
    if(!disable_mouse && activeWindow)
        relayMouseMessage(&Window::msgLeftDown, mc, activeWindow);
}

void WindowManager::msgLeftUp(MouseCoords mc)
{
    // Any desktop active?
    if(!curDesktop)
        return;

    unsigned timeNow = VIDEODRIVER.getTickCount();

    if(VIDEODRIVER.isTouch())
    {
        if(timeNow - lastLeftClickTime < TOUCH_DOUBLE_CLICK_INTERVAL)
        {
            // Calculate distance between two points
            const Point<int> diff = mc.pos - lastLeftClickPos;
            if(square(diff.x) + square(diff.y) <= square(TOUCH_MAX_DOUBLE_CLICK_DISTANCE))
                mc.dbl_click = true;
        }

    } else if(timeNow - lastLeftClickTime < DOUBLE_CLICK_INTERVAL && mc.pos == lastLeftClickPos)
        mc.dbl_click = true;

    if(!mc.dbl_click)
    {
        // Save values for next potential dbl click
        lastLeftClickPos = mc.pos;
        lastLeftClickTime = timeNow;
    }

    // Don't relay message if mouse is disabled (e.g. right after desktop switch)
    if(!disable_mouse)
        relayMouseMessage(&Window::msgLeftUp, mc);
    else if(!nextdesktop)
        disable_mouse = false;
}

void WindowManager::msgRightDown(const MouseCoords& mc)
{
    input::MouseClicked();
    if(!curDesktop)
        return;

    // Right-click closes (most) windows, so handle that first
    if(!windows.empty())
    {
        IngameWindow* foundWindow = findWindowAtPos(mc.pos);
        if(windows.back()->isModal())
        {
            // We have a modal window -> Activate it
            setActiveWindow(*windows.back());
            // Ignore actions in all other windows
            if(foundWindow != getTopMostWindow())
                return;
        }
        if(foundWindow)
        {
            // Close it if requested (unless pinned)
            if(foundWindow->getCloseBehavior() == CloseBehavior::Regular)
            {
                if(!foundWindow->isPinned())
                {
                    // Dieselbe Klammer wie im Tastaturpfad (BEFUND B): der Rechtsklick schliesst
                    // im Namen des Fensterbesitzers, nicht im Namen des Hauptspielers.
                    const ScopedWindowOwner ownerScope(*this, foundWindow->getOwner());
                    foundWindow->close();
                }
                return;
            }
        }
    }
    relayMouseMessage(&Window::msgRightDown, mc, findAndActivateWindow(mc.pos));
}

void WindowManager::msgRightUp(const MouseCoords& mc)
{
    relayMouseMessage(&Window::msgRightUp, mc);
}

void WindowManager::msgMiddleDown(const MouseCoords& mc)
{
    Window* activeWindow = findAndActivateWindow(mc.pos);

    if(activeWindow)
        relayMouseMessage(&Window::msgMiddleDown, mc, activeWindow);
}

void WindowManager::msgMiddleUp(const MouseCoords& mc)
{
    relayMouseMessage(&Window::msgMiddleUp, mc);
}

void WindowManager::msgWheelUp(const MouseCoords& mc)
{
    relayMouseMessage(&Window::msgWheelUp, mc, findAndActivateWindow(mc.pos));
}

void WindowManager::msgWheelDown(const MouseCoords& mc)
{
    relayMouseMessage(&Window::msgWheelDown, mc, findAndActivateWindow(mc.pos));
}

void WindowManager::msgMouseMove(const MouseCoords& mc)
{
    input::MouseMoved(mc.pos);
    lastMousePos = mc.pos;
    relayMouseMessage(&Window::msgMouseMove, mc);
}

void WindowManager::msgKeyDown(const KeyEvent& ke)
{
    input::KeyUsed();
    if(ke.alt && (ke.kt == KeyType::Return))
    {
        // Switch Fullscreen/Windowed
        const auto newMode =
          (SETTINGS.video.displayMode == DisplayMode::Fullscreen) ? DisplayMode::Windowed : DisplayMode::Fullscreen;
        const auto newScreenSize =
          (newMode == DisplayMode::Fullscreen) ? SETTINGS.video.fullscreenSize : SETTINGS.video.windowedSize;
        VIDEODRIVER.resizeScreen(newScreenSize, newMode);

        SETTINGS.video.displayMode = VIDEODRIVER.getDisplayMode();
    } else if(ke.kt == KeyType::Print)
        takeScreenshot();
    else
        relayKeyboardMessage(&Window::msgKeyDown, ke);
}

/**
 *  Handle resize of the window or change of resolution
 */
void WindowManager::windowResized()
{
    VIDEODRIVER.renewViewport();
    msgScreenResize(VIDEODRIVER.getRenderSize());
}

/**
 *  React to change of the render size
 */
void WindowManager::msgScreenResize(const Extent& newSize)
{
    // Don't handle it if nothing changed
    if(newSize == curRenderSize)
        return;

    ScreenResizeEvent sr(curRenderSize, elMax(VideoDriverWrapper::MinUiSize, newSize));
    curRenderSize = sr.newSize;

    // Don't change fullscreen size (only in menu)
    if(SETTINGS.video.displayMode == DisplayMode::Windowed)
        SETTINGS.video.windowedSize = VIDEODRIVER.getWindowSize();

    // Desktop (still) valid?
    if(!curDesktop)
        return;

    curDesktop->msgScreenResize(sr);

    // Move IngameWindows so they are completely visible
    for(const auto& window : windows)
    {
        DrawPoint delta = window->getPos() + DrawPoint(window->getSize()) - DrawPoint(sr.newSize);
        if(delta.x > 0 || delta.y > 0)
            window->setPos(window->getPos() - elMax(delta, DrawPoint(0, 0)));
        window->msgScreenResize(sr);
    }
}

IngameWindow* WindowManager::getTopMostWindow() const
{
    if(windows.empty())
        return nullptr;
    else
        return windows.back().get();
}

IngameWindow* WindowManager::getTopMostWindow(const unsigned owner) const
{
    for(const auto& wnd : helpers::reverse(windows))
    {
        if(wnd->getOwner() == owner || wnd->getOwner() == SHARED_WINDOW_OWNER)
            return wnd.get();
    }
    return nullptr;
}

void WindowManager::doClose(IngameWindow* window)
{
    const auto it = helpers::findPtr(windows, window);

    RTTR_Assert(it != windows.end());

    // Auch das Schliessen gehoert dem Besitzer: msgWindowClosed und alles, was ein Fenster
    // beim Aufraeumen noch ausloest, laeuft in seinem Namen.
    const ScopedWindowOwner ownerScope(*this, window->getOwner());

    setToolTip(nullptr, "");

    // Store if this was the active window
    const bool isActiveWnd = window == getTopMostWindow();

    // Remove from list and notify parent, hold onto it till parent is notified
    const auto tmpHolder = std::move(*it);
    windows.erase(it);
    // Die Padnavigation kann in genau diesem Fenster gestanden haben. Deterministisch hier
    // abmelden, statt sich auf einen Destruktor-Backstop zu verlassen: FocusPath::GetRoot ist
    // ein roher Zeiger, und der naechste Frame vergliche ihn mit einer neuen Wurzel.
    padInput_->OnRootDestroyed(tmpHolder.get());
    if(isActiveWnd)
    {
        if(windows.empty())
            setActiveWindow(*curDesktop);
        else
            setActiveWindow(*windows.back());
    }
    curDesktop->msgWindowClosed(*tmpHolder);
}

void WindowManager::close(const unsigned id, const unsigned owner)
{
    for(auto& wnd : windows)
    {
        if(wnd->getID() == id && wnd->getOwner() == owner && !wnd->shouldBeClosed())
            wnd->close();
    }
}

/**
 *  Closes _ALL_ windows with the given ID, in every view
 *
 *  @param[in] id ID of the window to be closed
 */
void WindowManager::CloseAll(const unsigned id)
{
    for(auto& wnd : windows)
    {
        if(wnd->getID() == id && !wnd->shouldBeClosed())
            wnd->close();
    }
}

void WindowManager::closeNow(IngameWindow* window)
{
    if(!window->shouldBeClosed())
        window->close();
    doClose(window);
}

/**
 *  Actually process the desktop change
 */
void WindowManager::doDesktopSwitch()
{
    RTTR_Assert(nextdesktop);
    VIDEODRIVER.clearScreen();

    setToolTip(nullptr, "");

    // If we have a current desktop close all windows
    if(curDesktop)
        windows.clear();

    // Der Fokus der Padnavigation gehoert immer in den Bildschirm, der gerade da ist. Beim
    // Desktopwechsel wird die gesamte Fensterliste geraeumt, ohne dass msgWindowClosed laeuft -
    // ohne diese Zeile hinge jeder Fokus an einer Wurzel, die es nicht mehr gibt. Der
    // GERAETEBESTAND bleibt bewusst stehen: wer im Hauptmenue sein Pad in der Hand hatte, hat es
    // in der Kartenauswahl immer noch.
    padInput_->ClearFocus();
    if(curDesktop)
        padInput_->OnRootDestroyed(curDesktop.get());

    // Do the switch
    curDesktop = std::move(nextdesktop);
    // The living menu background lives only behind the new menus (drawn by title and home, paused elsewhere)
    if(!curDesktop->KeepsLivingBackground())
        frontend::MenuShell::StopRunning();
    curDesktop->setActive(true);

    for(auto& nextWnd : nextWnds)
        show(std::move(nextWnd));
    nextWnds.clear();

    if(!VIDEODRIVER.isLeftDown())
        disable_mouse = false;

    // Dummy mouse move to init hovering etc
    msgMouseMove(MouseCoords(VIDEODRIVER.getMousePos()));
}

void WindowManager::closeMarkedIngameWnds()
{
    auto isWndMarkedForClose = [](const auto& wnd) { return wnd->shouldBeClosed(); };
    auto it = helpers::findIf(windows, isWndMarkedForClose);
    while(it != windows.end())
    {
        doClose(it->get());
        it = helpers::findIf(windows, isWndMarkedForClose);
    }
}

template<class T_Windows>
void setActiveWindowImpl(const Window& wnd, Desktop& desktop, T_Windows& windows)
{
    auto itWnd = helpers::findIf(windows, [&wnd](const auto& it) { return it.get() == &wnd; });
    if(itWnd != windows.end())
    {
        // If we have a modal window, don't make this active unless it is the top most one
        if(&wnd != windows.back().get() && helpers::containsIf(windows, [](const auto& it) { return it->isModal(); }))
        {
            return;
        }
        desktop.setActive(false);
        // Move window to the end (itWnd+1 -> itWnd -> end())
        std::rotate(itWnd, std::next(itWnd), windows.end());
    } else if(&wnd == &desktop)
        desktop.setActive(true);
    else
        return;
    for(const auto& curWnd : windows)
        curWnd->setActive(&wnd == curWnd.get());
}

void WindowManager::setActiveWindow(Window& wnd)
{
    if(curDesktop)
        setActiveWindowImpl(wnd, *curDesktop, windows);
    if(nextdesktop) // NOLINTNEXTLINE(clang-analyzer-cplusplus.Move)
        setActiveWindowImpl(wnd, *nextdesktop, nextWnds);
}

void WindowManager::takeScreenshot() const
{
    const auto windowSize = VIDEODRIVER.GetPhysicalWindowSize();
    libsiedler2::PixelBufferBGRA buffer(windowSize.width, windowSize.height);
    glReadPixels(0, 0, windowSize.width, windowSize.height, GL_BGRA, GL_UNSIGNED_BYTE, buffer.getPixelPtr());
    flipVertical(buffer);
    const bfs::path outFilepath =
      RTTRCONFIG.expandPath(s25::folders::screenshots) / (s25util::Time::formatTime("%Y-%m-%d_%H-%i-%s") + ".bmp");
    try
    {
        saveBitmap(buffer, outFilepath);
        LOG.write(_("Screenshot saved to %1%\n")) % outFilepath;
    } catch(const std::runtime_error& e)
    {
        LOG.write(_("Error writing screenshot: %1%\n")) % e.what();
    }
}

class WindowManager::Tooltip
{
    static constexpr unsigned BORDER_SIZE = 2;
    const ctrlBaseTooltip* showingCtrl;
    const glFont* font;
    std::vector<std::string> lines;
    unsigned width = 0, height = 0;
    unsigned short maxWidth;

public:
    Tooltip(const ctrlBaseTooltip* showingCtrl, const std::string& text, unsigned short maxWidth)
        : showingCtrl(showingCtrl), font(NormalFont), maxWidth(maxWidth)
    {
        setText(text);
    }

    auto getShowingCtrl() const { return showingCtrl; }
    auto getWidth() const { return width; }

    void setText(const std::string& text)
    {
        lines = font->getWrapInfo(text, maxWidth, maxWidth).createSingleStrings(text);
        if(lines.empty())
            return;
        width = 0;
        for(const auto& line : lines)
            width = std::max(width, font->getWidth(line));
        width += BORDER_SIZE * 2;
        height = lines.size() * font->getHeight() + BORDER_SIZE * 2;
    }

    void draw(DrawPoint pos) const
    {
        Window::drawRectangle(Rect(pos, width, height), 0x9F000000);
        pos += DrawPoint::all(BORDER_SIZE);
        const auto fontHeight = font->getHeight();
        for(const auto& line : lines)
        {
            font->draw(pos, line, FontStyle::TOP, COLOR_YELLOW);
            pos.y += fontHeight;
        }
    }
};

void WindowManager::setToolTip(const ctrlBaseTooltip* ttw, const std::string& tooltip, bool updateCurrent)
{
    // Max width of tooltip
    constexpr unsigned short MAX_TOOLTIP_WIDTH = 260;

    if(tooltip.empty())
    {
        if(curTooltip && (!ttw || curTooltip->getShowingCtrl() == ttw))
            curTooltip.reset();
    } else if(updateCurrent)
    {
        if(curTooltip && curTooltip->getShowingCtrl() == ttw)
            curTooltip->setText(tooltip);
    } else
        curTooltip = std::make_unique<Tooltip>(ttw, tooltip, MAX_TOOLTIP_WIDTH);
}

void WindowManager::drawToolTip()
{
    // Tooltip zeichnen
    if(curTooltip && lastMousePos.isValid())
    {
        constexpr unsigned cursorWidth = 32;
        constexpr unsigned cursorPadding = 5;
        // Horizontal space between mouse position and tooltip border
        constexpr unsigned rightSpacing = cursorWidth + cursorPadding;
        constexpr unsigned leftSpacing = cursorPadding;
        DrawPoint ttPos = DrawPoint(lastMousePos.x + rightSpacing, lastMousePos.y);
        unsigned rightEdge = ttPos.x + curTooltip->getWidth();

        // links neben der Maus, wenn es über den Rand gehen würde
        if(rightEdge > curRenderSize.x)
            ttPos.x = lastMousePos.x - leftSpacing - curTooltip->getWidth();
        curTooltip->draw(ttPos);
    }
}

SnapOffset WindowManager::snapWindow(Window* wnd, const Rect& wndRect) const
{
    const auto snapDistance = static_cast<int>(SETTINGS.interface.windowSnapDistance);
    if(snapDistance == 0)
        return SnapOffset::all(0); // No snapping

    /// Progressive minimum distance to another window edge; initial value limits to at most snapDistance
    auto minDist = Extent::all(snapDistance + 1);
    /// (Smallest) offset (signed distance) the window should be moved; initially zero, so no snapping
    SnapOffset minOffset = SnapOffset::all(0);

    const auto setOffsetIfLowerDist = [](int a, int b, unsigned& minDist, int& minOffset) {
        const int offset = b - a;
        const unsigned dist = std::abs(offset);
        if(dist < minDist)
        {
            minDist = dist;
            minOffset = offset;
        }
    };
    const auto setOffsetIfLowerDistX = [&](int x1, int x2) { setOffsetIfLowerDist(x1, x2, minDist.x, minOffset.x); };
    const auto setOffsetIfLowerDistY = [&](int y1, int y2) { setOffsetIfLowerDist(y1, y2, minDist.y, minOffset.y); };

    for(const auto& curWnd : windows)
    {
        if(curWnd.get() == wnd)
            continue;

        const Rect curWndRect = curWnd->getBoundaryRect();

        // Calculate smallest offset for each parallel pair of window edges, iff the windows overlap along the
        // orthogonal axis (± snap distance)
        if(wndRect.top <= (curWndRect.bottom + snapDistance) && wndRect.bottom >= (curWndRect.top - snapDistance))
        {
            setOffsetIfLowerDistX(wndRect.left, curWndRect.left);
            setOffsetIfLowerDistX(wndRect.left, curWndRect.right);
            setOffsetIfLowerDistX(wndRect.right, curWndRect.left);
            setOffsetIfLowerDistX(wndRect.right, curWndRect.right);
        }

        if(wndRect.left <= (curWndRect.right + snapDistance) && wndRect.right >= (curWndRect.left - snapDistance))
        {
            setOffsetIfLowerDistY(wndRect.top, curWndRect.top);
            setOffsetIfLowerDistY(wndRect.top, curWndRect.bottom);
            setOffsetIfLowerDistY(wndRect.bottom, curWndRect.top);
            setOffsetIfLowerDistY(wndRect.bottom, curWndRect.bottom);
        }
    }

    return minOffset;
}
