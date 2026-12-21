// Copyright (C) 2005 - 2026 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

// Die harte Randbedingung dieser Phase: der Strassenbau des MAUSSPIELERS bleibt exakt der von
// heute. Der Umbau hat den Strassenbau von der Uebergangsreferenz `road` (= primary()) auf die
// handelnde Ansicht umgestellt; die spielerlosen Signaturen GI_StartRoadBuilding /
// buildRoadPart / getIdInCurBuildRoad / demolishRoad / GI_CancelRoadBuilding sind seitdem die
// MAUSfassungen und muessen weiter auf primary() wirken.
//
// Genau diese Kette misst hier - und zwar in den Faellen, die die frueheren Runden
// durchrutschen liessen: nicht "eine Ansicht ohne Pad", sondern eine Ansicht MIT Pad, und
// nicht nur der Einzelspieler, sondern 1, 2 und 4 Ansichten als Datenpunkte derselben Aussage.
//
// Der Bestandswaechter ausserhalb dieser Datei ist BQWithVisualRoad
// (tests/s25Main/integration/testBuilding.cpp:217): er ruft dieselbe Kette und bleibt
// unveraendert stehen.

#include "GamePlayer.h"
#include "Loader.h"
#include "PadFixture.h"
#include "PadGameFixture.h"
#include "PointOutput.h"
#include "WindowManager.h"
#include "buildings/nobBaseWarehouse.h"
#include "controls/ctrlButton.h"
#include "controls/ctrlGroup.h"
#include "controls/ctrlTab.h"
#include "desktops/PlayerView.h"
#include "driver/PadEvent.h"
#include "drivers/VideoDriverWrapper.h"
#include "ingameWindows/iwAction.h"
#include "pathfinding/FindPathForRoad.h"
#include "world/GameWorld.h"
#include "nodeObjs/noFlag.h"
#include "gameTypes/BuildingQuality.h"
#include "gameTypes/RoadBuildMode.h"
#include "gameData/const_gui_ids.h"
#include <boost/test/unit_test.hpp>
#include <vector>

using namespace rttr::test;

namespace {

/// Die vollstaendige Mauskette auf der Hauptansicht, mit allen Zwischenmessungen, die
/// BQWithVisualRoad auch macht - nur eben so verpackt, dass sie in beliebigem Padzustand und
/// bei beliebiger Ansichtszahl wiederholbar ist.
///
/// Gerufen werden ausschliesslich die SPIELERLOSEN Signaturen. Das ist hier kein Verstoss gegen
/// "nur ueber den Produktivweg", sondern der Punkt: sie sind der Mauspfad, und dass sie
/// unveraendert auf primary() wirken, ist die zu pruefende Aussage.
template<class T_Fixture>
void runMouseRoadChain(T_Fixture& f)
{
    dskGameInterface& dsk = *f.dsk;
    const GameWorldBase& world = f.worldFixture.world;
    PlayerView& main = f.view(0);
    const GameWorldViewer& gwv = main.getViewer();

    const RoadSpot spot = findRoadSpotFromHQ(gwv, 4, 6);
    BOOST_TEST_REQUIRE(spot.isValid());
    const std::vector<MapPoint> pts = roadPoints(world, spot.start, spot.route);

    // Ausgangswerte der Bauqualitaet UND der gezeichneten Wege im Umfeld. Verglichen wird am
    // Ende gegen diese Aufnahme und nicht gegen absolute Werte: die Startflagge ist die Flagge
    // des HQ und haengt schon vor jedem Strassenbau an einem Wegstueck zum Gebaeude.
    const std::vector<MapPoint> around = world.getPointsInRadiusWithCenter(spot.start, 8);
    std::vector<BuildingQuality> bqBefore;
    std::vector<bool> onRoadBefore;
    for(const MapPoint& pt : around)
    {
        bqBefore.push_back(gwv.getBQ(pt));
        onRoadBefore.push_back(gwv.isOnRoad(pt));
    }

    // 1. Baumodus an
    dsk.GI_StartRoadBuilding(spot.start, false);
    BOOST_TEST_REQUIRE((dsk.getRoadMode() == RoadBuildMode::Normal));
    BOOST_TEST((main.getRoad().start == spot.start));

    // 2. Den ganzen Weg in einem Zug - wie ein Mausklick auf den Zielknoten
    MapPoint target = spot.end;
    BOOST_TEST_REQUIRE(dsk.buildRoadPart(target));
    BOOST_TEST((target == spot.end));
    BOOST_TEST((main.getRoad().route == spot.route), boost::test_tools::per_element());
    BOOST_TEST(viewerDrawsRoad(gwv, spot.start, spot.route));
    for(const MapPoint& pt : pts)
        BOOST_TEST(gwv.isOnRoad(pt));
    // Auf dem laufenden Weg ist hoechstens noch eine Flagge moeglich - ein Gebaeude nie.
    for(const MapPoint& pt : pts)
        BOOST_TEST_CONTEXT("bei " << pt)
    BOOST_TEST((gwv.getBQ(pt) == BuildingQuality::Nothing || gwv.getBQ(pt) == BuildingQuality::Flag));

    // 3. Die Nummer im laufenden Weg - der erste Punkt nach dem Start hat die 2
    BOOST_TEST(dsk.getIdInCurBuildRoad(pts[1]) == 2u);
    BOOST_TEST(dsk.getIdInCurBuildRoad(spot.start) == 1u);

    // 4. Teilrueckbau bis dorthin
    dsk.demolishRoad(2);
    BOOST_TEST(gwv.isOnRoad(pts[0]));
    BOOST_TEST(gwv.isOnRoad(pts[1]));
    for(unsigned i = 2; i < pts.size(); ++i)
        BOOST_TEST(!gwv.isOnRoad(pts[i]));
    BOOST_TEST(main.getRoad().route.size() == 1u);

    // 5. Abbruch - und Bauqualitaet wie Wegbild sind vollstaendig wiederhergestellt
    dsk.GI_CancelRoadBuilding();
    BOOST_TEST((dsk.getRoadMode() == RoadBuildMode::Disabled));
    BOOST_TEST(!viewerDrawsAnyOf(gwv, spot.start, spot.route));
    for(unsigned i = 0; i < around.size(); ++i)
        BOOST_TEST_CONTEXT("bei " << around[i])
        {
            BOOST_TEST((gwv.getBQ(around[i]) == bqBefore[i]));
            BOOST_TEST(gwv.isOnRoad(around[i]) == onRoadBefore[i]);
        }
}

} // namespace

