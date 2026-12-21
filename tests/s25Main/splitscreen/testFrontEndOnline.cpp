// Copyright (C) 2026 s25coop contributors
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "GameLobby.h"
#include "JoinPlayerInfo.h"
#include "Loader.h"
#include "LocalGameFixture.h"
#include "MenuPadFixture.h"
#include "RTTR_Version.h"
#include "RttrConfig.h"
#include "controls/ctrlButton.h"
#include "controls/ctrlChat.h"
#include "controls/ctrlCheck.h"
#include "controls/ctrlComboBox.h"
#include "controls/ctrlConnectionProgress.h"
#include "controls/ctrlEdit.h"
#include "controls/ctrlLobbyPlayerCard.h"
#include "controls/ctrlPercent.h"
#include "controls/ctrlTable.h"
#include "controls/ctrlText.h"
#include "controls/ctrlTextButton.h"
#include "controls/ctrlTextDeepening.h"
#include "desktops/dskFrontEndConnect.h"
#include "desktops/dskFrontEndHost.h"
#include "desktops/dskFrontEndInternet.h"
#include "desktops/dskFrontEndLan.h"
#include "desktops/dskFrontEndMaps.h"
#include "desktops/dskFrontEndOnline.h"
#include "desktops/dskHome.h"
#include "desktops/dskMultiPlayer.h"
#include "desktops/dskParty.h"
#include "desktops/dskTitle.h"
#include "driver/KeyEvent.h"
#include "driver/MouseCoords.h"
#include "files.h"
#include "helpers/format.hpp"
#include "ingameWindows/iwControllerKeyboard.h"
#include "ingameWindows/iwDirectIPCreate.h"
#include "ingameWindows/iwLobbyConnect.h"
#include "ingameWindows/iwMsgbox.h"
#include "mygettext/mygettext.h"
#include "network/GameMessage_Chat.h"
#include "network/GameMessages.h"
#include "warpzone/WarpzoneBridge.h"
#include "gameTypes/CompressedData.h"
#include "gameData/LanDiscoveryCfg.h"
#include "rttr/test/ConfigOverride.hpp"
#include "rttr/test/TmpFolder.hpp"
#include "s25util/MessageQueue.h"
#include "s25util/Serializer.h"
#include "s25util/Socket.h"
#include "s25util/SocketSet.h"
#include <boost/filesystem.hpp>
#include <boost/test/unit_test.hpp>
#include <algorithm>
#include <cstdlib>
#include <optional>
#include <stdexcept>
#include <thread>

namespace {
using Page = dskFrontEndConnect;
using Online = dskFrontEndOnline;
constexpr PadDeviceId pad = 241;
constexpr PadDeviceId other = 242;

[[noreturn]] void onlineCleanupProbe()
{
    throw std::runtime_error("online cleanup probe");
}

struct OnlineFixture : rttr::test::MenuPadFixture
{
    rttr::test::TmpFolder userData;
    rttr::test::ConfigOverride userOverride{"USERDATA", userData};
    rttr::test::ConfigOverride gameOverride{"GAME", userData};
    const decltype(SETTINGS.server) savedServer = SETTINGS.server;
    const decltype(SETTINGS.proxy) savedProxy = SETTINGS.proxy;
    const decltype(SETTINGS.video) savedVideo = SETTINGS.video;
    const VideoMode savedSize = VIDEODRIVER.getWindowSize();
    const DisplayMode savedMode = VIDEODRIVER.getDisplayMode();
    const unsigned savedScale = VIDEODRIVER.getGuiScale().percent();
    const unsigned savedReference = VIDEODRIVER.getUiReferenceHeight();
    bool cleaned = false;

    OnlineFixture()
    {
        SETTINGS.proxy.type = ProxyType::None;
        SETTINGS.server.lastIP = "127.0.0.1";
        SETTINGS.server.localPort = 2105;
        SETTINGS.server.ipv6 = false;
        LOADER.LoadDummyLanguageFiles();
    }
    void cleanup()
    {
        WINDOWMANAGER.switchTo(std::make_unique<Desktop>(nullptr));
        frame();
        GAMECLIENT.stop();
        GAMESERVER.stop();
        SETTINGS.server = savedServer;
        SETTINGS.proxy = savedProxy;
        VIDEODRIVER.setUiReferenceHeight(savedReference);
        VIDEODRIVER.setGuiScalePercent(savedScale);
        VIDEODRIVER.resizeScreen(savedSize, savedMode);
        SETTINGS.video = savedVideo;
        dskHome::ForgetLastChoice();
        cleaned = true;
    }
    template<class F>
    void checked(F&& body)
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
        BOOST_TEST(SETTINGS.server.lastIP == savedServer.lastIP);
        BOOST_TEST(SETTINGS.server.localPort == savedServer.localPort);
        BOOST_TEST(SETTINGS.server.ipv6 == savedServer.ipv6);
        BOOST_TEST((SETTINGS.video.windowedSize == savedVideo.windowedSize));
    }
    static Page& page()
    {
        auto* result = desktopAs<Page>();
        BOOST_TEST_REQUIRE(result);
        return *result;
    }
    void focus(unsigned id)
    {
        for(unsigned i = 0; i < 24 && focusedId(0) != id; ++i)
            press(pad, focusedId(0) < id ? PadButton::RightShoulder : PadButton::LeftShoulder);
        BOOST_TEST_REQUIRE(focusedId(0) == id);
    }
    void choose(unsigned id)
    {
        focus(id);
        press(pad, PadButton::A);
        frame();
    }
    void enter(bool join = true)
    {
        dskHome::ForgetLastChoice();
        WINDOWMANAGER.switchTo(dskHome::create());
        frame();
        pickUp(pad);
        choose(dskHome::ID_Online);
        BOOST_TEST_REQUIRE(desktopAs<Online>());
        if(join)
        {
            choose(Online::ID_Join);
            BOOST_TEST_REQUIRE(desktopAs<Page>());
        }
    }
    void click(Window& control)
    {
        MouseCoords mouse(control.getDrawPos() + Position(control.getSize() / 2u));
        WINDOWMANAGER.msgMouseMove(mouse);
        mouse.ldown = true;
        WINDOWMANAGER.msgLeftDown(mouse);
        mouse.ldown = false;
        WINDOWMANAGER.msgLeftUp(mouse);
        frame();
    }
    void type(unsigned id, const std::u32string& text)
    {
        const auto count = desktop()->getCtrl<ctrlEdit>(id)->getText().size();
        click(*desktop()->getCtrl<ctrlEdit>(id));
        WINDOWMANAGER.msgKeyDown(KeyEvent(KeyType::End));
        for(unsigned i = 0; i < count; ++i)
            WINDOWMANAGER.msgKeyDown(KeyEvent(KeyType::Backspace));
        for(const auto character : text)
            WINDOWMANAGER.msgKeyDown(KeyEvent(character));
    }
    static dskFrontEndLan& lan()
    {
        auto* result = desktopAs<dskFrontEndLan>();
        BOOST_TEST_REQUIRE(result);
        return *result;
    }
    void enterLan()
    {
        enter(false);
        choose(Online::ID_Lan);
        BOOST_TEST_REQUIRE(desktopAs<dskFrontEndLan>());
    }
    void advertise(uint16_t port = 2345, const std::string& name = "Fixture LAN",
                   const std::string& revision = rttr::version::getRevision(), bool active = true,
                   bool malformed = false, unsigned frames = 10)
    {
        LANDiscoveryBase::Info packet{};
        packet.getMagic() = LAN_DISCOVERY_CFG.magicResponse;
        packet.getVersion() = LAN_DISCOVERY_CFG.version;
        packet.getIsActive() = active ? 1 : 0;
        LanGameInfo info{name, true, "Fixture map", 1, 4, port, false, "Fixture version", revision};
        Serializer ser;
        info.serialize(ser);
        std::copy_n(ser.getData(), ser.getLength(), packet.getPayload().data());
        if(malformed)
            packet.getPayload().fill(static_cast<char>(0xff));
        Socket sender;
        BOOST_TEST_REQUIRE(sender.create(AF_INET, true));
        // BSD sendto requires the IPv4 address length, not PeerAddr's storage-union size.
        sockaddr_in receiver{};
        receiver.sin_family = AF_INET;
        receiver.sin_port = htons(LAN_DISCOVERY_CFG.portResponse);
        receiver.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        BOOST_TEST_REQUIRE(sendto(sender.getSocket(), packet.data.data(), sizeof(packet), 0,
                                  reinterpret_cast<const sockaddr*>(&receiver), sizeof(receiver))
                           == static_cast<int>(sizeof(packet)));
        for(unsigned i = 0; i < frames; ++i)
        {
            frame();
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    }
    void back()
    {
        press(pad, PadButton::B);
        frame();
    }
};

struct JoinFixture : rttr::test::LocalGameFixture, OnlineFixture
{
    uint16_t port = 0;
    Socket host;
    MessageQueue hostMessages{GameMessage::createGame};
    std::optional<uint8_t> hostSlot;
    bool hostVersion = false;
    bool hostPassword = false;
    bool membersAllowed = false;
    std::vector<std::string> chats;

