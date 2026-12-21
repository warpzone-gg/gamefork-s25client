// Copyright (C) 2026 s25coop contributors
//
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <boost/filesystem/path.hpp>
#include <string>
#include <vector>

/// Mods the Warpzone launcher installed and switched on (ROADMAP 13e M1). The launcher keeps them in
/// <warpzone data>/mods/s25coop/: active.lock.json names the active set, each version lives in <name>/<version>/
/// with warpzone-installed.json and, unpacked, its files/ folder. Plain files, so this works without libwarpzone.
namespace warpzone::mods {

/// Descriptor categories ([mods] in packaging/warpzone/s25coop.toml)
constexpr const char* categoryMap = "map";
constexpr const char* categoryScenario = "scenario";
constexpr const char* categoryCampaign = "campaign";

struct ActiveMod
{
    std::string name, version, category;
    /// The unpacked archive: maps at its root, or a campaign (campaign.lua) / campaign folders
    boost::filesystem::path files;
};

struct Failure
{
    std::string mod;
    std::string reason;
};

struct ActiveSet
{
    /// In the lockfile's load order
    std::vector<ActiveMod> mods;
    /// Active mods that cannot be used (not installed, checksum differs, not unpacked)
    std::vector<Failure> failures;
    /// The lockfile's hash (empty: no mods): what a Warpzone room carries so joiners run the same set
    std::string hash;
};

/// <warpzone data>/mods/s25coop; empty when the data folder is unknown
boost::filesystem::path storeDir();

/// The active set of the store. No store or no active.lock.json = no mods; a broken lockfile is one failure.
ActiveSet readActive(const boost::filesystem::path& store);
/// readActive(storeDir()), kept until reload() or a different store (the launcher changes mods while the game is not
/// running; the pages' Refresh buttons call reload), logged once per distinct result
ActiveSet active();
/// Forget what active() read, so the next call reads the store again (the Refresh buttons)
void reload();

/// files/ of the active map mods: map folders for the map catalog
std::vector<boost::filesystem::path> mapFolders(const ActiveSet& set);
/// files/ of the active campaign and scenario mods: campaign sources (a folder with campaign.lua is one campaign,
/// otherwise its immediate subfolders are)
std::vector<boost::filesystem::path> campaignSources(const ActiveSet& set);

} // namespace warpzone::mods