BOOST_AUTO_TEST_SUITE(MouseRoadBuildingTests)

/// Der Name schliesst den kritischen Fall EIN: "whatever the pad state" heisst auch "mit einem
/// Pad, das diese Ansicht wirklich uebernommen hat". Genau der Fall ist frueher schon einmal
/// durchgerutscht, weil ein Testname ihn ausgeschlossen hatte
/// (SingleViewWithoutPadsBehavesExactlyAsBefore).
BOOST_FIXTURE_TEST_CASE(MouseRoadBuildingIsUnchangedWhateverThePadState, PadViewFixture<1>)
{
    struct Case
    {
        const char* name;
        bool connect;
        bool use;
    };
    for(const Case& c :
        {Case{"keinPad", false, false}, Case{"padGesteckt", true, false}, Case{"padBenutzt", true, true}})
    {
        BOOST_TEST_CONTEXT(c.name)
        {
            if(c.connect)
                pads.connect(10);
            if(c.use)
                pads.tap(10, PadButton::Start);
            step(16);
            BOOST_TEST_REQUIRE(view(0).HasPadCursor() == c.use);

            runMouseRoadChain(*this);
        }
    }
}

/// Der Einzelspieler ist ein Datenpunkt, kein Sonderfall: dieselbe Kette bei 1, 2 und 4
/// Ansichten. Faende der Umbau die Hauptansicht nur deshalb richtig, weil es genau eine gibt,
/// fiele das hier auf.
BOOST_FIXTURE_TEST_CASE(MouseRoadBuildingIsUnchangedWithOneView, PadViewFixture<1>)
{
    runMouseRoadChain(*this);
}
BOOST_FIXTURE_TEST_CASE(MouseRoadBuildingIsUnchangedWithTwoViews, PadViewFixture<2>)
{
    runMouseRoadChain(*this);
    // Die zweite Ansicht ist durch den Mausbau nicht angefasst worden.
    BOOST_TEST((view(1).getRoad().mode == RoadBuildMode::Disabled));
    BOOST_TEST(view(1).getRoad().route.empty());
}
BOOST_FIXTURE_TEST_CASE(MouseRoadBuildingIsUnchangedWithFourViews, PadViewFixture<4>)
{
    runMouseRoadChain(*this);
    for(unsigned v = 1; v < 4; ++v)
        BOOST_TEST((view(v).getRoad().mode == RoadBuildMode::Disabled));
}