    void frame() override
    {
        video.tickCount_ += frameMs;
        GAMESERVER.run();
        GAMECLIENT.run();
        WINDOWMANAGER.draw();
    }
    template<class Predicate>
    void await(const Predicate& ready)
    {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        while(!ready() && std::chrono::steady_clock::now() < deadline)
        {
            frame();
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        BOOST_TEST_REQUIRE(ready());
    }
    void server(bool ipv6 = false, ServerType type = ServerType::Direct)
    {
        bool started = false;
        for(unsigned i = 0; i < 10 && !started; ++i)
        {
            GAMESERVER.stop();
            port = static_cast<uint16_t>(rttr::test::randomValue(1024, 49151));
            started = GAMESERVER.start(CreateServerInfo(type, port, "Online test", "secret", ipv6),
                                       MapDescription(mapPath(), MapType::OldMap), "host-secret");
        }
        BOOST_TEST_REQUIRE(started);
    }
    void receiveHost()
    {
        BOOST_TEST_REQUIRE(hostMessages.recvAll(host) >= 0);
        while(!hostMessages.empty())
        {
            const auto msg = hostMessages.pop();
            if(const auto* id = dynamic_cast<const GameMessage_Player_Id*>(msg.get()))
                hostSlot = id->player;
            else if(const auto* version = dynamic_cast<const GameMessage_Server_TypeOK*>(msg.get()))
                hostVersion = version->err_code == GameMessage_Server_TypeOK::StatusCode::Ok;
            else if(const auto* password = dynamic_cast<const GameMessage_Server_Password*>(msg.get()))
                hostPassword = password->password == "true";
            else if(const auto* members = dynamic_cast<const GameMessage_Coop_Members*>(msg.get()))
                membersAllowed = members->allowed;
            else if(const auto* chat = dynamic_cast<const GameMessage_Chat*>(msg.get()))
                chats.push_back(chat->text);
        }
    }
    void send(const GameMessage& message) { BOOST_TEST_REQUIRE(MessageQueue::sendMessage(host, message)); }
    void joinHost(ServerType type = ServerType::Direct)
    {
        BOOST_TEST_REQUIRE(host.connect("127.0.0.1", port, false));
        await([&] {
            receiveHost();
            return hostSlot.has_value();
        });
        send(GameMessage_Server_Type(type, rttr::version::getRevision()));
        await([&] {
            receiveHost();
            return hostVersion;
        });
        send(GameMessage_Server_Password("host-secret"));
        await([&] {
            receiveHost();
            return hostPassword;
        });
        send(GameMessage_Player_Name(0xFF, "Fixture host"));
        CompressedData data;
        unsigned checksum = 0;
        BOOST_TEST_REQUIRE(data.compressFromFile(mapPath(), &checksum));
        send(GameMessage_Map_Checksum(checksum, 0));
        send(GameMessage_Coop_AllowMembers(true));
        await([&] {
            receiveHost();
            return membersAllowed;
        });
    }
    void fill(const std::u32string& password = U"secret", bool ipv6 = false)
    {
        enter();
        // The existing resolver's localhost path reaches IPv6 loopback even without a global IPv6 interface.
        type(Page::ID_Host, ipv6 ? U"localhost" : U"127.0.0.1");
        const std::string portText = std::to_string(port);
        type(Page::ID_Port, std::u32string(portText.begin(), portText.end()));
        type(Page::ID_Password, password);
        if(ipv6)
            choose(Page::ID_Ipv6);
    }
    /// What a co-player of `leader` sees: every card read-only, no Start or co-play button, who it plays with, chat.
    void checkCoPlayerPage(const unsigned leader)
    {
        auto& party = *desktopAs<dskParty>();
        BOOST_TEST_REQUIRE(party.IsOnline());
        const auto lobby = GAMECLIENT.getGameLobby();
        for(unsigned id = 0; id < lobby->getNumPlayers(); ++id)
            BOOST_TEST(party.getCtrl<ctrlLobbyPlayerCard>(dskParty::ID_Net + id)->IsReadOnly());
        BOOST_TEST(!party.getCtrl<Window>(dskParty::ID_Start)->isVisible());
        BOOST_TEST(!party.getCtrl<Window>(dskParty::ID_Coop)->isVisible());
        // The host's rules can be looked at; closing them does not bring Start back.
        if(auto* rules = party.getCtrl<Window>(dskParty::ID_Rules))
        {
            click(*rules);
            BOOST_TEST_REQUIRE(party.getCtrl<Window>(dskParty::ID_RulesDone)->isVisible());
            click(*party.getCtrl<Window>(dskParty::ID_RulesDone));
            BOOST_TEST(!party.getCtrl<Window>(dskParty::ID_Start)->isVisible());
            BOOST_TEST(party.getCtrl<Window>(dskParty::ID_Net + leader)->isVisible());
        }
        await([&] { return lobby->getPlayer(leader).name == "Fixture host"; });
        frame();
        // F7e2 adds who plays on this screen after it.
        BOOST_TEST(party.getCtrl<ctrlText>(dskParty::ID_Mode)->getText().find(
                     helpers::format(_("You play together with %1%"), "Fixture host"))
                   == 0u);
        // The leader's card names its co-players, us among them.
        await([&] {
            return party.getCtrl<ctrlLobbyPlayerCard>(dskParty::ID_Net + leader)->getText().find(" + ")
                   != std::string::npos;
        });
        // Start belongs to the players: a co-player's does nothing, and nothing changes the leader's readiness.
        const bool readyBefore = lobby->getPlayer(leader).isReady;
        press(pad, PadButton::Start);
        frame();
        BOOST_TEST(lobby->getPlayer(leader).isReady == readyBefore);
        BOOST_TEST(WINDOWMANAGER.getTopMostWindow() == nullptr);
        // The chat stays: a line typed here reaches the host.
        type(dskParty::ID_ChatEdit, U"together");
        WINDOWMANAGER.msgKeyDown(KeyEvent(KeyType::Return));
        await([&] {
            receiveHost();
            return std::find(chats.begin(), chats.end(), "together") != chats.end();
        });
    }
    static std::string lobbyName(unsigned id) { return GAMECLIENT.getGameLobby()->getPlayer(id).name; }
    template<class F>
    void checkedJoin(F&& body)
    {
        try
        {
            body();
        } catch(...)
        {
            host.close();
            cleanup();
            throw;
        }
        host.close();
        cleanup();
        BOOST_TEST((GAMECLIENT.getState() == ClientState::Stopped));
        BOOST_TEST(SETTINGS.server.lastIP == savedServer.lastIP);
    }
};
} // namespace

BOOST_AUTO_TEST_SUITE(FrontEndOnlineTests)

BOOST_FIXTURE_TEST_CASE(FullScreenTrailAndResizeStayInsideTheFrame, OnlineFixture)
{
    checked([&] {
        enter();
        BOOST_TEST(WINDOWMANAGER.getTopMostWindow() == nullptr);
        BOOST_TEST(focusedId(0) == Page::ID_Host);
        for(const VideoMode size :
            {VideoMode(800, 480), VideoMode(800, 600), VideoMode(1024, 640), VideoMode(1280, 800)})
        {
            BOOST_TEST_REQUIRE(VIDEODRIVER.resizeScreen(size, DisplayMode::Windowed));
            frame();
            for(unsigned id = Page::ID_Host; id <= Page::ID_Status; ++id)
            {
                const auto rect = page().getCtrl<Window>(id)->getBoundaryRect();
                const auto& content = page().GetFrame().content;
                BOOST_TEST(rect.left >= content.left);
                BOOST_TEST(rect.right <= content.right);
                BOOST_TEST(rect.top >= content.top);
                BOOST_TEST(rect.bottom <= content.bottom);
            }
        }
        back();
        BOOST_TEST_REQUIRE(desktopAs<Online>());
        BOOST_TEST(focusedId(0) == Online::ID_Join);
        back();
        BOOST_TEST_REQUIRE(desktopAs<dskHome>());
        BOOST_TEST(focusedId(0) == dskHome::ID_Online);
    });
}

BOOST_FIXTURE_TEST_CASE(ControllerFieldsStageCommitCancelAndKeepPasswordsMasked, OnlineFixture)
{
    checked([&] {
        enter();
        pickUp(other);
        for(const unsigned id : {Page::ID_Host, Page::ID_Port, Page::ID_Password})
        {
            focus(id);
            const auto original = page().getCtrl<ctrlEdit>(id)->getText();
            press(pad, PadButton::A);
            auto* keyboard = dynamic_cast<iwControllerKeyboard*>(WINDOWMANAGER.getTopMostWindow());
            BOOST_TEST_REQUIRE(keyboard);
            press(other, PadButton::A);
            press(other, PadButton::Start);
            BOOST_TEST(keyboard->getCtrl<ctrlEdit>(0)->getText() == original);
            press(pad, PadButton::A);
            const auto draft = keyboard->getCtrl<ctrlEdit>(0)->getText();
            BOOST_TEST(draft == original + "1");
            BOOST_TEST(page().getCtrl<ctrlEdit>(id)->getText() == original);
            if(id == Page::ID_Password)
                BOOST_TEST(keyboard->getCtrl<ctrlEdit>(0)->getCtrl<ctrlTextDeepening>(0)->getText() == "*");
            press(pad, PadButton::Start);
            frame();
            BOOST_TEST(WINDOWMANAGER.getTopMostWindow() == nullptr);
            BOOST_TEST(page().getCtrl<ctrlEdit>(id)->getText() == draft);
            BOOST_TEST((GAMECLIENT.getState() == ClientState::Stopped));
        }
        focus(Page::ID_Host);
        const auto original = page().getCtrl<ctrlEdit>(Page::ID_Host)->getText();
        press(pad, PadButton::A);
        auto* keyboard = dynamic_cast<iwControllerKeyboard*>(WINDOWMANAGER.getTopMostWindow());
        BOOST_TEST_REQUIRE(keyboard);
        press(pad, PadButton::A);
        click(*keyboard->getCtrl<Window>(104));
        BOOST_TEST(page().getCtrl<ctrlEdit>(Page::ID_Host)->getText() == original);
        press(pad, PadButton::A);
        disconnect(pad);
        frame();
        BOOST_TEST(WINDOWMANAGER.getTopMostWindow() == nullptr);
    });
}

BOOST_FIXTURE_TEST_CASE(PortValidationNumericInputAndFailedConnectAllowRetry, OnlineFixture)
{
    checked([&] {
        enter();
        for(const std::u32string port : {U"", U"0", U"65536"})
        {
            type(Page::ID_Port, port);
            choose(Page::ID_Connect);
            BOOST_TEST(page().getCtrl<ctrlText>(Page::ID_Status)->getText()
                       == _("Invalid port. The valid port-range is 1 to 65535!"));
            BOOST_TEST((GAMECLIENT.getState() == ClientState::Stopped));
            BOOST_TEST(WINDOWMANAGER.getTopMostWindow() == nullptr);
            BOOST_TEST(page().getCtrl<ctrlButton>(Page::ID_Connect)->getEnabled());
        }
        type(Page::ID_Port, U"1abc");
        BOOST_TEST(page().getCtrl<ctrlEdit>(Page::ID_Port)->getText() == "1");
        type(Page::ID_Host, U"invalid host address");
        choose(Page::ID_Connect);
        BOOST_TEST(page().getCtrl<ctrlText>(Page::ID_Status)->getText() == "Connection failed!");
        BOOST_TEST(WINDOWMANAGER.getTopMostWindow() == nullptr);
        type(Page::ID_Port, U"65535");
        BOOST_TEST(page().getCtrl<ctrlText>(Page::ID_Status)->getText().empty());
        choose(Page::ID_Connect);
        BOOST_TEST(page().getCtrl<ctrlText>(Page::ID_Status)->getText() == "Connection failed!");
        BOOST_TEST(SETTINGS.server.lastIP == "127.0.0.1");
    });
}

BOOST_FIXTURE_TEST_CASE(BackAndReentryStartWithoutThePreviousPassword, OnlineFixture)
{
    checked([&] {
        enter();
        type(Page::ID_Password, U"secret");
        BOOST_TEST(page().getCtrl<ctrlEdit>(Page::ID_Password)->getCtrl<ctrlTextDeepening>(0)->getText() == "******");
        const auto rememberedHost = SETTINGS.server.lastIP;
        const auto rememberedPort = SETTINGS.server.localPort;
        back();
        BOOST_TEST_REQUIRE(desktopAs<Online>());
        choose(Online::ID_Join);
        BOOST_TEST(page().getCtrl<ctrlEdit>(Page::ID_Password)->getText().empty());
        BOOST_TEST(SETTINGS.server.lastIP == rememberedHost);
        BOOST_TEST(SETTINGS.server.localPort == rememberedPort);
    });
}

BOOST_FIXTURE_TEST_CASE(LegacyNetworkHostAndLobbyStayReachableWithProxyGuard, OnlineFixture)
{
    checked([&] {
        enter(false);
        choose(Online::ID_Host);
        BOOST_TEST_REQUIRE(desktopAs<dskFrontEndHost>());
        back();
        BOOST_TEST_REQUIRE(desktopAs<Online>());
        BOOST_TEST(WINDOWMANAGER.getTopMostWindow() == nullptr);
        SETTINGS.proxy.type = ProxyType::Socks4;
        choose(Online::ID_Host);
        BOOST_TEST_REQUIRE(dynamic_cast<iwMsgbox*>(WINDOWMANAGER.getTopMostWindow()));
        back();
        BOOST_TEST_REQUIRE(dynamic_cast<iwMsgbox*>(WINDOWMANAGER.getTopMostWindow()));
        press(pad, PadButton::A);
        frame();
        BOOST_TEST(WINDOWMANAGER.getTopMostWindow() == nullptr);
        SETTINGS.proxy.type = ProxyType::None;
        choose(Online::ID_Internet);
        BOOST_TEST_REQUIRE(desktopAs<dskFrontEndInternet>());
        back();
        BOOST_TEST_REQUIRE(desktopAs<Online>());
        choose(Online::ID_Lan);
        BOOST_TEST_REQUIRE(desktopAs<dskFrontEndLan>());
        back();
        BOOST_TEST_REQUIRE(desktopAs<Online>());
        BOOST_TEST(focusedId(0) == Online::ID_Lan);
        back();
        BOOST_TEST_REQUIRE(desktopAs<dskHome>());
    });
}

BOOST_FIXTURE_TEST_CASE(MouseKeyboardEnterAndEscapeUseTheSamePage, OnlineFixture)
{
    checked([&] {
        enter();
        type(Page::ID_Host, U"localhost");
        WINDOWMANAGER.msgKeyDown(KeyEvent(KeyType::Return));
        BOOST_TEST(page().getCtrl<ctrlEdit>(Page::ID_Port)->hasFocus());
        WINDOWMANAGER.msgKeyDown(KeyEvent(KeyType::Return));
        BOOST_TEST(page().getCtrl<ctrlEdit>(Page::ID_Password)->hasFocus());
        type(Page::ID_Port, U"0");
        click(*page().getCtrl<ctrlEdit>(Page::ID_Password));
        WINDOWMANAGER.msgKeyDown(KeyEvent(KeyType::Return));
        BOOST_TEST(page().getCtrl<ctrlText>(Page::ID_Status)->getText()
                   == _("Invalid port. The valid port-range is 1 to 65535!"));
        click(*page().getCtrl<Window>(Page::ID_Ipv6));
        click(*page().getCtrl<Window>(Page::ID_Coop));
        BOOST_TEST(page().getCtrl<ctrlCheck>(Page::ID_Ipv6)->isChecked());
        BOOST_TEST(page().getCtrl<ctrlCheck>(Page::ID_Coop)->isChecked());
        WINDOWMANAGER.msgKeyDown(KeyEvent(KeyType::Escape));
        frame();
        BOOST_TEST_REQUIRE(desktopAs<Online>());
        click(*desktop()->getCtrl<Window>(Online::ID_btBack));
        BOOST_TEST_REQUIRE(desktopAs<dskHome>());
    });
}

BOOST_FIXTURE_TEST_CASE(RealPasswordHandshakeRetriesThenJoinsTheOnlineLobby, JoinFixture)
{
    checkedJoin([&] {
        server();
        fill(U"wrong");
        choose(Page::ID_Connect);
        BOOST_TEST_REQUIRE(page().getCtrl<ctrlConnectionProgress>(Page::ID_Connection)->IsConnecting());
        BOOST_TEST(!page().getCtrl<ctrlButton>(Page::ID_Connect)->getEnabled());
        await([] { return !page().getCtrl<ctrlConnectionProgress>(Page::ID_Connection)->IsConnecting(); });
        BOOST_TEST(page().getCtrl<ctrlText>(Page::ID_Status)->getText()
                   == clientErrorToStr(ClientError::WrongPassword));
        BOOST_TEST(page().getCtrl<ctrlButton>(Page::ID_Connect)->getEnabled());
        type(Page::ID_Password, U"secret");
        choose(Page::ID_Connect);
        // F7d2: a player who joins from the new menus gets the full-screen party page.
        await([] { return desktopAs<dskParty>() != nullptr; });
        BOOST_TEST((GAMECLIENT.getState() == ClientState::Config));
        BOOST_TEST(!GAMECLIENT.isHost());
        BOOST_TEST(!GAMECLIENT.IsCoopMember());
        BOOST_TEST(SETTINGS.server.lastIP == "127.0.0.1");
    });
}

BOOST_FIXTURE_TEST_CASE(RealIPv6HandshakeAndAbortLeaveTheJoinTrailUsable, JoinFixture)
{
    checkedJoin([&] {
        server(true);
        fill(U"secret", true);
        choose(Page::ID_Connect);
        BOOST_TEST_REQUIRE(page().getCtrl<ctrlConnectionProgress>(Page::ID_Connection)->IsConnecting());
        back();
        BOOST_TEST(!page().getCtrl<ctrlConnectionProgress>(Page::ID_Connection)->IsConnecting());
        BOOST_TEST_REQUIRE(desktopAs<Page>());
        BOOST_TEST(WINDOWMANAGER.getTopMostWindow() == nullptr);
        BOOST_TEST((GAMECLIENT.getState() == ClientState::Stopped));
        BOOST_TEST(page().getCtrl<ctrlButton>(Page::ID_Connect)->getEnabled());
        choose(Page::ID_Connect);
        await([] { return desktopAs<dskParty>() != nullptr; });
        BOOST_TEST(SETTINGS.server.lastIP == "localhost");
        BOOST_TEST(SETTINGS.server.ipv6);
        BOOST_TEST(!GAMECLIENT.IsCoopMember());
    });
}

BOOST_FIXTURE_TEST_CASE(RealHostTribeMembershipUsesTheSelectedJoinPolicy, JoinFixture)
{
    checkedJoin([&] {
        server();
        joinHost();
        fill();
        choose(Page::ID_Coop);
        BOOST_TEST(page().getCtrl<ctrlCheck>(Page::ID_Coop)->isChecked());
        choose(Page::ID_Connect);
        // F7e: a co-player gets the party page too, as the player it joined.
        await([] { return desktopAs<dskParty>() != nullptr; });
        BOOST_TEST(GAMECLIENT.IsCoopMember());
        BOOST_TEST_REQUIRE(hostSlot.has_value());
        BOOST_TEST(GAMECLIENT.getPlayerId() == *hostSlot);
        await([] { return GAMECLIENT.GetCoopMembers().size() == 1u; });
        checkCoPlayerPage(*hostSlot);
    });
}

BOOST_FIXTURE_TEST_CASE(FullGameThatTakesCoPlayersJoinsTheHostsTribe, JoinFixture)
{
    checkedJoin([&] {
        server();
        joinHost();
        BOOST_TEST_REQUIRE(hostSlot.has_value());
        // Like a campaign whose mission script closed every other tribe: nobody gets a slot of their own.
        for(unsigned id = 0; id < MAX_PLAYERS; ++id)
        {
            if(id != *hostSlot)
                send(GameMessage_Player_State(static_cast<uint8_t>(id), PlayerState::Locked, AI::Info()));
        }
        // Co-players not allowed: the game is simply full.
        send(GameMessage_Coop_AllowMembers(false));
        await([&] {
            receiveHost();
            return !membersAllowed;
        });
        fill();
        choose(Page::ID_Connect);
        await([] { return !page().getCtrl<ctrlConnectionProgress>(Page::ID_Connection)->IsConnecting(); });
        BOOST_TEST(page().getCtrl<ctrlText>(Page::ID_Status)->getText() == clientErrorToStr(ClientError::ServerFull));
        BOOST_TEST(!GAMECLIENT.IsCoopMember());
        // Allowed: the same join, without asking for it, plays the host's tribe together with it.
        send(GameMessage_Coop_AllowMembers(true));
        await([&] {
            receiveHost();
            return membersAllowed;
        });
        choose(Page::ID_Connect);
        await([] { return desktopAs<dskParty>() != nullptr; });
        BOOST_TEST(GAMECLIENT.IsCoopMember());
        BOOST_TEST(GAMECLIENT.getPlayerId() == *hostSlot);
        await([] { return GAMECLIENT.GetCoopMembers().size() == 1u; });
        checkCoPlayerPage(*hostSlot);
    });
}

BOOST_FIXTURE_TEST_CASE(SecondPlayerOnTheJoinedComputerPlaysItsTribeInSplitscreen, JoinFixture)
{
    checkedJoin([&] {
        server();
        joinHost();
        BOOST_TEST_REQUIRE(hostSlot.has_value());
        // A campaign: every tribe but the host's is closed, so the joined computer plays the host's tribe.
        for(unsigned id = 0; id < MAX_PLAYERS; ++id)
        {
            if(id != *hostSlot)
                send(GameMessage_Player_State(static_cast<uint8_t>(id), PlayerState::Locked, AI::Info()));
        }
        // F7e2: two players sit in front of the joining computer and both joined on its title.
        WINDOWMANAGER.switchTo(dskTitle::create());
        frame();
        for(const PadDeviceId device : {pad, other})
        {
            connect(device);
            press(device, PadButton::A);
        }
        BOOST_TEST_REQUIRE(padInput().GetParty().Members().size() == 2u);
        fill();
        BOOST_TEST_REQUIRE(padInput().GetParty().Members().size() == 2u);
        choose(Page::ID_Connect);
        await([] { return desktopAs<dskParty>() != nullptr; });
        auto& party = *desktopAs<dskParty>();
        await([] { return GAMECLIENT.IsCoopMember(); });
        BOOST_TEST(GAMECLIENT.getPlayerId() == *hostSlot);
        // Both play the host's tribe: the second one as a shared view on this computer.
        await([] { return GAMECLIENT.GetSharedLocalViews() == 1u; });
        BOOST_TEST(router().GetSlot(pad) == 0u);
        BOOST_TEST(router().GetSlot(other) == 1u);
        await([&] { return lobbyName(*hostSlot) == "Fixture host"; });
        frame();
        BOOST_TEST(party.getCtrl<ctrlText>(dskParty::ID_Mode)->getText()
                   == helpers::format(_("You play together with %1%"), "Fixture host")
                        + ". On this screen: 2 of 12 players (A joins, B leaves).");
        // The guest leaves with B and comes back with A; neither ends the game for the others.
        press(other, PadButton::B);
        BOOST_TEST(GAMECLIENT.GetSharedLocalViews() == 0u);
        BOOST_TEST(desktopAs<dskParty>() == &party);
        press(other, PadButton::A);
        BOOST_TEST(GAMECLIENT.GetSharedLocalViews() == 1u);
        // The co-player page itself is unchanged: read-only cards, chat to the host.
        checkCoPlayerPage(*hostSlot);
        BOOST_TEST(GAMECLIENT.GetSharedLocalViews() == 1u);
    });
}

BOOST_FIXTURE_TEST_CASE(JoinedPlayerGetsThePartyPageWithOwnCardReadyChatAndCoPlay, JoinFixture)
{
    checkedJoin([&] {
        server();
        joinHost(); // a real host on the other end, which allows co-players
        fill();
        choose(Page::ID_Connect);
        await([] { return desktopAs<dskParty>() != nullptr; });
        auto& party = *desktopAs<dskParty>();
        BOOST_TEST_REQUIRE(party.IsOnline());
        BOOST_TEST(!GAMECLIENT.isHost());
        const auto lobby = GAMECLIENT.getGameLobby();
        const unsigned me = GAMECLIENT.getPlayerId();
        BOOST_TEST_REQUIRE(hostSlot.has_value());
        await([&] { return lobby->getPlayer(*hostSlot).name == "Fixture host"; });
        // Who hosts, and the cards: ours editable, the host's read-only.
        BOOST_TEST(party.getCtrl<ctrlText>(dskParty::ID_Address)->getText().find("Fixture host") != std::string::npos);
        BOOST_TEST(!party.getCtrl<ctrlLobbyPlayerCard>(dskParty::ID_Net + me)->IsReadOnly());
        BOOST_TEST(party.getCtrl<ctrlLobbyPlayerCard>(dskParty::ID_Net + *hostSlot)->IsReadOnly());
        // The rules are the host's: a joined player can only look at them.
        BOOST_TEST(
          !party.getCtrl<ctrlButton>(dskParty::ID_Rule + static_cast<unsigned>(dskParty::Rule::Goals))->getEnabled());
        // Our own colour goes through the server.
        focus(dskParty::ID_Net + me);
        const unsigned colorBefore = lobby->getPlayer(me).color;
        press(pad, PadButton::DpadRight);
        await([&] { return lobby->getPlayer(me).color != colorBefore; });
        // Ready instead of Start; pressing it again takes it back.
        auto* start = party.getCtrl<ctrlTextButton>(dskParty::ID_Start);
        BOOST_TEST(start->getText() == _("Ready"));
        focus(dskParty::ID_Start);
        press(pad, PadButton::A);
        frame();
        BOOST_TEST(lobby->getPlayer(me).isReady);
        BOOST_TEST(start->getText() == _("Not Ready"));
        press(pad, PadButton::A);
        // The server echoes both changes in order; on a slow runner the echo of "ready" can land after this second
        // press and set it again for a moment, so wait for the echo of "not ready".
        await([&] { return !lobby->getPlayer(me).isReady; });
        // The host's chat line shows up here.
        send(GameMessage_Chat(0xFF, ChatDestination::All, "hi there"));
        await([&] { return party.getCtrl<ctrlChat>(dskParty::ID_Chat)->GetNumMessages() > 0u; });
        // The host allows co-players: we may play its tribe together with it, which the classic lobby shows.
        await([&] {
            receiveHost();
            return party.getCtrl<Window>(dskParty::ID_Coop)->isVisible();
        });
        BOOST_TEST(party.getCtrl<ctrlTextButton>(dskParty::ID_Coop)->getText().find("Fixture host")
                   != std::string::npos);
        focus(dskParty::ID_Coop);
        press(pad, PadButton::A);
        // F7e: the same page goes on, now as the host's co-player.
        await([] { return GAMECLIENT.IsCoopMember(); });
        frame();
        BOOST_TEST(desktopAs<dskParty>() == &party);
        BOOST_TEST(GAMECLIENT.getPlayerId() == *hostSlot);
        checkCoPlayerPage(*hostSlot);
        BOOST_TEST(party.getCtrl<ctrlLobbyPlayerCard>(dskParty::ID_Net + me)->IsReadOnly());
    });
}

BOOST_AUTO_TEST_CASE(ExceptionCleanupRestoresSettingsWithAKeyboardOrHandshakeOpen)
{
    {
        OnlineFixture fixture;
        bool reached = false;
        BOOST_CHECK_THROW(fixture.checked([&] {
            fixture.enter();
            fixture.press(pad, PadButton::A);
            BOOST_TEST_REQUIRE(dynamic_cast<iwControllerKeyboard*>(WINDOWMANAGER.getTopMostWindow()));
            reached = true;
            onlineCleanupProbe();
        }),
                          std::runtime_error);
        BOOST_TEST(reached);
        BOOST_TEST(fixture.cleaned);
        BOOST_TEST(SETTINGS.server.lastIP == fixture.savedServer.lastIP);
        BOOST_TEST(WINDOWMANAGER.getTopMostWindow() == nullptr);
    }
    {
        JoinFixture fixture;
        bool reached = false;
        BOOST_CHECK_THROW(fixture.checkedJoin([&] {
            fixture.server();
            fixture.fill();
            fixture.choose(Page::ID_Connect);
            BOOST_TEST_REQUIRE(fixture.page().getCtrl<ctrlConnectionProgress>(Page::ID_Connection)->IsConnecting());
            reached = true;
            onlineCleanupProbe();
        }),
                          std::runtime_error);
        BOOST_TEST(reached);
        BOOST_TEST(fixture.cleaned);
        BOOST_TEST((GAMECLIENT.getState() == ClientState::Stopped));
        BOOST_TEST(WINDOWMANAGER.getTopMostWindow() == nullptr);
    }
}

BOOST_FIXTURE_TEST_CASE(LanDiscoveryEmptyRefreshResizeAndBackUseThePageTrail, OnlineFixture)
{
    checked([&] {
        enterLan();
        BOOST_TEST(!lan().getCtrl<ctrlButton>(dskFrontEndLan::ID_Join)->getEnabled());
        BOOST_TEST(focusedId(0) == dskFrontEndLan::ID_Refresh);
        advertise();
        auto* table = lan().getCtrl<ctrlTable>(dskFrontEndLan::ID_Servers);
        BOOST_TEST(table->getNumRows() == 1u);
        BOOST_TEST(table->getItemText(0, 0) == "(pwd) Fixture LAN");
        BOOST_TEST(table->getItemText(0, 1) == "Fixture map");
        BOOST_TEST(table->getItemText(0, 2) == "1/4");
        for(const VideoMode size :
            {VideoMode(800, 480), VideoMode(800, 600), VideoMode(1024, 640), VideoMode(1280, 800)})
        {
            BOOST_TEST_REQUIRE(VIDEODRIVER.resizeScreen(size, DisplayMode::Windowed));
            frame();
            for(unsigned id = dskFrontEndLan::ID_Servers; id <= dskFrontEndLan::ID_Host; ++id)
            {
                const auto rect = lan().getCtrl<Window>(id)->getBoundaryRect();
                const auto area = lan().GetFrame().content;
                BOOST_TEST(rect.left >= area.left);
                BOOST_TEST(rect.right <= area.right);
                BOOST_TEST(rect.top >= area.top);
                BOOST_TEST(rect.bottom <= area.bottom);
            }
        }
        choose(dskFrontEndLan::ID_Refresh);
        BOOST_TEST(table->getNumRows() == 0u);
        advertise(2345, "Renamed LAN");
        BOOST_TEST_REQUIRE(table->getSelection().has_value());
        BOOST_TEST(table->getItemText(*table->getSelection(), 0) == "(pwd) Renamed LAN");
        back();
        BOOST_TEST_REQUIRE(desktopAs<Online>());
        BOOST_TEST(focusedId(0) == Online::ID_Lan);
        WINDOWMANAGER.msgKeyDown(KeyEvent(KeyType::Escape));
        frame();
        BOOST_TEST_REQUIRE(desktopAs<dskHome>());
        BOOST_TEST(focusedId(0) == dskHome::ID_Online);
    });
}

BOOST_FIXTURE_TEST_CASE(LanEndpointReplacementWithdrawalVersionAndMalformedPayloadCannotJoin, OnlineFixture)
{
    checked([&] {
        enterLan();
        advertise();
        choose(dskFrontEndLan::ID_Servers);
        BOOST_TEST_REQUIRE(desktopAs<Page>());
        BOOST_TEST(page().getCtrl<ctrlEdit>(Page::ID_Host)->getText() == "127.0.0.1");
        BOOST_TEST(page().getCtrl<ctrlEdit>(Page::ID_Port)->getText() == "2345");
        type(Page::ID_Password, U"private");
        back();
        advertise(3456, "Different endpoint");
        auto* table = lan().getCtrl<ctrlTable>(dskFrontEndLan::ID_Servers);
        BOOST_TEST(!table->getSelection().has_value());
        BOOST_TEST(!lan().getCtrl<ctrlButton>(dskFrontEndLan::ID_Join)->getEnabled());
        focus(dskFrontEndLan::ID_Servers);
        press(pad, PadButton::DpadDown);
        choose(dskFrontEndLan::ID_Join);
        BOOST_TEST_REQUIRE(desktopAs<Page>());
        BOOST_TEST(page().getCtrl<ctrlEdit>(Page::ID_Port)->getText() == "3456");
        BOOST_TEST(page().getCtrl<ctrlEdit>(Page::ID_Password)->getText().empty());
        back();
        advertise(3456, "Different version", "incompatible");
        BOOST_TEST(!lan().getCtrl<ctrlButton>(dskFrontEndLan::ID_Join)->getEnabled());
        choose(dskFrontEndLan::ID_Servers);
        BOOST_TEST_REQUIRE(desktopAs<dskFrontEndLan>());
        advertise(3456, "Offline", rttr::version::getRevision(), false);
        BOOST_TEST(lan().getCtrl<ctrlTable>(dskFrontEndLan::ID_Servers)->getNumRows() == 0u);
        advertise(3456, "Invalid", rttr::version::getRevision(), true, true);
        BOOST_TEST(lan().getCtrl<ctrlTable>(dskFrontEndLan::ID_Servers)->getNumRows() == 0u);
        advertise(3456, "Restored");
        BOOST_TEST(lan().getCtrl<ctrlButton>(dskFrontEndLan::ID_Join)->getEnabled());
        // A malformed advertisement from the same address must not displace the valid entry.
        advertise(3456, "Invalid", rttr::version::getRevision(), true, true);
        BOOST_TEST(lan().getCtrl<ctrlTable>(dskFrontEndLan::ID_Servers)->getNumRows() == 1u);
        BOOST_TEST(lan().getCtrl<ctrlButton>(dskFrontEndLan::ID_Join)->getEnabled());
        focus(dskFrontEndLan::ID_Servers);
        // Queue the withdrawal without a paint; the next physical A must drain it before dispatch.
        advertise(3456, "Gone", rttr::version::getRevision(), false, false, 0);
        press(pad, PadButton::A);
        frame();
        BOOST_TEST_REQUIRE(desktopAs<dskFrontEndLan>());
        BOOST_TEST(lan().getCtrl<ctrlTable>(dskFrontEndLan::ID_Servers)->getNumRows() == 0u);
        BOOST_TEST((GAMECLIENT.getState() == ClientState::Stopped));
    });
}

BOOST_FIXTURE_TEST_CASE(LanMouseKeyboardHostProxyAndSmallWindowRecovery, OnlineFixture)
{
    checked([&] {
        enterLan();
        advertise();
        click(*lan().getCtrl<Window>(dskFrontEndLan::ID_Join));
        BOOST_TEST_REQUIRE(desktopAs<Page>());
        WINDOWMANAGER.msgKeyDown(KeyEvent(KeyType::Escape));
        frame();
        advertise();
        SETTINGS.proxy.type = ProxyType::Socks4;
        choose(dskFrontEndLan::ID_Host);
        BOOST_TEST_REQUIRE(dynamic_cast<iwMsgbox*>(WINDOWMANAGER.getTopMostWindow()));
        press(pad, PadButton::A);
        frame();
        BOOST_TEST(WINDOWMANAGER.getTopMostWindow() == nullptr);
        SETTINGS.proxy.type = ProxyType::None;
        choose(dskFrontEndLan::ID_Host);
        BOOST_TEST_REQUIRE(desktopAs<dskFrontEndHost>());
        back();
        BOOST_TEST(WINDOWMANAGER.getTopMostWindow() == nullptr);
        VIDEODRIVER.setUiReferenceHeight(0);
        VIDEODRIVER.setGuiScalePercent(100);
        BOOST_TEST_REQUIRE(VIDEODRIVER.resizeScreen(VideoMode(480, 320), DisplayMode::Windowed));
        frame();
        // Resize notifications clamp to the legacy minimum; a new page reads the actual render size.
        enterLan();
        BOOST_TEST_REQUIRE(lan().GetFrame().content.getSize().x < 480);
        for(unsigned id = dskFrontEndLan::ID_Servers; id <= dskFrontEndLan::ID_Host; ++id)
            BOOST_TEST(!lan().getCtrl<Window>(id)->isVisible());
        BOOST_TEST(lan().getCtrl<ctrlText>(dskFrontEndLan::ID_Status)->getText()
                   == _("Reduce the UI scale or enlarge the window."));
        BOOST_TEST_REQUIRE(VIDEODRIVER.resizeScreen(VideoMode(1280, 800), DisplayMode::Windowed));
        frame();
        BOOST_TEST(lan().getCtrl<Window>(dskFrontEndLan::ID_Servers)->isVisible());
        advertise();
        WINDOWMANAGER.msgKeyDown(KeyEvent(KeyType::Down));
        BOOST_TEST(lan().getCtrl<ctrlTable>(dskFrontEndLan::ID_Servers)->getSelection().has_value());
        click(*lan().getCtrl<Window>(dskFrontEndLan::ID_btBack));
        BOOST_TEST_REQUIRE(desktopAs<Online>());
    });
}

BOOST_FIXTURE_TEST_CASE(LanPasswordRetryAndHostTribeUseTheRealLanHandshake, JoinFixture)
{
    checkedJoin([&] {
        server(false, ServerType::LAN);
        joinHost(ServerType::LAN);
        enterLan();
        advertise(port, "Online test");
        auto* table = lan().getCtrl<ctrlTable>(dskFrontEndLan::ID_Servers);
        focus(dskFrontEndLan::ID_Servers);
        // Every announcement here uses the same host name, including the real server's broadcast.
        BOOST_TEST_REQUIRE(table->getSelection().has_value());
        BOOST_TEST_REQUIRE(table->getItemText(*table->getSelection(), 0) == "(pwd) Online test");
        press(pad, PadButton::A);
        frame();
        BOOST_TEST_REQUIRE(desktopAs<Page>());
        type(Page::ID_Password, U"wrong");
        choose(Page::ID_Connect);
        await([] { return !page().getCtrl<ctrlConnectionProgress>(Page::ID_Connection)->IsConnecting(); });
        BOOST_TEST(page().getCtrl<ctrlText>(Page::ID_Status)->getText()
                   == clientErrorToStr(ClientError::WrongPassword));
        type(Page::ID_Password, U"secret");
        choose(Page::ID_Coop);
        choose(Page::ID_Connect);
        await([] { return desktopAs<dskParty>() != nullptr; });
        BOOST_TEST(GAMECLIENT.IsCoopMember());
        BOOST_TEST(GAMECLIENT.getPlayerId() == *hostSlot);
    });
}

BOOST_AUTO_TEST_CASE(LanExceptionCleanupReleasesDiscoverySocketForReentry)
{
    OnlineFixture fixture;
    bool reached = false;
    BOOST_CHECK_THROW(fixture.checked([&] {
        fixture.enterLan();
        fixture.advertise();
        BOOST_TEST_REQUIRE(OnlineFixture::lan().getCtrl<ctrlTable>(dskFrontEndLan::ID_Servers)->getNumRows() == 1u);
        reached = true;
        onlineCleanupProbe();
    }),
                      std::runtime_error);
    BOOST_TEST(reached);
    BOOST_TEST(fixture.cleaned);
    fixture.checked([&] {
        fixture.enterLan();
        fixture.advertise();
        BOOST_TEST(OnlineFixture::lan().getCtrl<ctrlTable>(dskFrontEndLan::ID_Servers)->getNumRows() == 1u);
    });
}

BOOST_FIXTURE_TEST_CASE(NetworkMapHostUsesTheFullScreenBrowserAndValidatedMaskedForm, JoinFixture)
{
    checkedJoin([&] {
        const auto folder = RTTRCONFIG.expandPath(s25::folders::mapsOwn);
        boost::filesystem::create_directories(folder);
        const auto map = folder / "Online.SWD";
        boost::filesystem::copy_file(mapPath(), map);
        enter(false);
        choose(Online::ID_Host);
        BOOST_TEST_REQUIRE(desktopAs<dskFrontEndHost>());
        choose(dskFrontEndHost::ID_Maps);
        BOOST_TEST_REQUIRE(desktopAs<dskFrontEndMaps>());
        choose(dskFrontEndMaps::ID_Category);
        pressN(pad, PadButton::DpadDown, 3);
        press(pad, PadButton::A);
        frame();
        BOOST_TEST_REQUIRE(desktopAs<dskFrontEndMaps>()->GetSelectedPath() == map);
        choose(dskFrontEndMaps::ID_Continue);
        auto* form = desktopAs<dskFrontEndHost>();
        BOOST_TEST_REQUIRE(form);
        type(dskFrontEndHost::ID_Name, U"");
        choose(dskFrontEndHost::ID_Start);
        BOOST_TEST(form->getCtrl<ctrlText>(dskFrontEndHost::ID_Status)->getText()
                   == _("Please enter a name for the game"));
        type(dskFrontEndHost::ID_Name, U"Sofa game");
        type(dskFrontEndHost::ID_Port, U"0");
        choose(dskFrontEndHost::ID_Start);
        BOOST_TEST(form->getCtrl<ctrlText>(dskFrontEndHost::ID_Status)->getText()
                   == _("Invalid port. The valid port-range is 1 to 65535!"));
        type(dskFrontEndHost::ID_Password, U"secret");
        BOOST_TEST(form->getCtrl<ctrlEdit>(dskFrontEndHost::ID_Password)->getCtrl<ctrlTextDeepening>(0)->getText()
                   == "******");
        SETTINGS.proxy.type = ProxyType::Socks4;
        choose(dskFrontEndHost::ID_Start);
        BOOST_TEST((GAMECLIENT.getState() == ClientState::Stopped));
        SETTINGS.proxy.type = ProxyType::None;
        // A file removed while the hosting form is open must stay recoverable here.
        boost::filesystem::remove(map);
        type(dskFrontEndHost::ID_Port, U"2105");
        choose(dskFrontEndHost::ID_Start);
        BOOST_TEST(form->getCtrl<ctrlText>(dskFrontEndHost::ID_Status)->getText() == "Hosting of game not possible");
        BOOST_TEST(form->getCtrl<ctrlButton>(dskFrontEndHost::ID_Start)->getEnabled());
        boost::filesystem::copy_file(mapPath(), map);
        Socket reservation;
        BOOST_TEST_REQUIRE(reservation.listen(0, false, false));
        sockaddr_in address{};
        socklen_t length = sizeof(address);
        BOOST_TEST_REQUIRE(getsockname(reservation.getSocket(), reinterpret_cast<sockaddr*>(&address), &length) == 0);
        const auto portText = std::to_string(ntohs(address.sin_port));
        reservation.close();
        type(dskFrontEndHost::ID_Port, std::u32string(portText.begin(), portText.end()));
        choose(dskFrontEndHost::ID_Start);
        // F7d: a network game of an ordinary map gets the full-screen party page, not the classic lobby.
        await([] { return desktopAs<dskParty>() != nullptr; });
        BOOST_TEST(desktopAs<dskParty>()->IsOnline());
        BOOST_TEST(GAMECLIENT.isHost());
        BOOST_TEST(!GAMECLIENT.IsHostingCampaign());
        BOOST_TEST((GAMECLIENT.getState() == ClientState::Config));
    });
}

BOOST_FIXTURE_TEST_CASE(NetworkPartyShowsRemoteCardsReadyChatAndHowToJoin, JoinFixture)
{
    checkedJoin([&] {
        const auto folder = RTTRCONFIG.expandPath(s25::folders::mapsOwn);
        boost::filesystem::create_directories(folder);
        boost::filesystem::copy_file(mapPath(), folder / "Online.SWD");
        enter(false);
        choose(Online::ID_Host);
        choose(dskFrontEndHost::ID_Maps);
        choose(dskFrontEndMaps::ID_Category);
        pressN(pad, PadButton::DpadDown, 3);
        press(pad, PadButton::A);
        frame();
        choose(dskFrontEndMaps::ID_Continue);
        BOOST_TEST_REQUIRE(desktopAs<dskFrontEndHost>());
        type(dskFrontEndHost::ID_Name, U"Sofa game");
        type(dskFrontEndHost::ID_Password, U"secret");
        Socket reservation;
        BOOST_TEST_REQUIRE(reservation.listen(0, false, false));
        sockaddr_in address{};
        socklen_t length = sizeof(address);
        BOOST_TEST_REQUIRE(getsockname(reservation.getSocket(), reinterpret_cast<sockaddr*>(&address), &length) == 0);
        port = ntohs(address.sin_port);
        reservation.close();
        const auto portText = std::to_string(port);
        type(dskFrontEndHost::ID_Port, std::u32string(portText.begin(), portText.end()));
        choose(dskFrontEndHost::ID_Start);
        await([] { return desktopAs<dskParty>() != nullptr; });
        auto& party = *desktopAs<dskParty>();
        BOOST_TEST_REQUIRE(party.IsOnline());
        const auto lobby = GAMECLIENT.getGameLobby();
        const unsigned me = GAMECLIENT.getPlayerId();
        // How the others get in: the port is always named.
        const std::string joinText = party.getCtrl<ctrlText>(dskParty::ID_Address)->getText();
        BOOST_TEST(joinText.find(portText) != std::string::npos);
        // One card per tribe; the open ones wait for players and are not computer players (local F7c would be).
        BOOST_TEST_REQUIRE(lobby->getNumPlayers() >= 2u);
        unsigned remoteSlot = 0;
        for(unsigned id = 0; id < lobby->getNumPlayers(); ++id)
        {
            const auto* card = party.getCtrl<ctrlLobbyPlayerCard>(dskParty::ID_Net + id);
            BOOST_TEST_REQUIRE(card);
            BOOST_TEST(card->IsReadOnly() == (id != me));
            if(id != me)
            {
                BOOST_TEST((lobby->getPlayer(id).ps == PlayerState::Free));
                BOOST_TEST(card->getText() == _("Open: waiting for a player"));
                if(!remoteSlot)
                    remoteSlot = id;
            }
        }
        // The host's own card edits its colour through the server.
        BOOST_TEST(focusedId(0) == dskParty::ID_Start);
        focus(dskParty::ID_Net + me);
        const unsigned colorBefore = lobby->getPlayer(me).color;
        press(pad, PadButton::DpadRight);
        frame();
        await([&] { return lobby->getPlayer(me).color != colorBefore; });

        // A remote player joins through the real server.
        BOOST_TEST_REQUIRE(host.connect("127.0.0.1", port, false));
        await([&] {
            receiveHost();
            return hostSlot.has_value();
        });
        send(GameMessage_Server_Type(ServerType::Direct, rttr::version::getRevision()));
        await([&] {
            receiveHost();
            return hostVersion;
        });
        send(GameMessage_Server_Password("secret"));
        await([&] {
            receiveHost();
            return hostPassword;
        });
        send(GameMessage_Player_Name(0xFF, "Remote"));
        CompressedData data;
        unsigned checksum = 0;
        BOOST_TEST_REQUIRE(data.compressFromFile(mapPath(), &checksum));
        send(GameMessage_Map_Checksum(checksum, 0));
        const unsigned remote = *hostSlot;
        await([&] { return lobby->getPlayer(remote).ps == PlayerState::Occupied; });
        await([&] { return lobby->getPlayer(remote).name == "Remote"; });
        const auto* remoteCard = party.getCtrl<ctrlLobbyPlayerCard>(dskParty::ID_Net + remote);
        BOOST_TEST(remoteCard->IsReadOnly());
        BOOST_TEST(remoteCard->IsJoined());
        BOOST_TEST(remoteCard->getText().find("Remote") == 0u);
        BOOST_TEST(remoteCard->getText().find(_("not ready")) != std::string::npos);

        // Start waits for everybody to be ready, and says for whom.
        focus(dskParty::ID_Start);
        press(pad, PadButton::A);
        frame();
        auto* box = dynamic_cast<iwMsgbox*>(WINDOWMANAGER.getTopMostWindow());
        BOOST_TEST_REQUIRE(box);
        BOOST_TEST(box->getTitle() == _("Not ready"));
        press(pad, PadButton::A);
        frame();
        BOOST_TEST(WINDOWMANAGER.getTopMostWindow() == nullptr);

        // Chat both ways: the remote's line shows up, the host's line reaches the remote.
        send(GameMessage_Chat(0xFF, ChatDestination::All, "hello from afar"));
        await([&] { return party.getCtrl<ctrlChat>(dskParty::ID_Chat)->GetNumMessages() > 0u; });
        type(dskParty::ID_ChatEdit, U"welcome");
        WINDOWMANAGER.msgKeyDown(KeyEvent(KeyType::Return));
        await([&] {
            receiveHost();
            return std::find(chats.begin(), chats.end(), "welcome") != chats.end();
        });
        BOOST_TEST(party.getCtrl<ctrlEdit>(dskParty::ID_ChatEdit)->getText().empty());

        // Ready: the card says so and Start counts down; open slots are closed for the start.
        send(GameMessage_Player_Ready(0xFF, true));
        await([&] { return lobby->getPlayer(remote).isReady; });
        BOOST_TEST(remoteCard->getText().find(_("not ready")) == std::string::npos);
        const auto linesBefore = party.getCtrl<ctrlChat>(dskParty::ID_Chat)->GetNumMessages();
        focus(dskParty::ID_Start);
        press(pad, PadButton::A);
        frame();
        BOOST_TEST(WINDOWMANAGER.getTopMostWindow() == nullptr);
        await([&] { return party.getCtrl<ctrlChat>(dskParty::ID_Chat)->GetNumMessages() > linesBefore; });
        for(unsigned id = 0; id < lobby->getNumPlayers(); ++id)
        {
            if(id != me && id != remote)
                await([&] { return lobby->getPlayer(id).ps == PlayerState::Locked; });
        }
        // The host may still stop it; the open slots open again for players who are on their way.
        BOOST_TEST(party.getCtrl<ctrlTextButton>(dskParty::ID_Start)->getText() == _("Cancel start"));
        press(pad, PadButton::A);
        frame();
        for(unsigned id = 0; id < lobby->getNumPlayers(); ++id)
        {
            if(id != me && id != remote)
                await([&] { return lobby->getPlayer(id).ps == PlayerState::Free; });
        }
        await([&] { return party.getCtrl<ctrlTextButton>(dskParty::ID_Start)->getText() == _("Start game"); });
        // Mouse: a click on a row of the own card changes that row.
        auto* ownCard = party.getCtrl<ctrlLobbyPlayerCard>(dskParty::ID_Net + me);
        const auto nationBefore = lobby->getPlayer(me).nation;
        MouseCoords nationRow(ownCard->getDrawPos() + DrawPoint(20, 22 + 16 + 8));
        WINDOWMANAGER.msgMouseMove(nationRow);
        nationRow.ldown = true;
        WINDOWMANAGER.msgLeftDown(nationRow);
        nationRow.ldown = false;
        WINDOWMANAGER.msgLeftUp(nationRow);
        await([&] { return lobby->getPlayer(me).nation != nationBefore; });
        // The host lets co-players in.
        BOOST_TEST(!GAMECLIENT.AreCoopMembersAllowed());
        click(*party.getCtrl<Window>(dskParty::ID_Coop));
        await([] { return GAMECLIENT.AreCoopMembersAllowed(); });
        BOOST_TEST(party.getCtrl<ctrlTextButton>(dskParty::ID_Coop)->getText() == _("Co-players: allowed"));
        // A player who holds the game up can be removed: A on their card, then Yes.
        focus(dskParty::ID_Net + remote);
        press(pad, PadButton::A);
        frame();
        auto* removeBox = dynamic_cast<iwMsgbox*>(WINDOWMANAGER.getTopMostWindow());
        BOOST_TEST_REQUIRE(removeBox);
        BOOST_TEST(removeBox->getTitle() == _("Remove player"));
        click(*removeBox->getCtrl<Window>(2)); // Yes (iwMsgbox ID_BT_0)
        await([&] { return lobby->getPlayer(remote).ps == PlayerState::Free; });
        (void)remoteSlot;
    });
}

BOOST_FIXTURE_TEST_CASE(LanHostSelectionBackAndPasswordCancellationDoNotStartAGame, OnlineFixture)
{
    checked([&] {
        enterLan();
        choose(dskFrontEndLan::ID_Host);
        BOOST_TEST_REQUIRE(desktopAs<dskFrontEndHost>());
        choose(dskFrontEndHost::ID_Campaigns);
        back();
        BOOST_TEST_REQUIRE(desktopAs<dskFrontEndHost>());
        BOOST_TEST(focusedId(0) == dskFrontEndHost::ID_Campaigns);
        choose(dskFrontEndHost::ID_Saves);
        back();
        BOOST_TEST_REQUIRE(desktopAs<dskFrontEndHost>());
        back();
        BOOST_TEST_REQUIRE(desktopAs<dskFrontEndLan>());
        BOOST_TEST((GAMECLIENT.getState() == ClientState::Stopped));
    });
}

BOOST_FIXTURE_TEST_CASE(ConnectionUsesFullPageStatusResizeAndAllAbortPathsWithoutLosingPrivateInputs, JoinFixture)
{
    checkedJoin([&] {
        Socket silent;
        BOOST_TEST_REQUIRE(silent.listen(0, false, false));
        sockaddr_in address{};
        socklen_t length = sizeof(address);
        BOOST_TEST_REQUIRE(getsockname(silent.getSocket(), reinterpret_cast<sockaddr*>(&address), &length) == 0);
        port = ntohs(address.sin_port);
        fill();
        for(unsigned input = 0; input < 6; ++input)
        {
            choose(Page::ID_Connect);
            auto* connection = page().getCtrl<ctrlConnectionProgress>(Page::ID_Connection);
            BOOST_TEST_REQUIRE(connection->IsConnecting());
            BOOST_TEST(WINDOWMANAGER.getTopMostWindow() == nullptr);
            BOOST_TEST((WINDOWMANAGER.getCursor() == Cursor::Moon));
            BOOST_TEST(!page().getCtrl<Window>(Page::ID_Password)->isVisible());
            // Presentation callbacks exercise transfer percentages; the other cases run the real wire handshake.
            ClientInterface& updates = *connection;
            updates.CI_NextConnectState(ConnectState::ReceiveMap);
            updates.CI_MapPartReceived(3, 4);
            BOOST_TEST(connection->getCtrl<ctrlPercent>(ctrlConnectionProgress::ID_Progress)->getPercentage() == 75u);
            updates.CI_MapPartReceived(UINT32_MAX, 1);
            updates.CI_MapPartReceived(1, 0);
            BOOST_TEST(connection->getCtrl<ctrlPercent>(ctrlConnectionProgress::ID_Progress)->getPercentage() == 100u);
            for(const VideoMode size :
                {VideoMode(800, 480), VideoMode(800, 600), VideoMode(1024, 640), VideoMode(1280, 800)})
            {
                BOOST_TEST_REQUIRE(VIDEODRIVER.resizeScreen(size, DisplayMode::Windowed));
                frame();
                BOOST_TEST((connection->getBoundaryRect() == page().GetFrame().content));
                for(unsigned id = ctrlConnectionProgress::ID_Status; id <= ctrlConnectionProgress::ID_Abort; ++id)
                {
                    const auto rect = connection->getCtrl<Window>(id)->getBoundaryRect();
                    BOOST_TEST(rect.left >= 0);
                    BOOST_TEST(rect.right <= static_cast<int>(connection->getSize().x));
                    BOOST_TEST(rect.top >= 0);
                    BOOST_TEST(rect.bottom <= static_cast<int>(connection->getSize().y));
                }
            }
            Socket abandoned = silent.accept();
            BOOST_TEST_REQUIRE(abandoned.isValid());
            if(input == 5)
            {
                WINDOWMANAGER.switchTo(std::make_unique<Desktop>(nullptr));
                frame();
                BOOST_TEST((GAMECLIENT.getState() == ClientState::Stopped));
                BOOST_TEST((WINDOWMANAGER.getCursor() == Cursor::Hand));
                continue;
            }
            if(input == 0)
                back();
            else if(input == 1)
            {
                WINDOWMANAGER.msgKeyDown(KeyEvent(KeyType::Escape));
                frame();
            } else if(input == 2)
                click(*page().getCtrl<Window>(Page::ID_btBack));
            else if(input == 3)
                press(pad, PadButton::A);
            else
                click(*connection->getCtrl<Window>(ctrlConnectionProgress::ID_Abort));
            BOOST_TEST_REQUIRE(desktopAs<Page>());
            BOOST_TEST(!connection->IsConnecting());
            BOOST_TEST((WINDOWMANAGER.getCursor() == Cursor::Hand));
            BOOST_TEST((GAMECLIENT.getState() == ClientState::Stopped));
            BOOST_TEST(page().getCtrl<ctrlEdit>(Page::ID_Password)->getText() == "secret");
            BOOST_TEST(page().getCtrl<ctrlEdit>(Page::ID_Password)->isVisible());
            BOOST_TEST(page().getCtrl<ctrlButton>(Page::ID_Connect)->getEnabled());
        }
    });
}

#ifdef RTTR_WITH_WARPZONE
// W1-W3 end to end against a real Warpzone server (the one the library was built for): a host bridge opens an
// approve-only room for a real GameServer, the joiner finds it in the Internet page's table, knocks, is let in,
// connects with RTTR's own client through the tunnel (wrong password first, then the right one) and reaches the
// party page; then it leaves and comes back by the room's id. Needs network and two Warpzone identities, so it
// only runs when S25COOP_WARPZONE_TEST_HOMES names a directory for them (tools/coop/test-warpzone.sh).
BOOST_FIXTURE_TEST_CASE(WarpzoneRoomFromTheInternetPageReachesThePartyPage, JoinFixture)
{
    const char* homes = std::getenv("S25COOP_WARPZONE_TEST_HOMES");
    if(!homes)
    {
        BOOST_TEST_MESSAGE("skipped: S25COOP_WARPZONE_TEST_HOMES is not set");
        return;
    }
    const std::string savedName = SETTINGS.lobby.name;
    warpzone::Bridge hostBridge;
    auto& guest = warpzone::Bridge::get();
    const auto awaitLong = [&](const auto& ready) {
        // ready() is evaluated exactly once per round: some predicates take something (a knock).
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(40);
        bool done = ready();
        while(!done && std::chrono::steady_clock::now() < deadline)
        {
            frame();
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
            done = ready();
        }
        if(!done)
        {
            const auto g = guest.GetStatus();
            const auto h = hostBridge.GetStatus();
            BOOST_TEST_MESSAGE("guest state " << static_cast<int>(g.state) << " '" << g.error << "' port "
                                              << g.localPort << "; host state " << static_cast<int>(h.state) << " '"
                                              << h.error << "' peers " << h.peers);
        }
        BOOST_TEST_REQUIRE(done);
    };
    const auto letIn = [&] {
        std::optional<warpzone::Knock> knock;
        awaitLong([&] { return (knock = hostBridge.TakeKnock()).has_value(); });
        BOOST_TEST(knock->username == "s25test-guest");
        hostBridge.AnswerKnock(knock->id, true);
    };
    const auto stopBridges = [&] {
        hostBridge.stop();
        guest.stop();
        SETTINGS.lobby.name = savedName;
    };
    try
    {
        checkedJoin([&] {
            server();
            BOOST_TEST_REQUIRE((hostBridge.start(rttr::version::getVersion(), {}, std::string(homes) + "/host")
                                == warpzone::Launch::None));
            BOOST_TEST_REQUIRE(
              (guest.start(rttr::version::getVersion(), {}, std::string(homes) + "/guest") == warpzone::Launch::None));
            hostBridge.Host(port, 8, "Warpzone test map", true, "s25test-host");
            awaitLong([&] { return hostBridge.GetStatus().state == warpzone::State::Hosting; });
            // An approve-only room is listed and has an invite, but no code (codes belong to "code" rooms).
            const std::string roomId = hostBridge.GetStatus().room;
            BOOST_TEST_REQUIRE(!roomId.empty());
            BOOST_TEST(!hostBridge.GetStatus().invite.empty());

            // The Internet page lists the room without a lobby login, labelled as a Warpzone room.
            SETTINGS.lobby.name = "s25test-guest";
            enter(false);
            choose(Online::ID_Internet);
            auto* internet = desktopAs<dskFrontEndInternet>();
            BOOST_TEST_REQUIRE(internet);
            auto* table = internet->getCtrl<ctrlTable>(dskFrontEndInternet::ID_Servers);
            BOOST_TEST(table->isVisible());
            BOOST_TEST(internet->getCtrl<Window>(dskFrontEndInternet::ID_User)->isVisible());
            std::optional<unsigned> row;
            BOOST_TEST_MESSAGE("waiting for the room in the table");
            const auto findRow = [&] {
                row.reset();
                for(unsigned i = 0; i < table->getNumRows(); ++i)
                {
                    if(table->getItemText(i, 0).find("Warpzone: ") == 0
                       && table->getItemText(i, 0).find("s25test-host") != std::string::npos
                       && table->getItemText(i, 1) == "Warpzone test map")
                    {
                        // What a click on the row does: select it and tell the page.
                        table->setSelection(i);
                        static_cast<Window*>(internet)->msgTableSelectItem(dskFrontEndInternet::ID_Servers, i);
                        frame();
                        // Rows carry no id; the page joins the selected one. An older test room may still be
                        // listed, so only take the row whose selection is this room.
                        if(internet->getCtrl<ctrlButton>(dskFrontEndInternet::ID_Join)->getEnabled()
                           && internet->GetSelectedRoom() == roomId)
                        {
                            row = i;
                            break;
                        }
                    }
                }
                return row.has_value();
            };
            awaitLong(findRow);
            BOOST_TEST_REQUIRE(internet->getCtrl<ctrlButton>(dskFrontEndInternet::ID_Join)->getEnabled());
            click(*internet->getCtrl<Window>(dskFrontEndInternet::ID_Join));
            BOOST_TEST_REQUIRE(desktopAs<Page>());

            BOOST_TEST_MESSAGE("knocking");
            // Approve-only room: the host lets us in; the game itself still asks for its password.
            letIn();
            // The page connects by itself once the room is joined, with the (empty) password: refused.
            awaitLong([] {
                return page().getCtrl<ctrlText>(Page::ID_Status)->getText()
                         == clientErrorToStr(ClientError::WrongPassword)
                       && page().getCtrl<ctrlButton>(Page::ID_Connect)->getEnabled();
            });
            BOOST_TEST((warpzone::Bridge::get().GetStatus().state == warpzone::State::Joined));
            BOOST_TEST(!page().getCtrl<Window>(Page::ID_Host)->isVisible());
            type(Page::ID_Password, U"secret");
            choose(Page::ID_Connect);
            BOOST_TEST_MESSAGE("connecting through the room");
            awaitLong([] { return desktopAs<dskParty>() != nullptr; });
            BOOST_TEST(!GAMECLIENT.isHost());
            BOOST_TEST((GAMECLIENT.getState() == ClientState::Config));
            awaitLong([&] { return hostBridge.GetStatus().peers == 1u; });
            BOOST_TEST_MESSAGE("relayed: " << hostBridge.GetStatus().relayed);
            // The guest's name arrived through the tunnel at the real server.
            const auto lobby = GAMECLIENT.getGameLobby();
            const unsigned me = GAMECLIENT.getPlayerId();
            BOOST_TEST(lobby->getPlayer(me).isUsed());

            // Leaving the game leaves the room; joining by its id (what --warpzone-join does) brings us back.
            BOOST_TEST_MESSAGE("leaving");
            WINDOWMANAGER.switchTo(std::make_unique<Desktop>(nullptr));
            frame();
            GAMECLIENT.stop();
            awaitLong([&] { return guest.GetStatus().state == warpzone::State::Idle; });
            awaitLong([&] { return hostBridge.GetStatus().peers == 0u; });
            guest.Join(roomId, "s25test-guest");
            // Let in once, the same player comes back without knocking again.
            awaitLong(
              [&] { return guest.GetStatus().state == warpzone::State::Joined && guest.GetStatus().localPort; });
            guest.Leave();
            awaitLong([&] { return hostBridge.GetStatus().peers == 0u; });

            // W2: the launcher's Join button starts the game with --warpzone-join <room>; the title page goes
            // straight to the join page, which connects as soon as the room is joined.
            guest.stop();
            BOOST_TEST_REQUIRE((guest.start(rttr::version::getVersion(), {"s25client", "--warpzone-join", roomId},
                                            std::string(homes) + "/guest")
                                == warpzone::Launch::Join));
            WINDOWMANAGER.switchTo(dskTitle::create());
            frame();
            frame();
            BOOST_TEST_REQUIRE(desktopAs<Page>());
            awaitLong([] {
                return page().getCtrl<ctrlText>(Page::ID_Status)->getText()
                       == clientErrorToStr(ClientError::WrongPassword);
            });
            type(Page::ID_Password, U"secret");
            choose(Page::ID_Connect);
            awaitLong([] { return desktopAs<dskParty>() != nullptr; });
            BOOST_TEST(!GAMECLIENT.isHost());
            WINDOWMANAGER.switchTo(std::make_unique<Desktop>(nullptr));
            frame();
            GAMECLIENT.stop();
            hostBridge.Leave();
            awaitLong([&] { return hostBridge.GetStatus().state == warpzone::State::Idle; });
        });
    } catch(...)
    {
        stopBridges();
        throw;
    }
    stopBridges();
}
// W3 host side: the online party page opens a Warpzone room for its game, asks the host about a knocking guest,
// and the guest's RTTR connection through the room becomes a player of the real server; closing the room tells
// the guest. Same requirements as above.
BOOST_FIXTURE_TEST_CASE(WarpzoneRoomOpensFromThePartyPageAndLetsAGuestIn, JoinFixture)
{
    const char* homes = std::getenv("S25COOP_WARPZONE_TEST_HOMES");
    if(!homes)
    {
        BOOST_TEST_MESSAGE("skipped: S25COOP_WARPZONE_TEST_HOMES is not set");
        return;
    }
    const std::string savedName = SETTINGS.lobby.name;
    auto& hostBridge = warpzone::Bridge::get();
    warpzone::Bridge guest;
    const auto awaitLong = [&](const auto& ready) {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(40);
        bool done = ready();
        while(!done && std::chrono::steady_clock::now() < deadline)
        {
            frame();
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
            done = ready();
        }
        BOOST_TEST_REQUIRE(done);
    };
    const auto stopBridges = [&] {
        guest.stop();
        hostBridge.stop();
        SETTINGS.lobby.name = savedName;
    };
    try
    {
        checkedJoin([&] {
            BOOST_TEST_REQUIRE((hostBridge.start(rttr::version::getVersion(), {}, std::string(homes) + "/host")
                                == warpzone::Launch::None));
            BOOST_TEST_REQUIRE(
              (guest.start(rttr::version::getVersion(), {}, std::string(homes) + "/guest") == warpzone::Launch::None));
            SETTINGS.lobby.name = "s25test-host";
            const auto folder = RTTRCONFIG.expandPath(s25::folders::mapsOwn);
            boost::filesystem::create_directories(folder);
            boost::filesystem::copy_file(mapPath(), folder / "Online.SWD");
            enter(false);
            choose(Online::ID_Host);
            choose(dskFrontEndHost::ID_Maps);
            choose(dskFrontEndMaps::ID_Category);
            pressN(pad, PadButton::DpadDown, 3);
            press(pad, PadButton::A);
            frame();
            choose(dskFrontEndMaps::ID_Continue);
            BOOST_TEST_REQUIRE(desktopAs<dskFrontEndHost>());
            type(dskFrontEndHost::ID_Name, U"Warpzone sofa");
            type(dskFrontEndHost::ID_Password, U"secret");
            Socket reservation;
            BOOST_TEST_REQUIRE(reservation.listen(0, false, false));
            sockaddr_in address{};
            socklen_t length = sizeof(address);
            BOOST_TEST_REQUIRE(getsockname(reservation.getSocket(), reinterpret_cast<sockaddr*>(&address), &length)
                               == 0);
            port = ntohs(address.sin_port);
            reservation.close();
            const auto portText = std::to_string(port);
            type(dskFrontEndHost::ID_Port, std::u32string(portText.begin(), portText.end()));
            choose(dskFrontEndHost::ID_Start);
            await([] { return desktopAs<dskParty>() != nullptr; });
            auto& party = *desktopAs<dskParty>();
            BOOST_TEST_REQUIRE(party.IsOnline());
            const auto lobby = GAMECLIENT.getGameLobby();

            // The button opens the room; the join line says so.
            auto* button = party.getCtrl<ctrlTextButton>(dskParty::ID_Warpzone);
            BOOST_TEST_REQUIRE(button->isVisible());
            BOOST_TEST(button->getText() == _("Open Warpzone room"));
            click(*button);
            // Who may find it (B9): everyone.
            awaitLong([] { return dynamic_cast<iwMsgbox*>(WINDOWMANAGER.getTopMostWindow()) != nullptr; });
            click(*dynamic_cast<iwMsgbox*>(WINDOWMANAGER.getTopMostWindow())->getCtrl<Window>(2)); // Everyone
            awaitLong([&] { return hostBridge.GetStatus().state == warpzone::State::Hosting; });
            frame();
            BOOST_TEST(button->getText() == _("Close Warpzone room"));
            BOOST_TEST(party.getCtrl<ctrlText>(dskParty::ID_Address)->getText().find("Warpzone room open") == 0u);
            const std::string roomId = hostBridge.GetStatus().room;

            // The guest knocks; the host is asked and says yes.
            guest.Join(roomId, "s25test-guest");
            awaitLong([] { return dynamic_cast<iwMsgbox*>(WINDOWMANAGER.getTopMostWindow()) != nullptr; });
            click(*dynamic_cast<iwMsgbox*>(WINDOWMANAGER.getTopMostWindow())->getCtrl<Window>(2)); // Yes
            awaitLong([&] { return guest.GetStatus().state == warpzone::State::Joined; });

            // An RTTR client on the guest's side, through the room, into the real server.
            BOOST_TEST_REQUIRE(host.connect("127.0.0.1", guest.GetStatus().localPort, false));
            awaitLong([&] {
                receiveHost();
                return hostSlot.has_value();
            });
            send(GameMessage_Server_Type(ServerType::Direct, rttr::version::getRevision()));
            awaitLong([&] {
                receiveHost();
                return hostVersion;
            });
            send(GameMessage_Server_Password("secret"));
            awaitLong([&] {
                receiveHost();
                return hostPassword;
            });
            send(GameMessage_Player_Name(0xFF, "Warpzone guest"));
            // The map came through the room too: the checksum completes the join.
            CompressedData data;
            unsigned checksum = 0;
            BOOST_TEST_REQUIRE(data.compressFromFile(mapPath(), &checksum));
            send(GameMessage_Map_Checksum(checksum, 0));
            awaitLong([&] {
                receiveHost();
                return lobby->getPlayer(*hostSlot).ps == PlayerState::Occupied
                       && lobby->getPlayer(*hostSlot).name == "Warpzone guest";
            });
            awaitLong([&] { return hostBridge.GetStatus().peers == 1u; });
            frame();
            BOOST_TEST(party.getCtrl<ctrlText>(dskParty::ID_Address)->getText().find("1 connected")
                       != std::string::npos);

            // Closing the room tells the guest; its RTTR connection ends with it.
            click(*button);
            awaitLong([&] { return hostBridge.GetStatus().state == warpzone::State::Idle; });
            awaitLong([&] { return guest.GetStatus().state == warpzone::State::Failed; });
            BOOST_TEST(guest.GetStatus().error == "The room was closed.");
            awaitLong([&] { return lobby->getPlayer(*hostSlot).ps == PlayerState::Free; });
        });
    } catch(...)
    {
        stopBridges();
        throw;
    }
    stopBridges();
}
// The tunnel itself over Warpzone's relay: `wz host s25coop --relay` (an echo peer that forces the relay) prints a
// code; with S25COOP_WARPZONE_ECHO_CODE set to it, 300 KB go through a joined room and must come back intact and
// in order (many 1100-byte datagrams each way).
BOOST_AUTO_TEST_CASE(WarpzoneTunnelCarriesALargeStreamOverTheRelay)
{
    const char* homes = std::getenv("S25COOP_WARPZONE_TEST_HOMES");
    const char* code = std::getenv("S25COOP_WARPZONE_ECHO_CODE");
    if(!homes || !code)
    {
        BOOST_TEST_MESSAGE("skipped: S25COOP_WARPZONE_ECHO_CODE is not set");
        return;
    }
    warpzone::Bridge guest;
    BOOST_TEST_REQUIRE(
      (guest.start(rttr::version::getVersion(), {}, std::string(homes) + "/guest") == warpzone::Launch::None));
    const auto waitFor = [](const auto& ready) {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(40);
        bool done = ready();
        while(!done && std::chrono::steady_clock::now() < deadline)
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
            done = ready();
        }
        return done;
    };
    guest.JoinCode(code, "s25test-guest");
    BOOST_TEST_REQUIRE(waitFor([&] { return guest.GetStatus().state == warpzone::State::Joined; }));
    Socket socket;
    BOOST_TEST_REQUIRE(socket.connect("127.0.0.1", guest.GetStatus().localPort, false));
    const char* kb = std::getenv("S25COOP_WARPZONE_ECHO_KB");
    std::vector<uint8_t> sent((kb ? std::stoul(kb) : 300u) * 1024);
    for(size_t i = 0; i < sent.size(); ++i)
        sent[i] = static_cast<uint8_t>((i * 7919u) >> 3);
    std::vector<uint8_t> received;
    size_t offset = 0;
    const auto begin = std::chrono::steady_clock::now();
    const auto deadline = begin + std::chrono::seconds(120);
    while(received.size() < sent.size() && std::chrono::steady_clock::now() < deadline)
    {
        if(offset < sent.size())
        {
            const int chunk = static_cast<int>(std::min<size_t>(4096, sent.size() - offset));
            const int n = socket.send(sent.data() + offset, chunk);
            BOOST_TEST_REQUIRE(n > 0);
            offset += static_cast<size_t>(n);
        }
        SocketSet set;
        set.add(socket);
        if(set.select(10, 0) > 0)
        {
            uint8_t buffer[8192];
            const int n = socket.recv(buffer, sizeof(buffer));
            BOOST_TEST_REQUIRE(n > 0);
            received.insert(received.end(), buffer, buffer + n);
        }
    }
    BOOST_TEST_MESSAGE("relayed: " << guest.GetStatus().relayed << ", echoed " << received.size() << " bytes in "
                                    << std::chrono::duration_cast<std::chrono::milliseconds>(
                                         std::chrono::steady_clock::now() - begin)
                                         .count()
                                    << " ms");
    BOOST_TEST(guest.GetStatus().relayed);
    BOOST_TEST_REQUIRE(received.size() == sent.size());
    BOOST_TEST((received == sent));
    socket.close();
    guest.stop();
}
// The same volume through two bridges of ours (host to a local TCP echo server, guest), both with backpressure:
// 300 KB each way must arrive intact and in order.
BOOST_AUTO_TEST_CASE(WarpzoneTunnelCarriesALargeStreamIntact)
{
    const char* homes = std::getenv("S25COOP_WARPZONE_TEST_HOMES");
    if(!homes)
    {
        BOOST_TEST_MESSAGE("skipped: S25COOP_WARPZONE_TEST_HOMES is not set");
        return;
    }
    const auto waitFor = [](const auto& ready) {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(40);
        bool done = ready();
        while(!done && std::chrono::steady_clock::now() < deadline)
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
            done = ready();
        }
        return done;
    };
    Socket echoListener;
    uint16_t echoPort = 0;
    for(uint16_t candidate = 23665; candidate < 23700 && !echoPort; ++candidate)
    {
        if(echoListener.listen(candidate, false, false))
            echoPort = candidate;
    }
    BOOST_TEST_REQUIRE(echoPort != 0u);
    warpzone::Bridge hostBridge, guest;
    BOOST_TEST_REQUIRE((hostBridge.start(rttr::version::getVersion(), {}, std::string(homes) + "/host")
                        == warpzone::Launch::None));
    BOOST_TEST_REQUIRE((guest.start(rttr::version::getVersion(), {}, std::string(homes) + "/guest")
                        == warpzone::Launch::None));
    hostBridge.Host(echoPort, 2, "Echo", false, "s25test-host");
    BOOST_TEST_REQUIRE(waitFor([&] { return hostBridge.GetStatus().state == warpzone::State::Hosting; }));
    guest.Join(hostBridge.GetStatus().room, "s25test-guest");
    BOOST_TEST_REQUIRE(waitFor([&] { return guest.GetStatus().state == warpzone::State::Joined; }));
    Socket socket;
    BOOST_TEST_REQUIRE(socket.connect("127.0.0.1", guest.GetStatus().localPort, false));
    Socket echo;
    std::vector<uint8_t> sent(300 * 1024);
    for(size_t i = 0; i < sent.size(); ++i)
        sent[i] = static_cast<uint8_t>((i * 7919u) >> 3);
    std::vector<uint8_t> received;
    size_t offset = 0;
    const auto begin = std::chrono::steady_clock::now();
    const auto deadline = begin + std::chrono::seconds(120);
    uint8_t buffer[8192];
    while(received.size() < sent.size() && std::chrono::steady_clock::now() < deadline)
    {
        if(offset < sent.size())
        {
            const int chunk = static_cast<int>(std::min<size_t>(4096, sent.size() - offset));
            const int n = socket.send(sent.data() + offset, chunk);
            BOOST_TEST_REQUIRE(n > 0);
            offset += static_cast<size_t>(n);
        }
        SocketSet set;
        set.add(socket);
        set.add(echoListener);
        if(echo.isValid())
            set.add(echo);
        if(set.select(5, 0) <= 0)
            continue;
        if(set.inSet(echoListener))
            echo = echoListener.accept();
        if(echo.isValid() && set.inSet(echo))
        {
            const int n = echo.recv(buffer, sizeof(buffer));
            BOOST_TEST_REQUIRE(n > 0);
            for(int done = 0; done < n;)
            {
                const int w = echo.send(buffer + done, n - done);
                BOOST_TEST_REQUIRE(w > 0);
                done += w;
            }
        }
        if(set.inSet(socket))
        {
            const int n = socket.recv(buffer, sizeof(buffer));
            BOOST_TEST_REQUIRE(n > 0);
            received.insert(received.end(), buffer, buffer + n);
        }
    }
    BOOST_TEST_MESSAGE("relayed: " << guest.GetStatus().relayed << ", echoed " << received.size() << " bytes in "
                                    << std::chrono::duration_cast<std::chrono::milliseconds>(
                                         std::chrono::steady_clock::now() - begin)
                                         .count()
                                    << " ms");
    BOOST_TEST_REQUIRE(received.size() == sent.size());
    BOOST_TEST((received == sent));
    socket.close();
    guest.stop();
    hostBridge.stop();
}
#endif

BOOST_AUTO_TEST_SUITE_END()
