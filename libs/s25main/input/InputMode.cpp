// Copyright (C) 2026 s25coop contributors
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "InputMode.h"
#include <cstdlib>
#include <optional>
#ifdef RTTR_WITH_WARPZONE
#    include <warpzone.h>
#endif

namespace input {
namespace {
#ifdef RTTR_WITH_WARPZONE
    /// The platform's tracker: the same rules (dead zones, mouse jitter) as every Warpzone game.
    wz_input_tracker* tracker()
    {
        static wz_input_tracker* t = wz_input_tracker_new(0);
        return t;
    }
#else
    bool padMode = false;
#endif
    std::optional<Position> lastPos;
} // namespace

void PadConnected()
{
#ifdef RTTR_WITH_WARPZONE
    wz_input_pad_connected(tracker(), 0);
#endif
}

void PadDisconnected()
{
#ifdef RTTR_WITH_WARPZONE
    wz_input_pad_disconnected(tracker());
#endif
}

void PadUsed()
{
#ifdef RTTR_WITH_WARPZONE
    wz_input_pad(tracker(), 0);
#else
    padMode = true;
#endif
}

void KeyUsed()
{
#ifdef RTTR_WITH_WARPZONE
    wz_input_key(tracker());
#else
    padMode = false;
#endif
}

void MouseMoved(const Position& to)
{
    if(!lastPos)
    {
        lastPos = to;
        return;
    }
    const auto dx = static_cast<float>(to.x - lastPos->x);
    const auto dy = static_cast<float>(to.y - lastPos->y);
    lastPos = to;
    if(dx == 0.f && dy == 0.f)
        return;
#ifdef RTTR_WITH_WARPZONE
    wz_input_mouse_moved(tracker(), dx, dy);
#else
    if(std::abs(dx) + std::abs(dy) > 8)
        padMode = false;
#endif
}

void MouseClicked()
{
#ifdef RTTR_WITH_WARPZONE
    wz_input_mouse_button(tracker());
#else
    padMode = false;
#endif
}

void PointerWarped(const Position& to)
{
    lastPos = to;
}

bool ShowPadGlyphs()
{
#ifdef RTTR_WITH_WARPZONE
    return wz_input_hints(tracker()) == 2;
#else
    return padMode;
#endif
}

void reset()
{
#ifdef RTTR_WITH_WARPZONE
    // A fresh tracker: no pad seen yet.
    static_cast<void>(tracker());
    wz_input_pad_disconnected(tracker());
    wz_input_key(tracker());
#else
    padMode = false;
#endif
    lastPos.reset();
}

} // namespace input
