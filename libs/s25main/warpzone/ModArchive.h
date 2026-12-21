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

/// The Warpzone mod archive from inside the game (ROADMAP 13e M2b): list what it has for s25coop, add a mod to the
/// launcher's active set or take it out. libwarpzone does the network, the checksum and the unpacking (wz_mods_*,
/// docs/mods.md "From inside a game"), into the same store warpzone::mods reads, so an installed map is in the
/// catalogs at once.
namespace warpzone::mods {

/// One mod as the archive lists it (ModSummary)
struct ArchiveEntry
{
    std::string name, title, category, author, latest, description;
    uint64_t downloads = 0;
};

/// The calls the archive page needs. Each blocks and throws std::runtime_error on failure.
class ArchiveBackend
{
public:
    virtual ~ArchiveBackend() = default;
    /// [ModSummary] as JSON; category empty = all
    virtual std::string list(const std::string& category) = 0;
    /// Resolve, download, verify and unpack `name` (and what it needs), then make it active
    virtual void add(const std::string& name) = 0;
    /// Take `name` out of the active set
    virtual void remove(const std::string& name) = 0;
};

/// libwarpzone's archive (WARPZONE_SERVER or the build's server); null when built without libwarpzone
std::unique_ptr<ArchiveBackend> libraryBackend();
/// Tests: where the next Archive gets its backend from (empty function = libraryBackend again)
void setBackendFactory(std::function<std::unique_ptr<ArchiveBackend>()> factory);

/// The game's categories in a [ModSummary] answer, in the archive's order. Throws on JSON that is not one.
std::vector<ArchiveEntry> parseSummaries(const std::string& json);

/// One request at a time on a worker thread; the page polls Take().
class Archive
{
public:
    enum class Job
    {
        List,
        Add,
        Remove
    };
    struct Result
    {
        Job job = Job::List;
        /// Add/Remove: the mod; List: the category
        std::string arg;
        /// Empty = it worked
        std::string error;
        std::vector<ArchiveEntry> entries;
    };

    Archive();
    /// Never waits for a running request: libwarpzone's calls cannot be cancelled, and leaving the page must not
    /// freeze the game until a download ends. The request finishes on its own and its result is dropped.
    ~Archive();
    Archive(const Archive&) = delete;
    Archive& operator=(const Archive&) = delete;

    bool Available() const { return backend_ != nullptr; }
    /// A request runs, or its result was not taken yet
    bool Busy() const;
    /// A request runs
    bool Running() const;
    /// false: busy (see Busy) or no backend
    bool Start(Job job, const std::string& arg);
    /// The finished request, once. After Add/Remove the active set is read again (mods::reload).
    std::optional<Result> Take();

private:
    struct Shared
    {
        std::mutex mutex;
        bool running = false;
        std::optional<Result> result;
    };
    std::shared_ptr<ArchiveBackend> backend_;
    std::shared_ptr<Shared> shared_;
};

} // namespace warpzone::mods
