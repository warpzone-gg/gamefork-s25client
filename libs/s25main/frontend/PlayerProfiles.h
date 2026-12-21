// Copyright (C) 2026 s25coop contributors
//
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "gameTypes/Nation.h"
#include <map>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace frontend {

/// Player profiles (doc/coop/MenuRedesign.md, slice 4a): a name with the colour and nation its player likes.
///
/// Picked on a seat's card on the party page; picking one sets that seat's colour and nation where the game
/// allows it, and changing them on the card while the profile is picked updates the profile. Stored in the
/// settings file, section "profiles". Names are unique (case-sensitive) and never empty.
class PlayerProfiles
{
public:
    struct Profile
    {
        std::string name;
        unsigned color;
        Nation nation;
        /// The Warpzone account this profile is (B2: accounts per seat); empty = a profile of this game only.
        std::string accountId{};
        /// The account's name was taken by somebody else before it could be claimed: ask for another.
        bool nameConflict = false;
    };
    /// A Warpzone account on this machine as the profiles see it (warpzone/Accounts reads them).
    struct AccountEntry
    {
        std::string id;
        /// Claimed or pending name; empty = none yet (a fresh device's primary account).
        std::string name;
        bool nameConflict = false;
        /// The colour and nation stored with the account for this game, if any.
        std::optional<unsigned> color{};
        std::optional<Nation> nation{};
        /// The account's id on its server once registered (replay participants, B11c).
        std::optional<int64_t> serverAccount{};
    };
    static constexpr unsigned MaxProfiles = 16;
    static constexpr unsigned MaxNameLength = 20;

    const std::vector<Profile>& get() const { return profiles_; }
    bool empty() const { return profiles_.empty(); }
    unsigned size() const { return static_cast<unsigned>(profiles_.size()); }
    const Profile* find(const std::string& name) const;
    /// Index of the profile with this name, if any.
    std::optional<unsigned> IndexOf(const std::string& name) const;

    /// Trims the name and cuts it to MaxNameLength characters. Empty = not a valid name.
    static std::string CleanName(const std::string& name);
    /// A new profile. false = invalid or taken name, or no room.
    bool add(const std::string& name, unsigned color, Nation nation);
    /// false = no such profile, or the new name is invalid or another profile's.
    bool Rename(const std::string& oldName, const std::string& newName);
    bool remove(const std::string& name);
    /// Remember the colour and nation of a profile; false = no such profile.
    bool update(const std::string& name, unsigned color, Nation nation);

    /// Make the profiles the accounts on this machine, in their order: names come from the accounts (made
    /// unique, a nameless one is called fallbackName), colour and nation from the account, else from the profile
    /// that was this account (or, before the first merge, had its name). Returns the profiles of this game only
    /// that no account matched and that should become accounts (only until the first merge marked them
    /// migrated); they stay in the list until then.
    std::vector<Profile> MergeAccounts(const std::vector<AccountEntry>& accounts, const std::string& fallbackName);
    bool AccountsMigrated() const { return accountsMigrated_; }
    void SetAccountsMigrated() { accountsMigrated_ = true; }
    const Profile* FindAccount(const std::string& accountId) const;

    /// The profile the host's seat used last; empty if none (or it was removed).
    const std::string& GetLastHost() const { return lastHost_; }
    void SetLastHost(const std::string& name)
    {
        lastHost_ = find(name) ? name : std::string();
        lastHostAccount_.clear();
    }

    /// Settings file entries: "01".."16" = "<colour hex>,<nation>,<name>", "last_host" = name,
    /// "last_host_account" = its account id (names of accounts may change while the game is closed),
    /// "accounts" = 1 once they were migrated to Warpzone accounts.
    void ReadSaveData(const std::string& key, const std::string& value);
    std::map<std::string, std::string> CreateSaveData() const;
    void clear();

private:
    std::vector<Profile> profiles_;
    std::string lastHost_;
    /// The account of lastHost_ as read from the settings file (ids are not kept for the other profiles).
    std::string lastHostAccount_;
    /// The profiles of this game were turned into Warpzone accounts once ("accounts" in the settings file).
    bool accountsMigrated_ = false;
};

} // namespace frontend
