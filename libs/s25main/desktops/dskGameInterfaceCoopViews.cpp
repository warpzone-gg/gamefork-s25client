// Copyright (C) 2026 s25coop contributors
//
// SPDX-License-Identifier: GPL-2.0-or-later

// s25coop, view toggle (ROADMAP 13d): online co-players of one tribe switch with one button between their own view
// and a split screen that also shows each co-player's live view. The positions travel beside the game
// (GameClient::SendCoopView / GetCoopViews, NMS_COOP_VIEW); a remote view is a PlayerView of our own player that only
// draws, centred where that co-player's main view looks.

#include "Game.h"
#include "Loader.h"
#include "TvDisplay.h"
#include "drivers/VideoDriverWrapper.h"
#include "dskGameInterface.h"
#include "helpers/format.hpp"
#include "network/GameClient.h"
#include "ogl/FontStyle.h"
#include "ogl/glFont.h"
#include "world/GameWorldBase.h"
#include "world/MapGeometry.h"
#include "gameData/MapConsts.h"
#include <algorithm>

namespace {
/// How often our position goes out while the camera moves, and how often anyway (a co-player who took the tribe
/// over, or whose message got lost, catches up)
constexpr unsigned viewSendMinMs = 150;
constexpr unsigned viewResendMs = 3000;

int floorDiv(int a, int b)
{
    return a >= 0 ? a / b : -((-a + b - 1) / b);
}

} // namespace

namespace {
/// The world pixel a view centres on (the space of GameWorldView::getOffset)
Position CentrePixel(const PlayerView& view)
{
    const GameWorldView& gwv = view.getView();
    return gwv.viewPosToMap(view.GetViewCenter()) + gwv.getOffset();
}
} // namespace

MapPoint dskGameInterface::ViewCentrePt(const PlayerView& view)
{
    const GameWorldView& gwv = view.getView();
    const GameWorldBase& world = gwv.getWorld();
    const Position px = CentrePixel(view);
    const auto nodeAt = [&world](const Position& p) {
        const int y = floorDiv(p.y, TR_H);
        const int x = floorDiv(p.x - ((y & 1) ? TR_W / 2 : 0), TR_W);
        return world.makeMapPoint(Position(x, y));
    };
    // A node is drawn HEIGHT_FACTOR pixels higher per altitude step: look up the height where the flat guess lands
    // and guess again with it, so moveToMapPt (which uses the height) brings the spot back to the centre
    const MapPoint flat = nodeAt(px);
    return nodeAt(px + Position(0, HEIGHT_FACTOR * world.getNode(flat).altitude));
}

void dskGameInterface::StepCoopViews(const unsigned nowMs)
{
    SendOwnView(nowMs);
    UpdateCoopViews();
}

bool dskGameInterface::CanShowCoopViews() const
{
    // Four local seats fill the screen: no room for anybody else's view
    return views_.size() < MAX_VIEWPORTS && GAMECLIENT.HasRemoteCoopPartners();
}

void dskGameInterface::ToggleCoopViews()
{
    if(!showCoopViews_ && !CanShowCoopViews())
        return;
    showCoopViews_ = !showCoopViews_;
    if(showCoopViews_ && GAMECLIENT.GetCoopViews().empty())
        messenger.addMessage("", 0, ChatDestination::System, _("Co-players' views: waiting for them to look around"),
                             COLOR_YELLOW);
    UpdateCoopViews();
}

void dskGameInterface::SendOwnView(const unsigned now)
{
    // Even without room for theirs: they may want to see ours
    if(!GAMECLIENT.HasRemoteCoopPartners())
        return;
    const MapPoint pt = ViewCentrePt(primary());
    const unsigned since = now - sentViewTick_;
    if((pt != sentViewPt_ && since >= viewSendMinMs) || since >= viewResendMs)
    {
        GAMECLIENT.SendCoopView(pt);
        sentViewPt_ = pt;
        sentViewTick_ = now;
    }
}

