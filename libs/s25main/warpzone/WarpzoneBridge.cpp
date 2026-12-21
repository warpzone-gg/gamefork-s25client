// Copyright (C) 2026 s25coop contributors
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "WarpzoneBridge.h"
#include "Mods.h"
#include "Replays.h"
#include "mygettext/mygettext.h"
#include <atomic>
#include <deque>
#include <thread>

#ifdef RTTR_WITH_WARPZONE
#    include "s25util/Log.h"
#    include "s25util/Socket.h"
#    include "s25util/SocketSet.h"
#    include <boost/property_tree/json_parser.hpp>
#    include <boost/property_tree/ptree.hpp>
#    include <chrono>
#    include <cstdlib>
#    include <future>
#    include <map>
#    include <set>
#    include <sstream>
#    include <warpzone.h>
#endif

namespace warpzone {

#ifdef RTTR_WITH_WARPZONE
namespace {
    namespace pt = boost::property_tree;

    std::optional<pt::ptree> parseJson(const char* json)
    {
        if(!json || !*json)
            return std::nullopt;
        try
        {
            std::istringstream in(json);
            pt::ptree tree;
            pt::read_json(in, tree);
            return tree;
        } catch(const std::exception&)
        {
            return std::nullopt;
        }
    }

    /// A JSON string literal. Bytes that are not valid UTF-8 become '?', so a map title in an old codepage cannot
    /// make the server refuse the room.
    std::string jsonString(const std::string& text)
    {
        std::string out = "\"";
        for(size_t i = 0; i < text.size(); ++i)
        {
            const auto ch = static_cast<unsigned char>(text[i]);
            if(ch >= 0x80)
            {
                const size_t len = (ch & 0xE0) == 0xC0 ? 2 : (ch & 0xF0) == 0xE0 ? 3 : (ch & 0xF8) == 0xF0 ? 4 : 0;
                bool valid = len && i + len <= text.size();
                for(size_t k = 1; valid && k < len; ++k)
                    valid = (static_cast<unsigned char>(text[i + k]) & 0xC0) == 0x80;
                if(valid)
                {
                    out.append(text, i, len);
                    i += len - 1;
                } else
                    out += '?';
                continue;
            }
            switch(ch)
            {
                case '"': out += "\\\""; break;
                case '\\': out += "\\\\"; break;
                case '\n': out += "\\n"; break;
                case '\r': out += "\\r"; break;
                case '\t': out += "\\t"; break;
                default:
                    if(ch < 0x20)
                    {
                        char buf[8];
                        snprintf(buf, sizeof(buf), "\\u%04x", static_cast<unsigned>(ch));
                        out += buf;
                    } else
                        out += static_cast<char>(ch);
            }
        }
        return out + "\"";
    }

    unsigned countOrNumber(const pt::ptree& node)
    {
        if(!node.empty())
            return static_cast<unsigned>(node.size());
        try
        {
            return node.get_value<unsigned>();
        } catch(const std::exception&)
        {
            return 0;
        }
    }

    bool trace()
    {
        static const bool enabled = getenv("S25COOP_WARPZONE_TRACE") != nullptr;
        return enabled;
    }

    bool isLoopback(const std::string& ip)
    {
        return ip == "127.0.0.1" || ip == "::1" || ip == "::ffff:127.0.0.1";
    }

    constexpr size_t maxPayload = WZ_MAX_DATAGRAM - 2;
    /// Stop reading a TCP stream while this much of it waits for the room (backpressure).
    constexpr size_t maxQueued = 64 * 1024;
    using Clock = std::chrono::steady_clock;
} // namespace
#endif

struct Bridge::Impl
{
    mutable std::mutex mutex;
    Status status;
    std::optional<std::vector<Room>> rooms;
    std::deque<Knock> knocks;
    std::string launchTarget;
    Launch launch = Launch::None;
    bool launchByCode = false;
    bool hostOnArrival = false;
    std::deque<WarpMessage> warpMessages;
    std::deque<std::vector<uint8_t>> spectatorData;
    std::shared_ptr<replays::StreamSource> spectatorSource;
    bool spectatorsAllowed = false;
    std::string peersCsv;
    std::deque<std::function<void()>> commands;
    std::atomic<bool> stop{false};
    std::thread thread;

