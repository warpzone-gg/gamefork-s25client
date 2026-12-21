// Copyright (C) 2026 s25coop contributors
//
// SPDX-License-Identifier: GPL-2.0-or-later

// Couch coop, M3c step 3 (doc/coop/SharedLocalViews.md): several views on ONE player need their
// own seat identity, and a road built from one view must not leave another view's preview in a
// state it can never build. Step 4: an economy window one view leaves open follows the settings
// another view on the same player transmits.

#include "GamePlayer.h"
#include "LeatherLoader.h"
#include "Loader.h"
#include "PadGameFixture.h"
#include "PointOutput.h"
#include "WindowManager.h"
#include "buildings/nobBaseWarehouse.h"
#include "controls/ctrlImageButton.h"
#include "controls/ctrlList.h"
#include "controls/ctrlOptionGroup.h"
#include "controls/ctrlProgress.h"
#include "controls/ctrlTab.h"
#include "desktops/PlayerView.h"
#include "helpers/EnumRange.h"
#include "ingameWindows/IngameWindow.h"
#include "ingameWindows/iwBuildOrder.h"
#include "ingameWindows/iwDistribution.h"
#include "ingameWindows/iwMilitary.h"
#include "ingameWindows/iwTools.h"
#include "ingameWindows/iwTransport.h"
#include "network/GameClient.h"
#include "pathfinding/FindPathForRoad.h"
#include "world/GameWorld.h"
#include "gameTypes/RoadBuildMode.h"
#include "rttr/test/TmpFolder.hpp"
#include "s25util/colors.h"
#include <libsiedler2/Archiv.h>
#include <libsiedler2/ArchivItem_Bitmap_Raw.h>
#include <libsiedler2/PixelBufferBGRA.h>
#include <libsiedler2/libsiedler2.h>
#include <boost/filesystem.hpp>
#include <boost/test/unit_test.hpp>
#include <algorithm>
#include <type_traits>
#include <vector>

using namespace rttr::test;

namespace {

struct ButtonWnd : IngameWindow
{
    ButtonWnd() : IngameWindow(CGI_HELP, DrawPoint(0, 0), Extent(200, 120), "", nullptr, false, CloseBehavior::Regular)
    {
        addTextButton(1, DrawPoint(10, 10), Extent(80, 20), TextureColor::Green1, "A", NormalFont);
    }
};

struct SharedViewsFixture : PadGameFixture
{
    /// Player 0 seen through two views, players 1 and 2 stay AIs (no slot taken over).
    void setUpSharedViews()
    {
        hostAndEnterLobby();
        GAMECLIENT.SetSharedLocalViews(1);
        lobby().setPlayerState(1, PlayerState::AI, AI::Info(AI::Type::Dummy));
        lobby().setPlayerState(2, PlayerState::AI, AI::Info(AI::Type::Dummy));
        pumpUntil(
          [] {
              const auto l = GAMECLIENT.getGameLobby();
              return l->getPlayer(1).ps == PlayerState::AI && l->getPlayer(2).ps == PlayerState::AI;
          },
          "lobby to apply the player configuration");
        startGame();
        dsk = std::make_unique<TestableGameInterface>(ci().game, GAMECLIENT.getNWFInfo(), GAMECLIENT.getPlayerId(),
                                                      /*initOGL*/ false);
        BOOST_TEST_REQUIRE(dsk->GetNumViews() == 2u);
        BOOST_TEST_REQUIRE(dsk->GetPlayerView(0).getPlayerId() == 0u);
        BOOST_TEST_REQUIRE(dsk->GetPlayerView(1).getPlayerId() == 0u);
    }

    /// Starts a road preview in this view through the same calls the pad path uses.
    void preview(const unsigned viewIdx, const RoadSpot& spot)
    {
        PlayerView& v = dsk->GetPlayerView(viewIdx);
        dsk->StartRoadBuilding(v, spot.start, false);
        MapPoint target = spot.end;
        BOOST_TEST_REQUIRE((dsk->buildRoadPart(v, target) == dskGameInterface::RoadPartResult::Built));
        BOOST_TEST_REQUIRE((v.getRoad().route == spot.route), boost::test_tools::per_element());
        BOOST_TEST_REQUIRE(viewerDrawsRoad(v.getViewer(), spot.start, spot.route));
    }

