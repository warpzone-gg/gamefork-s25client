// Copyright (C) 2005 - 2021 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "ctrlButton.h"
#include <functional>

struct MouseCoords;
class Window;

class ctrlBuildingIcon : public ctrlButton
{
public:
    ctrlBuildingIcon(Window* parent, unsigned id, const DrawPoint& pos, BuildingType type, Nation nation,
                     unsigned short size = 36, const std::string& tooltip = "");
    /// liefert den GebäudeTyp des Icons.
    BuildingType getType() const { return type; }

    /// Das Bild, mit dem dieses Gebaeude im Kreismenue steht - DASSELBE, das drawImpl zeichnet.
    /// Es kann nullptr sein: LOADER.getNationIcon liest nationIcons_, und das fuellt allein
    /// loadFilesAtGame. In einer Umgebung ohne Originaldaten steht dort nichts, und der Ring
    /// faellt dann auf seinen Text zurueck.
    ITexture* GetRingIcon() const override;
    /// Set callback for hover-state changes (called with true when hovered, false when not)
    void setOnHoverChanged(std::function<void(bool)> cb) { onHoverChanged_ = std::move(cb); }

protected:
    /// zeichnet das Fenster.
    void drawImpl() override;
    void drawContent() const override;
    bool msgMouseMove(const MouseCoords& mc) override;

    const BuildingType type; /// der GebäudeType des Icons.
    const Nation nation;     /// Volk

private:
    std::function<void(bool)> onHoverChanged_;
};
