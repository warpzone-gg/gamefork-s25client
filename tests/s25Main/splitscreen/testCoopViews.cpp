// Copyright (C) 2026 s25coop contributors
//
// SPDX-License-Identifier: GPL-2.0-or-later

// View toggle (ROADMAP 13d): an online co-player's live view beside our own. The network half (who gets which
// position) is CoopNet_CoopViews; here the server's messages are handed to the real GameClient of a running game and
// the real dskGameInterface must split, follow, label and restore.

#include "LocalGameFixture.h"
#include "PadFixture.h"
#include "controls/ctrlTextButton.h"
#include "desktops/PlayerView.h"
#include "desktops/dskGameInterface.h"
#include "drivers/VideoDriverWrapper.h"
#include "ingameWindows/iwPadSystemMenu.h"
#include "network/GameClient.h"
#include "network/GameMessages.h"
#include "world/GameWorld.h"
#include "gameTypes/AIInfo.h"
#include "gameTypes/PlayerState.h"
#include <boost/test/unit_test.hpp>
#include <memory>

using rttr::test::LocalGameFixture;
using rttr::test::TestableGameInterface;

namespace {
struct CoopViewFixture : LocalGameFixture
{
    std::unique_ptr<TestableGameInterface> dsk;
    unsigned nowMs = 1000;

    CoopViewFixture()
    {
        hostAndEnterLobby();
        const unsigned numPlayers = GAMECLIENT.getGameLobby()->getNumPlayers();
        for(unsigned i = 1; i < numPlayers; i++)
            lobby().setPlayerState(i, PlayerState::AI, AI::Info(AI::Type::Dummy));
        pumpUntil(
          [numPlayers] {
              for(unsigned i = 1; i < numPlayers; i++)
              {
                  if(GAMECLIENT.getGameLobby()->getPlayer(i).ps != PlayerState::AI)
                      return false;
              }
              return true;
          },
          "the AI slots");
        startGame();
        dsk = std::make_unique<TestableGameInterface>(ci().game, GAMECLIENT.getNWFInfo(), GAMECLIENT.getPlayerId(),
                                                      /*initOGL*/ false);
        BOOST_TEST_REQUIRE(dsk->GetNumViews() == 1u);
    }

    /// What the server would tell us
    static void members(std::vector<CoopMemberInfo> list)
    {
        GameMessageInterface& client = GAMECLIENT;
        client.onGameMessage(GameMessage_Coop_Members(true, std::move(list)));
    }
    static void view(uint32_t source, MapPoint pt)
    {
        GameMessageInterface& client = GAMECLIENT;
        client.onGameMessage(GameMessage_Coop_View(source, pt.x, pt.y));
    }
    void frame()
    {
        nowMs += 20;
        dsk->StepCoopViews(nowMs);
    }
    unsigned distanceToCentre(const PlayerView& v, MapPoint pt) const
    {
        return world().calcDistance(dskGameInterface::ViewCentrePt(v), pt);
    }
    const GameWorld& world() const { return const_cast<CoopViewFixture*>(this)->LocalGameFixture::world(); }
};
} // namespace

BOOST_AUTO_TEST_SUITE(CoopViews)

BOOST_FIXTURE_TEST_CASE(NoToggleWithoutRemoteCoPlayers, CoopViewFixture)
{
    BOOST_TEST(!dsk->CanShowCoopViews());
    dsk->ToggleCoopViews();
    BOOST_TEST(!dsk->IsShowingCoopViews());
    // A member of ANOTHER player is no co-player of ours, and its position is dropped
    members({CoopMemberInfo{7, 1, "Other"}});
    BOOST_TEST(!dsk->CanShowCoopViews());
    view(7, MapPoint(5, 5));
    BOOST_TEST(GAMECLIENT.GetCoopViews().empty());
    // The controller menu offers nothing
    iwPadSystemMenu menu(*dsk, dsk->GetPlayerView(0), DrawPoint(0, 0));
    BOOST_TEST(!menu.getCtrl<ctrlTextButton>(iwPadSystemMenu::ID_COOP_VIEWS));
}

