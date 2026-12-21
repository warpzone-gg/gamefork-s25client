// Copyright (C) 2005 - 2026 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "GuiScale.h"
#include "KeyEvent.h"
#include "PadEvent.h"
#include "Point.h"
#include "VideoMode.h"
#include "exportImport.h"
#include <string>
#include <type_traits>
#include <vector>

/// Function type for loading OpenGL methods
using OpenGL_Loader_Proc = void* (*)(const char*);

class BOOST_SYMBOL_VISIBLE IVideoDriver
{
public:
    virtual ~IVideoDriver() = 0;

    /// Funktion zum Auslesen des Treibernamens.
    virtual const char* getName() const = 0;

    virtual bool initialize() = 0;

    /// Erstellt das Fenster mit entsprechenden Werten.
    virtual bool createScreen(const std::string& title, VideoMode newSize, DisplayMode displayMode) = 0;

    virtual bool resizeScreen(VideoMode newSize, DisplayMode displayMode) = 0;

    /// Schliesst das Fenster.
    virtual void destroyScreen() = 0;

    /// Wechselt die OpenGL-Puffer.
    virtual bool swapBuffers() = 0;

    /// Die Nachrichtenschleife.
    virtual bool messageLoop() = 0;

    /// Return the current tick count (time since epoch in ms)
    virtual unsigned long getTickCount() const = 0;

    /// Funktion zum Holen einer Subfunktion.
    virtual OpenGL_Loader_Proc getLoaderFunction() const = 0;

    virtual std::vector<VideoMode> listVideoModes() const = 0;

    /// Funktion zum Auslesen der Mauskoordinaten.
    virtual Position getMousePos() const = 0;

    /// Funktion zum Setzen der Mauskoordinaten.
    virtual void setMousePos(Position pos) = 0;

    /// Return true when left mouse button is pressed
    virtual bool getMouseStateL() const = 0;
    /// Return true when right mouse button is pressed
    virtual bool getMouseStateR() const = 0;
    /// Return true if at least 1 finger is on screen
    virtual bool isTouchEvent() const = 0;

    /// Get the size of the window in screen coordinates
    virtual VideoMode getWindowSize() const = 0;
    /// Get the size of the render region in pixels
    virtual Extent getRenderSize() const = 0;
    virtual DisplayMode getDisplayMode() const = 0;

    /// Get the factor required to scale "normal" DPI to the display DPI
    virtual float getDpiScale() const = 0;

    /// Get the scale applied to the user interface
    virtual const GuiScale& getGuiScale() const = 0;

    /// Set the scale applied to the user interface in percent
    virtual void setGuiScalePercent(unsigned percent) = 0;

    /// Get minimum, maximum, and recommended GUI scale percentages for the current window and render size
    virtual GuiScaleRange getGuiScaleRange() const = 0;

    /// Get state of the modifier keys
    virtual KeyEvent getModKeyState() const = 0;

    /// Get pointer to window (device-dependent!), HWND unter Windows
    virtual void* getMapPointer() const = 0;

    virtual bool isInitialized() const = 0;
    /// Shall we support OpenGL? (Disabled for tests)
    virtual bool isOpenGL() const = 0;

    // Display the problem to the gamer
    virtual void showErrorMessage(const std::string& title, const std::string& message) = 0;

    /// Holt die seit dem letzten Aufruf aufgelaufenen Gamepad-Ereignisse ab und leert `out`
    /// vorher. Standard: keine - ein Treiber ohne Gamepadunterstuetzung (WinAPI, Mockup) meldet
    /// schlicht nichts und braucht keine Zeile Code.
    ///
    /// Bewusst eine ABHOLNAHT und bewusst NICHT ueber VideoDriverLoaderInterface: dessen
    /// einziger Implementierer im ganzen Baum ist der WindowManager - ein Singleton mit genau
    /// einem Desktop, einem Fokus und einem Cursor (WindowManager.h:35). Vier Spieler koennen
    /// sich diesen einen Zustand nicht teilen. Da die Pad-Ereignisse hier abgeholt statt
    /// zugestellt werden, bleibt VideoDriverLoaderInterface.h unveraendert und der
    /// Maus-/Tastaturpfad strukturell unberuehrt.
    ///
    /// Achsen reisen als Ereignis, werden aber vom Empfaenger als ZUSTAND gehalten: SDL feuert
    /// SDL_CONTROLLERAXISMOTION nur bei Aenderung, ein auf Anschlag gehaltener Stick erzeugt
    /// also genau ein Ereignis und danach nichts mehr.
    ///
    /// Neu in DRIVERAPIVERSION 9.
    virtual void FetchPadEvents(std::vector<PadEvent>& out) { out.clear(); }

    /// Hoehe der logischen Leinwand, gegen die die EMPFOHLENE GUI-Skalierung gerechnet wird.
    /// 0 (Standard) = altes Verhalten: die Empfehlung kommt aus getDpiScale().
    ///
    /// Warum das hier und nicht beim Aufrufer steht: die Empfehlung wird auch TREIBERINTERN
    /// gebraucht - setGuiScalePercent(0) und jedes setNewSize holen sie sich aus
    /// getGuiScaleRange(). Saesse die Regel im Spielcode, bliebe die Automatik beim alten Wert
    /// stehen, sobald sich die Fenstergroesse aendert.
    ///
    /// Neu in DRIVERAPIVERSION 10.
    virtual void setUiReferenceHeight(unsigned) {}
    virtual unsigned getUiReferenceHeight() const { return 0; }

    /// Show or hide the window. A hidden window takes no keyboard, mouse or controller input (controllers
    /// still connect and disconnect). Warpzone's seamless switch starts the next game hidden and shows it when it
    /// takes over; the environment variable S25COOP_START_HIDDEN=1 creates the window hidden.
    /// New in DRIVERAPIVERSION 11.
    virtual void SetWindowVisible(bool) {}

    /// Is the key that types this character held down right now? 1 = yes, 0 = no, -1 = the driver cannot tell.
    /// For actions that must be held (the warp menu's "Quit to menu"): the drivers deliver no key-up events.
    /// New in DRIVERAPIVERSION 12.
    virtual int GetCharKeyState(char32_t /*c*/) const { return -1; }
};

class VideoDriverLoaderInterface;

/// Instanzierungsfunktion der Treiber.
RTTR_DECL IVideoDriver* CreateVideoInstance(VideoDriverLoaderInterface* CallBack);
RTTR_DECL void FreeVideoInstance(IVideoDriver* driver);

using CreateVideoInstance_t = decltype(CreateVideoInstance);
using FreeVideoInstance_t = decltype(FreeVideoInstance);
