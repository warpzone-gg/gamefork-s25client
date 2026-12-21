// Copyright (C) 2026 s25coop contributors
//
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "Point.h"

/// Which input the player used last (ROADMAP item 10, B8; Warpzone's input mode tracker, wz_input_*): controller
/// button pictures only while a controller is what is being played with. Moving the mouse, clicking or typing
/// hides them; the next press on a pad shows them again. The window manager feeds it.
namespace input {

void PadConnected();
void PadDisconnected();
/// A button, or a stick beyond its dead zone.
void PadUsed();
void KeyUsed();
/// The pointer is at `to` now (deltas are measured from the last known position, warps included).
void MouseMoved(const Position& to);
void MouseClicked();
/// The game itself moved the pointer (VideoDriverWrapper::setMousePos): the next delta starts there (the driver
/// swallows the motion of a warp, and a page switch replays the position).
void PointerWarped(const Position& to);

/// Show controller glyphs (else keyboard/mouse: the buttons speak for themselves).
bool ShowPadGlyphs();

/// Back to the start state (tests).
void reset();

} // namespace input