BOOST_FIXTURE_TEST_CASE(SplitFollowsTheCoPlayerAndTogglesBack, CoopViewFixture)
{
    const Extent full = VIDEODRIVER.getRenderSize();
    PlayerView& own = dsk->GetPlayerView(0);
    const MapPoint ownCentre = dskGameInterface::ViewCentrePt(own);
    BOOST_TEST_REQUIRE((own.getView().getSize() == full));

    members({CoopMemberInfo{7, 0, "Anna"}});
    BOOST_TEST_REQUIRE(dsk->CanShowCoopViews());
    iwPadSystemMenu menu(*dsk, own, DrawPoint(0, 0));
    auto* btn = menu.getCtrl<ctrlTextButton>(iwPadSystemMenu::ID_COOP_VIEWS);
    BOOST_TEST_REQUIRE(btn);
    BOOST_TEST(btn->getText() == "Co-players: off");

    // On, but Anna has not told us where she looks yet: still only our own view
    menu.msgButtonClick(iwPadSystemMenu::ID_COOP_VIEWS);
    BOOST_TEST(dsk->IsShowingCoopViews());
    BOOST_TEST(btn->getText() == "Co-players: on");
    frame();
    BOOST_TEST(dsk->GetNumCoopViews() == 0u);

    const MapPoint annaPt(12, 10);
    view(7, annaPt);
    frame();
    BOOST_TEST_REQUIRE(dsk->GetNumCoopViews() == 1u);
    BOOST_TEST(dsk->GetCoopViewName(0) == "Anna");
    const PlayerView& anna = dsk->GetCoopView(0);
    BOOST_TEST(anna.getPlayerId() == own.getPlayerId());
    // Side by side, the whole screen used, nothing overlapping
    BOOST_TEST(own.getView().getSize().x + anna.getView().getSize().x == full.x);
    BOOST_TEST(anna.getView().getPos().x == static_cast<int>(own.getView().getSize().x));
    BOOST_TEST(distanceToCentre(anna, annaPt) <= 2u);
    // Our own view still looks where it did
    BOOST_TEST(distanceToCentre(own, ownCentre) <= 2u);

    // The mouse over her view belongs to no view: a click there never acts on a node of ours off our view's edge
    const Position overAnna = anna.getView().getPos() + Position(anna.getView().getSize()) / 2;
    dsk->UpdateInput(0, overAnna);
    BOOST_TEST(!own.getView().GetCursorPos().has_value());
    // ... while over our own view it is ours as always
    dsk->UpdateInput(0, own.getView().getPos() + Position(10, 10));
    BOOST_TEST(own.getView().GetCursorPos().has_value());

    // She moves: her view follows
    const MapPoint annaPt2(20, 18);
    view(7, annaPt2);
    frame();
    BOOST_TEST(distanceToCentre(dsk->GetCoopView(0), annaPt2) <= 2u);

    // One key: back to only our own view, full size, same spot
    BOOST_TEST(dsk->msgKeyDown(KeyEvent{U'g'}));
    frame();
    BOOST_TEST(!dsk->IsShowingCoopViews());
    BOOST_TEST(dsk->GetNumCoopViews() == 0u);
    BOOST_TEST((own.getView().getSize() == full));
    BOOST_TEST(distanceToCentre(own, ownCentre) <= 2u);

    // ... and again: her last position is still known
    BOOST_TEST(dsk->msgKeyDown(KeyEvent{U'g'}));
    frame();
    BOOST_TEST_REQUIRE(dsk->GetNumCoopViews() == 1u);
    BOOST_TEST(distanceToCentre(dsk->GetCoopView(0), annaPt2) <= 2u);

    // She leaves: her view goes, and with nobody left the toggle switches itself off
    members({});
    frame();
    BOOST_TEST(dsk->GetNumCoopViews() == 0u);
    BOOST_TEST(!dsk->IsShowingCoopViews());
    BOOST_TEST((own.getView().getSize() == full));
}

BOOST_FIXTURE_TEST_CASE(EveryCoPlayerGetsAViewUpToFour, CoopViewFixture)
{
    members({CoopMemberInfo{3, 0, "Anna"}, CoopMemberInfo{4, 0, "Ben"}, CoopMemberInfo{5, 0, "Cleo"},
             CoopMemberInfo{6, 0, "Dan"}});
    dsk->ToggleCoopViews();
    for(uint32_t id = 3; id <= 6; id++)
        view(id, MapPoint(static_cast<MapCoord>(4 + 4 * id), 10));
    frame();
    // Our own view and three of theirs: MAX_VIEWPORTS
    BOOST_TEST_REQUIRE(dsk->GetNumCoopViews() == MAX_VIEWPORTS - 1u);
    BOOST_TEST(dsk->GetCoopViewName(0) == "Anna");
    BOOST_TEST(dsk->GetCoopViewName(2) == "Cleo");
    // Ben leaves: Dan moves up
    members({CoopMemberInfo{3, 0, "Anna"}, CoopMemberInfo{5, 0, "Cleo"}, CoopMemberInfo{6, 0, "Dan"}});
    frame();
    BOOST_TEST_REQUIRE(dsk->GetNumCoopViews() == 3u);
    BOOST_TEST(dsk->GetCoopViewName(1) == "Cleo");
    BOOST_TEST(dsk->GetCoopViewName(2) == "Dan");
    BOOST_TEST(distanceToCentre(dsk->GetCoopView(2), MapPoint(28, 10)) <= 2u);
}

BOOST_AUTO_TEST_SUITE_END()