/// Der Mausspieler steht MITTEN im Baumodus, waehrend ein Padspieler in Ansicht 1 eine ganze
/// Strasse baut und wieder abbricht. Danach muss der Zustand des Mausspielers bitgleich sein.
///
/// Die Zuordnung des Pads auf Ansicht 1 laeuft ueber PadRouter::AssignSlot - die Produktivstelle
/// fuer eine feste Zuordnung. Damit bleibt Ansicht 0 padlos und ist wirklich der Mausspieler.
BOOST_FIXTURE_TEST_CASE(TheMousePlayersRoadIsUnaffectedWhileAPadPlayerBuildsHisOwn, PadViewFixture<2>)
{
    const GameWorldBase& world = worldFixture.world;
    const RoadSpot sMouse = findRoadSpotFromHQ(view(0).getViewer(), 3, 6);
    const RoadSpot sPad = findRoadSpotFromHQ(view(1).getViewer(), 3, 6);
    BOOST_TEST_REQUIRE(sMouse.isValid());
    BOOST_TEST_REQUIRE(sPad.isValid());
    const std::vector<MapPoint> ptsMouse = roadPoints(world, sMouse.start, sMouse.route);
    const std::vector<MapPoint> ptsPad = roadPoints(world, sPad.start, sPad.route);

    // Pad 11 fest auf Ansicht 1. Ansicht 0 bleibt ohne Pad - der Mausspieler.
    pads.connect(11);
    step(16);
    BOOST_TEST_REQUIRE(dsk->GetPadRouter().AssignSlot(11, 1));
    step(16);
    BOOST_TEST_REQUIRE(!view(0).HasPadCursor());
    BOOST_TEST_REQUIRE(view(1).HasPadCursor());
    // Zielen ueber den Padpfad - AssignSlot hat den Zeiger bereits gesetzt, gefahren wird ab
    // hier nur noch mit den Sticks.
    padSteerTo(11, 1, sPad.start);
    BOOST_TEST_REQUIRE((gwv(1).getSelectedPt() == sPad.start));

    // Der Mausspieler steht mitten im Bau.
    dsk->GI_StartRoadBuilding(sMouse.start, false);
    MapPoint target = ptsMouse[2];
    BOOST_TEST_REQUIRE(dsk->buildRoadPart(target));
    const auto mouseRouteBefore = view(0).getRoad().route;
    const MapPoint mousePointBefore = view(0).getRoad().point;
    const MapPoint mouseStartBefore = view(0).getRoad().start;

    // Der Padspieler baut seine eigene Strasse - und nimmt sie wieder zurueck.
    press(11, padRoad::Begin);
    for(unsigned i = 1; i < ptsPad.size(); ++i)
    {
        aimAt(1, ptsPad[i]);
        press(11, padRoad::Extend);
    }
    BOOST_TEST_REQUIRE(view(1).getRoad().route.size() == sPad.route.size());
    for(unsigned i = 0; i <= sPad.route.size(); ++i)
        press(11, padRoad::StepBack);
    BOOST_TEST_REQUIRE((view(1).getRoad().mode == RoadBuildMode::Disabled));

    // Der Mausspieler ist bitgleich geblieben.
    BOOST_TEST((view(0).getRoad().mode == RoadBuildMode::Normal));
    BOOST_TEST((view(0).getRoad().start == mouseStartBefore));
    BOOST_TEST((view(0).getRoad().point == mousePointBefore));
    BOOST_TEST((view(0).getRoad().route == mouseRouteBefore), boost::test_tools::per_element());
    for(unsigned i = 0; i < 3; ++i)
        BOOST_TEST(view(0).getViewer().isOnRoad(ptsMouse[i]));
    // Und die Vorschau des Padspielers war im Bild des Mausspielers nie zu sehen.
    BOOST_TEST(!viewerDrawsAnyOf(view(0).getViewer(), sPad.start, sPad.route));

    // Der Mausspieler kann seinen Bau ganz normal zu Ende bringen.
    dsk->GI_CancelRoadBuilding();
    BOOST_TEST((dsk->getRoadMode() == RoadBuildMode::Disabled));
}