    /// Continues this view's preview by one or more edges to `target`.
    void extend(const unsigned viewIdx, const MapPoint target)
    {
        MapPoint t = target;
        BOOST_TEST_REQUIRE(
          (dsk->buildRoadPart(dsk->GetPlayerView(viewIdx), t) == dskGameInterface::RoadPartResult::Built));
        BOOST_TEST_REQUIRE((t == target));
    }

    /// Opens an economy window exactly as dskGameInterface does for this view.
    template<class T>
    T& openFor(const unsigned viewIdx)
    {
        PlayerView& v = dsk->GetPlayerView(viewIdx);
        const dskGameInterface::ViewScope ownerScope(viewIdx);
        if constexpr(std::is_same_v<T, iwBuildOrder>)
            return WINDOWMANAGER.show(std::make_unique<T>(v.getViewer()));
        else
            return WINDOWMANAGER.show(std::make_unique<T>(v.getViewer(), dskGameInterface::gcFactoryFor(v)));
    }

    void buildFromView0(const RoadSpot& spot)
    {
        BOOST_TEST_REQUIRE(dsk->CommitRoad(dsk->GetPlayerView(0)));
        pumpUntil([&] { return worldHasRoad(world(), spot.start, spot.route); }, "road from view 0 to be built");
    }
};

/// A second road from the HQ flag whose nodes, apart from the shared start flag, stay away from
/// `other`'s nodes and their neighbours.
RoadSpot findDisjointSpot(const GameWorldViewer& viewer, const RoadSpot& other)
{
    const GameWorldBase& world = viewer.getWorld();
    const std::vector<MapPoint> otherPts = roadPoints(world, other.start, other.route);
    const auto nearOther = [&](const MapPoint pt) {
        return std::any_of(otherPts.begin() + 1, otherPts.end(),
                           [&](const MapPoint o) { return world.calcDistance(pt, o) < 2u; });
    };
    RoadSpot spot;
    spot.start = other.start;
    for(const MapPoint& pt : world.getPointsInRadiusWithCenter(spot.start, 7))
    {
        if(pt == spot.start || world.getNode(pt).obj || world.isFlagAround(pt)
           || world.getBQ(pt, viewer.getPlayerId()) == BuildingQuality::Nothing)
            continue;
        std::vector<Direction> route = findPathForRoad(viewer, spot.start, pt, false, 100);
        const auto runsNearOther = [&]() {
            const std::vector<MapPoint> pts = roadPoints(world, spot.start, route);
            return std::any_of(pts.begin() + 1, pts.end(), nearOther);
        };
        // One combined filter: which test rejects a node depends on the map, and a separate
        // continue that this map never reaches fails the coverage check.
        if(route.size() < 2u || route.size() > 5u || runsNearOther())
            continue;
        spot.end = pt;
        spot.route = std::move(route);
        return spot;
    }
    return {}; // LCOV_EXCL_LINE
}

bool contains(const std::vector<MapPoint>& pts, const MapPoint pt)
{
    return std::find(pts.begin(), pts.end(), pt) != pts.end();
}

/// A free node next to `from` that is not on `avoid`, and the direction to it.
std::pair<MapPoint, Direction> freeNeighbour(const GameWorldViewer& viewer, const MapPoint from,
                                             const std::vector<MapPoint>& avoid)
{
    const GameWorldBase& world = viewer.getWorld();
    for(const Direction dir : helpers::EnumRange<Direction>{})
    {
        const MapPoint pt = world.getNeighbour(from, dir);
        if(!contains(avoid, pt) && !world.getNode(pt).obj && !world.isFlagAround(pt)
           && world.getBQ(pt, viewer.getPlayerId()) != BuildingQuality::Nothing)
            return {pt, dir};
    }
    return {MapPoint::invalid(), Direction::West}; // LCOV_EXCL_LINE
}

/// Waypoints from `spot.start` to a neighbour of `spot.end` whose way touches none of `spot`'s
/// other nodes: continued through `spot.end` it meets that road only at its END flag. The way
/// goes around through a free node first, because the direct one runs along the road.
std::vector<MapPoint> approachEndFlag(const GameWorldViewer& viewer, const RoadSpot& spot)
{
    const GameWorldBase& world = viewer.getWorld();
    const std::vector<MapPoint> roadPts = roadPoints(world, spot.start, spot.route);
    const auto avoids = [&](const MapPoint from, const std::vector<Direction>& way,
                            const std::vector<MapPoint>& avoid) {
        const std::vector<MapPoint> pts = roadPoints(world, from, way);
        return std::none_of(pts.begin() + 1, pts.end(), [&](const MapPoint pt) { return contains(avoid, pt); });
    };
    for(const MapPoint& w : world.getPointsInRadius(spot.start, 7))
    {
        const std::vector<Direction> first = (contains(roadPts, w) || world.getNode(w).obj) ?
                                               std::vector<Direction>{} :
                                               findPathForRoad(viewer, spot.start, w, false, 100);
        // Combined for the same reason as in findDisjointSpot.
        if(first.empty() || !avoids(spot.start, first, roadPts))
            continue;
        std::vector<MapPoint> taken = roadPts;
        for(const MapPoint pt : roadPoints(world, spot.start, first))
            taken.push_back(pt);
        for(const Direction dir : helpers::EnumRange<Direction>{})
        {
            const MapPoint x = world.getNeighbour(spot.end, dir);
            if(contains(taken, x) || world.getNode(x).obj)
                continue;
            const std::vector<Direction> second = findPathForRoad(viewer, w, x, false, 100);
            if(!second.empty() && avoids(w, second, taken))
                return {w, x};
        }
    }
    return {}; // LCOV_EXCL_LINE
}

/// Moves a slider to a different value through the window's own change handler, as input does.
unsigned shiftBar(Window& wnd, ctrlProgress& bar, const unsigned ctrlId)
{
    const unsigned newPos = bar.getPosition() == 0u ? 1u : bar.getPosition() - 1u;
    bar.setPosition(newPos);
    wnd.msgProgressChange(ctrlId, newPos);
    return newPos;
}

ctrlProgress& militaryBar(iwMilitary& w)
{
    // Ids 0 and 1 are Help and Default; the first slider follows.
    return *w.getCtrls<ctrlProgress>().front();
}

/// The distribution window needs the leather addon's pig icon, which the dummy GUI files lack.
void loadPigIcon(const rttr::test::TmpFolder& graphics)
{
    const auto path = graphics / "leather_bobs.lst";
    boost::filesystem::create_directories(path);
    const auto icon = leatheraddon::bobIndex[leatheraddon::BobType::DistributionOfPigsIcon];
    libsiedler2::Archiv sprite;
    auto bitmap = std::make_unique<libsiedler2::ArchivItem_Bitmap_Raw>();
    bitmap->create(libsiedler2::PixelBufferBGRA(1, 1));
    sprite.push(std::move(bitmap));
    BOOST_TEST_REQUIRE(libsiedler2::write(path / (std::to_string(icon) + ".bmp"), sprite) == 0);
    BOOST_TEST_REQUIRE(LOADER.loadFiles({path.string()}));
}

ctrlProgress& distributionBar(iwDistribution& w)
{
    return *w.getCtrl<ctrlTab>(0)->getGroup(0)->getCtrl<ctrlProgress>(0);
}

const std::string& firstTransportTooltip(iwTransport& w)
{
    return w.getCtrl<ctrlOptionGroup>(6)->getCtrl<ctrlImageButton>(0)->getTooltip();
}

} // namespace

