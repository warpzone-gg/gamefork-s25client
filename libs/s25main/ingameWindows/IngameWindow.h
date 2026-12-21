// Copyright (C) 2005 - 2026 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "DrawPoint.h"
#include "Point.h"
#include "SnapOffset.h"
#include "Window.h"
#include "helpers/EnumArray.h"
#include "input/PlayerBrief.h"
#include "gameData/const_gui_ids.h"
#include <array>
#include <optional>
#include <vector>

class FocusPath;
class PadRouter;
class glArchivItem_Bitmap;
struct MouseCoords;
struct PersistentWindowSettings;
template<typename T>
struct Point;

enum CloseBehavior
{
    /// Closeable via right-click, button, keyboard (ESC, ALT+W)
    Regular,
    /// Close behavior is managed by window, e.g. explicit button
    Custom,
    /// Same as Regular, but doesn't (auto-)close on right-click
    NoRightClick,
};

enum class IwButton
{
    Close,
    Title, /// Pseudo-button to respond to double-clicks on the title bar
    PinOrMinimize
};
constexpr auto maxEnumValue(IwButton)
{
    return IwButton::PinOrMinimize;
}

class IngameWindow : public Window
{
public:
    /// Special position that gets translated to the last know position or screen center when passed to the ctor
    static const DrawPoint posLastOrCenter;
    /// Special position that gets translated to the screen center when passed to the ctor
    static const DrawPoint posCenter;
    /// Special position that gets translated to the mouse position when passed to the ctor
    static const DrawPoint posAtMouse;

    static const Extent borderSize;

    IngameWindow(unsigned id, const DrawPoint& pos, const Extent& size, std::string title,
                 glArchivItem_Bitmap* background, bool modal = false,
                 CloseBehavior closeBehavior = CloseBehavior::Regular, Window* parent = nullptr);
    ~IngameWindow() override;

    /// Opt-in modal routing before generic menu focus/Back handling. Ownership names a device,
    /// since the router may move that device to another slot while the dialog stays open.
    virtual std::optional<bool> AllowsMenuPadInput(PadDeviceId /*device*/) const { return std::nullopt; }
    virtual bool HandleMenuPadButton(PadDeviceId /*device*/, PadButton /*button*/) { return false; }
    virtual void ReconcileMenuPads(const PadRouter& /*router*/) {}

    /// Set background image
    void setBackground(glArchivItem_Bitmap* background) { this->background = background; }
    /// Get background image
    glArchivItem_Bitmap* getBackground() const { return background; }

    /// Set window title
    void setTitle(const std::string& title) { this->title_ = title; }
    /// Get window title
    const std::string& getTitle() const { return title_; }

    void resize(const Extent& newSize) override;
    /// Set the size of the (expanded) content area
    void setIwSize(const Extent& newSize);
    /// Get the size of the (expanded) content area
    Extent getIwSize() const;
    /// Get the full size of the window, even when minimized
    Extent getFullSize() const;
    /// Get the current lower right corner of the content area
    DrawPoint getRightBottomBoundary();

    /// Set the position for the window after adjusting newPos so the window is in the visible area
    void setPos(DrawPoint newPos, bool saveRestorePos = true);

    /// Queue the window for closing, will be done in next draw cycle
    virtual void close();
    /// Return if the window will be closes
    bool shouldBeClosed() const { return closeme; }

    /// Minimize window (only title bar and bottom border remains)
    void setMinimized(bool minimized = true);
    /// Return whether the window is minimized
    bool isMinimized() const { return isMinimized_; }

    void setPinned(bool pinned = true);
    bool isPinned() const { return isPinned_; }

    CloseBehavior getCloseBehavior() const { return closeBehavior_; }

    /// Modal windows cannot be minimized, are always active and stay on top of non-modal ones
    bool isModal() const { return isModal_; }

    GUI_ID getGUIID() const { return static_cast<GUI_ID>(Window::getID()); }

    /// Nummer der ANSICHT, der dieses Fenster gehoert, oder SHARED_WINDOW_OWNER
    /// (WindowManager.h) fuer Fenster, die dem Bildschirm gehoeren.
    ///
    /// Die Fensterkennung ist ab jetzt das PAAR (GUI_ID, Besitzer). getGUIID() behaelt seine
    /// bisherige Bedeutung "Art des Fensters" - Settings, iwHelp und die bestehenden Tests
    /// lesen sie unveraendert. Der Besitzer wird beim KONSTRUIEREN gestempelt, aus der offenen
    /// Eingabeklammer (WindowManager::ScopedWindowOwner); deshalb steht er schon fest, bevor
    /// toggleWindow/replaceWindow nach einem Vorgaenger suchen.
    unsigned getOwner() const { return ownerIdx_; }
    /// Nur fuer die wenigen Stellen, an denen der Besitzer NICHT aus der Klammer stammt.
    void setOwner(unsigned ownerIdx) { ownerIdx_ = ownerIdx; }