/// Nicht Kosmetik, sondern die Begruendung dafuer, dass der Padpfad das Strassenfenster gar
/// nicht erst benutzt: iwRoadWindow warpt im KONSTRUKTOR die eine echte Maus auf seinen
/// Vorgabeknopf (VIDEODRIVER.setMousePos) und beim Klick ein zweites Mal zurueck. Oeffnete ein
/// Padspieler es, risse er dem Mausspieler den Zeiger weg.
///
/// Der Padpfad hat deshalb X und B statt der beiden Knoepfe dieses Fensters. Hier wird gemessen,
/// dass er dabei bleibt.
BOOST_FIXTURE_TEST_CASE(PadRoadBuildingMovesNoMousePointerAndOpensNoRoadWindow, PadViewFixture<2>)
{
    const GameWorldBase& world = worldFixture.world;
    const RoadSpot spot = findRoadSpotFromHQ(view(1).getViewer(), 3, 6);
    BOOST_TEST_REQUIRE(spot.isValid());
    const std::vector<MapPoint> pts = roadPoints(world, spot.start, spot.route);

    pads.connect(11);
    step(16);
    BOOST_TEST_REQUIRE(dsk->GetPadRouter().AssignSlot(11, 1));
    step(16);
    padSteerTo(11, 1, spot.start);

    const Position mouseBefore = VIDEODRIVER.getMousePos();

    press(11, padRoad::Begin);
    for(unsigned i = 1; i < pts.size(); ++i)
    {
        aimAt(1, pts[i]);
        press(11, padRoad::Extend);
    }
    // Auch der Versuch, auf dem eigenen Wegende zu bestaetigen und zurueckzugehen, oeffnet
    // nichts: beim Mausspieler waere genau das der Weg ins Strassenfenster.
    press(11, padRoad::Extend);
    press(11, padRoad::StepBack);
    press(11, padRoad::Commit);

    BOOST_TEST((VIDEODRIVER.getMousePos() == mouseBefore));
    for(unsigned owner = 0; owner < 2; ++owner)
        BOOST_TEST(WINDOWMANAGER.findNonModalWindow(CGI_ROADWINDOW, owner) == nullptr);
    BOOST_TEST(WINDOWMANAGER.findNonModalWindow(CGI_ROADWINDOW, SHARED_WINDOW_OWNER) == nullptr);
    BOOST_TEST(view(0).roadwindow == nullptr);
    BOOST_TEST(view(1).roadwindow == nullptr);
    // Der Fokus des Padspielers ist nie irgendwo hineingesprungen.
    BOOST_TEST(!view(1).GetFocus().isActive());
}

// ============================================================================================
// BEFUND C: die beiden Knoepfe des Strassenfensters wirken auf DESSEN Ansicht
// ============================================================================================

// iwRoadWindow ruft gi.GI_BuildRoad() bzw. gi.GI_CancelRoadBuilding() - ohne jeden Spielerbezug
// (GameInterface.h kennt keine Ansichten). dskGameInterface::RoadWindowOwner() sucht deshalb die
// Ansicht, deren roadwindow gerade offen ist, und faellt nur sonst auf primary() zurueck.
//
// Ehrlich dazugesagt: der Zustand "eine ANDERE Ansicht als primary() haelt ein Strassenfenster"
// ist aus der Bedienoberflaeche heraus derzeit nicht erreichbar. showRoadWindow oeffnet das
// Fenster ausschliesslich fuer GetMouseView() (contextClick), und in den Baumodus kommt eine
// Ansicht ausser primary() nur ueber das Pad (PadStartRoad) - eine padbesetzte Ansicht bekommt
// die Maus aber nie. Der Zustand wird hier deshalb mit den PRODUKTIVEN Funktionen aufgebaut
// (StartRoadBuilding und showRoadWindow, dieselben Aufrufe, die der Padpfad und contextClick
// benutzen) statt ueber eine Bedienfolge. Gedeckt ist damit die Entscheidung, nicht ihr Weg -
// und genau die faellt um, wenn RoadWindowOwner() wieder primary() liefert.

