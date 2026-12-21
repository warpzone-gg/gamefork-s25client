// Copyright (C) 2026 s25coop contributors
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "LanServers.h"
#include "gameData/MaxPlayers.h"
#include "s25util/Serializer.h"
#include <algorithm>
#include <stdexcept>

namespace {
std::string readString(Serializer& ser, unsigned maxLength)
{
    // Decode untrusted varints here: the shared decoder shifts signed promoted bytes.
    uint32_t length = 0;
    for(unsigned shift = 0;; shift += 7)
    {
        const uint32_t byte = ser.popUnsignedChar();
        if(shift == 28 && (byte & 0xf0))
            throw std::runtime_error("Invalid LAN string length encoding");
        length |= (byte & 0x7f) << shift;
        if(!(byte & 0x80))
            break;
    }
    if(length > maxLength || length > ser.getBytesLeft())
        throw std::runtime_error("Invalid LAN string length");
    const auto* bytes = ser.popAndDiscard(length);
    return std::string(reinterpret_cast<const char*>(bytes), length);
}

bool readBool(Serializer& ser)
{
    const unsigned value = ser.popUnsignedChar();
    if(value > 1)
        throw std::runtime_error("Invalid LAN boolean");
    return value != 0;
}
} // namespace

namespace frontend {
LanDiscovery::LanDiscovery(const Config& config) : LANDiscoveryBase(config, false) {}

bool LanDiscovery::start()
{
    if(!listening_)
    {
        listening_ = LANDiscoveryBase::start();
        if(listening_)
            refresh();
    }
    return listening_;
}

void LanDiscovery::refresh()
{
    services_.clear();
    if(listening_)
        broadcast(request.data.data(), sizeof(request));
}

bool LanDiscovery::run()
{
    if(!listening_)
        return true;
    for(unsigned i = 0; i < packetBudget && isDataAvailable(); ++i)
    {
        LANDiscoveryClient::ServiceInfo service{};
        PeerAddr address;
        // One extra byte detects an oversized datagram even when recvfrom truncates it on POSIX.
        std::array<char, sizeof(service.info) + 1> data{};
        if(socket.recv(data.data(), data.size(), address) != static_cast<int>(sizeof(service.info)))
            continue;
        std::copy_n(data.begin(), service.info.data.size(), service.info.data.begin());
        if(service.info.getMagic() != config.magicResponse || service.info.getVersion() != config.version
           || service.info.getIsActive() > 1)
            continue;
        service.ip = address.getIp();
        if(!service.info.getIsActive())
            services_.erase(service.ip);
        // A malformed advertisement must neither replace a valid entry nor take one of the bounded slots.
        else if(!ReadLanServer(service))
            continue;
        else if(services_.count(service.ip) || services_.size() < serviceLimit)
            services_[service.ip] = std::move(service);
    }
    return !isDataAvailable();
}

std::string LanServer::Key() const
{
    return ip + ":" + std::to_string(info.port) + (info.isIPv6 ? "/6" : "/4");
}

std::optional<LanServer> ReadLanServer(const LANDiscoveryClient::ServiceInfo& service)
{
    try
    {
        const auto& payload = service.info.getPayload();
        Serializer ser(payload.data(), payload.size());
        LanServer result;
        result.ip = service.ip;
        auto& info = result.info;
        info.name = readString(ser, 64);
        info.hasPwd = readBool(ser);
        info.map = readString(ser, 64);
        info.curNumPlayers = ser.popUnsignedChar();
        info.maxNumPlayers = ser.popUnsignedChar();
        info.port = ser.popUnsignedShort();
        info.isIPv6 = readBool(ser);
        info.version = readString(ser, 16);
        info.revision = readString(ser, payload.size());
        if(result.ip.empty() || !info.port || !info.maxNumPlayers || info.maxNumPlayers > MAX_PLAYERS
           || info.curNumPlayers > info.maxNumPlayers)
            return std::nullopt;
        return result;
    } catch(const std::runtime_error&)
    {
        return std::nullopt;
    }
}
} // namespace frontend
