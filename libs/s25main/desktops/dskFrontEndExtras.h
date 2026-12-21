// Copyright (C) 2026 s25coop contributors
//
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "dskFrontEndPage.h"

/// Home -> Extras (doc/coop/FrontEnd.md, F12): what only the old main menu offered - replays, the intro
/// and the readme - so Home no longer needs a way into the classic menus.
class dskFrontEndExtras : public dskFrontEndPage
{
public:
    dskFrontEndExtras();
    enum ControlIds
    {
        ID_Replay = ID_FIRST_FREE,
        ID_Intro,
        ID_Readme
    };

private:
    void OnChoose(unsigned id) override;
};
