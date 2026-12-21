// Copyright (C) 2026 s25coop contributors
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "Mods.h"
#include "CommonSettings.h"
#include "s25util/Log.h"
#include <boost/filesystem/operations.hpp>
#include <boost/nowide/fstream.hpp>
#include <boost/property_tree/json_parser.hpp>
#include <boost/property_tree/ptree.hpp>
#include <algorithm>
#include <mutex>
#include <optional>
#include <set>

namespace warpzone::mods {
namespace {
    namespace bfs = boost::filesystem;
    namespace pt = boost::property_tree;

    constexpr const char* gameId = "s25coop";

    std::optional<pt::ptree> readJson(const bfs::path& file, std::string& error)
    {
        boost::nowide::ifstream in(file);
        if(!in)
        {
            error = "cannot open " + file.filename().string();
            return std::nullopt;
        }
        try
        {
            pt::ptree tree;
            pt::read_json(in, tree);
            return tree;
        } catch(const pt::ptree_error& e)
        {
            error = file.filename().string() + ": " + e.what();
            return std::nullopt;
        }
    }

    struct LockEntry
    {
        std::string name, version, sha256, category;
    };

    /// A name or version that is a single plain path component (the store's folder names)
    bool safeComponent(const std::string& s)
    {
        return !s.empty() && s != "." && s != ".." && s.find_first_of("/\\:") == std::string::npos;
    }

    std::mutex cacheMutex;
    std::optional<ActiveSet> cache;
    /// The store the cache was read from: a changed WARPZONE_HOME reads again
    bfs::path cacheStore;
    std::string lastLogged;
} // namespace

bfs::path storeDir()
{
    const bfs::path data = common::dataDir();
    return data.empty() ? data : data / "mods" / gameId;
}

ActiveSet readActive(const bfs::path& store)
{
    ActiveSet set;
    const bfs::path lockFile = store / "active.lock.json";
    boost::system::error_code ec;
    if(store.empty() || !bfs::is_regular_file(lockFile, ec))
        return set;
    std::string error;
    const auto lock = readJson(lockFile, error);
    if(!lock)
    {
        set.failures.push_back({"active.lock.json", error});
        return set;
    }
    if(lock->get<std::string>("game", "") != gameId)
    {
        set.failures.push_back({"active.lock.json", "lockfile of another game"});
        return set;
    }
    // The launcher also checks the lockfile's hash; it writes the file atomically, so its content is taken as is
    if(lock->get<int>("format", 0) != 1)
    {
        set.failures.push_back({"active.lock.json", "unknown lockfile format"});
        return set;
    }
    set.hash = lock->get<std::string>("hash", "");
    std::vector<LockEntry> entries;
    if(const auto mods = lock->get_child_optional("mods"))
    {
        for(const auto& item : *mods)
        {
            const pt::ptree& m = item.second;
            entries.push_back({m.get<std::string>("name", ""), m.get<std::string>("version", ""),
                               m.get<std::string>("sha256", ""), m.get<std::string>("category", "")});
        }
    }
    std::vector<std::string> order;
    if(const auto names = lock->get_child_optional("order"))
    {
        for(const auto& item : *names)
            order.push_back(item.second.get_value<std::string>());
    }
    // Older or hand-written lockfiles without an order: the entries' order
    if(order.empty())
    {
        for(const auto& e : entries)
            order.push_back(e.name);
    }
    std::set<std::string> done;
    for(const auto& name : order)
    {
        if(!done.insert(name).second)
            continue;
        const auto it =
          std::find_if(entries.begin(), entries.end(), [&name](const LockEntry& e) { return e.name == name; });
        if(it == entries.end())
        {
            set.failures.push_back({name, "missing from the lockfile"});
            continue;
        }
        if(!safeComponent(it->name) || !safeComponent(it->version))
        {
            set.failures.push_back({name, "invalid name or version"});
            continue;
        }
        const bfs::path dir = store / it->name / it->version;
        const auto meta = readJson(dir / "warpzone-installed.json", error);
        if(!meta)
        {
            set.failures.push_back({name, "not installed"});
            continue;
        }
        if(meta->get<std::string>("sha256", "") != it->sha256 || it->sha256.empty())
        {
            set.failures.push_back({name, "installed version differs from the active one"});
            continue;
        }
        const bfs::path files = dir / "files";
        if(!meta->get<bool>("extracted", false) || !bfs::is_directory(files, ec))
        {
            set.failures.push_back({name, "not unpacked"});
            continue;
        }
        set.mods.push_back({it->name, it->version, it->category, files});
    }
    return set;
}

ActiveSet active()
{
    std::lock_guard<std::mutex> lock(cacheMutex);
    const bfs::path store = storeDir();
    if(!cache || store != cacheStore)
    {
        cache = readActive(store);
        cacheStore = store;
        std::string summary;
        for(const auto& mod : cache->mods)
            summary += " " + mod.name + "@" + mod.version;
        for(const auto& failure : cache->failures)
            summary += " (" + failure.mod + ": " + failure.reason + ")";
        if(summary != lastLogged)
        {
            LOG.write("Warpzone mods:%1%\n") % (summary.empty() ? std::string(" none") : summary);
            lastLogged = summary;
        }
    }
    return *cache;
}

void reload()
{
    std::lock_guard<std::mutex> lock(cacheMutex);
    cache.reset();
}

std::vector<bfs::path> mapFolders(const ActiveSet& set)
{
    std::vector<bfs::path> result;
    for(const auto& mod : set.mods)
    {
        if(mod.category == categoryMap)
            result.push_back(mod.files);
    }
    return result;
}

std::vector<bfs::path> campaignSources(const ActiveSet& set)
{
    std::vector<bfs::path> result;
    for(const auto& mod : set.mods)
    {
        if(mod.category == categoryCampaign || mod.category == categoryScenario)
            result.push_back(mod.files);
    }
    return result;
}

} // namespace warpzone::mods