BOOST_AUTO_TEST_SUITE(SharedViewsTests)

BOOST_FIXTURE_TEST_CASE(SharedViewsGetDistinctSeatColours, SharedViewsFixture)
{
    setUpSharedViews();
    PlayerView& v0 = dsk->GetPlayerView(0);
    PlayerView& v1 = dsk->GetPlayerView(1);
    BOOST_TEST(dsk->SeatColor(v0) == PLAYER_COLORS[0]);
    BOOST_TEST(dsk->SeatColor(v1) == PLAYER_COLORS[1]);
    BOOST_TEST(dsk->SeatColor(v0) != dsk->SeatColor(v1));

    // The focus ring of a window entered by the second seat carries that seat's colour.
    IngameWindow* wnd;
    {
        const dskGameInterface::ViewScope scope(1);
        wnd = &WINDOWMANAGER.show(std::make_unique<ButtonWnd>());
    }
    BOOST_TEST_REQUIRE(dsk->EnterWindow(v1, wnd));
    BOOST_TEST_REQUIRE(wnd->GetFocusRingColor(v1.GetFocus()).has_value());
    BOOST_TEST(*wnd->GetFocusRingColor(v1.GetFocus()) == PLAYER_COLORS[1]);
    BOOST_TEST(!wnd->GetFocusRingColor(v0.GetFocus()).has_value());
    wnd->close();
    WINDOWMANAGER.draw();
    tearDownDesktop();
}