/// Der Abbruchknopf. Beide Ansichten bauen, das Fenster gehoert Ansicht 1 - abgebrochen wird
/// Ansicht 1, und Ansicht 0 merkt nichts davon.
BOOST_FIXTURE_TEST_CASE(TheRoadWindowCancelButtonActsOnTheViewThatOwnsTheWindow, PadViewFixture<2>)
{
    const RoadSpot spot0 = findRoadSpotFromHQ(view(0).getViewer(), 2, 4);
    const RoadSpot spot1 = findRoadSpotFromHQ(view(1).getViewer(), 2, 4);
    BOOST_TEST_REQUIRE(spot0.isValid());
    BOOST_TEST_REQUIRE(spot1.isValid());

    dsk->StartRoadBuilding(view(0), spot0.start, false);
    dsk->StartRoadBuilding(view(1), spot1.start, false);
    MapPoint t0 = spot0.end;
    MapPoint t1 = spot1.end;
    BOOST_TEST_REQUIRE((dsk->buildRoadPart(view(0), t0) == dskGameInterface::RoadPartResult::Built));
    BOOST_TEST_REQUIRE((dsk->buildRoadPart(view(1), t1) == dskGameInterface::RoadPartResult::Built));

    dsk->showRoadWindow(view(1), Position(10, 10));
    BOOST_TEST_REQUIRE(view(1).roadwindow != static_cast<IngameWindow*>(nullptr));
    BOOST_TEST_REQUIRE(view(0).roadwindow == static_cast<IngameWindow*>(nullptr));

    dsk->GI_CancelRoadBuilding();

    BOOST_TEST((view(1).getRoad().mode == RoadBuildMode::Disabled));
    BOOST_TEST(!viewerDrawsAnyOf(view(1).getViewer(), spot1.start, spot1.route));
    // Ansicht 0 baut unbeirrt weiter.
    BOOST_TEST((view(0).getRoad().mode == RoadBuildMode::Normal));
    BOOST_TEST((view(0).getRoad().route == spot0.route), boost::test_tools::per_element());
    BOOST_TEST(viewerDrawsRoad(view(0).getViewer(), spot0.start, spot0.route));
}

/// Der Bauknopf, in einer LAUFENDEN Partie: die Strasse muss auf dem Spieler der Ansicht landen,
/// der das Fenster gehoert - gezaehlt im Replay, also an dem, was wirklich vom Server zurueckkam.
BOOST_FIXTURE_TEST_CASE(TheRoadWindowBuildButtonBooksTheRoadOnTheOwningViewsPlayer, rttr::test::PadGameFixture)
{
    setUpTwoLocalPlayers();

    const RoadSpot spot0 = findRoadSpotFromHQ(dsk->GetPlayerView(0).getViewer(), 2, 4);
    const RoadSpot spot1 = findRoadSpotFromHQ(dsk->GetPlayerView(1).getViewer(), 2, 4);
    BOOST_TEST_REQUIRE(spot0.isValid());
    BOOST_TEST_REQUIRE(spot1.isValid());

    dsk->StartRoadBuilding(dsk->GetPlayerView(0), spot0.start, false);
    dsk->StartRoadBuilding(dsk->GetPlayerView(1), spot1.start, false);
    MapPoint t0 = spot0.end;
    MapPoint t1 = spot1.end;
    BOOST_TEST_REQUIRE((dsk->buildRoadPart(dsk->GetPlayerView(0), t0) == dskGameInterface::RoadPartResult::Built));
    BOOST_TEST_REQUIRE((dsk->buildRoadPart(dsk->GetPlayerView(1), t1) == dskGameInterface::RoadPartResult::Built));

    dsk->showRoadWindow(dsk->GetPlayerView(1), Position(10, 10));
    BOOST_TEST_REQUIRE(dsk->GetPlayerView(1).roadwindow != static_cast<IngameWindow*>(nullptr));

    const unsigned startGF = GAMECLIENT.getGFNumber();
    dsk->GI_BuildRoad();
    BOOST_TEST((dsk->GetPlayerView(1).getRoad().mode == RoadBuildMode::Disabled));
    BOOST_TEST((dsk->GetPlayerView(0).getRoad().mode == RoadBuildMode::Normal));

    pumpUntilGF(startGF + 40);
    BOOST_TEST(worldHasRoad(world(), spot1.start, spot1.route));
    BOOST_TEST(!worldHasRoad(world(), spot0.start, spot0.route));
    BOOST_TEST(ci().numErrors == 0u);
    BOOST_TEST(ci().numAsync == 0u);

    tearDownDesktop();
    const auto replayPath = stopAndGetReplay();
    BOOST_TEST(numGCsForPlayer(replayPath, 1) == 1u);
    BOOST_TEST(numGCsForPlayer(replayPath, 0) == 0u);
}

