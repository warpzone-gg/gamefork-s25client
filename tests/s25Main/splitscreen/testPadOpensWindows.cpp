// Copyright (C) 2005 - 2026 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "PadFixture.h"
#include "PointOutput.h"
#include "RttrForeachPt.h"
#include "WindowManager.h"
#include "buildings/nobMilitary.h"
#include "desktops/PlayerView.h"
#include "desktops/dskGameInterface.h"
#include "factories/BuildingFactory.h"
#include "ingameWindows/IngameWindow.h"
#include "input/FocusPath.h"
#include "world/GameWorld.h"
#include "world/GameWorldViewer.h"
#include "world/MapBase.h"
#include "gameTypes/BuildingQuality.h"
#include "gameTypes/BuildingType.h"
#include "gameTypes/Nation.h"
#include "gameData/const_gui_ids.h"
#include <boost/test/unit_test.hpp>
#include <memory>

using rttr::test::PadViewFixture;

namespace {

/// Ein Punkt im Gebiet DIESES Spielers, auf dem ein Militaergebaeude Platz hat.
///
/// Bewusst ueber getBQ(pt, player) gesucht und nicht geraten: dieselbe Pruefung, die auch das
/// Spiel anstellt, bevor dort gebaut werden darf.
MapPoint findOwnBuildingSpot(const GameWorld& world, const GameWorldViewer& viewer)
{
    RTTR_FOREACH_PT(MapPoint, world.getSize())
    {
        if(!viewer.isOwner(pt))
            continue;
        if(world.getBQ(pt, static_cast<unsigned char>(viewer.getPlayerId())) < BuildingQuality::Hut)
            continue;
        if(world.getNO(pt)->getType() != NodalObjectType::Nothing)
            continue; // LCOV_EXCL_LINE
        return pt;
    }
    return MapPoint::invalid(); // LCOV_EXCL_LINE
}

/// Setzt ein Militaergebaeude fuer diesen Spieler und liefert seinen Punkt.
MapPoint placeBarracksFor(GameWorld& world, const GameWorldViewer& viewer)
{
    const MapPoint pt = findOwnBuildingSpot(world, viewer);
    BOOST_TEST_REQUIRE(pt.isValid());
    BOOST_TEST_REQUIRE(BuildingFactory::createBuilding(world, BuildingType::Barracks, pt,
                                                       static_cast<unsigned char>(viewer.getPlayerId()), Nation::Romans)
                       != static_cast<noBuilding*>(nullptr));
    return pt;
}

unsigned buildingWndId(const MapPoint pt)
{
    return CGI_BUILDING + MapBase::createGUIID(pt);
}

} // namespace

BOOST_AUTO_TEST_SUITE(PadOpensWindowsTests)

/// DER fehlende Weg: ein Padspieler oeffnet das Fenster SEINES Gebaeudes.
///
/// Bis hierher konnte ein Padspieler ueberhaupt kein Fenster oeffnen - A setzte eine Flagge, Y
/// betrat ein vorhandenes. Der Fensterbesitz war damit gebaut, aber im Spiel nicht erreichbar:
/// jedes Fenster einer laufenden Partie trug Besitzer 0 oder SHARED_WINDOW_OWNER.
///
/// Gemessen wird ausdruecklich am PRODUKTIVEN Weg: der Test legt KEINE eigene Besitzklammer an.
/// Der Besitzer kann hier nur aus dskGameInterface::OnPadButton stammen.
BOOST_FIXTURE_TEST_CASE(APadPlayerOpensTheWindowOfHisOwnBuildingAndOwnsIt, PadViewFixture<2>)
{
    const MapPoint bldPt = placeBarracksFor(worldFixture.world, view(1).getViewer());
    const unsigned wndId = buildingWndId(bldPt);
    BOOST_TEST_REQUIRE(WINDOWMANAGER.findNonModalWindow(wndId, 1) == static_cast<IngameWindow*>(nullptr));

    // Pad 10 nimmt Ansicht 0, Pad 11 danach Ansicht 1 (Reihenfolge der Benutzung).
    pads.pickUp(10);
    step(16);
    aimPadAt(11, 1, bldPt);
    BOOST_TEST_REQUIRE(view(1).HasPadCursor());
    BOOST_TEST_REQUIRE((gwv(1).getSelectedPt() == bldPt));

    pads.tap(11, PadButton::A);
    step(16);

    IngameWindow* wnd = WINDOWMANAGER.findNonModalWindow(wndId, 1);
    BOOST_TEST_REQUIRE(wnd != static_cast<IngameWindow*>(nullptr));
    BOOST_TEST(wnd->getOwner() == 1u);
    // ... und ausdruecklich NICHT der Hauptansicht.
    BOOST_TEST(WINDOWMANAGER.findNonModalWindow(wndId, 0) == static_cast<IngameWindow*>(nullptr));

    // Solange die Welt noch lebt aufraeumen - die Fenster ueberleben sonst den WorldFixture.
    wnd->close();
    WINDOWMANAGER.draw();
}