    void Queue(std::function<void()> command)
    {
        std::lock_guard<std::mutex> lock(mutex);
        commands.push_back(std::move(command));
    }
    template<class F>
    void update(F&& change)
    {
        std::lock_guard<std::mutex> lock(mutex);
        change(status);
        ++status.revision;
    }
    void setState(State state, const std::string& error = "")
    {
        update([state, &error](Status& s) {
            const unsigned revision = s.revision;
            s = Status();
            s.state = state;
            s.error = error;
            s.revision = revision;
        });
    }

#ifdef RTTR_WITH_WARPZONE
    // Everything below belongs to the bridge thread (libwarpzone wants all its calls from one thread).
    wz_client* client = nullptr;
    std::string version;
    bool loggedIn = false;
    bool hasName = false;
    /// Waits for the login (and a username) before it runs.
    std::function<void()> pending;
    std::string pendingName;
    Clock::time_point pendingSince;
    bool registering = false;
    bool hosting = false;
    bool guest = false;
    /// B11e: in a room as a spectator (neither host nor guest: nothing is tunnelled).
    bool watching = false;
    /// Guest: waiting for wz_sync_mods to install the room's mod set (this lockfile hash)
    bool syncingMods = false;
    std::string syncingLockfile;
    /// Host: the spectator feed of the current recording, the writer it was made for, who watches, how far behind.
    wz_spectator_feed* feed = nullptr;
    void* feedWriter = nullptr;
    replays::StreamSource* feedSource = nullptr;
    /// The visibility of the room we host, for "friends" spectators.
    std::string hostVisibility;
    std::set<wz_peer> spectators;
    uint32_t spectatorDelay = spectatorDelaySeconds;
    uint16_t gamePort = 0;
    /// Frames for one peer that wz_send did not take yet, in order.
    struct Outbox
    {
        std::deque<std::vector<uint8_t>> frames;
        size_t bytes = 0;
    };
    struct HostStream
    {
        Socket socket;
        uint8_t conn = 0;
    };
    /// Host: one TCP connection to the local RTTR server per guest.
    std::map<wz_peer, HostStream> streams;
    std::map<wz_peer, Outbox> outboxes;
    std::map<wz_peer, bool> peers; // connected peers: relayed?
    /// Guest: the host's peer id once known; frames wait in outboxes[0] until then.
    std::optional<wz_peer> hostPeer;
    std::string hostName;
    Outbox guestBacklog;
    Socket listener;
    Socket local;
    uint8_t conn = 0;