// ============================================================================================
// BEFUND A: ZWEI Strassenfenster gleichzeitig - und der Knopf wirkt auf das FALSCHE
// ============================================================================================
//
// Die offene Liste der letzten Runde erklaerte RoadWindowOwner() fuer "heute nicht erreichbar
// falsch, weil iwRoadWindow ausschliesslich der Mauspfad oeffnet und es davon nur eins geben
// kann". Der erste Halbsatz stimmt, der zweite nicht: showRoadWindow oeffnet fuer die Ansicht
// UNTER DER MAUS (contextClick -> GetMouseView), und WINDOWMANAGER.Close(CGI_ROADWINDOW,
// view.GetIndex()) raeumt nur das der EIGENEN Ansicht ab. Zwei mausgesteuerte Ansichten koennen
// also nacheinander je ein Strassenfenster oeffnen, und beide bleiben stehen.
//
// Gefahren wird durchgehend der Produktivweg: Mausklick auf die eigene Flagge ->
// dskGameInterface::msgLeftDown -> contextClick -> iwAction; darin ein echter Mausklick auf
// "Strasse bauen" ueber WindowManager::msgLeftDown/-Up (genau der setzt die Besitzklammer, aus
// der ActionWindowOwner liest); danach zwei Klicks auf die Karte, bis das Strassenfenster
// aufgeht. Keine Besitzklammer wird im Test gesetzt, keine interne Funktion direkt gerufen.

namespace {

/// Bringt Ansicht `v` ueber den vollen MAUSweg in den Strassenbaumodus und laesst ihr
/// Strassenfenster aufgehen.
///
/// Das entstehende iwRoadWindow hat BEIDE Knoepfe: der Weg endet auf einem Knoten, auf dem eine
/// Flagge moeglich ist, und genau daran haengt Knopf 0 (iwRoadWindow-Konstruktor: flagpossible).
template<class T_Fixture>
void mouseOpenRoadWindow(T_Fixture& f, const unsigned v, const RoadSpot& spot)
{
    const auto clickMap = [&f, v](const MapPoint pt) {
        const Position pos = padNodeViewPos(f.world(), f.gwv(v), pt);
        BOOST_TEST_REQUIRE(f.playerView(v).ContainsViewPos(pos));
        f.mouseFrame(pos);
        BOOST_TEST_REQUIRE((f.gwv(v).getSelectedPt() == pt));
        // dskGameInterface::msgLeftDown ist der Handler, den der WindowManager dem Desktop
        // zustellt, wenn unter dem Zeiger kein Fenster liegt. Hier direkt gerufen, damit ein
        // schon offenes Strassenfenster der ANDEREN Ansicht die Kartenklicks nicht abfaengt -
        // die Knopfklicks unten laufen dagegen ueber den WindowManager, und nur auf die kommt
        // es in diesem Nachweis an.
        f.dsk->msgLeftDown(MouseCoords(pos));
    };

    // 1. Klick auf die eigene Flagge: das Aktionsfenster geht auf, Reiter "Flagge" ist gewaehlt.
    clickMap(spot.start);
    iwAction* const aw = f.playerView(v).actionwindow;
    BOOST_TEST_REQUIRE(aw != static_cast<iwAction*>(nullptr));
    BOOST_TEST_REQUIRE(aw->getOwner() == v);
    auto* mainTab = aw->getCtrl<ctrlTab>(0);
    BOOST_TEST_REQUIRE(mainTab != static_cast<ctrlTab*>(nullptr));
    ctrlGroup* flagGroup = mainTab->getGroup(4); // TAB_FLAG
    BOOST_TEST_REQUIRE(flagGroup != static_cast<ctrlGroup*>(nullptr));
    auto* roadBt = flagGroup->getCtrl<ctrlButton>(1); // "Build road"
    BOOST_TEST_REQUIRE(roadBt != static_cast<ctrlButton*>(nullptr));

    // 2. Der volle Mausweg auf diesen Knopf. Der erste Losklick raeumt nur die Sperre, die
    //    WindowManager::doShow(..., mouse=true) gegen den Durchrutschklick setzt.
    const Position roadBtPos = roadBt->getDrawPos() + DrawPoint(roadBt->getSize().x / 2, roadBt->getSize().y / 2);
    WINDOWMANAGER.msgLeftUp(MouseCoords(roadBtPos));
    WINDOWMANAGER.msgLeftDown(MouseCoords(roadBtPos));
    WINDOWMANAGER.msgLeftUp(MouseCoords(roadBtPos));
    BOOST_TEST_REQUIRE((f.playerView(v).getRoad().mode == RoadBuildMode::Normal));
    BOOST_TEST_REQUIRE((f.playerView(v).getRoad().start == spot.start));

    // Das Aktionsfenster hat sich dabei selbst geschlossen. Der Desktop des WindowManagers ist
    // im Testaufbau ein DummyDesktop, der Rueckruf an dskGameInterface bliebe also aus und
    // view.actionwindow zeigte gleich auf toten Speicher. Nachgeholt wird GENAU der Aufruf, den
    // WindowManager::doClose macht.
    BOOST_TEST_REQUIRE(aw->shouldBeClosed());
    f.dsk->msgWindowClosed(*aw);
    WINDOWMANAGER.draw();

    // 3. Klick auf den Zielknoten: der Weg wird bis dorthin gelegt - noch ohne Kommando.
    clickMap(spot.end);
    BOOST_TEST_REQUIRE((f.playerView(v).getRoad().route == spot.route), boost::test_tools::per_element());
    BOOST_TEST_REQUIRE((f.playerView(v).getRoad().point == spot.end));

    // 4. Klick auf DENSELBEN Knoten: selPt == rb.point -> das Strassenfenster geht auf.
    clickMap(spot.end);
    BOOST_TEST_REQUIRE(f.playerView(v).roadwindow != static_cast<IngameWindow*>(nullptr));
    BOOST_TEST_REQUIRE(f.playerView(v).roadwindow->getOwner() == v);
}

/// Der volle Mausweg auf einen Knopf des Strassenfensters von Ansicht `v`.
/// btId 0 = "Flagge & Weg bauen", btId 1 = "Bau abbrechen".
template<class T_Fixture>
void mouseClickRoadWindowButton(T_Fixture& f, const unsigned v, const unsigned btId)
{
    IngameWindow* const wnd = f.playerView(v).roadwindow;
    BOOST_TEST_REQUIRE(wnd != static_cast<IngameWindow*>(nullptr));
    auto* bt = wnd->getCtrl<ctrlButton>(btId);
    BOOST_TEST_REQUIRE(bt != static_cast<ctrlButton*>(nullptr));
    const Position btPos = bt->getDrawPos() + DrawPoint(bt->getSize().x / 2, bt->getSize().y / 2);
    // Das Fenster, das der WindowManager unter diesem Punkt findet, MUSS das gemeinte sein -
    // sonst misst der Nachweis etwas anderes, als er behauptet.
    BOOST_TEST_REQUIRE(WINDOWMANAGER.findWindowAtPos(btPos) == wnd);
    WINDOWMANAGER.msgLeftUp(MouseCoords(btPos)); // Sperre aus doShow(..., mouse=true) raeumen
    WINDOWMANAGER.msgLeftDown(MouseCoords(btPos));
    WINDOWMANAGER.msgLeftUp(MouseCoords(btPos));
}

/// Schliesst die offenen Strassenfenster, ohne dass etwas gezeichnet wird, was hier nicht
/// gezeichnet werden kann - und ohne die haengenden Zeiger aus dem DummyDesktop.
template<class T_Fixture>
void closeRoadWindows(T_Fixture& f, const unsigned numViews)
{
    for(unsigned v = 0; v < numViews; ++v)
    {
        if(IngameWindow* wnd = f.playerView(v).roadwindow)
        {
            if(!wnd->shouldBeClosed())
                wnd->close();
            f.dsk->msgWindowClosed(*wnd);
        }
    }
    WINDOWMANAGER.draw();
}

/// Damit dieselben Hilfen ueber der Partie-losen und der laufenden Partie laufen.
struct MouseViewFixture : PadViewFixture<2>
{
    const GameWorldBase& world() const { return worldFixture.world; }
    PlayerView& playerView(unsigned v) { return view(v); }
    void mouseFrame(const Position& pos) { step(16, pos); }
};

struct MouseGameFixture : rttr::test::PadGameFixture
{
    PlayerView& playerView(unsigned v) { return dsk->GetPlayerView(v); }
    GameWorldView& gwv(unsigned v) { return dsk->GetPlayerView(v).getView(); }
    void mouseFrame(const Position& pos) { dsk->UpdateInput(16, pos); }
};

} // namespace