/// Die Gegenprobe, ohne die die Aussage oben nichts wert waere: A wirkt auf den Knoten unter
/// SEINEM Zeiger. Zeigt Ansicht 1 auf das Gebaeude von Spieler 0, entsteht kein Fenster - dort
/// ist er nicht Eigentuemer.
BOOST_FIXTURE_TEST_CASE(APadPlayerDoesNotOpenTheWindowOfSomebodyElsesBuilding, PadViewFixture<2>)
{
    const MapPoint foreignPt = placeBarracksFor(worldFixture.world, view(0).getViewer());
    const unsigned wndId = buildingWndId(foreignPt);

    pads.pickUp(10);
    step(16);
    aimPadAt(11, 1, foreignPt);
    BOOST_TEST_REQUIRE((gwv(1).getSelectedPt() == foreignPt));

    pads.tap(11, PadButton::A);
    step(16);

    BOOST_TEST(WINDOWMANAGER.findNonModalWindow(wndId, 1) == static_cast<IngameWindow*>(nullptr));
    BOOST_TEST(WINDOWMANAGER.getTopMostWindow() == static_cast<IngameWindow*>(nullptr));
}

/// Die Y-VERSCHLECHTERUNG: EnterTopMostWindow filtert seit dem Fensterbesitz auf die eigene
/// Ansicht. Solange Ansicht 1 gar kein Fenster besitzen KONNTE, betrat Spieler 1 mit Y nur noch
/// besitzerlose Fenster - Y war fuer ihn faktisch wirkungslos.
///
/// Der Nachweis muss deshalb ueber den produktiven Weg laufen: Spieler 1 oeffnet sein Fenster
/// selbst (A) und betritt es dann (Y). Ein Test, der sein Fenster selbst mit einer Klammer
/// erzeugt, misst genau die Luecke NICHT.
BOOST_FIXTURE_TEST_CASE(YEntersTheWindowThePadPlayerJustOpenedHimself, PadViewFixture<2>)
{
    const MapPoint myPt = placeBarracksFor(worldFixture.world, view(1).getViewer());
    const MapPoint foreignPt = placeBarracksFor(worldFixture.world, view(0).getViewer());
    BOOST_TEST_REQUIRE((myPt != foreignPt));

    aimPadAt(10, 0, foreignPt);
    aimPadAt(11, 1, myPt);

    // Spieler 0 oeffnet zuerst SEIN Fenster - es liegt danach oben.
    pads.tap(10, PadButton::A);
    step(16);
    IngameWindow* wnd0 = WINDOWMANAGER.findNonModalWindow(buildingWndId(foreignPt), 0);
    BOOST_TEST_REQUIRE(wnd0 != static_cast<IngameWindow*>(nullptr));

    // Dann Spieler 1 seines.
    pads.tap(11, PadButton::A);
    step(16);
    IngameWindow* wnd1 = WINDOWMANAGER.findNonModalWindow(buildingWndId(myPt), 1);
    BOOST_TEST_REQUIRE(wnd1 != static_cast<IngameWindow*>(nullptr));

    // Y bringt Spieler 1 in SEIN Fenster.
    pads.tap(11, PadButton::Y);
    step(16);
    BOOST_TEST_REQUIRE(view(1).GetFocus().isActive());
    BOOST_TEST(view(1).GetFocus().GetRoot() == static_cast<Window*>(wnd1));

    // Und Spieler 0 in seines - keiner landet im Fenster des anderen.
    pads.tap(10, PadButton::Y);
    step(16);
    BOOST_TEST_REQUIRE(view(0).GetFocus().isActive());
    BOOST_TEST(view(0).GetFocus().GetRoot() == static_cast<Window*>(wnd0));

    wnd0->close();
    wnd1->close();
    WINDOWMANAGER.draw();
}

/// Zweimal A auf dasselbe Gebaeude darf kein zweites Fenster erzeugen - genau wie der zweite
/// Mausklick des Mausspielers das vorhandene nur nach vorn holt.
BOOST_FIXTURE_TEST_CASE(PressingOpenTwiceKeepsExactlyOneWindow, PadViewFixture<2>)
{
    const MapPoint bldPt = placeBarracksFor(worldFixture.world, view(1).getViewer());
    const unsigned wndId = buildingWndId(bldPt);

    pads.pickUp(10);
    step(16);
    aimPadAt(11, 1, bldPt);

    pads.tap(11, PadButton::A);
    step(16);
    IngameWindow* first = WINDOWMANAGER.findNonModalWindow(wndId, 1);
    BOOST_TEST_REQUIRE(first != static_cast<IngameWindow*>(nullptr));

    pads.tap(11, PadButton::A);
    step(16);
    BOOST_TEST(WINDOWMANAGER.findNonModalWindow(wndId, 1) == first);
    BOOST_TEST(!first->shouldBeClosed());

    first->close();
    WINDOWMANAGER.draw();
}

BOOST_AUTO_TEST_SUITE_END()