    void run(const std::string& home, const std::string& server, const std::vector<std::string>& args,
             std::promise<int>& started);
    void handleEvent(const wz_event& ev);
    void HandleData(wz_peer peer, const uint8_t* data, size_t len);
    void Pump();
    void SendFrame(wz_peer peer, Frame type, uint8_t connection, const uint8_t* data = nullptr, size_t len = 0);
    Outbox* OutboxFor(wz_peer peer);
    void flush();
    void WithName(const std::string& name, std::function<void()> action);
    void ResetRoom();
    /// Guest in the room (and its mods installed): listen for RTTR's client
    void OpenGuestPort();
    void Fail(const std::string& error);
    void PublishPeers();
    void PumpSpectators();
    void DropFeed();
    static bool SendAll(const Socket& socket, const uint8_t* data, size_t len);
#endif
};

Bridge& Bridge::get()
{
    // Never destroyed: GameClient's static destructor may still call Leave(). Stop() joins the thread.
    static Bridge* bridge = new Bridge;
    return *bridge;
}

bool Bridge::Compiled()
{
#ifdef RTTR_WITH_WARPZONE
    return true;
#else
    return false;
#endif
}

Bridge::Bridge() : impl_(std::make_unique<Impl>()) {}

Bridge::~Bridge()
{
    stop();
}

bool Bridge::Running() const
{
    return impl_->thread.joinable();
}

Status Bridge::GetStatus() const
{
    std::lock_guard<std::mutex> lock(impl_->mutex);
    return impl_->status;
}

std::optional<std::vector<Room>> Bridge::TakeRooms()
{
    std::lock_guard<std::mutex> lock(impl_->mutex);
    auto rooms = std::move(impl_->rooms);
    impl_->rooms.reset();
    return rooms;
}

std::optional<Knock> Bridge::TakeKnock()
{
    std::lock_guard<std::mutex> lock(impl_->mutex);
    if(impl_->knocks.empty())
        return std::nullopt;
    Knock knock = impl_->knocks.front();
    impl_->knocks.pop_front();
    return knock;
}

std::string Bridge::GetLaunchTarget() const
{
    std::lock_guard<std::mutex> lock(impl_->mutex);
    return impl_->launchTarget;
}

Launch Bridge::TakeLaunch()
{
    std::lock_guard<std::mutex> lock(impl_->mutex);
    const Launch launch = impl_->launch;
    impl_->launch = Launch::None;
    return launch;
}

bool Bridge::LaunchByCode() const
{
    std::lock_guard<std::mutex> lock(impl_->mutex);
    return impl_->launchByCode;
}

void Bridge::SetHostOnArrival(bool host)
{
    std::lock_guard<std::mutex> lock(impl_->mutex);
    impl_->hostOnArrival = host;
}

bool Bridge::TakeHostOnArrival()
{
    std::lock_guard<std::mutex> lock(impl_->mutex);
    const bool host = impl_->hostOnArrival;
    impl_->hostOnArrival = false;
    return host;
}

std::vector<WarpMessage> Bridge::TakeWarpMessages()
{
    std::lock_guard<std::mutex> lock(impl_->mutex);
    std::vector<WarpMessage> result(impl_->warpMessages.begin(), impl_->warpMessages.end());
    impl_->warpMessages.clear();
    return result;
}

std::vector<std::vector<uint8_t>> Bridge::TakeSpectatorData()
{
    std::lock_guard<std::mutex> lock(impl_->mutex);
    std::vector<std::vector<uint8_t>> result(std::make_move_iterator(impl_->spectatorData.begin()),
                                             std::make_move_iterator(impl_->spectatorData.end()));
    impl_->spectatorData.clear();
    return result;
}

bool Bridge::SpectatorsAllowed() const
{
    std::lock_guard<std::mutex> lock(impl_->mutex);
    return impl_->spectatorsAllowed;
}

std::string Bridge::PeersCsv() const
{
    std::lock_guard<std::mutex> lock(impl_->mutex);
    return impl_->peersCsv;
}

#ifndef RTTR_WITH_WARPZONE
Launch Bridge::start(const std::string&, const std::vector<std::string>&, const std::string&, const std::string&)
{
    return Launch::None;
}
void Bridge::stop() {}
void Bridge::Host(uint16_t, unsigned, const std::string&, bool, const std::string&, const std::string&) {}
void Bridge::HostOpen(uint16_t, unsigned, const std::string&, const std::string&, const std::string&) {}
void Bridge::SendWarp(const std::string&) {}
void Bridge::Join(const std::string&, const std::string&, const std::string&) {}
void Bridge::JoinCode(const std::string&, const std::string&) {}
void Bridge::Leave() {}
void Bridge::SetClosed(bool) {}
void Bridge::AnswerKnock(const std::string&, bool) {}
void Bridge::RequestRooms() {}
void Bridge::Watch(const std::string&, const std::string&, const std::string&) {}
void Bridge::SetSpectatorStream(std::shared_ptr<replays::StreamSource>) {}
void Bridge::SetSpectatorsAllowed(bool) {}
#else

Launch Bridge::start(const std::string& gameVersion, const std::vector<std::string>& args, const std::string& home,
                     const std::string& server)
{
    if(Running())
        return Launch::None;
    impl_->stop = false;
    impl_->version = gameVersion;
    // The launcher's join target, for the join page (wz_handle_launch reads the same arguments on the thread).
    for(size_t i = 0; i < args.size(); ++i)
    {
        for(const std::string option : {"--warpzone-join", "--warpzone-code"})
        {
            std::string value;
            if(args[i] == option && i + 1 < args.size())
                value = args[i + 1];
            else if(args[i].rfind(option + "=", 0) == 0)
                value = args[i].substr(option.size() + 1);
            if(!value.empty())
            {
                std::lock_guard<std::mutex> lock(impl_->mutex);
                impl_->launchTarget = value;
                impl_->launchByCode = option == "--warpzone-code";
            }
        }
    }
    std::promise<int> started;
    auto result = started.get_future();
    impl_->thread = std::thread([this, home, server, args, &started] { impl_->run(home, server, args, started); });
    const int handled = result.get();
    if(handled < 0)
    {
        impl_->thread.join();
        impl_->setState(State::Unavailable);
        return Launch::None;
    }
    const Launch launch = handled == 1 ? Launch::Join : handled == 2 ? Launch::Host : Launch::None;
    std::lock_guard<std::mutex> lock(impl_->mutex);
    impl_->launch = launch;
    return launch;
}

void Bridge::stop()
{
    if(!Running())
        return;
    impl_->stop = true;
    impl_->thread.join();
    impl_->setState(State::Unavailable);
}

void Bridge::HostOpen(uint16_t gamePort, unsigned maxPlayers, const std::string& map, const std::string& name,
                      const std::string& visibility)
{
    Host(gamePort, maxPlayers, map, false, name, visibility);
}

void Bridge::SendWarp(const std::string& json)
{
    if(!Running())
        return;
    impl_->Queue([this, json] {
        Impl& d = *impl_;
        const auto* data = reinterpret_cast<const uint8_t*>(json.data());
        if(trace())
            LOG.write("Warpzone: warp out %1%\n") % json;
        if(d.hosting)
            wz_broadcast(d.client, warpChannel, data, json.size(), 1);
        else if(d.guest && d.hostPeer)
            wz_send(d.client, *d.hostPeer, warpChannel, data, json.size(), 1);
    });
}

void Bridge::Host(uint16_t gamePort, unsigned maxPlayers, const std::string& map, bool approve, const std::string& name,
                  const std::string& visibility)
{
    if(!Running())
        return;
    impl_->setState(State::Opening);
    const std::string vis = visibility == "friends" || visibility == "unlisted" ? visibility : "public";
    // M3: the room names the host's active mod set; joiners install exactly that before they connect
    const std::string lockfile = mods::active().hash;
    impl_->Queue([this, gamePort, maxPlayers, map, approve, name, vis, lockfile] {
        Impl& d = *impl_;
        d.ResetRoom();
        d.setState(State::Opening);
        d.WithName(name, [&d, gamePort, maxPlayers, map, approve, vis, lockfile] {
            d.gamePort = gamePort;
            d.hosting = true;
            d.hostVisibility = vis;
            bool watchable;
            {
                std::lock_guard<std::mutex> lock(d.mutex);
                watchable = d.spectatorsAllowed;
            }
            // Friends-only rooms still knock: the room code on the host's screen would let anyone in otherwise.
            const bool knock = approve;
            const std::string options = "{\"max_players\":" + std::to_string(std::max(2u, maxPlayers))
                                        + ",\"visibility\":\"" + vis + "\",\"entry\":\"" + (knock ? "approve" : "open")
                                        + "\",\"metadata\":{\"map\":" + jsonString(map) + "}"
                                        // B11e: if the host allows it, who may find the room may watch, a little behind
                                        + ",\"spectators\":\""
                                        + (!watchable ? "nobody" : vis == "friends" ? "friends" : "everyone")
                                        + "\",\"spectator_delay_s\":" + std::to_string(spectatorDelaySeconds)
                                        + ",\"max_spectators\":16"
                                        + (lockfile.empty() ? "" : ",\"lockfile\":" + jsonString(lockfile)) + "}";
            wz_host(d.client, options.c_str());
        });
    });
}

void Bridge::Join(const std::string& room, const std::string& name, const std::string& code)
{
    if(!Running())
        return;
    impl_->setState(State::Opening);
    impl_->Queue([this, room, name, code] {
        Impl& d = *impl_;
        d.ResetRoom();
        d.setState(State::Opening);
        d.WithName(name, [&d, room, code] {
            if(trace())
                LOG.write("Warpzone: join %1%\n") % room;
            d.guest = true;
            // An invite carries "<room>#<secret>".
            const auto hash = room.find('#');
            const std::string id = room.substr(0, hash);
            const std::string secret = hash == std::string::npos ? "" : room.substr(hash + 1);
            wz_join(d.client, id.c_str(), code.empty() ? nullptr : code.c_str(),
                    secret.empty() ? nullptr : secret.c_str());
        });
    });
}

void Bridge::JoinCode(const std::string& code, const std::string& name)
{
    if(!Running())
        return;
    impl_->setState(State::Opening);
    impl_->Queue([this, code, name] {
        Impl& d = *impl_;
        d.ResetRoom();
        d.setState(State::Opening);
        d.WithName(name, [&d, code] {
            d.guest = true;
            wz_join_code(d.client, code.c_str());
        });
    });
}

void Bridge::Watch(const std::string& room, const std::string& name, const std::string& code)
{
    if(!Running())
        return;
    impl_->setState(State::Opening);
    impl_->Queue([this, room, name, code] {
        Impl& d = *impl_;
        d.ResetRoom();
        d.setState(State::Opening);
        d.WithName(name, [&d, room, code] {
            d.watching = true;
            {
                std::lock_guard<std::mutex> lock(d.mutex);
                d.spectatorData.clear();
            }
            if(room.empty())
            {
                wz_join_code_spectator(d.client, code.c_str());
                return;
            }
            const auto hash = room.find('#');
            const std::string id = room.substr(0, hash);
            const std::string secret = hash == std::string::npos ? "" : room.substr(hash + 1);
            wz_join_spectator(d.client, id.c_str(), code.empty() ? nullptr : code.c_str(),
                              secret.empty() ? nullptr : secret.c_str());
        });
    });
}

void Bridge::SetSpectatorsAllowed(const bool allowed)
{
    {
        std::lock_guard<std::mutex> lock(impl_->mutex);
        impl_->spectatorsAllowed = allowed;
    }
    if(!Running())
        return;
    impl_->Queue([this, allowed] {
        Impl& d = *impl_;
        if(d.hosting)
            wz_set_spectators(d.client,
                              !allowed                        ? "nobody" :
                              d.hostVisibility == "friends" ? "friends" :
                                                              "everyone",
                              spectatorDelaySeconds, 16);
    });
}

void Bridge::SetSpectatorStream(std::shared_ptr<replays::StreamSource> source)
{
    // Read by the bridge thread under the same mutex; the feed follows at its next round
    std::lock_guard<std::mutex> lock(impl_->mutex);
    impl_->spectatorSource = std::move(source);
}

void Bridge::Leave()
{
    if(!Running())
        return;
    // Idle at once: a page opened right after this must not see the old room's port.
    impl_->setState(State::Idle);
    impl_->Queue([this] {
        impl_->ResetRoom();
        impl_->setState(State::Idle);
    });
}

void Bridge::SetClosed(bool closed)
{
    if(!Running())
        return;
    impl_->Queue([this, closed] {
        if(impl_->hosting)
            wz_set_closed(impl_->client, closed ? 1 : 0);
    });
}

void Bridge::AnswerKnock(const std::string& knock, bool accept)
{
    if(!Running())
        return;
    impl_->Queue([this, knock, accept] {
        if(trace())
            LOG.write("Warpzone: answer knock %1% %2% (hosting %3%)\n") % knock % accept % impl_->hosting;
        if(impl_->hosting)
            wz_answer_knock(impl_->client, knock.c_str(), accept ? 1 : 0);
    });
}

void Bridge::RequestRooms()
{
    if(!Running())
        return;
    impl_->Queue([this] { wz_list_rooms(impl_->client, 0); });
}

void Bridge::Impl::Fail(const std::string& error)
{
    ResetRoom();
    setState(State::Failed, error);
}

void Bridge::Impl::WithName(const std::string& name, std::function<void()> action)
{
    if(loggedIn && hasName)
    {
        action();
        return;
    }
    pending = std::move(action);
    pendingName = name;
    pendingSince = Clock::now();
    if(loggedIn && !registering)
    {
        if(pendingName.empty())
            Fail(
              gettext_noop("This computer has no Warpzone name yet. Start the game once from the Warpzone launcher."));
        else
        {
            registering = true;
            wz_register(client, pendingName.c_str());
        }
    }
}

void Bridge::Impl::OpenGuestPort()
{
    // RTTR's client connects here; the first free port of a small range. Only this computer may use it
    // (checked on accept).
    uint16_t port = 0;
    for(uint16_t candidate = 13665; candidate < 13700 && !port; ++candidate)
    {
        if(listener.listen(candidate, false, false))
            port = candidate;
    }
    if(!port)
    {
        Fail(gettext_noop("No free local port for the Warpzone connection."));
        return;
    }
    update([port](Status& s) {
        s.state = State::Joined;
        s.localPort = port;
        s.error.clear();
    });
    LOG.write("Warpzone: joined the room, game connection on port %1%\n") % port;
}

void Bridge::Impl::ResetRoom()
{
    if(trace())
        LOG.write("Warpzone: reset room (hosting %1%, guest %2%)\n") % hosting % guest;
    if(hosting || guest || watching)
        wz_leave(client);
    // The feed stays with its recording (it drains it); only who watched goes
    if(feed)
    {
        for(const wz_peer peer : spectators)
            wz_spectator_feed_remove(feed, peer);
    }
    spectators.clear();
    spectatorDelay = spectatorDelaySeconds;
    hostVisibility.clear();
    watching = false;
    for(auto& entry : streams)
        entry.second.socket.close();
    streams.clear();
    outboxes.clear();
    peers.clear();
    hostPeer.reset();
    hostName.clear();
    guestBacklog = Outbox();
    listener.close();
    local.close();
    hosting = guest = false;
    syncingMods = false;
    pending = nullptr;
    std::lock_guard<std::mutex> lock(mutex);
    knocks.clear();
    warpMessages.clear();
    // spectatorData stays: what arrived before the room closed is still the game (Watch clears it)
    peersCsv.clear();
}

void Bridge::Impl::DropFeed()
{
    if(feed)
        wz_spectator_feed_free(feed);
    feed = nullptr;
    feedWriter = nullptr;
    feedSource = nullptr;
}

void Bridge::Impl::PumpSpectators()
{
    std::shared_ptr<replays::StreamSource> source;
    {
        std::lock_guard<std::mutex> lock(mutex);
        source = spectatorSource;
    }
    if(!source)
    {
        DropFeed();
        return;
    }
    // The game thread writes the recording under this lock; the feed only reads what the writer gives it. Pumped
    // also when no room is hosted (nobody to send to): the stream's chunks would pile up in the writer otherwise
    std::lock_guard<std::recursive_mutex> lock(source->mutex);
    if(source->writer != feedWriter || source.get() != feedSource)
    {
        DropFeed();
        feedSource = source.get();
        if(source->writer)
        {
            feed = wz_spectator_feed_new(static_cast<wz_replay_writer*>(source->writer), spectatorDelay);
            if(!feed)
                LOG.write("Warpzone: no spectator feed (%1%)\n") % (wz_last_error() ? wz_last_error() : "?");
            feedWriter = source->writer;
            for(const wz_peer peer : spectators)
            {
                if(feed)
                    wz_spectator_feed_add(feed, peer);
            }
        }
    }
    source->feeding = feed != nullptr;
    if(!feed || !feedWriter)
        return;
    // The game ended: nothing left to hold back
    if(source->ending && !source->ended)
        wz_spectator_feed_set_delay(feed, 0);
    wz_spectator_feed_pump(feed, static_cast<wz_replay_writer*>(feedWriter), client);
    if(source->ending)
        source->ended = true;
}

void Bridge::Impl::PublishPeers()
{
    bool anyRelayed = false;
    for(const auto& peer : peers)
        anyRelayed |= peer.second;
    const auto count = static_cast<unsigned>(peers.size());
    std::string csv;
    for(const auto& peer : peers)
        csv += (csv.empty() ? "" : ",") + std::to_string(peer.first);
    {
        std::lock_guard<std::mutex> lock(mutex);
        peersCsv = csv;
    }
    update([count, anyRelayed](Status& s) {
        s.peers = count;
        s.relayed = anyRelayed;
    });
}

Bridge::Impl::Outbox* Bridge::Impl::OutboxFor(wz_peer peer)
{
    if(hosting)
        return &outboxes[peer];
    if(!hostPeer)
        return &guestBacklog;
    return &outboxes[*hostPeer];
}

void Bridge::Impl::SendFrame(wz_peer peer, Frame type, uint8_t connection, const uint8_t* data, size_t len)
{
    std::vector<uint8_t> frame(len + 2);
    frame[0] = static_cast<uint8_t>(type);
    frame[1] = connection;
    if(len)
        std::copy(data, data + len, frame.begin() + 2);
    Outbox& box = *OutboxFor(peer);
    box.bytes += frame.size();
    box.frames.push_back(std::move(frame));
    flush();
}

void Bridge::Impl::flush()
{
    // Reliable frames go out in order; whatever wz_send does not take now waits for the next round.
    for(auto& entry : outboxes)
    {
        Outbox& box = entry.second;
        while(!box.frames.empty())
        {
            const auto& frame = box.frames.front();
            if(wz_send(client, entry.first, channel, frame.data(), frame.size(), 1) != 1)
                break;
            box.bytes -= frame.size();
            box.frames.pop_front();
        }
    }
}

bool Bridge::Impl::SendAll(const Socket& socket, const uint8_t* data, size_t len)
{
    while(len)
    {
        const int sent = socket.send(data, static_cast<int>(len));
        if(sent <= 0)
            return false;
        data += sent;
        len -= static_cast<size_t>(sent);
    }
    return true;
}

void Bridge::Impl::HandleData(wz_peer peer, const uint8_t* data, size_t len)
{
    if(len < 2)
        return;
    const auto type = static_cast<Frame>(data[0]);
    const uint8_t connection = data[1];
    data += 2;
    len -= 2;
    if(hosting)
    {
        auto it = streams.find(peer);
        if(type == Frame::open)
        {
            if(it != streams.end())
            {
                it->second.socket.close();
                streams.erase(it);
            }
            HostStream stream;
            stream.conn = connection;
            if(!stream.socket.connect("localhost", gamePort, false)
               && !stream.socket.connect("localhost", gamePort, true))
            {
                LOG.write("Warpzone: cannot reach the game server on port %1%\n") % gamePort;
                SendFrame(peer, Frame::Close, connection);
                return;
            }
            streams.emplace(peer, std::move(stream));
        } else if(it != streams.end() && it->second.conn == connection)
        {
            if(type == Frame::Data && SendAll(it->second.socket, data, len))
                return;
            if(type == Frame::Data)
                SendFrame(peer, Frame::Close, connection);
            it->second.socket.close();
            streams.erase(it);
        }
    } else if(guest && hostPeer && peer == *hostPeer && connection == conn && local.isValid())
    {
        if(type == Frame::Data && SendAll(local, data, len))
            return;
        if(type == Frame::Data)
            SendFrame(peer, Frame::Close, connection);
        if(type == Frame::Data || type == Frame::Close)
            local.close();
    }
}

void Bridge::Impl::handleEvent(const wz_event& ev)
{
    const auto json = parseJson(ev.json);
    if(trace() && ev.type != WZ_EVENT_PEER_DATA)
        LOG.write("Warpzone event %1% %2%\n") % static_cast<int>(ev.type) % (ev.json ? ev.json : "");
    switch(ev.type)
    {
        case WZ_EVENT_LOGGED_IN:
            loggedIn = true;
            hasName = json && json->get_child_optional("account") && !json->get_child("account").empty();
            // What friends see this account play (B9); an account without a name has no friends yet.
            if(hasName)
                wz_set_presence(client, "s25coop");
            if(pending)
                WithName(pendingName, std::move(pending));
            break;
        case WZ_EVENT_REGISTERED:
            registering = false;
            hasName = true;
            wz_set_presence(client, "s25coop");
            if(pending)
            {
                auto action = std::move(pending);
                pending = nullptr;
                action();
            }
            break;
        case WZ_EVENT_ROOM_HOSTED:
        {
            if(!hosting)
            {
                // Opened after the host closed it again (Close while Opening): close it for good.
                wz_leave(client);
                break;
            }
            std::string code = json ? json->get("code", "") : "";
            if(code == "null")
                code.clear();
            const std::string invite = json ? json->get("invite", "") : "";
            const std::string room = json ? json->get("room.id", "") : "";
            update([&](Status& s) {
                s.state = State::Hosting;
                s.room = room;
                s.code = code;
                s.invite = invite;
                s.error.clear();
            });
            LOG.write("Warpzone: room %1% open\n") % room;
            break;
        }
        case WZ_EVENT_KNOCKING:
            if(guest)
                update([](Status& s) { s.state = State::Knocking; });
            break;
        case WZ_EVENT_KNOCK_DENIED:
            if(guest)
                Fail(gettext_noop("The host did not let you in."));
            break;
        case WZ_EVENT_ROOM_JOINED:
        {
            if(hosting)
                break;
            if(watching)
            {
                update([](Status& s) {
                    s.state = State::Watching;
                    s.error.clear();
                });
                LOG.write("Warpzone: watching the room\n");
                break;
            }
            if(!guest)
            {
                // A join that completed after we left (or that nobody here asked for): leave again.
                wz_leave(client);
                break;
            }
            hostName = json ? json->get("room.host", "") : "";
            // M3: a room with mods: install and switch to exactly its set first (the map itself would also come
            // through RttR's map transfer, but scripts and campaigns may read more of the mod's files)
            std::string lockfile = json ? json->get("room.lockfile", "") : "";
            if(lockfile == "null")
                lockfile.clear();
            if(!lockfile.empty() && lockfile != mods::active().hash)
            {
                LOG.write("Warpzone: the room uses mod set %1%, installing it\n") % lockfile;
                syncingMods = true;
                syncingLockfile = lockfile;
                wz_sync_mods(client, lockfile.c_str());
                break;
            }
            OpenGuestPort();
            break;
        }
        case WZ_EVENT_MODS_SYNCED:
            // A late answer for a room we left since must not open the port for the next one
            if(syncingMods && guest && json && json->get("lockfile.hash", "") == syncingLockfile)
            {
                syncingMods = false;
                mods::reload();
                LOG.write("Warpzone: the room's mods are installed\n");
                OpenGuestPort();
            }
            break;
        case WZ_EVENT_KNOCK:
            if(json && hosting)
            {
                std::lock_guard<std::mutex> lock(mutex);
                knocks.push_back(Knock{json->get("knock", ""), json->get("username", "")});
            }
            break;
        case WZ_EVENT_PEER_JOINED:
        case WZ_EVENT_PEER_CONNECTED:
        case WZ_EVENT_PEER_PATH:
        {
            if(watching)
                break;
            // A guest's only peer is the room's host (rooms are a star).
            if(guest && !hostPeer
               && (ev.type != WZ_EVENT_PEER_JOINED || hostName.empty() || !json
                   || json->get("username", "") == hostName))
            {
                hostPeer = ev.peer;
                Outbox& box = outboxes[ev.peer];
                for(auto& frame : guestBacklog.frames)
                    box.frames.push_back(std::move(frame));
                box.bytes += guestBacklog.bytes;
                guestBacklog = Outbox();
                flush();
            }
            if(ev.type != WZ_EVENT_PEER_JOINED)
            {
                peers[ev.peer] = json && json->get("relayed", false);
                PublishPeers();
            }
            break;
        }
        case WZ_EVENT_PEER_DATA:
            if(watching)
            {
                if(ev.channel == spectatorChannel && ev.len > 0)
                {
                    std::lock_guard<std::mutex> lock(mutex);
                    spectatorData.emplace_back(ev.data, ev.data + ev.len);
                }
            } else if(ev.channel == channel)
                HandleData(ev.peer, ev.data, ev.len);
            else if(ev.channel == warpChannel && ev.len > 0 && (hosting || guest))
            {
                WarpMessage msg;
                msg.peer = std::to_string(ev.peer);
                msg.data.assign(reinterpret_cast<const char*>(ev.data), ev.len);
                if(trace())
                    LOG.write("Warpzone: warp in from %1%: %2%\n") % msg.peer % msg.data;
                std::lock_guard<std::mutex> lock(mutex);
                warpMessages.push_back(std::move(msg));
            }
            break;
        case WZ_EVENT_PEER_LEFT:
        {
            if(peers.count(ev.peer))
            {
                std::lock_guard<std::mutex> lock(mutex);
                warpMessages.push_back(WarpMessage{std::to_string(ev.peer), "", true});
            }
            peers.erase(ev.peer);
            outboxes.erase(ev.peer);
            if(auto it = streams.find(ev.peer); it != streams.end())
            {
                it->second.socket.close();
                streams.erase(it);
            }
            if(guest && hostPeer && ev.peer == *hostPeer)
            {
                local.close();
                hostPeer.reset();
            }
            PublishPeers();
            break;
        }
        case WZ_EVENT_SPECTATOR_JOINED:
        case WZ_EVENT_SPECTATOR_LEFT:
            if(!hosting)
                break;
            if(ev.type == WZ_EVENT_SPECTATOR_JOINED)
            {
                spectators.insert(ev.peer);
                if(feed)
                    wz_spectator_feed_add(feed, ev.peer);
            } else
            {
                spectators.erase(ev.peer);
                if(feed)
                    wz_spectator_feed_remove(feed, ev.peer);
            }
            update([n = static_cast<unsigned>(spectators.size())](Status& s) { s.spectators = n; });
            break;
        case WZ_EVENT_ROOM_UPDATED:
            if(hosting && json)
            {
                spectatorDelay = json->get("room.spectator_delay_s", spectatorDelay);
                if(feed)
                    wz_spectator_feed_set_delay(feed, spectatorDelay);
            }
            break;
        case WZ_EVENT_ROOM_CLOSED:
        case WZ_EVENT_KICKED:
            if(hosting || guest || watching)
                Fail(ev.type == WZ_EVENT_KICKED ? gettext_noop("You were removed from the room.") :
                                                  gettext_noop("The room was closed."));
            break;
        case WZ_EVENT_ROOM_LIST:
        {
            std::vector<Room> list;
            if(json)
            {
                for(const auto& entry : *json)
                {
                    const auto& info = entry.second;
                    Room room;
                    room.id = info.get("id", "");
                    room.name = info.get("name", "");
                    room.map = info.get("metadata.map", "");
                    room.version = info.get("game_version", "");
                    if(const auto players = info.get_child_optional("players"))
                        room.players = countOrNumber(*players);
                    room.maxPlayers = info.get("max_players", 0u);
                    room.approve = info.get("entry", "") == "approve";
                    room.friendsOnly = info.get("visibility", "") == "friends";
                    const std::string watch = info.get("spectators", "nobody");
                    room.spectators = !watch.empty() && watch != "nobody";
                    room.compatible = room.version == version;
                    if(!room.id.empty())
                        list.push_back(std::move(room));
                }
            }
            std::lock_guard<std::mutex> lock(mutex);
            rooms = std::move(list);
            break;
        }
        case WZ_EVENT_ERROR:
        {
            const std::string op = json ? json->get("op", "") : "";
            const std::string message = json ? json->get("message", "") : "";
            LOG.write("Warpzone: %1% failed: %2%\n") % op % message;
            if(op == "register")
                registering = false;
            // Only what this computer asked for fails; a transient error of the session leaves a room alone.
            const bool modsFailed = op == "mods" && syncingMods && guest;
            if(op == "mods")
                syncingMods = false;
            const bool request = op == "register" || op == "host" || op == "join" || op == "join_code" || modsFailed;
            // Presence is a courtesy: its failure never cancels what the player is doing.
            if(op != "presence" && (pending || (request && (hosting || guest || watching || op == "register"))))
                Fail(message.empty() ? gettext_noop("Warpzone did not answer.") : message);
            break;
        }
        default: break;
    }
}

void Bridge::Impl::Pump()
{
    flush();
    SocketSet set;
    bool any = false;
    if(listener.isValid())
    {
        set.add(listener);
        any = true;
    }
    // A stream whose bytes still wait for the room is not read until they went out (backpressure).
    if(local.isValid() && OutboxFor(0)->bytes < maxQueued)
    {
        set.add(local);
        any = true;
    }
    for(const auto& entry : streams)
    {
        if(outboxes[entry.first].bytes < maxQueued)
        {
            set.add(entry.second.socket);
            any = true;
        }
    }
    if(!any)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
        return;
    }
    if(set.select(5, 0) <= 0)
        return;
    uint8_t buffer[maxPayload];
    if(listener.isValid() && set.inSet(listener))
    {
        Socket accepted = listener.accept();
        // Only RTTR on this computer, and one game connection at a time.
        if(accepted.isValid() && (!isLoopback(accepted.getPeerIP()) || local.isValid()))
            accepted.close();
        else if(accepted.isValid())
        {
            local = std::move(accepted);
            ++conn;
            SendFrame(0, Frame::open, conn);
        }
    }
    if(local.isValid() && set.inSet(local))
    {
        const int got = local.recv(buffer, sizeof(buffer));
        if(got > 0)
            SendFrame(0, Frame::Data, conn, buffer, static_cast<size_t>(got));
        else
        {
            SendFrame(0, Frame::Close, conn);
            local.close();
        }
    }
    for(auto it = streams.begin(); it != streams.end();)
    {
        if(set.inSet(it->second.socket))
        {
            const int got = it->second.socket.recv(buffer, sizeof(buffer));
            if(got > 0)
                SendFrame(it->first, Frame::Data, it->second.conn, buffer, static_cast<size_t>(got));
            else
            {
                SendFrame(it->first, Frame::Close, it->second.conn);
                it->second.socket.close();
                it = streams.erase(it);
                continue;
            }
        }
        ++it;
    }
}