    bool msgLeftDown(const MouseCoords&) override;
    bool msgLeftUp(const MouseCoords&) override;
    bool msgMiddleDown(const MouseCoords&) override;
    bool msgMiddleUp(const MouseCoords&) override;
    bool msgMouseMove(const MouseCoords&) override;

    /// Fokusrahmen, die dieses Fenster ueber seine Controls zeichnen soll.
    ///
    /// Ein Rahmen gehoert dem SPIELER (PlayerView::GetFocus()), nicht dem Fenster - deshalb ist
    /// es eine LISTE und kein einzelner Platz: solange die Fensterliste des WindowManagers
    /// gemeinsam ist, koennen mehrere lokale Spieler gleichzeitig in demselben Fenster stehen.
    /// Mit einem einzigen Platz ueberschriebe der zweite den Rahmen des ersten, und das
    /// Abmelden des einen risse den des anderen mit weg (Befund B4).
    /// Abgemeldet wird an derselben Stelle, an der auch PlayerView::actionwindow genullt wird
    /// (dskGameInterface::msgWindowClosed).
    /// Einzelspieler mit Maus: die Liste bleibt leer, es wird kein einziger Zeichenaufruf
    /// zusaetzlich abgesetzt.
    void AddFocusRing(FocusPath& focus, unsigned color);
    void RemoveFocusRing(const FocusPath& focus);
    /// Ist der Rahmen DIESES Fokus an diesem Fenster angemeldet?
    bool HasFocusRing(const FocusPath& focus) const;
    /// The colour this focus's ring is drawn in, if it is registered here.
    std::optional<unsigned> GetFocusRingColor(const FocusPath& focus) const;
    /// Wie viele lokale Spieler stehen gerade in diesem Fenster? Beobachtbar gemacht, weil an
    /// dieser Zahl die LEBENSDAUER haengt: bleibt hier ein Eintrag stehen, waehrend der
    /// zugehoerige FocusPath schon tot ist, greift ~IngameWindow auf freigegebenen Speicher zu.
    unsigned GetNumFocusRings() const { return static_cast<unsigned>(focusRings_.size()); }
    void msgPaintAfter() override;

    /// KLARTEXT ZU EINEM FOKUSSIERTEN CONTROL DIESES FENSTERS - leer, wenn dieses Fenster keinen
    /// hat.
    ///
    /// Der Grund, warum die Auskunft HIER haengt und nicht in brief::ForControl: die Bedeutung
    /// eines Knopfes steht in seinem FENSTER. Ein ctrlButton mit der ID 4 in einer ctrlGroup ist
    /// fuer sich genommen nichts; erst iwAction weiss, dass das "Geologen rufen" ist. Eine
    /// Tabelle in PlayerBrief, die Fenster-, Reiter- und Knopfnummern aufzaehlte, waere eine
    /// zweite Beschriftung neben der ersten und veraltete beim naechsten neuen Knopf still.
    ///
    /// Reine Anzeige: der Rueckgabewert wird gelesen und gezeichnet, sonst nichts. Diese Methode
    /// darf keinen Zustand aendern und kein GameCommand erzeugen.
    ///
    /// Fuer Maus und Tastatur ist sie folgenlos - gerufen wird sie ausschliesslich aus
    /// dskGameInterface::RefreshBrief, und das laeuft nur fuer Ansichten mit angestecktem Pad.
    virtual brief::Brief GetPadBrief(const Window* focused) const;

protected:
    void drawImpl() final;
    /// Called when not minimized before drawing the frame
    virtual void drawBackground();
    /// Called when not minimized after the frame and background have been drawn
    virtual void drawContent() {}

    /// Move window to center of screen
    void moveToCenter();
    /// Move window next to current cursor position
    void moveNextToMouse();

    /// Return if events (mouse move...) should be passed to controls of the window
    bool isMessageRelayAllowed() const override;

    void saveOpenStatus(bool isOpen) const;

    void startDragging(const Position& pos);

    // Return true if dragging stopped
    bool stopDragging();

    unsigned short iwHeight;
    std::string title_;
    glArchivItem_Bitmap* background;
    DrawPoint lastMousePos;

    /// Offset from left and top to actual content
    Extent contentOffset;
    /// Offset from content to right and bottom boundary
    Extent contentOffsetEnd;
    CloseBehavior closeBehavior_;

private:
    /// Get bounds of given button
    Rect getButtonBounds(IwButton btn) const;

    /// Siehe getOwner(). Gesetzt im Konstruktor aus der offenen Eingabeklammer.
    unsigned ownerIdx_;
    bool isModal_;
    bool closeme;
    bool isPinned_;
    bool isMinimized_;
    bool isMoving;
    SnapOffset snapOffset_;
    helpers::EnumArray<ButtonState, IwButton> buttonStates_;
    PersistentWindowSettings* windowSettings_;
    DrawPoint restorePos_;
    struct FocusRing
    {
        FocusPath* focus;
        unsigned color;
    };
    /// Hoechstens so viele Eintraege, wie es lokale Spieler gibt (MAX_VIEWPORTS).
    std::vector<FocusRing> focusRings_;
};