BOOST_FIXTURE_TEST_CASE(DistinctPlayersKeepTheirPlayerColour, PadGameFixture)
{
    setUpTwoLocalPlayers();
    for(unsigned i = 0; i < 2u; ++i)
        BOOST_TEST(dsk->SeatColor(dsk->GetPlayerView(i)) == world().getPlayer(i).color);
    tearDownDesktop();
}

BOOST_FIXTURE_TEST_CASE(RoadFromOneViewStopsTheOtherViewsCrossingPreview, SharedViewsFixture)
{
    setUpSharedViews();
    const RoadSpot spot = findRoadSpotFromHQ(dsk->GetPlayerView(0).getViewer(), 2, 4);
    BOOST_TEST_REQUIRE(spot.isValid());
    PlayerView& v1 = dsk->GetPlayerView(1);
    const auto beyond = freeNeighbour(v1.getViewer(), spot.end, roadPoints(world(), spot.start, spot.route));
    BOOST_TEST_REQUIRE(beyond.first.isValid());
    // Neither viewer sees the other's preview, so both can plan through the same nodes. The
    // second one runs on past the first one's end, so part of it is preview only.
    preview(0, spot);
    preview(1, spot);
    extend(1, beyond.first);
    BOOST_TEST_REQUIRE(viewerDrawsRoad(v1.getViewer(), spot.end, {beyond.second}));

    buildFromView0(spot);

    BOOST_TEST((v1.getRoad().mode == RoadBuildMode::Disabled));
    BOOST_TEST(v1.getRoad().route.empty());
    // The edge that was only ever a preview is gone; the rest is the real road, in both viewers.
    BOOST_TEST(!viewerDrawsAnyOf(v1.getViewer(), spot.end, {beyond.second}));
    BOOST_TEST(viewerDrawsRoad(v1.getViewer(), spot.start, spot.route));
    BOOST_TEST(viewerDrawsRoad(dsk->GetPlayerView(0).getViewer(), spot.start, spot.route));
    BOOST_TEST(ci().numErrors == 0u);
    BOOST_TEST(ci().numAsync == 0u);
    tearDownDesktop();
}

BOOST_FIXTURE_TEST_CASE(NewEndFlagInsideAnotherPreviewStopsIt, SharedViewsFixture)
{
    setUpSharedViews();
    const RoadSpot spot = findRoadSpotFromHQ(dsk->GetPlayerView(0).getViewer(), 2, 4);
    BOOST_TEST_REQUIRE(spot.isValid());
    PlayerView& v1 = dsk->GetPlayerView(1);
    // The second view reaches the first view's end node another way and runs on through it:
    // after the build that node is a flag in the middle of its preview.
    const std::vector<MapPoint> waypoints = approachEndFlag(v1.getViewer(), spot);
    BOOST_TEST_REQUIRE(waypoints.size() == 2u);
    preview(0, spot);
    dsk->StartRoadBuilding(v1, spot.start, false);
    for(const MapPoint pt : waypoints)
        extend(1, pt);
    extend(1, spot.end);
    std::vector<MapPoint> taken = roadPoints(world(), spot.start, spot.route);
    for(const MapPoint pt : roadPoints(world(), spot.start, v1.getRoad().route))
        taken.push_back(pt);
    const auto beyond = freeNeighbour(v1.getViewer(), spot.end, taken);
    BOOST_TEST_REQUIRE(beyond.first.isValid());
    extend(1, beyond.first);
    const std::vector<Direction> previewRoute = v1.getRoad().route;
    const std::vector<MapPoint> previewPts = roadPoints(world(), spot.start, previewRoute);
    // Precondition of this case: only the end node is shared, not the road between the flags.
    const std::vector<MapPoint> roadPts = roadPoints(world(), spot.start, spot.route);
    for(unsigned i = 1; i + 1u < roadPts.size(); ++i)
        BOOST_TEST_REQUIRE(!contains(previewPts, roadPts[i]));
    BOOST_TEST_REQUIRE(contains(previewPts, spot.end));
    BOOST_TEST_REQUIRE(previewPts.back() != spot.end);

    buildFromView0(spot);

    BOOST_TEST((v1.getRoad().mode == RoadBuildMode::Disabled));
    BOOST_TEST(!viewerDrawsAnyOf(v1.getViewer(), spot.start, previewRoute));
    BOOST_TEST(ci().numErrors == 0u);
    BOOST_TEST(ci().numAsync == 0u);
    tearDownDesktop();
}

