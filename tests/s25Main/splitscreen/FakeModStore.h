// Copyright (C) 2026 s25coop contributors
//
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "warpzone/Mods.h"
#include <boost/filesystem/operations.hpp>
#include <boost/nowide/cstdlib.hpp>
#include <boost/nowide/fstream.hpp>
#include <boost/test/unit_test.hpp>
#include <optional>
#include <string>
#include <vector>

namespace rttr::test {

/// The Warpzone launcher's mod store as modstore.rs lays it out: $WARPZONE_HOME/mods/s25coop/<name>/<version>/
/// with warpzone-installed.json and files/, active.lock.json naming the active set. Points WARPZONE_HOME at
/// `home` for its lifetime.
class FakeModStore
{
public:
    struct Entry
    {
        std::string name, version, category, sha256;
    };

    explicit FakeModStore(const boost::filesystem::path& home) : home_(home)
    {
        if(const char* old = boost::nowide::getenv("WARPZONE_HOME"))
            oldHome_ = old;
        boost::nowide::setenv("WARPZONE_HOME", home.string().c_str(), 1);
        warpzone::mods::reload();
    }
    ~FakeModStore()
    {
        if(oldHome_)
            boost::nowide::setenv("WARPZONE_HOME", oldHome_->c_str(), 1);
        else
            boost::nowide::unsetenv("WARPZONE_HOME");
        warpzone::mods::reload();
    }
    FakeModStore(const FakeModStore&) = delete;
    FakeModStore& operator=(const FakeModStore&) = delete;

    boost::filesystem::path root() const { return home_ / "mods" / "s25coop"; }
    boost::filesystem::path versionDir(const std::string& name, const std::string& version) const
    {
        return root() / name / version;
    }
    /// Installs (unpacked) and returns its files/ folder; the caller fills it
    boost::filesystem::path install(const std::string& name, const std::string& version, const std::string& category,
                                    const std::string& sha256 = "", bool extracted = true)
    {
        const Entry entry{name, version, category, sha256.empty() ? name + "-" + version + "-sha" : sha256};
        const auto dir = versionDir(name, version);
        boost::filesystem::create_directories(dir / "files");
        boost::nowide::ofstream meta(dir / "warpzone-installed.json");
        meta << R"({"name":")" << name << R"(","version":")" << version << R"(","sha256":")" << entry.sha256
             << R"(","size":1,"category":")" << category << R"(","game_version":"0.1.62","dependencies":[],)"
             << R"("file":")" << name << R"(.zip","extracted":)" << (extracted ? "true" : "false") << "}";
        BOOST_TEST_REQUIRE(meta.good());
        entries_.push_back(entry);
        return dir / "files";
    }
    /// Writes active.lock.json: these entries in this load order (default: all installed, in install order)
    void activate(std::vector<Entry> entries = {}, const std::string& game = "s25coop")
    {
        if(entries.empty())
            entries = entries_;
        boost::filesystem::create_directories(root());
        boost::nowide::ofstream lock(root() / "active.lock.json");
        lock << R"({"format":1,"game":")" << game << R"(","game_version":"0.1.62","mods":[)";
        for(unsigned i = 0; i < entries.size(); ++i)
            lock << (i ? "," : "") << R"({"name":")" << entries[i].name << R"(","version":")" << entries[i].version
                 << R"(","sha256":")" << entries[i].sha256 << R"(","size":1,"category":")" << entries[i].category
                 << R"("})";
        lock << R"(],"order":[)";
        for(unsigned i = 0; i < entries.size(); ++i)
            lock << (i ? "," : "") << '"' << entries[i].name << '"';
        lock << R"(],"hash":"0"})";
        BOOST_TEST_REQUIRE(lock.good());
        lock.close();
        warpzone::mods::reload();
    }
    void deactivate()
    {
        boost::filesystem::remove(root() / "active.lock.json");
        warpzone::mods::reload();
    }
    const std::vector<Entry>& installed() const { return entries_; }

private:
    boost::filesystem::path home_;
    std::optional<std::string> oldHome_;
    std::vector<Entry> entries_;
};

} // namespace rttr::test
