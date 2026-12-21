// Copyright (C) 2005 - 2021 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "IngameWindow.h"
class ResourceId;
class Window;

class iwMsgbox : public IngameWindow
{
    /// Buttons, die auf der Box erscheinen sollen
    MsgboxButton button;
    /// ID für die Msgbox, um unterschiedliche
    unsigned msgboxid;

    /// Einzelne Stringzeilen, die durch die Umbrechung ggf. zu Stande kommen
    std::vector<std::string> strings;

    Window* msgHandler_;
    /// Id des Knopfes, der die HARMLOSE Antwort traegt (Abbrechen/Nein, sonst der einzige).
    /// iwMsgbox stellt den Mauszeiger schon immer dorthin; GetPadEntryCtrl gibt der
    /// Padnavigation denselben Ausgangspunkt.
    unsigned defaultBtId_ = 0;

public:
    iwMsgbox(const std::string& title, const std::string& text, Window* msgHandler, MsgboxButton button,
             MsgboxIcon icon, unsigned msgboxid = 0);
    iwMsgbox(const std::string& title, const std::string& text, Window* msgHandler, MsgboxButton button,
             const ResourceId& iconFile, unsigned iconIdx, unsigned msgboxid = 0);

    ~iwMsgbox() override;

    /// Another label for the button at index (0 = left); the answer stays that button's MsgboxResult.
    void SetButtonText(unsigned index, const std::string& text);
    /// The button the mouse and the pad start on (the harmless answer).
    void SetDefaultButton(unsigned index);

    /// Moves the icon to given position
    void moveIcon(const DrawPoint& pos);

    /// Die Padnavigation faengt auf der harmlosen Antwort an - siehe Window::GetPadEntryCtrl.
    Window* GetPadEntryCtrl(unsigned /*slot*/) override { return getCtrl<Window>(defaultBtId_); }

private:
    void init(const std::string& text, const ResourceId& iconFile, unsigned iconIdx);

    void addButton(unsigned short id, int x, const std::string& text, TextureColor tc);

    void msgButtonClick(unsigned ctrl_id) override;
};