BOOST_FIXTURE_TEST_CASE(RoadFromOneViewKeepsTheOtherViewsSeparatePreview, SharedViewsFixture)
{
    setUpSharedViews();
    const RoadSpot spot = findRoadSpotFromHQ(dsk->GetPlayerView(0).getViewer(), 2, 4);
    BOOST_TEST_REQUIRE(spot.isValid());
    const RoadSpot other = findDisjointSpot(dsk->GetPlayerView(1).getViewer(), spot);
    BOOST_TEST_REQUIRE(other.isValid());
    preview(0, spot);
    preview(1, other);

    buildFromView0(spot);

    PlayerView& v1 = dsk->GetPlayerView(1);
    BOOST_TEST_REQUIRE((v1.getRoad().mode == RoadBuildMode::Normal));
    BOOST_TEST((v1.getRoad().route == other.route), boost::test_tools::per_element());
    BOOST_TEST(viewerDrawsRoad(v1.getViewer(), other.start, other.route));

    // ... and that preview can still be built.
    BOOST_TEST_REQUIRE(dsk->CommitRoad(v1));
    pumpUntil([&] { return worldHasRoad(world(), other.start, other.route); }, "road from view 1 to be built");
    BOOST_TEST(ci().numErrors == 0u);
    BOOST_TEST(ci().numAsync == 0u);
    tearDownDesktop();
}

/// Step 4: every economy window kind, open in both views on the shared player. A change sent from
/// view 0 shows up in view 1's window without reopening it.
BOOST_FIXTURE_TEST_CASE(EconomyWindowsFollowTheOtherSharedViewsTransmission, SharedViewsFixture)
{
    setUpSharedViews();
    // Ware icons (transport), building pictures (build order) and the pig icon (distribution) are
    // not part of the dummy GUI files.
    LOADER.loadDummyMapFiles();
    LOADER.LoadDummyBuildingFiles();
    const rttr::test::TmpFolder graphics;
    loadPigIcon(graphics);

    auto& mil0 = openFor<iwMilitary>(0);
    auto& mil1 = openFor<iwMilitary>(1);
    auto& dist0 = openFor<iwDistribution>(0);
    auto& dist1 = openFor<iwDistribution>(1);
    auto& tools0 = openFor<iwTools>(0);
    auto& tools1 = openFor<iwTools>(1);
    auto& trans0 = openFor<iwTransport>(0);
    auto& trans1 = openFor<iwTransport>(1);
    auto& order0 = openFor<iwBuildOrder>(0);
    auto& order1 = openFor<iwBuildOrder>(1);
    const std::vector<IngameWindow*> shownIn0{&mil0, &dist0, &tools0, &trans0, &order0};
    const std::vector<IngameWindow*> shownIn1{&mil1, &dist1, &tools1, &trans1, &order1};

    const unsigned milPos = shiftBar(mil0, militaryBar(mil0), militaryBar(mil0).getID());
    // Distribution sliders sit in tab groups and report through the group handler.
    auto& distBar0 = distributionBar(dist0);
    const unsigned distPos = distBar0.getPosition() == 0u ? 1u : distBar0.getPosition() - 1u;
    distBar0.setPosition(distPos);
    static_cast<Window&>(dist0).msgGroupProgressChange(0, 0, distPos);
    BOOST_TEST_REQUIRE(unsigned(distributionBar(dist1).getPosition()) != distPos);
    auto& toolBar0 = *tools0.getCtrl<ctrlProgress>(0);
    const unsigned toolPos = shiftBar(tools0, toolBar0, 0);
    // Transport: move the second good to the top.
    trans0.getCtrl<ctrlOptionGroup>(6)->setSelection(1);
    const std::string topGood = trans0.getCtrl<ctrlOptionGroup>(6)->getCtrl<ctrlImageButton>(1)->getTooltip();
    static_cast<Window&>(trans0).msgButtonClick(3);
    BOOST_TEST_REQUIRE(firstTransportTooltip(trans0) == topGood);
    // Build order: move the second building up.
    order0.getCtrl<ctrlList>(0)->setSelection(1u);
    const std::string topBuilding = order0.getCtrl<ctrlList>(0)->getItemText(1);
    static_cast<Window&>(order0).msgButtonClick(2);
    BOOST_TEST_REQUIRE(order0.getCtrl<ctrlList>(0)->getItemText(0) == topBuilding);

    // Before transmission view 1 still shows the old values: the refresh follows the transmission,
    // not the slider.
    BOOST_TEST_REQUIRE(unsigned(militaryBar(mil1).getPosition()) != milPos);
    BOOST_TEST_REQUIRE(firstTransportTooltip(trans1) != topGood);
    BOOST_TEST_REQUIRE(order1.getCtrl<ctrlList>(0)->getItemText(0) != topBuilding);

    for(IngameWindow* w : shownIn0)
        PadGameFixture::fireTransmitTimer(*w);

    BOOST_TEST(unsigned(militaryBar(mil1).getPosition()) == milPos);
    BOOST_TEST(unsigned(distributionBar(dist1).getPosition()) == distPos);
    BOOST_TEST(unsigned(tools1.getCtrl<ctrlProgress>(0)->getPosition()) == toolPos);
    BOOST_TEST(firstTransportTooltip(trans1) == topGood);
    BOOST_TEST(order1.getCtrl<ctrlList>(0)->getItemText(0) == topBuilding);

    // The transmission itself reached the game for player 0 (checked for military; the commands
    // are the unchanged single-view ones).
    pumpUntilGF(GAMECLIENT.getGFNumber() + 40);
    BOOST_TEST(unsigned(world().getPlayer(0).getMilitarySetting(0)) == milPos);
    BOOST_TEST(ci().numAsync == 0u);

    for(IngameWindow* w : shownIn0)
        WINDOWMANAGER.closeNow(w);
    for(IngameWindow* w : shownIn1)
        WINDOWMANAGER.closeNow(w);
    tearDownDesktop();
}

