// Copyright (C) 2026 s25coop contributors
//
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace warpzone {
namespace replays {
    struct StreamSource;
}

/// A Warpzone room as the Internet browser shows it.
struct Room
{
    std::string id;
    std::string name;
    std::string map;
    std::string version;
    unsigned players = 0;
    unsigned maxPlayers = 0;
    /// Joiners knock and the host lets them in.
    bool approve = false;
    /// Same game version as ours: RTTR's network protocol needs it.
    bool compatible = false;
    /// Listed for the host's friends only (B9).
    bool friendsOnly = false;
    /// B11e: the host lets (some) people watch.
    bool spectators = false;
};

/// A guest knocking at the room we host.
struct Knock
{
    std::string id;
    std::string username;
};

enum class State
{
    /// Built without libwarpzone, or wz_create failed.
    Unavailable,
    /// Signed in (or trying to), in no room.
    Idle,
    /// Asked the server for a room / to join one.
    Opening,
    /// Hosting: guests' connections go to the RTTR server on this computer.
    Hosting,
    /// Knocked at a room, waiting for its host.
    Knocking,
    /// In a room as a guest: RTTR connects to 127.0.0.1:localPort.
    Joined,
    /// The last request failed or the room went away: see error.
    Failed,
    /// B11e: watching a room as a spectator: the host's game arrives through TakeSpectatorData.
    Watching
};

struct Status
{
    State state = State::Unavailable;
    std::string error;
    /// Hosting: the room id, its 6-character code (rooms with entry "code" only) and the invite link.
    std::string room;
    std::string code;
    std::string invite;
    /// Joined: the local port the RTTR client connects to.
    uint16_t localPort = 0;
    /// Hosting: connected guests; joined: 1 once the host is reachable.
    unsigned peers = 0;
    /// Some peer path goes through Warpzone's relay.
    bool relayed = false;
    /// Hosting: people watching (B11e).
    unsigned spectators = 0;
    /// Increases with every change, for pages that redraw on change.
    unsigned revision = 0;
};

/// A message on Warpzone's warp channel (255): the online game switch (docs/kit.md "Seamless switching").
struct WarpMessage
{
    /// The sending peer, as the warp group knows it.
    std::string peer;
    std::string data;
    /// No data: this peer left the room.
    bool left = false;
};

/// What the launcher asked for on the command line (--warpzone-join/--warpzone-code/--warpzone-host).
enum class Launch
{
    None,
    Join,
    Host
};

/// RTTR's game traffic is TCP between the clients and the hosting game's server. Warpzone rooms carry
/// datagrams between the host and its guests (hole-punched or relayed, encrypted). The bridge tunnels the
/// TCP streams through the room: on a guest it listens on 127.0.0.1 and RTTR's ordinary client connects
/// there; on the host every guest's stream becomes a TCP connection to the local RTTR server. The RTTR
/// game code does not know about Warpzone at all.
///
/// libwarpzone wants one thread for all its calls, so the bridge creates, uses and destroys its client on a
/// thread of its own that also moves the bytes (with backpressure: a TCP stream is not read while its bytes
/// still wait for the room); the UI only queues requests and reads Status. Without libwarpzone (CMake
/// option RTTR_WARPZONE off) every call is a no-op and the state stays Unavailable.
class Bridge
{
public:
    static Bridge& get();
    /// Was the game built with libwarpzone?
    static bool Compiled();

    Bridge();
    ~Bridge();
    Bridge(const Bridge&) = delete;
    Bridge& operator=(const Bridge&) = delete;

    /// Start the thread, which creates the client (home empty: the shared Warpzone identity) and reads the
    /// launcher's arguments; returns once that is done. Safe to call when not compiled in.
    Launch start(const std::string& gameVersion, const std::vector<std::string>& args, const std::string& home = "",
                 const std::string& server = "");
    void stop();
    bool Running() const;

    /// Open a public room whose guests reach the RTTR server listening on gamePort of this computer.
    /// approve: guests knock and the host lets them in (AnswerKnock). name: claimed as Warpzone username
    /// if this identity has none yet.
    /// visibility: "public", "friends" (listed for the host's friends only, who join without being let in) or
    /// "unlisted".
    void Host(uint16_t gamePort, unsigned maxPlayers, const std::string& map, bool approve, const std::string& name,
              const std::string& visibility = "public");
    /// Join by room id ("<id>" or "<id>#<secret>" from an invite) or by code.
    void Join(const std::string& room, const std::string& name, const std::string& code = "");
    void JoinCode(const std::string& code, const std::string& name);
    void Leave();
    /// Host: no new guests while the game runs.
    void SetClosed(bool closed);
    void AnswerKnock(const std::string& knock, bool accept);
    /// Ask for the public rooms; TakeRooms returns them once they arrived.
    void RequestRooms();

    /// B11e: watch a room instead of playing in it (id, "<id>#<secret>" or, with room empty, by code). Nothing is
    /// tunnelled; the host's delayed game arrives as stream bytes.
    void Watch(const std::string& room, const std::string& name, const std::string& code = "");
    /// Spectator: the stream's bytes that arrived since the last call, in order.
    std::vector<std::vector<uint8_t>> TakeSpectatorData();
    /// Host: the recording spectators are fed from (null: none). Fed while hosting a room; drained without
    /// spectators otherwise, so it never piles up.
    void SetSpectatorStream(std::shared_ptr<replays::StreamSource> source);
    /// Host: may people watch the rooms we host (friends rooms: friends only)? Off by default; applies to the open
    /// room at once and to rooms hosted later.
    void SetSpectatorsAllowed(bool allowed);
    bool SpectatorsAllowed() const;

    /// Warp channel: the host sends to every guest, a guest to the host. Reliable, in order.
    void SendWarp(const std::string& json);
    /// Received warp-channel messages (and peers that left), oldest first.
    std::vector<WarpMessage> TakeWarpMessages();
    /// The peers in the room (host: its guests; guest: the host), comma-separated, for the warp group.
    std::string PeersCsv() const;
    /// Host an open room (no knocking) for a warp match. visibility as in Host.
    void HostOpen(uint16_t gamePort, unsigned maxPlayers, const std::string& map, const std::string& name,
                  const std::string& visibility);

    Status GetStatus() const;
    std::optional<std::vector<Room>> TakeRooms();
    std::optional<Knock> TakeKnock();
    /// The room id/code the launcher asked to join (valid after Start returned Launch::Join).
    std::string GetLaunchTarget() const;
    /// What Start found on the command line, once (the title page acts on it).
    Launch TakeLaunch();
    /// Was the launch target a room code (--warpzone-code) rather than a room id?
    bool LaunchByCode() const;
    /// The party page opens a room by itself when it is reached (the launcher's host button).
    void SetHostOnArrival(bool host);
    bool TakeHostOnArrival();

    /// The tunnel frames on the Warpzone channel (exposed for tests): type, connection number, payload.
    enum class Frame : uint8_t
    {
        open = 'O',
        Data = 'D',
        Close = 'C'
    };
    static constexpr uint8_t channel = 0;
    static constexpr uint8_t warpChannel = 255;
    static constexpr uint8_t spectatorChannel = 254;
    /// How far spectators are behind the players, in seconds of game time.
    static constexpr unsigned spectatorDelaySeconds = 10;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace warpzone
