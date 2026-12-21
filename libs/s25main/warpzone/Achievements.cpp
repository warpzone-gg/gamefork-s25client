// Copyright (C) 2026 s25coop contributors
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "Achievements.h"
#include "mygettext/mygettext.h"
#include "warpzone/Accounts.h"
#include "s25util/Log.h"
#include <algorithm>
#include <array>
#include <mutex>
#include <utility>
#ifdef RTTR_WITH_WARPZONE
#    include <warpzone.h>
#endif

namespace warpzone::achievements {
namespace {
    constexpr const char* gameId = "s25coop";
    std::mutex mutex;
    /// (player id, account); empty = the primary account plays every local tribe.
    std::vector<std::pair<unsigned, std::string>> seatAccounts;
    bool muted = false;
    std::vector<std::string> earned;

    struct Known
    {
        const char* id;
        const char* name;
    };
    // Keep in step with packaging/warpzone/s25coop.toml.
    constexpr std::array<Known, 6> known{{
      {"first-mission", gettext_noop("First mission won")},
      {"roman-campaign", gettext_noop("Roman campaign completed")},
      {"roman2-campaign", gettext_noop("Roman campaign II completed")},
      {"world-campaign", gettext_noop("World campaign completed")},
      {"first-win", gettext_noop("First victory")},
      {"won-together", gettext_noop("Won together")},
    }};
} // namespace

const char* NameOf(const std::string& id)
{
    for(const auto& k : known)
    {
        if(id == k.id)
            return k.name;
    }
    return nullptr;
}

void SetSeatAccounts(std::vector<std::pair<unsigned, std::string>> seats)
{
    for(auto& seat : seats)
    {
        if(seat.second.empty())
            seat.second = "primary";
    }
    std::lock_guard<std::mutex> lock(mutex);
    seatAccounts = std::move(seats);
}

std::vector<std::pair<unsigned, std::string>> SeatAccounts()
{
    std::lock_guard<std::mutex> lock(mutex);
    return seatAccounts;
}

void SetMuted(const bool on)
{
    std::lock_guard<std::mutex> lock(mutex);
    muted = on;
#ifdef RTTR_WITH_WARPZONE
    if(accounts::Active())
        wz_achievements_mute(gameId, on ? 1 : 0);
#endif
}

void Unlock(const std::string& id, const std::set<unsigned>* onlyPlayers)
{
    if(!NameOf(id) || !accounts::Active())
        return;
    std::lock_guard<std::mutex> lock(mutex);
    if(muted)
        return;
    std::vector<std::string> who;
    for(const auto& [player, account] : seatAccounts)
    {
        if((!onlyPlayers || onlyPlayers->count(player)) && std::find(who.begin(), who.end(), account) == who.end())
            who.push_back(account);
    }
    if(seatAccounts.empty())
        who.emplace_back("primary");
#ifdef RTTR_WITH_WARPZONE
    bool isNew = false;
    for(const auto& account : who)
    {
        const int r = wz_achievement_unlock(gameId, account == "primary" ? nullptr : account.c_str(), id.c_str());
        if(r == 1)
            isNew = true;
        else if(r < 0)
        {
            const char* e = wz_last_error();
            LOG.write("Warpzone: achievement %1% not recorded: %2%\n") % id % (e ? e : "");
        }
    }
    if(isNew)
        earned.push_back(_(NameOf(id)));
#endif
}

std::vector<std::string> TakeNewlyEarned()
{
    std::lock_guard<std::mutex> lock(mutex);
    return std::exchange(earned, {});
}

void OnChapterCompleted()
{
    Unlock("first-mission");
}

void OnCampaignCompleted(const std::string& campaignUid)
{
    if(campaignUid == "roman")
        Unlock("roman-campaign");
    else if(campaignUid == "roman2")
        Unlock("roman2-campaign");
    else if(campaignUid == "world")
        Unlock("world-campaign");
}

void OnWin(const std::set<unsigned>& winners, const bool coopMember)
{
    if(winners.empty())
        return;
    Unlock("first-win", &winners);
    // Several people on the winning tribes: two here, or a co-player online.
    unsigned people = 0;
    {
        std::lock_guard<std::mutex> lock(mutex);
        for(const auto& seat : seatAccounts)
            people += winners.count(seat.first) ? 1u : 0u;
    }
    if(people > 1 || coopMember)
        Unlock("won-together", &winners);
}

} // namespace warpzone::achievements