/// A window with its own unsent change is not overwritten by the other view: that change is sent
/// later and then wins in both windows.
BOOST_FIXTURE_TEST_CASE(APendingSharedEditIsKeptAndWinsWhenSent, SharedViewsFixture)
{
    setUpSharedViews();

    auto& mil0 = openFor<iwMilitary>(0);
    auto& mil1 = openFor<iwMilitary>(1);
    auto& bar0 = militaryBar(mil0);
    auto& bar1 = militaryBar(mil1);

    const unsigned pos0 = shiftBar(mil0, bar0, bar0.getID());
    const unsigned pos1 = pos0 == 0u ? 2u : pos0 - 1u;
    bar1.setPosition(pos1);
    static_cast<Window&>(mil1).msgProgressChange(bar1.getID(), pos1);
    BOOST_TEST_REQUIRE(unsigned(bar1.getPosition()) == pos1);

    PadGameFixture::fireTransmitTimer(mil0);
    BOOST_TEST(unsigned(bar1.getPosition()) == pos1);

    PadGameFixture::fireTransmitTimer(mil1);
    BOOST_TEST(unsigned(bar0.getPosition()) == pos1);
    BOOST_TEST(unsigned(GAMECLIENT.GetVisualSettings(0).military_settings[0]) == pos1);

    // Closing a window with an unsent change sends it, and the other view follows that too.
    const unsigned closePos = shiftBar(mil0, bar0, bar0.getID());
    BOOST_TEST_REQUIRE(closePos != pos1);
    mil0.close();
    BOOST_TEST_REQUIRE(mil0.shouldBeClosed());
    BOOST_TEST(unsigned(bar1.getPosition()) == closePos);

    WINDOWMANAGER.closeNow(&mil0);
    WINDOWMANAGER.closeNow(&mil1);
    tearDownDesktop();
}

/// Two local players with their OWN tribes: one player's transmission leaves the other's window alone.
BOOST_FIXTURE_TEST_CASE(DistinctPlayersWindowsDoNotFollowEachOther, SharedViewsFixture)
{
    setUpTwoLocalPlayers();
    BOOST_TEST_REQUIRE(dsk->GetPlayerView(0).getPlayerId() != dsk->GetPlayerView(1).getPlayerId());

    auto& mil0 = openFor<iwMilitary>(0);
    auto& mil1 = openFor<iwMilitary>(1);
    const unsigned before1 = militaryBar(mil1).getPosition();
    const unsigned pos0 = shiftBar(mil0, militaryBar(mil0), militaryBar(mil0).getID());
    BOOST_TEST_REQUIRE(pos0 != before1);

    PadGameFixture::fireTransmitTimer(mil0);
    BOOST_TEST(unsigned(militaryBar(mil1).getPosition()) == before1);

    WINDOWMANAGER.closeNow(&mil0);
    WINDOWMANAGER.closeNow(&mil1);
    tearDownDesktop();
}

BOOST_AUTO_TEST_SUITE_END()
