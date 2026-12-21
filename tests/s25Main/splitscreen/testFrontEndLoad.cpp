// Copyright (C) 2026 s25coop contributors
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "AsyncChecksum.h"
#include "BasePlayerInfo.h"
#include "GamePlayer.h"
#include "LocalGameFixture.h"
#include "MenuPadFixture.h"
#include "PadFixture.h"
#include "Savegame.h"
#include "SerializedGameData.h"
#include "controls/ctrlButton.h"
#include "controls/ctrlEdit.h"
#include "controls/ctrlLobbyPlayerCard.h"
#include "controls/ctrlTable.h"
#include "controls/ctrlText.h"
#include "controls/ctrlTextButton.h"
#include "desktops/PlayerView.h"
#include "desktops/dskFrontEndHost.h"
#include "desktops/dskFrontEndLoad.h"
#include "desktops/dskGameLobby.h"
#include "desktops/dskHome.h"
#include "desktops/dskParty.h"
#include "desktops/dskSinglePlayer.h"
#include "desktops/dskTitle.h"
#include "driver/KeyEvent.h"
#include "driver/MouseCoords.h"
#include "factories/GameCommandFactory.h"
#include "frontend/ReplayResume.h"
#include "frontend/SavePreview.h"
#include "helpers/serializeEnums.h"
#include "ingameWindows/iwConnecting.h"
#include "ingameWindows/iwMsgbox.h"
#include "ingameWindows/iwPadSystemMenu.h"
#include "ingameWindows/iwSave.h"
#include "ingameWindows/iwSkipGFs.h"
#include "ogl/glFont.h"
#include "gameTypes/CompressedData.h"
#include "test/testConfig.h"
#include "libendian/ConvertEndianess.h"
#include "rttr/test/ConfigOverride.hpp"
#include "rttr/test/TmpFolder.hpp"
#include "s25util/BinaryFile.h"
#include "s25util/Socket.h"
#include <boost/nowide/fstream.hpp>
#include <boost/test/unit_test.hpp>
#include <algorithm>
#include <memory>

namespace {
constexpr PadDeviceId pad = 81;
constexpr const char* upstreamSaveName = "upstream-94af63d6-gf3000.sav";

[[noreturn]] void cleanupProbe()
{
    throw std::runtime_error("deliberate cleanup probe");
}

void makeMetadata(const boost::filesystem::path& path, unsigned index)
{
    Savegame save;
    BasePlayerInfo player;
    player.ps = PlayerState::Occupied;
    player.name = "Player " + std::to_string(index);
    save.addPlayer(player);
    player.ps = PlayerState::AI;
    player.name = "AI " + std::to_string(index);
    save.addPlayer(player);
    save.start_gf = 100 + index;
    {
        BinaryFile file;
        BOOST_TEST_REQUIRE(file.open(path, OpenFileMode::Write));
        save.writeAllHeaderData(file, "Map " + std::to_string(index));
        save.writePlayerData(file);
        save.writeGGS(file);
    }
    boost::nowide::fstream file(path.string(), std::ios::binary | std::ios::in | std::ios::out);
    BOOST_TEST_REQUIRE(file.good());
    file.seekp(16);
    const auto time = libendian::ConvertEndianess<false>::fromNative(100 + static_cast<s25util::time64_t>(index));
    file.write(reinterpret_cast<const char*>(&time), sizeof(time));
    BOOST_TEST_REQUIRE(file.good());
}

struct LoadFixture : rttr::test::MenuPadFixture
{
    rttr::test::TmpFolder userData;
    rttr::test::ConfigOverride userDataOverride{"USERDATA", userData};
    rttr::test::ConfigOverride gameOverride{"GAME", userData};
    const boost::filesystem::path saves = RTTRCONFIG.expandPath(s25::folders::save);

    LoadFixture() { boost::filesystem::create_directories(saves); }

    static dskFrontEndLoad& page()
    {
        auto* p = desktopAs<dskFrontEndLoad>();
        BOOST_TEST_REQUIRE(p);
        return *p;
    }
    void enter(unsigned count = 3)
    {
        for(unsigned i = 0; i < count; ++i)
            makeMetadata(saves / ("save" + std::to_string(i) + ".sav"), i);
        dskHome::ForgetLastChoice();
        WINDOWMANAGER.switchTo(dskHome::create());
        frame();
        pickUp(pad);
        chooseHome(dskHome::ID_Load);
        BOOST_TEST_REQUIRE(WINDOWMANAGER.getTopMostWindow() == nullptr);
    }
    void chooseHome(unsigned id)
    {
        for(unsigned n = 0; n < 15 && focusedId(0) != id; ++n)
            press(pad, focusedId(0) < id ? PadButton::RightShoulder : PadButton::LeftShoulder);
        BOOST_TEST_REQUIRE(focusedId(0) == id);
        press(pad, PadButton::A);
        frame();
    }
    void click(const Window& ctrl)
    {
        MouseCoords mouse(ctrl.getDrawPos() + Position(ctrl.getSize() / 2u));
        WINDOWMANAGER.msgMouseMove(mouse);
        mouse.ldown = true;
        WINDOWMANAGER.msgLeftDown(mouse);
        mouse.ldown = false;
        WINDOWMANAGER.msgLeftUp(mouse);
        frame();
    }
    void closeError()
    {
        auto* error = dynamic_cast<iwMsgbox*>(WINDOWMANAGER.getTopMostWindow());
        BOOST_TEST_REQUIRE(error);
        click(*error->getCtrl<Window>(2));
        frame();
        BOOST_TEST_REQUIRE(WINDOWMANAGER.getTopMostWindow() == nullptr);
    }
};

struct ResumeFixture : rttr::test::LocalGameFixture, rttr::test::MenuPadFixture
{
    const uint16_t savedPort = SETTINGS.server.localPort;
    const boost::filesystem::path saves = RTTRCONFIG.expandPath(s25::folders::save);
    boost::filesystem::path savedGame;
    std::vector<BasePlayerInfo> savedPlayers;
    unsigned savedGF = 0;