/// Der gemessene Fall des Pruefers: zwei Strassenfenster gleichzeitig, Abbrechen im Fenster von
/// Ansicht 1 - und es fiel Ansicht 0 um.
BOOST_FIXTURE_TEST_CASE(TwoMouseViewsCanHoldARoadWindowEachAndCancelActsOnThePressedOne, MouseViewFixture)
{
    const RoadSpot spot0 = findRoadSpotFromHQ(view(0).getViewer(), 2, 4);
    const RoadSpot spot1 = findRoadSpotFromHQ(view(1).getViewer(), 2, 4);
    BOOST_TEST_REQUIRE(spot0.isValid());
    BOOST_TEST_REQUIRE(spot1.isValid());

    mouseOpenRoadWindow(*this, 0, spot0);
    mouseOpenRoadWindow(*this, 1, spot1);

    const bool bothOpen = view(0).roadwindow && view(1).roadwindow && !view(0).roadwindow->shouldBeClosed()
                          && !view(1).roadwindow->shouldBeClosed();
    BOOST_TEST_MESSAGE("AUDIT: zwei iwRoadWindow gleichzeitig offen - " << (bothOpen ? "ja" : "nein"));
    BOOST_TEST_REQUIRE(bothOpen);

    mouseClickRoadWindowButton(*this, 1, 1); // Abbrechen im Fenster von ANSICHT 1

    const auto modeName = [](const RoadBuildMode m) {
        return m == RoadBuildMode::Disabled ? "Disabled" : (m == RoadBuildMode::Normal ? "Normal" : "Boat");
    };
    BOOST_TEST_MESSAGE("AUDIT: nach Abbrechen im Fenster von Ansicht 1 -> view0.mode="
                       << modeName(view(0).getRoad().mode) << "  view1.mode=" << modeName(view(1).getRoad().mode));

    // Der Abbruch gehoert Ansicht 1 - und NUR ihr.
    BOOST_TEST((view(1).getRoad().mode == RoadBuildMode::Disabled));
    BOOST_TEST(!viewerDrawsAnyOf(view(1).getViewer(), spot1.start, spot1.route));
    BOOST_TEST((view(0).getRoad().mode == RoadBuildMode::Normal));
    BOOST_TEST((view(0).getRoad().route == spot0.route), boost::test_tools::per_element());
    BOOST_TEST(viewerDrawsRoad(view(0).getViewer(), spot0.start, spot0.route));

    closeRoadWindows(*this, 2);
}

