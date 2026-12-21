// Copyright (C) 2026 s25coop contributors
//
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <string>
#include <vector>

/// Seamless warp, the game switched TO (docs/kit.md "Seamless switching", ROADMAP item 11 O3): the game being left
/// starts this one in standby and plays on. Here the window stays hidden, sound muted and input ignored while the
/// warp start runs as usual (its save or a new match, hosting or joining the hand-off's room); once the match is
/// running it is paused and reported ready. On "take over" the window shows, sound and input come back and the
/// match unpauses; on "abort" the game quits without saving. Without libwarpzone nothing of this exists.
namespace warpzone::standby {

/// Every start, before the window is created: opens the standby when the launch is a seamless switch (then the
/// window will be created hidden).
void open(const std::vector<std::string>& args);
/// Every start, once the window exists: this build can start in standby (desktop builds).
void Declare();
/// After the window exists: the "start hidden" request is used up (children must not inherit it).
void ConsumeHidden();
/// Waiting to take over (hidden).
bool Active();
/// The warp start may load now: false while the previous run of this game still writes its save.
bool MayLoad();
/// The warp start could not get ready (the switch is called off, the other game plays on); quits. No-op outside
/// a standby.
void Fail(const std::string& reason);
/// Every frame.
void Tick();
/// After the take-over, while the other game saves: the line to show; empty = none.
std::string StatusLine();
/// The standby was aborted: quit without saving anything.
bool Aborted();

} // namespace warpzone::standby