void dskGameInterface::UpdateCoopViews()
{
    std::vector<GameClient::CoopView> wanted;
    if(showCoopViews_)
    {
        if(CanShowCoopViews())
            wanted = GAMECLIENT.GetCoopViews();
        else
            showCoopViews_ = false; // Our co-players are gone (left, or we took the tribe over and are alone)
    }
    // Local seats come first; the co-players get what is left of MAX_VIEWPORTS
    const unsigned room = MAX_VIEWPORTS > views_.size() ? MAX_VIEWPORTS - static_cast<unsigned>(views_.size()) : 0u;
    if(wanted.size() > room)
        wanted.resize(room);

    const bool sameSet = wanted.size() == remoteViews_.size()
                         && std::equal(wanted.begin(), wanted.end(), remoteViews_.begin(),
                                       [](const auto& w, const auto& r) { return w.source == r.source; });
    if(!sameSet)
    {
        std::vector<RemoteCoopView> next;
        next.reserve(wanted.size());
        for(const GameClient::CoopView& w : wanted)
        {
            auto it = std::find_if(remoteViews_.begin(), remoteViews_.end(),
                                   [&w](const RemoteCoopView& r) { return r.source == w.source && r.view; });
            if(it != remoteViews_.end())
            {
                next.push_back(std::move(*it));
                continue;
            }
            RemoteCoopView remote;
            remote.source = w.source;
            remote.view =
              std::make_unique<PlayerView>(static_cast<unsigned>(views_.size() + next.size()), primary().getPlayerId(),
                                           const_cast<Game&>(*game_).world_, Viewport{Position(0, 0), Extent(1, 1)});
            // A co-player's view shows the world, not our display choices; and it never writes them to the ini
            remote.view->getView().StopPersistingHudSettings();
            if(initOGL_)
                remote.view->getViewer().initTerrainRenderer();
            else
                remote.view->getViewer().InitTerrainGeometry();
            next.push_back(std::move(remote));
        }
        remoteViews_ = std::move(next);
        RelayoutKeepingCentres();
    }
    for(unsigned i = 0; i < remoteViews_.size(); ++i)
    {
        RemoteCoopView& remote = remoteViews_[i];
        remote.name = wanted[i].name;
        if(remote.shownPt != wanted[i].pt)
        {
            remote.view->getView().moveToMapPt(wanted[i].pt);
            remote.shownPt = wanted[i].pt;
        }
    }
}

void dskGameInterface::RelayoutKeepingCentres()
{
    // In pixels, not map points: a re-layout must not move a local view by even a node
    std::vector<Position> centres;
    centres.reserve(views_.size());
    for(const auto& view : views_)
        centres.push_back(CentrePixel(*view));
    LayoutViews(VIDEODRIVER.getRenderSize());
    for(unsigned i = 0; i < views_.size(); ++i)
    {
        GameWorldView& gwv = views_[i]->getView();
        // moveTo would remember the old spot for "back" (b); a layout change is no move of the player's
        const DrawPoint last = gwv.GetLastOffset();
        gwv.moveTo(gwv.getOffset() + centres[i] - CentrePixel(*views_[i]));
        gwv.SetLastOffset(last);
    }
}

void dskGameInterface::DrawCoopViewLabel(const RemoteCoopView& remote) const
{
    const GameWorldView& gwv = remote.view->getView();
    const Position origin = gwv.getPos();
    const Extent size = gwv.getSize();
    // A thin frame tells it apart from our own views, which have a cursor and a brief
    constexpr unsigned frameColor = 0xC0F0D060;
    drawRectangle(Rect(origin, Extent(size.x, 2)), frameColor);
    drawRectangle(Rect(origin + Position(0, size.y - 2), Extent(size.x, 2)), frameColor);
    drawRectangle(Rect(origin, Extent(2, size.y)), frameColor);
    drawRectangle(Rect(origin + Position(size.x - 2, 0), Extent(2, size.y)), frameColor);
    const std::string text = helpers::format(_("%s's view"), remote.name);
    const glFont& font = *NormalFont;
    const Extent textSize(font.getWidth(text) + 12, font.getHeight() + 6);
    // Inside the decorative screen border where the view reaches it (it is drawn over the world's edge)
    const Rect chrome = tv::ScreenChromeRect(VIDEODRIVER.getRenderSize());
    const Position labelPos = elMax(origin + Position(4, 4), Position(chrome.getOrigin()) + Position(16, 16));
    drawRectangle(Rect(labelPos, textSize), COLOR_SHADOW);
    font.draw(labelPos + Position(6, 3), text, FontStyle{}, COLOR_YELLOW);
}