    void frame() override
    {
        video.tickCount_ += frameMs;
        pump();
        WINDOWMANAGER.draw();
    }
    void cleanup()
    {
        GAMECLIENT.stop();
        GAMESERVER.stop();
        GAMECLIENT.setInterface(&ci());
        WINDOWMANAGER.switchTo(std::make_unique<Desktop>(nullptr));
        frame();
        SETTINGS.server.localPort = savedPort;
        dskHome::ForgetLastChoice();
        BOOST_TEST(SETTINGS.server.localPort == savedPort);
    }
    template<class F>
    void checked(const F& body)
    {
        try
        {
            body();
        } catch(...)
        {
            cleanup();
            throw;
        }
        cleanup();
    }
    template<class F>
    bool until(const F& done)
    {
        for(unsigned n = 0; n < 20000 && !done(); ++n)
        {
            frame();
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        return done();
    }
    /// How the save's header writes slot 1, a saved idle AI in the actual world.
    enum class Slot1
    {
        Saved,
        /// As GameClient::ApplyAdditionalLocalPlayers leaves a further local player's own slot (idle AI
        /// "Local player 2"), as in a save played in own slots.
        FormerLocal,
        /// A human, as in a save of a network game: it comes back as a free slot.
        PastHuman,
    };
    void saveSolo(Slot1 slot1 = Slot1::Saved)
    {
        hostAndEnterLobby();
        const unsigned numPlayers = GAMECLIENT.getGameLobby()->getNumPlayers();
        for(unsigned i = 1; i < numPlayers; ++i)
            lobby().setPlayerState(i, i == numPlayers - 1 ? PlayerState::Locked : PlayerState::AI,
                                   AI::Info(AI::Type::Dummy));
        BOOST_TEST_REQUIRE(until([numPlayers] {
            for(unsigned i = 1; i < numPlayers; ++i)
            {
                const PlayerState expected = i == numPlayers - 1 ? PlayerState::Locked : PlayerState::AI;
                if(GAMECLIENT.getGameLobby()->getPlayer(i).ps != expected)
                    return false;
            }
            return true;
        }));
        GAMECLIENT.commandSetReady(true);
        lobby().startCountdown(0);
        BOOST_TEST_REQUIRE(until([] { return GAMECLIENT.getState() == ClientState::Loading; }));
        GAMECLIENT.gameLoaded();
        BOOST_TEST_REQUIRE(until([] { return GAMECLIENT.getState() == ClientState::Game; }));
        GAMECLIENT.onGameStart();
        BOOST_TEST_REQUIRE(GAMECLIENT.GetAdditionalLocalPlayers().empty());
        BOOST_TEST_REQUIRE(GAMECLIENT.GetSharedLocalViews() == 0u);
        const unsigned target = GAMECLIENT.getGFNumber() + 10;
        BOOST_TEST_REQUIRE(until([target] { return GAMECLIENT.getGFNumber() >= target; }));
        boost::filesystem::create_directories(saves);
        savedGame = saves / "solo.sav";
        BOOST_TEST_REQUIRE(GAMECLIENT.saveToFile(savedGame));
        Savegame save;
        {
            BinaryFile file;
            BOOST_TEST_REQUIRE(file.open(savedGame, OpenFileMode::Read));
            BOOST_TEST_REQUIRE(save.load(file, SaveGameDataToLoad::HeaderAndSettings));
            // Read the exact saved snapshot without Savegame's Debug rttrGameData.raw side effect.
            BOOST_TEST_REQUIRE(file.readUnsignedInt() == 1u);
            const unsigned rawSize = file.readUnsignedInt();
            std::vector<char> compressed(file.readUnsignedInt());
            file.readRawData(compressed.data(), compressed.size());
            const auto snapshot = CompressedData::decompress(compressed, rawSize);
            save.sgd.pushRawData(snapshot.data(), snapshot.size());
        }
        savedGF = save.start_gf;
        for(unsigned i = 0; i < save.getNumPlayers(); ++i)
            savedPlayers.push_back(save.getPlayer(i));
        BOOST_TEST_REQUIRE(savedPlayers.size() > 1u);
        BOOST_TEST_REQUIRE(savedPlayers[0].isHuman());
        BOOST_TEST_REQUIRE((savedPlayers[1].ps == PlayerState::AI));
        GAMECLIENT.stop();
        GAMESERVER.stop();
        GAMECLIENT.setInterface(&ci());
        // Convert only the player-info header to upstream 4.0 (no portrait/start-goods fields).
        // The actual solo world is retained; it has no s25coop local seats or shared views.
        const auto legacy = saves / "legacy.sav";
        {
            BinaryFile file;
            BOOST_TEST_REQUIRE(file.open(legacy, OpenFileMode::Write));
            file.writeRawData("RTTRSV", 6);
            file.writeUnsignedChar(4);
            file.writeUnsignedChar(0);
            save.writeExtHeader(file, save.getMapName());
            Serializer players;
            players.pushUnsignedChar(save.getNumPlayers());
            for(const auto& player : savedPlayers)
            {
                const bool second = &player == &savedPlayers[1];
                const PlayerState ps = second && slot1 == Slot1::PastHuman ? PlayerState::Occupied : player.ps;
                helpers::pushEnum<uint8_t>(players, ps);
                if(!player.isUsed())
                    continue;
                if(ps == PlayerState::AI)
                    player.aiInfo.serialize(players);
                players.pushLongString(second && slot1 == Slot1::FormerLocal ? "Local player 2" : player.name);
                helpers::pushEnum<uint8_t>(players, player.nation);
                players.pushUnsignedInt(player.color);
                helpers::pushEnum<uint8_t>(players, player.team);
            }
            players.writeToFile(file);
            save.writeGGS(file);
            // Uncompressed legacy encoding. The production reader supports this exact path.
            file.writeUnsignedInt(save.sgd.getLength());
            file.writeRawData(save.sgd.getData(), save.sgd.getLength());
        }
        boost::filesystem::remove(savedGame);
        savedGame = legacy;
        Savegame reread;
        BOOST_TEST_REQUIRE(reread.load(savedGame, SaveGameDataToLoad::All));
        BOOST_TEST(reread.getMinorVersion() == 0u);
        BOOST_TEST(reread.start_gf == savedGF);
        BOOST_TEST_REQUIRE(reread.sgd.getLength() == save.sgd.getLength());
        BOOST_TEST(std::equal(reread.sgd.getData(), reread.sgd.getData() + reread.sgd.getLength(), save.sgd.getData()));
    }
    /// A save written by unmodified upstream RttR (tests/testData/saves/README.md): one human tribe, seven hard AIs.
    void useUpstreamSave()
    {
        boost::filesystem::create_directories(saves);
        savedGame = saves / "upstream.sav";
        boost::filesystem::copy_file(rttr::test::rttrBaseDir / "tests" / "testData" / "saves" / upstreamSaveName,
                                     savedGame);
        Savegame save;
        BOOST_TEST_REQUIRE(save.load(savedGame, SaveGameDataToLoad::HeaderAndSettings));
        // Upstream's 4.1 player header: no s25coop start goods field
        BOOST_TEST_REQUIRE(save.getMajorVersion() == 4u);
        BOOST_TEST_REQUIRE(save.getMinorVersion() == 1u);
        savedGF = save.start_gf;
        BOOST_TEST_REQUIRE(savedGF > 0u);
        for(unsigned i = 0; i < save.getNumPlayers(); ++i)
            savedPlayers.push_back(save.getPlayer(i));
        BOOST_TEST_REQUIRE(savedPlayers.size() == 8u);
        BOOST_TEST_REQUIRE(savedPlayers[0].isHuman());
        for(unsigned i = 1; i < savedPlayers.size(); ++i)
            BOOST_TEST_REQUIRE((savedPlayers[i].ps == PlayerState::AI));
    }
    void joinParty(unsigned count)
    {
        dskHome::ForgetLastChoice();
        WINDOWMANAGER.switchTo(dskTitle::create());
        frame();
        for(unsigned i = 0; i < count; ++i)
        {
            connect(pad + i);
            press(pad + i, PadButton::A);
        }
        BOOST_TEST_REQUIRE(padInput().GetParty().Members().size() == count);
        press(pad, PadButton::A);
        frame();
        BOOST_TEST_REQUIRE(desktopAs<dskHome>());
    }
    void chooseHome(unsigned id)
    {
        for(unsigned n = 0; n < 15 && focusedId(0) != id; ++n)
            press(pad, focusedId(0) < id ? PadButton::RightShoulder : PadButton::LeftShoulder);
        BOOST_TEST_REQUIRE(focusedId(0) == id);
        press(pad, PadButton::A);
        frame();
    }
    void openAndLoad(unsigned count, bool continueTile, Slot1 slot1 = Slot1::Saved, bool upstream = false)
    {
        if(upstream)
            useUpstreamSave();
        else
            saveSolo(slot1);
        joinParty(count);
        Socket occupied;
        // Reserve both address families: Socket::Listen enables SO_REUSEADDR, which on Windows
        // can let the game bind the same port and connect to this silent listener instead.
        BOOST_TEST_REQUIRE(occupied.create(AF_INET6));
        const int disabled = 0;
        BOOST_TEST_REQUIRE(occupied.setSockOpt(SO_REUSEADDR, &disabled, sizeof(disabled), SOL_SOCKET));
        BOOST_TEST_REQUIRE(occupied.setSockOpt(IPV6_V6ONLY, &disabled, sizeof(disabled), IPPROTO_IPV6));
#ifdef _WIN32
        const int exclusive = 1;
        BOOST_TEST_REQUIRE(occupied.setSockOpt(SO_EXCLUSIVEADDRUSE, &exclusive, sizeof(exclusive), SOL_SOCKET));
#endif
        BOOST_TEST_REQUIRE(occupied.bind(0, true));
        BOOST_TEST_REQUIRE(listen(occupied.getSocket(), 1) == 0);
        address_t address{};
        socklen_t addressSize = sizeof(address);
        BOOST_TEST_REQUIRE(getsockname(occupied.getSocket(), &address.sa, &addressSize) == 0);
        const uint16_t busyPort = ntohs(address.sa_in6.sin6_port);
        bool loaded = false;
        for(unsigned attempt = 0; attempt < 10 && !loaded; ++attempt)
        {
            // The first bind fails deliberately; subsequent attempts retry the real UI route.
            SETTINGS.server.localPort =
              attempt == 0 ? busyPort : static_cast<uint16_t>(rttr::test::randomValue(1024, 49151));
            chooseHome(continueTile ? dskHome::ID_Continue : dskHome::ID_Load);
            BOOST_TEST_REQUIRE(desktopAs<dskFrontEndLoad>());
            if(!continueTile)
            {
                BOOST_TEST_REQUIRE(focusedId(0) == dskFrontEndLoad::ID_Saves);
                // Two activations before paint must keep the same connecting modal.
                tap(pad, PadButton::A);
                tap(pad, PadButton::Start);
                frame();
            }
            if(attempt == 0)
                BOOST_TEST_REQUIRE(dynamic_cast<iwMsgbox*>(WINDOWMANAGER.getTopMostWindow()) != nullptr);
            loaded = until([] {
                         return desktopAs<dskParty>() != nullptr
                                || dynamic_cast<iwMsgbox*>(WINDOWMANAGER.getTopMostWindow()) != nullptr;
                     })
                     && desktopAs<dskParty>() != nullptr;
            if(!loaded)
            {
                occupied.close();
                GAMECLIENT.stop();
                GAMESERVER.stop();
                GAMECLIENT.setInterface(&ci());
                WINDOWMANAGER.switchTo(dskHome::create());
                frame();
            }
        }
        BOOST_TEST_REQUIRE(loaded);
        BOOST_TEST_REQUIRE(GAMECLIENT.getGameLobby()->isSavegame());
        BOOST_TEST(until([count] { return GAMECLIENT.GetSharedLocalViews() == count - 1; }));
        BOOST_TEST(GAMECLIENT.GetAdditionalLocalPlayers().empty());
        const auto lobby = GAMECLIENT.getGameLobby();
        BOOST_TEST_REQUIRE(lobby->getNumPlayers() == savedPlayers.size());
        if(slot1 != Slot1::Saved)
            BOOST_TEST(until([&lobby] { return lobby->getPlayer(1).aiInfo.type == AI::Type::Default; }));
        for(unsigned i = 1; i < savedPlayers.size(); ++i)
        {
            const auto& actual = lobby->getPlayer(i);
            const auto& expected = savedPlayers[i];
            BOOST_TEST((actual.ps == expected.ps));
            // A former local player's own tribe would stand still as an idle AI, a past human's free slot would
            // refuse the start; both get a real AI.
            if(slot1 != Slot1::Saved && i == 1)
                BOOST_TEST((actual.aiInfo.type == AI::Type::Default));
            else
                BOOST_TEST((actual.aiInfo.type == expected.aiInfo.type));
            BOOST_TEST((actual.aiInfo.level == expected.aiInfo.level));
            BOOST_TEST(actual.color == expected.color);
            BOOST_TEST((actual.nation == expected.nation));
        }
        for(unsigned i = 0; i < count; ++i)
            BOOST_TEST(router().GetSlot(pad + i) == i);
        // The full-screen party page: everybody on the saved tribe, whose colour/nation/team the save owns.
        auto* party = desktopAs<dskParty>();
        BOOST_TEST(party->getCtrl<ctrlText>(dskParty::ID_Mode)->getText()
                   == "Everyone plays the saved tribe together.");
        BOOST_TEST_REQUIRE(party->GetSeats().NumTaken() == count);
        for(unsigned i = 0; i < count; ++i)
        {
            const auto& model = party->getCtrl<ctrlLobbyPlayerCard>(dskParty::ID_Seat + i)->GetModel();
            for(unsigned row = 0; row < 3; ++row)
                BOOST_TEST(model.GetSnapshot().lockReasons[row] == "Saved game");
        }
        const auto hostBefore = lobby->getPlayer(GAMECLIENT.getPlayerId());
        for(unsigned n = 0; n < 15 && focusedId(0) != dskParty::ID_Seat; ++n)
            press(pad, focusedId(0) < dskParty::ID_Seat ? PadButton::RightShoulder : PadButton::LeftShoulder);
        BOOST_TEST_REQUIRE(focusedId(0) == dskParty::ID_Seat);
        for(const auto button : {PadButton::DpadRight, PadButton::DpadDown, PadButton::DpadRight, PadButton::DpadDown,
                                 PadButton::DpadRight})
            press(pad, button);
        for(unsigned n = 0; n < 20; ++n)
            frame();
        BOOST_TEST(lobby->getPlayer(GAMECLIENT.getPlayerId()).color == hostBefore.color);
        BOOST_TEST((lobby->getPlayer(GAMECLIENT.getPlayerId()).nation == hostBefore.nation));
        BOOST_TEST((lobby->getPlayer(GAMECLIENT.getPlayerId()).team == hostBefore.team));
        // Only the loading screen is bypassed: the mock data cannot draw original S2 resources.
        GAMECLIENT.setInterface(&ci());
        press(pad, PadButton::Start);
        BOOST_TEST_REQUIRE(until([] { return GAMECLIENT.getState() == ClientState::Loading; }));
        GAMECLIENT.gameLoaded();
        BOOST_TEST_REQUIRE(until([] { return GAMECLIENT.getState() == ClientState::Game; }));
        GAMECLIENT.onGameStart();
        BOOST_TEST_REQUIRE(ci().game);
        BOOST_TEST(world().getNumPlayers() == savedPlayers.size());
        {
            const auto view = std::make_unique<rttr::test::TestableGameInterface>(ci().game, GAMECLIENT.getNWFInfo(),
                                                                                  GAMECLIENT.getPlayerId(), false);
            BOOST_TEST_REQUIRE(view->GetNumViews() == count);
            for(unsigned i = 0; i < count; ++i)
                BOOST_TEST(view->GetPlayerView(i).getPlayerId() == GAMECLIENT.getPlayerId());
        }
        GAMECLIENT.setInterface(&ci());
        BOOST_TEST(GAMECLIENT.getGFNumber() >= savedGF);
        const unsigned target = GAMECLIENT.getGFNumber() + 12;
        BOOST_TEST_REQUIRE(until([target] { return GAMECLIENT.getGFNumber() >= target; }));
        BOOST_TEST(ci().numErrors == 0u);
        BOOST_TEST(ci().numAsync == 0u);
    }
};
} // namespace

BOOST_AUTO_TEST_SUITE(FrontEndLoadTests)

BOOST_FIXTURE_TEST_CASE(EmptyBrowserHasNoLoadActionAndOneBackReturnsHome, LoadFixture)
{
    enter(0);
    BOOST_TEST(page().GetCatalog().entries.empty());
    BOOST_TEST(!page().getCtrl<ctrlButton>(dskFrontEndLoad::ID_Load)->getEnabled());
    BOOST_TEST(focusedId(0) == dskFrontEndLoad::ID_Refresh);
    BOOST_TEST(page().getCtrl<ctrlText>(dskFrontEndLoad::ID_Status)->getText() == "No saved games");
    press(pad, PadButton::A);
    WINDOWMANAGER.msgKeyDown(KeyEvent(KeyType::Return));
    BOOST_TEST(WINDOWMANAGER.getTopMostWindow() == nullptr);
    press(pad, PadButton::B);
    frame();
    BOOST_TEST_REQUIRE(desktopAs<dskHome>());
    BOOST_TEST(focusedId(0) == dskHome::ID_Load);
}

BOOST_FIXTURE_TEST_CASE(PadBrowsesAllRowsAndDetailsTrackTheSelectedIdentity, LoadFixture)
{
    enter(80);
    BOOST_TEST(focusedId(0) == dskFrontEndLoad::ID_Saves);
    BOOST_TEST(page().GetSelectedPath() == saves / "save79.sav");
    BOOST_TEST(page().getCtrl<ctrlText>(dskFrontEndLoad::ID_Map)->getText() == "Map 79");
    BOOST_TEST(page().getCtrl<ctrlText>(dskFrontEndLoad::ID_Players)->getText() == "1 human tribes, 1 AI tribes");
    BOOST_TEST(page().getCtrl<ctrlText>(dskFrontEndLoad::ID_Preview)->getText() == "No preview stored");
    pressN(pad, PadButton::DpadDown, 79);
    BOOST_TEST(page().GetSelectedPath() == saves / "save0.sav");
    BOOST_TEST(page().getCtrl<ctrlText>(dskFrontEndLoad::ID_Map)->getText() == "Map 0");
    BOOST_TEST(page().getCtrl<ctrlText>(dskFrontEndLoad::ID_Names)->getText() == "Player 0, AI 0");
    pressN(pad, PadButton::DpadUp, 79);
    BOOST_TEST(page().GetSelectedPath() == saves / "save79.sav");
}

BOOST_FIXTURE_TEST_CASE(RefreshKeepsASelectionWhenNewerFilesAppearAndRecoversAfterRemoval, LoadFixture)
{
    enter();
    press(pad, PadButton::DpadDown);
    BOOST_TEST_REQUIRE(page().GetSelectedPath() == saves / "save1.sav");
    makeMetadata(saves / "newer.sav", 100);
    press(pad, PadButton::RightShoulder);
    press(pad, PadButton::RightShoulder);
    BOOST_TEST_REQUIRE(focusedId(0) == dskFrontEndLoad::ID_Refresh);
    press(pad, PadButton::A);
    BOOST_TEST(page().GetSelectedPath() == saves / "save1.sav");
    boost::filesystem::remove(saves / "save1.sav");
    press(pad, PadButton::A);
    BOOST_TEST(page().GetSelectedPath() == saves / "newer.sav");
    for(const auto& file : boost::filesystem::directory_iterator(saves))
        boost::filesystem::remove(file.path());
    press(pad, PadButton::A);
    BOOST_TEST(page().GetSelectedPath().empty());
    BOOST_TEST(!page().getCtrl<ctrlButton>(dskFrontEndLoad::ID_Load)->getEnabled());
    BOOST_TEST(!page().getCtrl<ctrlText>(dskFrontEndLoad::ID_Map)->isVisible());
}

BOOST_FIXTURE_TEST_CASE(PhysicalSelectionAndRefreshReplacePreviewsWithoutLoadingAWorld, LoadFixture)
{
    enter();
    const auto path = saves / "save2.sav";
    {
        BinaryFile file;
        BOOST_TEST_REQUIRE(file.open(path, OpenFileMode::WriteAppend));
        // An intentionally invalid world: the browser must skip it, not deserialize it.
        file.writeUnsignedInt(4);
        file.writeUnsignedInt(0x12345678);
    }
    libsiedler2::PixelBufferBGRA pixels(frontend::savePreviewWidth, frontend::savePreviewHeight,
                                        libsiedler2::ColorBGRA(0xFF13579B));
    BOOST_TEST_REQUIRE(frontend::AppendSavePreview(path, pixels));
    BOOST_TEST(!page().HasPreview()); // No eager rescan of an open row.
    press(pad, PadButton::DpadDown);
    BOOST_TEST(page().GetSelectedPath() == saves / "save1.sav");
    BOOST_TEST(!page().HasPreview());
    press(pad, PadButton::DpadUp);
    BOOST_TEST(page().GetSelectedPath() == path);
    BOOST_TEST(page().HasPreview());
    BOOST_TEST(!page().getCtrl<ctrlText>(dskFrontEndLoad::ID_Preview)->isVisible());
    BOOST_TEST((GAMECLIENT.getState() == ClientState::Stopped));
    WINDOWMANAGER.msgKeyDown(KeyEvent(KeyType::Down));
    frame();
    BOOST_TEST(!page().HasPreview());
    BOOST_TEST(page().getCtrl<ctrlText>(dskFrontEndLoad::ID_Preview)->isVisible());
    auto* table = page().getCtrl<ctrlTable>(dskFrontEndLoad::ID_Saves);
    const int rowHeight = NormalFont->getHeight();
    MouseCoords mouse(table->getDrawPos() + DrawPoint(20, rowHeight + 10 + rowHeight / 2));
    WINDOWMANAGER.msgMouseMove(mouse);
    mouse.ldown = true;
    WINDOWMANAGER.msgLeftDown(mouse);
    mouse.ldown = false;
    WINDOWMANAGER.msgLeftUp(mouse);
    frame();
    BOOST_TEST_REQUIRE(page().GetSelectedPath() == path);
    BOOST_TEST(page().HasPreview());
    makeMetadata(path, 2); // Overwrite removes the old trailer, including at the same identity.
    press(pad, PadButton::RightShoulder);
    press(pad, PadButton::RightShoulder);
    BOOST_TEST_REQUIRE(focusedId(0) == dskFrontEndLoad::ID_Refresh);
    press(pad, PadButton::A);
    BOOST_TEST(page().GetSelectedPath() == path);
    BOOST_TEST(!page().HasPreview());
    BOOST_TEST(page().getCtrl<ctrlText>(dskFrontEndLoad::ID_Preview)->isVisible());
    for(const auto& file : boost::filesystem::directory_iterator(saves))
        boost::filesystem::remove(file.path());
    press(pad, PadButton::A);
    BOOST_TEST(!page().HasPreview());
    BOOST_TEST(!page().getCtrl<ctrlText>(dskFrontEndLoad::ID_Preview)->isVisible());
}

BOOST_FIXTURE_TEST_CASE(DeletedAndIncompleteSavesFailOnTheBrowserWithoutSwitchingToMaps, LoadFixture)
{
    enter();
    boost::filesystem::remove(page().GetSelectedPath());
    press(pad, PadButton::A);
    BOOST_TEST_REQUIRE(desktopAs<dskFrontEndLoad>());
    BOOST_TEST(page().GetCatalog().entries.size() == 2u);
    closeError();
    // Metadata can become truncated while this page is still open.
    {
        boost::nowide::ofstream file(page().GetSelectedPath().string(), std::ios::binary);
        file << "broken now";
    }
    press(pad, PadButton::A);
    BOOST_TEST_REQUIRE(desktopAs<dskFrontEndLoad>());
    closeError();
    BOOST_TEST((GAMECLIENT.getState() == ClientState::Stopped));
}

BOOST_FIXTURE_TEST_CASE(MouseAndKeyboardChooseSavesAndEscapeReturnsToHome, LoadFixture)
{
    enter();
    disconnect(pad);
    frame();
    WINDOWMANAGER.msgKeyDown(KeyEvent(KeyType::Down));
    BOOST_TEST(page().GetSelectedPath() == saves / "save1.sav");
    {
        const auto* table = page().getCtrl<ctrlTable>(dskFrontEndLoad::ID_Saves);
        const int rowHeight = NormalFont->getHeight();
        MouseCoords mouse(table->getDrawPos() + DrawPoint(20, rowHeight + 10 + (2 * rowHeight) + (rowHeight / 2)));
        WINDOWMANAGER.msgMouseMove(mouse);
        mouse.ldown = true;
        WINDOWMANAGER.msgLeftDown(mouse);
        mouse.ldown = false;
        WINDOWMANAGER.msgLeftUp(mouse);
        frame();
        BOOST_TEST(page().GetSelectedPath() == saves / "save0.sav");
    }
    WINDOWMANAGER.msgKeyDown(KeyEvent(KeyType::Up));
    WINDOWMANAGER.msgKeyDown(KeyEvent(KeyType::Up));
    BOOST_TEST(page().GetSelectedPath() == saves / "save2.sav");
    click(*page().getCtrl<Window>(dskFrontEndLoad::ID_Refresh));
    BOOST_TEST(page().GetSelectedPath() == saves / "save2.sav");
    {
        boost::nowide::ofstream file(page().GetSelectedPath().string(), std::ios::binary);
        file << "broken now";
    }
    WINDOWMANAGER.msgKeyDown(KeyEvent(KeyType::Return));
    frame();
    closeError();
    {
        boost::nowide::ofstream file(page().GetSelectedPath().string(), std::ios::binary);
        file << "broken now";
    }
    click(*page().getCtrl<Window>(dskFrontEndLoad::ID_Load));
    closeError();
    WINDOWMANAGER.msgKeyDown(KeyEvent(KeyType::Escape));
    frame();
    BOOST_TEST_REQUIRE(desktopAs<dskHome>());
}

BOOST_FIXTURE_TEST_CASE(ClassicLoadStillUsesItsOriginalDialog, LoadFixture)
{
    dskSinglePlayer::prepareLoadGame();
    frame();
    BOOST_TEST(dynamic_cast<iwLoad*>(WINDOWMANAGER.getTopMostWindow()) != nullptr);
    BOOST_TEST(desktopAs<dskFrontEndLoad>() == nullptr);
}

BOOST_FIXTURE_TEST_CASE(SoloWorldWithLegacyPlayerHeaderResumesWithTwoJoinedPlayersAndKeepsAiTribes, ResumeFixture)
{
    checked([&] { openAndLoad(2, false); });
}

BOOST_FIXTURE_TEST_CASE(ContinueResumesSoloWorldWithLegacyPlayerHeaderAndFourPlayers, ResumeFixture)
{
    checked([&] { openAndLoad(4, true); });
}

BOOST_FIXTURE_TEST_CASE(UpstreamSaveResumesWithTwoJoinedPlayersAndKeepsItsAiTribes, ResumeFixture)
{
    checked([&] { openAndLoad(2, false, Slot1::Saved, true); });
}

BOOST_FIXTURE_TEST_CASE(ContinueResumesUpstreamSaveWithFourPlayers, ResumeFixture)
{
    checked([&] { openAndLoad(4, true, Slot1::Saved, true); });
}

BOOST_FIXTURE_TEST_CASE(OwnSlotSaveGivesTheFormerLocalTribeARealAiOnThePartyPage, ResumeFixture)
{
    checked([&] { openAndLoad(2, false, Slot1::FormerLocal); });
}

BOOST_FIXTURE_TEST_CASE(NetworkSaveGivesThePastHumanTribeARealAiAndStarts, ResumeFixture)
{
    checked([&] { openAndLoad(2, false, Slot1::PastHuman); });
}

BOOST_FIXTURE_TEST_CASE(DeletedContinueTargetDoesNotStartAnotherSave, LoadFixture)
{
    makeMetadata(saves / "older.sav", 1);
    makeMetadata(saves / "newest.sav", 2);
    dskHome::ForgetLastChoice();
    WINDOWMANAGER.switchTo(dskHome::create());
    frame();
    pickUp(pad);
    boost::filesystem::remove(saves / "newest.sav");
    chooseHome(dskHome::ID_Continue);
    BOOST_TEST_REQUIRE(desktopAs<dskFrontEndLoad>());
    BOOST_TEST(page().GetSelectedPath() == saves / "older.sav");
    BOOST_TEST((GAMECLIENT.getState() == ClientState::Stopped));
    closeError();
    // Reactivation after acknowledgement must not repeat Continue's automatic attempt.
    frame();
    BOOST_TEST(WINDOWMANAGER.getTopMostWindow() == nullptr);
    press(pad, PadButton::B);
    frame();
    BOOST_TEST_REQUIRE(desktopAs<dskHome>());
    BOOST_TEST(focusedId(0) == dskHome::ID_Continue);
}

BOOST_FIXTURE_TEST_CASE(LayoutKeepsTheListDetailsAndActionsAboveTheFooter, LoadFixture)
{
    const auto savedVideo = SETTINGS.video;
    const auto savedSize = VIDEODRIVER.getWindowSize();
    const auto savedMode = VIDEODRIVER.getDisplayMode();
    const auto savedScale = VIDEODRIVER.getGuiScale().percent();
    const auto savedReference = VIDEODRIVER.getUiReferenceHeight();
    const auto restore = [&] {
        WINDOWMANAGER.switchTo(std::make_unique<Desktop>(nullptr));
        frame();
        VIDEODRIVER.setUiReferenceHeight(savedReference);
        VIDEODRIVER.setGuiScalePercent(savedScale);
        VIDEODRIVER.resizeScreen(savedSize, savedMode);
        SETTINGS.video = savedVideo;
        BOOST_TEST((SETTINGS.video.windowedSize == savedVideo.windowedSize));
        BOOST_TEST(SETTINGS.video.guiScale == savedVideo.guiScale);
        BOOST_TEST((VIDEODRIVER.getWindowSize() == savedSize));
    };
    const auto checkedLayout = [&](const auto& body) {
        try
        {
            body();
        } catch(...)
        {
            restore();
            throw;
        }
        restore();
    };
    checkedLayout([&] {
        enter(80);
        for(const VideoMode size : {VideoMode(800, 600), VideoMode(1280, 800), VideoMode(800, 480)})
        {
            VIDEODRIVER.setUiReferenceHeight(0);
            VIDEODRIVER.setGuiScalePercent(100);
            VIDEODRIVER.resizeScreen(size, DisplayMode::Windowed);
            frame();
            const Rect& area = page().GetFrame().content;
            const Rect& preview = page().GetPreviewArea();
            BOOST_TEST(preview.getSize().x > 0u);
            BOOST_TEST(preview.getSize().y > 0u);
            BOOST_TEST((preview.left >= area.left && preview.right <= area.right && preview.top >= area.top
                        && preview.bottom <= area.bottom));
            BOOST_TEST(preview.top >= page().getCtrl<Window>(dskFrontEndLoad::ID_Names)->getBoundaryRect().bottom);
            BOOST_TEST(preview.bottom < page().getCtrl<Window>(dskFrontEndLoad::ID_Coop)->getBoundaryRect().top);
            for(unsigned id = dskFrontEndLoad::ID_Saves; id <= dskFrontEndLoad::ID_Coop; ++id)
            {
                const auto* control = page().getCtrl<Window>(id);
                BOOST_TEST_REQUIRE(control);
                const Rect rect = control->getBoundaryRect();
                BOOST_TEST((rect.left >= area.left && rect.right <= area.right && rect.top >= area.top
                            && rect.bottom <= area.bottom));
            }
            press(pad, PadButton::DpadDown);
            BOOST_TEST(focusedId(0) == dskFrontEndLoad::ID_Saves);
        }
    });
    bool reachedProbe = false;
    BOOST_CHECK_THROW(checkedLayout([&] {
                          WINDOWMANAGER.switchTo(
                            dskFrontEndPage::create([] { return std::make_unique<dskFrontEndLoad>(); }));
                          frame();
                          VIDEODRIVER.resizeScreen(VideoMode(1280, 800), DisplayMode::Windowed);
                          BOOST_TEST_REQUIRE(desktopAs<dskFrontEndLoad>());
                          reachedProbe = true;
                          cleanupProbe();
                      }),
                      std::runtime_error);
    BOOST_TEST(reachedProbe);
}

BOOST_FIXTURE_TEST_CASE(ExceptionalCleanupReachesTheConnectingProbeAndRestoresThePort, ResumeFixture)
{
    bool reachedProbe = false;
    BOOST_CHECK_THROW(checked([&] {
                          saveSolo();
                          joinParty(2);
                          SETTINGS.server.localPort = static_cast<uint16_t>(rttr::test::randomValue(1024, 49151));
                          chooseHome(dskHome::ID_Load);
                          press(pad, PadButton::A);
                          BOOST_TEST_REQUIRE(dynamic_cast<iwConnecting*>(WINDOWMANAGER.getTopMostWindow()));
                          reachedProbe = true;
                          cleanupProbe();
                      }),
                      std::runtime_error);
    BOOST_TEST(reachedProbe);
    BOOST_TEST((GAMECLIENT.getState() == ClientState::Stopped));
    BOOST_TEST(SETTINGS.server.localPort == savedPort);
    BOOST_TEST(WINDOWMANAGER.getTopMostWindow() == nullptr);
}

BOOST_FIXTURE_TEST_CASE(NetworkSaveSelectionUsesTheMaskedHostFormAndRealSavedLobby, ResumeFixture)
{
    checked([&] {
        saveSolo(Slot1::PastHuman);
        joinParty(1);
        WINDOWMANAGER.switchTo(dskFrontEndPage::create(
          [] { return std::make_unique<dskFrontEndLoad>(boost::filesystem::path{}, ServerType::Direct); }));
        frame();
        BOOST_TEST_REQUIRE(desktopAs<dskFrontEndLoad>());
        press(pad, PadButton::A);
        frame();
        auto* form = desktopAs<dskFrontEndHost>();
        BOOST_TEST_REQUIRE(form);
        const auto backup = savedGame.string() + ".backup";
        boost::filesystem::rename(savedGame, backup);
        auto* start = form->getCtrl<Window>(dskFrontEndHost::ID_Start);
        auto clickStart = [&] {
            MouseCoords mouse(start->getDrawPos() + Position(start->getSize() / 2u));
            WINDOWMANAGER.msgMouseMove(mouse);
            mouse.ldown = true;
            WINDOWMANAGER.msgLeftDown(mouse);
            mouse.ldown = false;
            WINDOWMANAGER.msgLeftUp(mouse);
            frame();
        };
        clickStart();
        BOOST_TEST(form->getCtrl<ctrlText>(dskFrontEndHost::ID_Status)->getText()
                   == "The specified file couldn't be loaded!");
        BOOST_TEST((GAMECLIENT.getState() == ClientState::Stopped));
        boost::filesystem::rename(backup, savedGame);
        // Reuse the port the fixture has already hosted successfully; saveSolo stopped its server.
        clickStart();
        // F7e: a network save we host gets the full-screen party page too.
        BOOST_TEST_REQUIRE(until([] { return desktopAs<dskParty>() != nullptr; }));
        auto* party = desktopAs<dskParty>();
        BOOST_TEST_REQUIRE(party->IsOnline());
        BOOST_TEST(GAMECLIENT.isHost());
        const auto lobby = GAMECLIENT.getGameLobby();
        BOOST_TEST(lobby->isSavegame());
        // The past human's tribe stays open for whoever joins (a local party would give it an AI right away).
        BOOST_TEST((lobby->getPlayer(1).ps == PlayerState::Free));
        BOOST_TEST(party->getCtrl<ctrlLobbyPlayerCard>(dskParty::ID_Net + 1)->getText()
                   == "Open: waiting for a player");
        for(unsigned i = 2; i < savedPlayers.size(); ++i)
        {
            const auto& player = lobby->getPlayer(i);
            BOOST_TEST((player.ps == savedPlayers[i].ps));
            BOOST_TEST((player.nation == savedPlayers[i].nation));
            BOOST_TEST(player.color == savedPlayers[i].color);
        }
        // Whoever joins without a free tribe plays the host's saved tribe together with it; the saved values stay.
        BOOST_TEST_REQUIRE(until([] { return GAMECLIENT.AreCoopMembersAllowed(); }));
        const unsigned me = GAMECLIENT.getPlayerId();
        const auto& own = party->getCtrl<ctrlLobbyPlayerCard>(dskParty::ID_Net + me)->GetModel();
        for(unsigned row = 0; row < 3; ++row)
            BOOST_TEST(own.GetSnapshot().lockReasons[row] == "Saved game");
        // Start: the open tribe nobody took plays on as a computer player, and the game loads with it.
        // Only the loading screen is bypassed: the mock data cannot draw original S2 resources.
        GAMECLIENT.setInterface(&ci());
        press(pad, PadButton::Start);
        BOOST_TEST_REQUIRE(until([] { return GAMECLIENT.getState() == ClientState::Loading; }));
        BOOST_TEST((lobby->getPlayer(1).ps == PlayerState::AI));
        BOOST_TEST((lobby->getPlayer(1).aiInfo.type == AI::Type::Default));
    });
}

// ROADMAP 13c: a replay stopped at some frame plays on as a new game. The save it writes holds exactly the replayed
// world at that frame (same serialized world and GF after loading), the recorded tribe gets the players who join now
// (two here, the recording had one), the recorded computer tribe stays a computer, and the game runs on in sync.
BOOST_FIXTURE_TEST_CASE(AReplayPlaysOnFromAnyFrameAsANewGameWithTheSameWorld, ResumeFixture)
{
    checked([&] {
        // Record: one human, one dummy AI, a locked slot; the human changes the military settings once
        hostAndEnterLobby();
        const unsigned numPlayers = GAMECLIENT.getGameLobby()->getNumPlayers();
        for(unsigned i = 1; i < numPlayers; ++i)
            lobby().setPlayerState(i, i == 1 ? PlayerState::AI : PlayerState::Locked, AI::Info(AI::Type::Dummy));
        BOOST_TEST_REQUIRE(until([] { return GAMECLIENT.getGameLobby()->getPlayer(1).ps == PlayerState::AI; }));
        startGame();
        const MilitarySettings military{{1, 2, 3, 4, 5, 6, 7, 8}};
        BOOST_TEST_REQUIRE(GAMECLIENT.GetGCFactory(0)->ChangeMilitary(military));
        pumpUntilGF(GAMECLIENT.getGFNumber() + 60u);
        const auto recording = RTTRCONFIG.expandPath(s25::folders::replays) / GAMECLIENT.getReplayFilename();
        const std::string mapTitle = GAMECLIENT.getMapTitle();
        GAMECLIENT.stop();
        GAMESERVER.stop();
        BOOST_TEST_REQUIRE(boost::filesystem::is_regular_file(recording));

        // Not in a game, nothing to play on from
        BOOST_TEST(!frontend::CanPlayOnFromReplay());
        BOOST_TEST(!frontend::PlayOnFromReplay());

        joinParty(2);

        // Watch the replay up to some frame in the middle and stop there
        GAMECLIENT.setInterface(&ci());
        BOOST_TEST_REQUIRE(GAMECLIENT.startReplay(recording));
        BOOST_TEST(GAMECLIENT.getMapTitle() == mapTitle);
        BOOST_TEST(!frontend::CanPlayOnFromReplay()); // still loading
        GAMECLIENT.gameLoaded();
        BOOST_TEST_REQUIRE(until([] { return GAMECLIENT.getState() == ClientState::Game; }));
        BOOST_TEST(!frontend::CanPlayOnFromReplay()); // the world has not run its start yet
        GAMECLIENT.onGameStart();
        GAMECLIENT.setPause(false);
        BOOST_TEST_REQUIRE(until([] { return GAMECLIENT.getGFNumber() >= 30u; }));
        GAMECLIENT.setPause(true);
        const unsigned replayGF = GAMECLIENT.getGFNumber();
        BOOST_TEST_REQUIRE(replayGF < GAMECLIENT.getLastReplayGF());
        const AsyncChecksum replayChecksum = AsyncChecksum::create(*ci().game);
        SerializedGameData replayWorld;
        replayWorld.makeSnapshot(*ci().game);
        BOOST_TEST_REQUIRE(frontend::CanPlayOnFromReplay());
        const auto expectedSave = frontend::ReplayResumeSavePath();
        BOOST_TEST(expectedSave.filename().string().find(mapTitle + " (replay ") == 0u);
        BOOST_TEST(expectedSave.filename().string().find(':') == std::string::npos);
        SETTINGS.server.localPort = static_cast<uint16_t>(rttr::test::randomValue(1024, 49151));
        {
            rttr::test::TestableGameInterface view(ci().game, GAMECLIENT.getNWFInfo(), GAMECLIENT.getPlayerId(), false);
            // Offered in the controller's Back menu
            iwPadSystemMenu menu(view, view.GetPlayerView(0), DrawPoint(0, 0));
            BOOST_TEST_REQUIRE(menu.getCtrl<ctrlTextButton>(iwPadSystemMenu::ID_PLAY_ON));
            BOOST_TEST(menu.getCtrl<ctrlTextButton>(iwPadSystemMenu::ID_PLAY_ON)->getText() == "Play on from here");
            // ... and in the replay's skip window (J), whose button is pressed here
            iwSkipGFs skip(view.GetPlayerView(0).getView());
            const auto buttons = skip.getCtrls<ctrlTextButton>();
            const auto playOn = std::find_if(buttons.begin(), buttons.end(),
                                             [](const ctrlTextButton* b) { return b->getText() == "Play on from here"; });
            BOOST_TEST_REQUIRE((playOn != buttons.end()));
            static_cast<Window&>(skip).msgButtonClick((*playOn)->getID()); // what a click does
        }
        GAMECLIENT.setInterface(&ci());
        BOOST_TEST(!GAMECLIENT.isReplayModeOn());
        BOOST_TEST(!frontend::PlayOnFromReplay()); // not twice
        BOOST_TEST_REQUIRE(boost::filesystem::is_regular_file(expectedSave));
        {
            Savegame save;
            BOOST_TEST_REQUIRE(save.load(expectedSave, SaveGameDataToLoad::HeaderAndSettings));
            BOOST_TEST(save.start_gf == replayGF);
            BOOST_TEST(save.getMapName() == mapTitle);
            BOOST_TEST_REQUIRE(save.getNumPlayers() == numPlayers);
            BOOST_TEST(save.getPlayer(0).isHuman());
            BOOST_TEST((save.getPlayer(1).ps == PlayerState::AI));
        }
        // Home takes the arrival: the save's page loads that save straight away and leads to its party page
        BOOST_TEST_REQUIRE(until([] {
            return desktopAs<dskParty>() != nullptr || dynamic_cast<iwMsgbox*>(WINDOWMANAGER.getTopMostWindow());
        }));
        BOOST_TEST_REQUIRE(desktopAs<dskParty>());
        BOOST_TEST_REQUIRE(GAMECLIENT.getGameLobby()->isSavegame());
        BOOST_TEST(until([] { return GAMECLIENT.GetSharedLocalViews() == 1u; }));
        BOOST_TEST((GAMECLIENT.getGameLobby()->getPlayer(1).ps == PlayerState::AI));

        GAMECLIENT.setInterface(&ci());
        press(pad, PadButton::Start);
        BOOST_TEST_REQUIRE(until([] { return GAMECLIENT.getState() == ClientState::Loading; }));
        GAMECLIENT.gameLoaded();
        BOOST_TEST_REQUIRE(until([] { return GAMECLIENT.getState() == ClientState::Game; }));
        BOOST_TEST(!GAMECLIENT.isReplayModeOn());
        // The new game starts with exactly the replayed world
        BOOST_TEST(GAMECLIENT.getGFNumber() == replayGF);
        // Byte for byte the replayed world. The checksum's random part differs: like every loaded save the game
        // gets a new random seed from the server (the same on every machine of an online game).
        {
            SerializedGameData loadedWorld;
            loadedWorld.makeSnapshot(*ci().game);
            BOOST_TEST_REQUIRE(loadedWorld.getLength() == replayWorld.getLength());
            BOOST_TEST(std::equal(loadedWorld.getData(), loadedWorld.getData() + loadedWorld.getLength(),
                                  replayWorld.getData()));
        }
        const AsyncChecksum loadedChecksum = AsyncChecksum::create(*ci().game);
        BOOST_TEST(loadedChecksum.objCt == replayChecksum.objCt);
        BOOST_TEST(loadedChecksum.objIdCt == replayChecksum.objIdCt);
        BOOST_TEST(loadedChecksum.eventCt == replayChecksum.eventCt);
        BOOST_TEST(loadedChecksum.evInstanceCt == replayChecksum.evInstanceCt);
        for(unsigned i = 0; i < military.size(); ++i)
            BOOST_TEST(world().getPlayer(0).getMilitarySetting(i) == military[i]);
        GAMECLIENT.onGameStart();
        const unsigned target = GAMECLIENT.getGFNumber() + 20;
        BOOST_TEST_REQUIRE(until([target] { return GAMECLIENT.getGFNumber() >= target; }));
        BOOST_TEST(ci().numErrors == 0u);
        BOOST_TEST(ci().numAsync == 0u);
    });
}

BOOST_AUTO_TEST_SUITE_END()