void Bridge::Impl::run(const std::string& home, const std::string& server, const std::vector<std::string>& args,
                       std::promise<int>& started)
{
    // Created, used and destroyed on this thread only.
    wz_config config{};
    config.abi = WZ_ABI_VERSION;
    config.server = server.empty() ? nullptr : server.c_str();
    config.game = "s25coop";
    config.game_version = version.c_str();
    config.home = home.empty() ? nullptr : home.c_str();
    config.auto_join_matches = 0;
    client = wz_create(&config);
    if(!client)
    {
        const char* error = wz_last_error();
        LOG.write("Warpzone: not available (%1%)\n") % (error ? error : "?");
        started.set_value(-1);
        return;
    }
    setState(State::Idle);
    std::vector<const char*> argv;
    for(const auto& arg : args)
        argv.push_back(arg.c_str());
    const int handled = wz_handle_launch(client, static_cast<int>(argv.size()), argv.data());
    if(handled == 1)
    {
        guest = true;
        setState(State::Opening);
    }
    started.set_value(handled); // `started` is gone after this
    while(!stop)
    {
        std::deque<std::function<void()>> todo;
        {
            std::lock_guard<std::mutex> lock(mutex);
            todo.swap(commands);
        }
        for(auto& command : todo)
            command();
        wz_poll(client);
        wz_event ev;
        while(wz_next_event(client, &ev))
            handleEvent(ev);
        PumpSpectators();
        if(pending && Clock::now() - pendingSince > std::chrono::seconds(20))
            Fail(gettext_noop("Warpzone is not reachable."));
        Pump();
    }
    // Leave/close the room and give the library a moment to tell the server, so the room does not linger in
    // browsers until its heartbeat times out.
    const bool inRoom = hosting || guest || watching;
    ResetRoom();
    for(unsigned i = 0; inRoom && i < 30; ++i)
    {
        wz_poll(client);
        wz_event ev;
        while(wz_next_event(client, &ev))
        {}
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    wz_destroy(client);
    client = nullptr;
    loggedIn = hasName = registering = false;
    {
        std::lock_guard<std::mutex> lock(mutex);
        commands.clear();
    }
}
#endif

} // namespace warpzone
