// Copyright (C) 2026 s25coop contributors
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "frontend/PlayerProfiles.h"
#include "helpers/MaxEnumValue.h"
#include "s25util/colors.h"
#include "s25util/utf8.h"
#include <algorithm>
#include <sstream>

namespace frontend {

namespace {
bool isSpace(const char32_t c)
{
    return c == U' ' || c == U'\t' || c == U'\r' || c == U'\n';
}
} // namespace

const PlayerProfiles::Profile* PlayerProfiles::find(const std::string& name) const
{
    const auto index = IndexOf(name);
    return index ? &profiles_[*index] : nullptr;
}

std::optional<unsigned> PlayerProfiles::IndexOf(const std::string& name) const
{
    for(unsigned i = 0; i < profiles_.size(); ++i)
    {
        if(profiles_[i].name == name)
            return i;
    }
    return std::nullopt;
}

std::string PlayerProfiles::CleanName(const std::string& name)
{
    std::u32string text = s25util::utf8to32(name);
    // No control characters: a name is one line of the settings file.
    text.erase(std::remove_if(text.begin(), text.end(), [](char32_t c) { return c < 32 && !isSpace(c); }),
               text.end());
    std::replace_if(text.begin(), text.end(), isSpace, U' ');
    while(!text.empty() && isSpace(text.front()))
        text.erase(text.begin());
    while(!text.empty() && isSpace(text.back()))
        text.pop_back();
    if(text.size() > MaxNameLength)
    {
        text.resize(MaxNameLength);
        while(!text.empty() && isSpace(text.back()))
            text.pop_back();
    }
    return s25util::utf32to8(text);
}

bool PlayerProfiles::add(const std::string& name, const unsigned color, const Nation nation)
{
    const std::string clean = CleanName(name);
    if(clean.empty() || clean != name || find(clean) || profiles_.size() >= MaxProfiles)
        return false;
    profiles_.push_back(Profile{clean, color, nation});
    return true;
}

bool PlayerProfiles::Rename(const std::string& oldName, const std::string& newName)
{
    const auto index = IndexOf(oldName);
    const std::string clean = CleanName(newName);
    if(!index || clean.empty() || clean != newName)
        return false;
    if(clean == oldName)
        return true;
    if(find(clean))
        return false;
    profiles_[*index].name = clean;
    if(lastHost_ == oldName)
        lastHost_ = clean;
    return true;
}

bool PlayerProfiles::remove(const std::string& name)
{
    const auto index = IndexOf(name);
    if(!index)
        return false;
    profiles_.erase(profiles_.begin() + *index);
    if(lastHost_ == name)
        lastHost_.clear();
    return true;
}

bool PlayerProfiles::update(const std::string& name, const unsigned color, const Nation nation)
{
    const auto index = IndexOf(name);
    if(!index)
        return false;
    profiles_[*index].color = color;
    profiles_[*index].nation = nation;
    return true;
}

void PlayerProfiles::ReadSaveData(const std::string& key, const std::string& value)
{
    if(key == "accounts")
    {
        accountsMigrated_ = value == "1";
        return;
    }
    if(key == "last_host_account")
    {
        lastHostAccount_ = value;
        return;
    }
    if(key == "last_host")
    {
        lastHost_ = value; // checked once every profile is read: see CreateSaveData/SetLastHost
        return;
    }
    // "<colour hex>,<nation>,<name>": the name comes last, so it may contain commas.
    const auto comma1 = value.find(',');
    const auto comma2 = comma1 == std::string::npos ? std::string::npos : value.find(',', comma1 + 1);
    if(comma2 == std::string::npos)
        return;
    unsigned color = 0;
    unsigned nation = 0;
    std::istringstream colorText(value.substr(0, comma1));
    std::istringstream nationText(value.substr(comma1 + 1, comma2 - comma1 - 1));
    if(!(colorText >> std::hex >> color) || !(nationText >> nation))
        return;
    // Only colours and nations a card can show; anything else falls back to the first of each.
    if(std::find(PLAYER_COLORS.begin(), PLAYER_COLORS.end(), color) == PLAYER_COLORS.end())
        color = PLAYER_COLORS[0];
    if(nation > helpers::MaxEnumValue_v<Nation>)
        nation = static_cast<unsigned>(Nation::Romans);
    add(CleanName(value.substr(comma2 + 1)), color, static_cast<Nation>(nation));
}

std::map<std::string, std::string> PlayerProfiles::CreateSaveData() const
{
    std::map<std::string, std::string> data;
    for(unsigned i = 0; i < profiles_.size(); ++i)
    {
        std::ostringstream value;
        value << std::hex << profiles_[i].color << std::dec << ',' << static_cast<unsigned>(profiles_[i].nation)
              << ',' << profiles_[i].name;
        // Two digits keep the file's (sorted) order the profiles' order.
        std::ostringstream key;
        key << (i + 1 < 10 ? "0" : "") << (i + 1);
        data[key.str()] = value.str();
    }
    if(const auto* host = find(lastHost_))
    {
        data["last_host"] = lastHost_;
        if(!host->accountId.empty())
            data["last_host_account"] = host->accountId;
    }
    if(accountsMigrated_)
        data["accounts"] = "1";
    return data;
}

void PlayerProfiles::clear()
{
    profiles_.clear();
    lastHost_.clear();
    lastHostAccount_.clear();
    accountsMigrated_ = false;
}

const PlayerProfiles::Profile* PlayerProfiles::FindAccount(const std::string& accountId) const
{
    if(accountId.empty())
        return nullptr;
    const auto it = std::find_if(profiles_.begin(), profiles_.end(),
                                 [&accountId](const Profile& p) { return p.accountId == accountId; });
    return it == profiles_.end() ? nullptr : &*it;
}

std::vector<PlayerProfiles::Profile> PlayerProfiles::MergeAccounts(const std::vector<AccountEntry>& accounts,
                                                                   const std::string& fallbackName)
{
    std::vector<Profile> merged;
    std::vector<bool> used(profiles_.size(), false);
    // The host's profile is followed once, by account id if known, else by what it was before this merge.
    const auto hostIndex = IndexOf(lastHost_);
    std::string hostAccount = hostIndex ? profiles_[*hostIndex].accountId : std::string();
    if(hostAccount.empty())
        hostAccount = lastHostAccount_;
    std::optional<std::string> host;
    const auto isTaken = [&merged](const std::string& name) {
        return std::any_of(merged.begin(), merged.end(), [&name](const Profile& p) { return p.name == name; });
    };
    for(const auto& account : accounts)
    {
        if(merged.size() >= MaxProfiles)
            break;
        std::string base = CleanName(account.name.empty() ? fallbackName : account.name);
        if(base.empty())
            base = "?";
        std::string name = base;
        for(unsigned n = 2; isTaken(name); ++n)
        {
            const std::string suffix = " (" + std::to_string(n) + ")";
            name =
              CleanName(base.substr(0, MaxNameLength > suffix.size() ? MaxNameLength - suffix.size() : 0)) + suffix;
        }
        // The profile this account was: by id, or (only before the first migration) a game profile of its name.
        std::optional<unsigned> old;
        for(unsigned i = 0; i < profiles_.size() && !old; ++i)
        {
            if(!used[i] && !account.id.empty() && profiles_[i].accountId == account.id)
                old = i;
        }
        for(unsigned i = 0; i < profiles_.size() && !old && !accountsMigrated_; ++i)
        {
            if(!used[i] && profiles_[i].accountId.empty() && profiles_[i].name == base)
                old = i;
        }
        Profile profile{name, PLAYER_COLORS[0], Nation::Romans, account.id, account.nameConflict};
        if(old)
        {
            used[*old] = true;
            profile.color = profiles_[*old].color;
            profile.nation = profiles_[*old].nation;
        }
        if(account.color
           && std::find(PLAYER_COLORS.begin(), PLAYER_COLORS.end(), *account.color) != PLAYER_COLORS.end())
            profile.color = *account.color;
        if(account.nation && static_cast<unsigned>(*account.nation) <= helpers::MaxEnumValue_v<Nation>)
            profile.nation = *account.nation;
        if(old && hostIndex && *old == *hostIndex)
            host = name;
        merged.push_back(profile);
    }
    std::vector<Profile> toCreate;
    for(unsigned i = 0; i < profiles_.size(); ++i)
    {
        if(used[i] || !profiles_[i].accountId.empty() || accountsMigrated_)
            continue;
        toCreate.push_back(profiles_[i]);
        if(merged.size() < MaxProfiles && !isTaken(profiles_[i].name))
            merged.push_back(profiles_[i]);
    }
    profiles_ = std::move(merged);
    if(!hostAccount.empty())
    {
        if(const auto* p = FindAccount(hostAccount))
            host = p->name;
    }
    if(host)
        lastHost_ = *host;
    else if(!find(lastHost_))
        lastHost_.clear();
    lastHostAccount_.clear(); // only for the first merge after loading: the profiles carry ids from now on
    return toCreate;
}

} // namespace frontend