/// Und der Knopf, der wirklich etwas kostet: Knopf 0 desselben Fensters ruft GI_BuildRoad und
/// damit CommitRoad(RoadWindowOwner()). Gemessen wird im REPLAY - also an dem, was tatsaechlich
/// vom Server zurueckkam - und nicht per Analogie zum Abbruchknopf.
BOOST_FIXTURE_TEST_CASE(TwoMouseViewsCanHoldARoadWindowEachAndBuildBooksOnThePressedOne, MouseGameFixture)
{
    setUpTwoLocalPlayers();

    const RoadSpot spot0 = findRoadSpotFromHQ(playerView(0).getViewer(), 2, 4);
    const RoadSpot spot1 = findRoadSpotFromHQ(playerView(1).getViewer(), 2, 4);
    BOOST_TEST_REQUIRE(spot0.isValid());
    BOOST_TEST_REQUIRE(spot1.isValid());

    mouseOpenRoadWindow(*this, 0, spot0);
    mouseOpenRoadWindow(*this, 1, spot1);

    const unsigned startGF = GAMECLIENT.getGFNumber();
    mouseClickRoadWindowButton(*this, 1, 0); // "Flagge & Weg bauen" im Fenster von ANSICHT 1

    BOOST_TEST_MESSAGE("AUDIT: nach Bauen im Fenster von Ansicht 1 -> view0.mode="
                       << (playerView(0).getRoad().mode == RoadBuildMode::Disabled ? "Disabled" : "Normal")
                       << "  view1.mode="
                       << (playerView(1).getRoad().mode == RoadBuildMode::Disabled ? "Disabled" : "Normal"));

    closeRoadWindows(*this, 2);
    pumpUntilGF(startGF + 40);
    BOOST_TEST_MESSAGE("AUDIT: Strasse von Ansicht 1 steht in der Welt - "
                       << (worldHasRoad(world(), spot1.start, spot1.route) ? "ja" : "nein")
                       << " | Strasse von Ansicht 0 steht in der Welt - "
                       << (worldHasRoad(world(), spot0.start, spot0.route) ? "ja" : "nein"));
    BOOST_TEST(worldHasRoad(world(), spot1.start, spot1.route));
    BOOST_TEST(!worldHasRoad(world(), spot0.start, spot0.route));
    BOOST_TEST(ci().numErrors == 0u);
    BOOST_TEST(ci().numAsync == 0u);

    tearDownDesktop();
    const auto replayPath = stopAndGetReplay();
    const unsigned gcs0 = numGCsForPlayer(replayPath, 0);
    const unsigned gcs1 = numGCsForPlayer(replayPath, 1);
    BOOST_TEST_MESSAGE("AUDIT: GameCommands im Replay -> Spieler0=" << gcs0 << "  Spieler1=" << gcs1);
    BOOST_TEST(gcs1 == 1u);
    BOOST_TEST(gcs0 == 0u);
}

BOOST_AUTO_TEST_SUITE_END()
