// Copyright (C) 2026 s25coop contributors
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "Accounts.h"
#include "RttrConfig.h"
#include "Settings.h"
#include "Standby.h"
#include "Replays.h"
#include "Warp.h"
#include "files.h"
#include "frontend/SaveCatalog.h"
#include "helpers/MaxEnumValue.h"
#include "mygettext/mygettext.h"
#include "s25util/Log.h"
#include <boost/filesystem.hpp>
#include <boost/filesystem/fstream.hpp>
#include <boost/property_tree/json_parser.hpp>
#include <boost/property_tree/ptree.hpp>
#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <deque>
#include <functional>
#include <mutex>
#include <set>
#include <sstream>
#include <thread>
#ifdef RTTR_WITH_WARPZONE
#    include <warpzone.h>
#endif
#ifdef _WIN32
#    include <boost/nowide/convert.hpp>
#endif

namespace warpzone::accounts {
namespace bfs = boost::filesystem;
namespace {
    namespace pt = boost::property_tree;

    std::atomic<bool> enabled{false};
    std::time_t startTime = 0; // saves written after this are this session's
    /// Whose save data and sync store this is (game loop only; background calls take a copy).
    /// Empty = no scope (not active, or the save folder could not be made).
    std::string saveAccount;
    std::string saveFolder;
#ifdef RTTR_WITH_WARPZONE
    /// The library's account argument: NULL for the device's own identity.
    const char* acc(const std::string& id)
    {
        return id.empty() || id == "primary" ? nullptr : id.c_str();
    }
#endif

    /// Background calls run one after another on one thread; their results wait for the game loop.
    /// Every wz_accounts_* call holds libMutex: the library's account files are not safe for two threads at once.
    struct Worker
    {
        /// The game may end without Shutdown (Xlib exits the process when the X server goes away): a finished
        /// or running thread must not take the process down with std::terminate on the way out.
        ~Worker()
        {
            if(thread.joinable())
                thread.detach();
        }
        std::mutex mutex; // guards everything below
        std::thread thread;
        std::deque<std::pair<Job, std::function<JobResult()>>> queue;
        Job running = Job::None;
        std::deque<JobResult> results;
        /// Settings and "used" marks made while a call talks to the server: written by the worker afterwards.
        std::vector<std::function<void()>> pendingWrites;
    };
    Worker& worker()
    {
        static Worker w;
        return w;
    }
    std::mutex& libMutex()
    {
        static std::mutex m;
        return m;
    }
    /// The same for the sync store (wz_sync_*): its own files, so a fetch never makes the party page wait.
    std::mutex& syncMutex()
    {
        static std::mutex m;
        return m;
    }
    /// Replay jobs (B11c): their network calls must not make the party page or the account switch wait on
    /// libMutex; an upload takes libMutex only for the short account list read.
    std::mutex& replayMutex()
    {
        static std::mutex m;
        return m;
    }
    /// Set while Shutdown waits for the worker: an upload run stops between files (the rest waits for next time).
    std::atomic<bool> stopping{false};

#ifdef RTTR_WITH_WARPZONE
    /// Run a quick write now, or after the running background call (never blocks the game loop on the server).
    void writeSoon(std::function<void()> write)
    {
        auto& w = worker();
        {
            std::lock_guard<std::mutex> lock(w.mutex);
            if(w.running != Job::None)
            {
                w.pendingWrites.push_back(std::move(write));
                return;
            }
        }
        // Only the game loop starts the worker, so it stays idle until this returns.
        std::lock_guard<std::mutex> lock(libMutex());
        write();
    }
#endif

    void workerLoop()
    {
        auto& w = worker();
        while(true)
        {
            std::function<JobResult()> run;
            std::vector<std::function<void()>> writes;
            {
                std::lock_guard<std::mutex> lock(w.mutex);
                writes.swap(w.pendingWrites);
                if(writes.empty())
                {
                    if(w.queue.empty())
                    {
                        w.running = Job::None;
                        return;
                    }
                    w.running = w.queue.front().first;
                    run = std::move(w.queue.front().second);
                    w.queue.pop_front();
                }
            }
            {
                std::lock_guard<std::mutex> lib(libMutex());
                for(auto& write : writes)
                    write();
            }
            if(run)
            {
                const bool sync = w.running == Job::Fetch || w.running == Job::Download;
                const bool replay = w.running == Job::ReplayUpload || w.running == Job::ReplayList
                                    || w.running == Job::ReplayDownload;
                std::lock_guard<std::mutex> lib(sync ? syncMutex() : replay ? replayMutex() : libMutex());
                JobResult r = run();
                std::lock_guard<std::mutex> lock(w.mutex);
                // Fetch: its result is the fetched progress (PollProgress); an upload has nothing to show
                if(r.job != Job::Fetch && r.job != Job::ReplayUpload)
                    w.results.push_back(std::move(r));
            }
        }
    }

    /// Campaign progress (B3). fetched*: written by the worker, read by the game loop under worker().mutex.
    struct ProgressState
    {
        unsigned generation = 0; // +1 per account switch: a fetch of the account before is dropped
        bool fetchStarted = false;
        bool fetchDone = false;
        std::optional<std::string> storeBefore; // the store's value before a remote one replaced it
        std::optional<std::string> fetched;     // the store's value after the fetch; nullopt = unreadable
        // Game loop only:
        bool applied = false;
        bool usable = false;   // the store could be read: writes and the quit question only then
        bool uploaded = false; // this quit already sent it
        Progress published;    // what the store holds
        unsigned frames = 0;
    };
    ProgressState& progressState()
    {
        static ProgressState p;
        return p;
    }

#ifdef RTTR_WITH_WARPZONE
    /// Server ids of the local accounts, as last read (game loop and worker).
    std::mutex serverIdMutex;
    std::map<std::string, int64_t> serverIds;
    void rememberServerIds(const std::vector<frontend::PlayerProfiles::AccountEntry>& entries)
    {
        std::lock_guard<std::mutex> lock(serverIdMutex);
        for(const auto& entry : entries)
        {
            if(entry.serverAccount)
                serverIds[entry.id] = *entry.serverAccount;
            else
                serverIds.erase(entry.id);
        }
    }
    /// Under libMutex: the server ids of every local account (wz_accounts_list reads this machine's files only).
    void refreshServerIds();
    std::optional<int64_t> cachedServerId(const std::string& localId)
    {
        std::lock_guard<std::mutex> lock(serverIdMutex);
        const auto it = serverIds.find(localId.empty() ? std::string("primary") : localId);
        return it == serverIds.end() ? std::nullopt : std::optional<int64_t>(it->second);
    }
#endif

    /// A JSON string field; property_tree reads null as the text "null".
    std::string text(const pt::ptree& tree, const char* key)
    {
        const auto v = tree.get_optional<std::string>(key);
        return v && *v != "null" ? *v : std::string();
    }

#ifdef RTTR_WITH_WARPZONE
    /// Take a library string (NULL = failure: the error).
    std::optional<std::string> take(char* s, std::string* error = nullptr)
    {
        if(!s)
        {
            if(error)
            {
                const char* e = wz_last_error();
                *error = e ? e : "";
            }
            return std::nullopt;
        }
        std::string result(s);
        wz_string_free(s);
        return result;
    }
    std::string lastError()
    {
        const char* e = wz_last_error();
        return e ? e : "";
    }
#endif

    [[maybe_unused]] bool startJob(Job job, std::function<JobResult()> run)
    {
        if(!Active())
            return false;
        auto& w = worker();
        std::lock_guard<std::mutex> lock(w.mutex);
        // One link at a time; a claim already waiting covers a newer request too.
        for(const auto& queued : w.queue)
        {
            if(queued.first == job)
                return job == Job::Reconcile;
        }
        if((job == Job::Link || job == Job::Download) && w.running == job)
            return false;
        w.queue.emplace_back(job, std::move(run));
        if(w.running == Job::None)
        {
            if(w.thread.joinable())
                w.thread.join(); // finished: its results are waiting
            w.running = w.queue.front().first;
            w.thread = std::thread(workerLoop);
        }
        return true;
    }
} // namespace

void Enable(const bool on)
{
#ifdef RTTR_WITH_WARPZONE
    enabled = on;
    if(on && !startTime)
        startTime = std::time(nullptr);
#else
    (void)on;
#endif
}

bool Active()
{
    return enabled;
}

namespace {
    /// Stop the worker: only a running call is waited for.
    void stopWorker()
    {
        auto& w = worker();
        std::thread t;
        {
            std::lock_guard<std::mutex> lock(w.mutex);
            w.queue.clear();
            t = std::move(w.thread);
        }
#ifdef RTTR_WITH_WARPZONE
        stopping = true;
#endif
        if(t.joinable())
            t.join();
#ifdef RTTR_WITH_WARPZONE
        stopping = false;
#endif
    }

    /// A JSON status field of wz_sync_status (path like "prefs.upload").
    [[maybe_unused]] std::string syncStatus(const char* path)
    {
#ifdef RTTR_WITH_WARPZONE
        const auto status = take(wz_sync_status(acc(saveAccount), gameId));
        if(!status)
            return {};
        try
        {
            pt::ptree tree;
            std::istringstream in(*status);
            pt::read_json(in, tree);
            return tree.get<std::string>(path, "");
        } catch(const pt::ptree_error&)
        {
            return {};
        }
#else
        (void)path;
        return {};
#endif
    }
} // namespace

void shutdown()
{
#ifdef RTTR_WITH_WARPZONE
    auto& p = progressState();
    if(Active() && p.usable)
    {
        p.frames = 1000;
        PollProgress(); // the last chapters into the store
    }
#endif
    stopWorker();
#ifdef RTTR_WITH_WARPZONE
    // Where warp mode continues next time (queued like a setting).
    // A standby that was called off played nothing: the players' warp state stays as it was.
    const bool warpState = Active() && p.usable && !standby::Aborted() && warp::RememberState(startTime);
    // Progress the player agreed to upload ("always") and queued settings go out once; offline they stay queued.
    if(Active() && p.usable && (!p.uploaded || warpState))
    {
        std::lock_guard<std::mutex> lock(syncMutex());
        const std::string queued = syncStatus("queued");
        if(!queued.empty() && queued != "0")
            take(wz_sync_flush(acc(saveAccount), gameId, nullptr));
        p.uploaded = true;
    }
#endif
}

std::vector<frontend::PlayerProfiles::AccountEntry> ParseAccounts(const std::string& listJson)
{
    std::vector<frontend::PlayerProfiles::AccountEntry> result;
    pt::ptree tree;
    std::istringstream in(listJson);
    pt::read_json(in, tree);
    for(const auto& [_, item] : tree)
    {
        frontend::PlayerProfiles::AccountEntry entry;
        entry.id = text(item, "id");
        if(entry.id.empty())
            continue;
        entry.name = text(item, "username");
        if(entry.name.empty())
            entry.name = text(item, "pending_name");
        entry.nameConflict = text(item, "name_conflict") == "true";
        const std::string serverId = text(item, "account_id");
        if(!serverId.empty())
        {
            try
            {
                entry.serverAccount = std::stoll(serverId);
            } catch(const std::exception&)
            {}
        }
        result.push_back(std::move(entry));
    }
    return result;
}

void ParseSettings(const std::string& settingsJson, frontend::PlayerProfiles::AccountEntry& entry)
{
    if(settingsJson.empty() || settingsJson == "null")
        return;
    pt::ptree tree;
    std::istringstream in(settingsJson);
    try
    {
        pt::read_json(in, tree);
    } catch(const pt::json_parser_error&)
    {
        return;
    }
    const std::string color = text(tree, "color");
    if(!color.empty())
    {
        std::istringstream hex(color);
        unsigned value = 0;
        if(hex >> std::hex >> value)
            entry.color = value;
    }
    if(const auto nation = tree.get_optional<unsigned>("nation"))
    {
        if(*nation <= helpers::MaxEnumValue_v<Nation>)
            entry.nation = static_cast<Nation>(*nation);
    }
}

std::string SettingsJson(const unsigned color, const Nation nation)
{
    std::ostringstream out;
    out << "{\"color\":\"" << std::hex << color << std::dec << "\",\"nation\":" << static_cast<unsigned>(nation) << "}";
    return out.str();
}

#ifdef RTTR_WITH_WARPZONE
namespace {
    void refreshServerIds()
    {
        if(const auto list = take(wz_accounts_list()))
        {
            try
            {
                rememberServerIds(ParseAccounts(*list));
            } catch(const pt::ptree_error&)
            {}
        }
    }
} // namespace
#endif

bool SyncProfiles(frontend::PlayerProfiles& profiles)
{
#ifdef RTTR_WITH_WARPZONE
    if(!Active())
        return false;
    const auto read = [] {
        std::vector<frontend::PlayerProfiles::AccountEntry> entries;
        std::lock_guard<std::mutex> lib(libMutex());
        const auto list = take(wz_accounts_list());
        if(!list)
            return std::optional<decltype(entries)>();
        try
        {
            entries = ParseAccounts(*list);
        } catch(const pt::json_parser_error&)
        {
            return std::optional<decltype(entries)>();
        }
        for(auto& entry : entries)
        {
            if(const auto settings = take(wz_accounts_settings(entry.id.c_str(), gameId)))
                ParseSettings(*settings, entry);
        }
        rememberServerIds(entries);
        return std::optional<decltype(entries)>(std::move(entries));
    };
    auto entries = read();
    if(!entries)
    {
        LOG.write("Warpzone accounts unavailable: %1%\n") % lastError();
        return false;
    }
    const std::string fallback = _("Player");
    const auto toCreate = profiles.MergeAccounts(*entries, fallback);
    if(!profiles.AccountsMigrated())
    {
        // This game's profiles from before accounts: each becomes an account of this machine, once.
        // Done only once every one of them is an account: a failed one stays a profile and is tried again.
        bool allCreated = true;
        for(const auto& old : toCreate)
        {
            std::string error;
            const std::string id = create(old.name, &error);
            if(id.empty())
            {
                allCreated = false;
                LOG.write("Could not make the profile %1% a Warpzone account: %2%\n") % old.name % error;
            } else
                StoreSettings(id, old.color, old.nation);
        }
        if(allCreated)
            profiles.SetAccountsMigrated();
        entries = read();
        if(!entries)
            return false;
        profiles.MergeAccounts(*entries, fallback);
    }
    return true;
#else
    (void)profiles;
    return false;
#endif
}

std::string create(const std::string& name, std::string* error)
{
#ifdef RTTR_WITH_WARPZONE
    if(!Active())
        return {};
    std::lock_guard<std::mutex> lib(libMutex());
    const auto account = take(wz_accounts_create(name.c_str()), error);
    if(!account)
        return {};
    try
    {
        pt::ptree tree;
        std::istringstream in(*account);
        pt::read_json(in, tree);
        return text(tree, "id");
    } catch(const pt::json_parser_error&)
    {
        return {};
    }
#else
    (void)name;
    (void)error;
    return {};
#endif
}

bool Rename(const std::string& id, const std::string& name, std::string* error)
{
#ifdef RTTR_WITH_WARPZONE
    if(!Active())
        return false;
    std::lock_guard<std::mutex> lib(libMutex());
    return take(wz_accounts_rename(id.c_str(), name.c_str()), error).has_value();
#else
    (void)id;
    (void)name;
    (void)error;
    return false;
#endif
}

std::string RemoveWarning(const std::string& id)
{
#ifdef RTTR_WITH_WARPZONE
    if(!Active())
        return {};
    std::lock_guard<std::mutex> lib(libMutex());
    const auto check = take(wz_accounts_remove_check(id.c_str(), nullptr));
    if(!check)
        return {};
    try
    {
        pt::ptree tree;
        std::istringstream in(*check);
        pt::read_json(in, tree);
        return text(tree, "warning");
    } catch(const pt::json_parser_error&)
    {
        return {};
    }
#else
    (void)id;
    return {};
#endif
}

bool remove(const std::string& id, std::string* error)
{
#ifdef RTTR_WITH_WARPZONE
    if(!Active())
        return false;
    std::lock_guard<std::mutex> lib(libMutex());
    if(wz_accounts_remove(id.c_str()) == 0)
        return true;
    if(error)
        *error = lastError();
    return false;
#else
    (void)id;
    (void)error;
    return false;
#endif
}

bool IsPrimary(const std::string& id)
{
    return id == "primary";
}

void Touch(const std::string& id)
{
#ifdef RTTR_WITH_WARPZONE
    if(Active() && !id.empty())
        writeSoon([id] { wz_accounts_touch(id.c_str()); });
#else
    (void)id;
#endif
}

void StoreSettings(const std::string& id, const unsigned color, const Nation nation)
{
#ifdef RTTR_WITH_WARPZONE
    if(!Active() || id.empty())
        return;
    // A failure is not logged: this may run on the background thread, and the colour comes back with the card.
    writeSoon([id, json = SettingsJson(color, nation)] { wz_accounts_set_settings(id.c_str(), gameId, json.c_str()); });
#else
    (void)id;
    (void)color;
    (void)nation;
#endif
}

bool StartReconcile()
{
#ifdef RTTR_WITH_WARPZONE
    return startJob(Job::Reconcile, [] {
        JobResult r;
        r.job = Job::Reconcile;
        std::string error;
        r.ok = take(wz_accounts_reconcile(nullptr), &error).has_value();
        r.error = error;
        return r;
    });
#else
    return false;
#endif
}

bool StartLink(const std::string& code)
{
#ifdef RTTR_WITH_WARPZONE
    return startJob(Job::Link, [code] {
        JobResult r;
        r.job = Job::Link;
        const auto account = take(wz_accounts_link(code.c_str(), nullptr), &r.error);
        if(account)
        {
            try
            {
                pt::ptree tree;
                std::istringstream in(*account);
                pt::read_json(in, tree);
                r.accountId = text(tree, "id");
                r.ok = !r.accountId.empty();
            } catch(const pt::json_parser_error&)
            {
                r.ok = false;
            }
        }
        return r;
    });
#else
    (void)code;
    return false;
#endif
}

Job Running()
{
    auto& w = worker();
    std::lock_guard<std::mutex> lock(w.mutex);
    if(w.running == Job::Link
       || std::any_of(w.queue.begin(), w.queue.end(), [](const auto& q) { return q.first == Job::Link; }))
        return Job::Link;
    return w.running;
}

std::optional<JobResult> TakeResult(const Job job)
{
    auto& w = worker();
    std::lock_guard<std::mutex> lock(w.mutex);
    const auto it =
      std::find_if(w.results.begin(), w.results.end(), [job](const JobResult& r) { return r.job == job; });
    if(it == w.results.end())
        return std::nullopt;
    auto r = std::move(*it);
    w.results.erase(it);
    return r;
}

std::optional<JobResult> TakeResult()
{
    auto& w = worker();
    std::lock_guard<std::mutex> lock(w.mutex);
    if(w.results.empty())
        return std::nullopt;
    auto r = std::move(w.results.front());
    w.results.pop_front();
    return r;
}

bool ValidProgressUid(const std::string& uid)
{
    // ASCII only: JSON escaping of other bytes differs between Boost versions.
    return !uid.empty() && std::all_of(uid.begin(), uid.end(), [](const char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == '_'
               || c == '-';
    });
}

Progress ParseProgress(const std::string& json)
{
    Progress result;
    if(json.empty() || json == "null")
        return result;
    try
    {
        pt::ptree tree;
        std::istringstream in(json);
        pt::read_json(in, tree);
        for(const auto& [uid, value] : tree)
        {
            const std::string states = value.get_value<std::string>();
            if(ValidProgressUid(uid) && !states.empty()
               && std::all_of(states.begin(), states.end(), [](char c) { return c >= '0' && c <= '2'; }))
                result[uid] = states;
        }
    } catch(const pt::ptree_error&)
    {
        return {};
    }
    return result;
}

std::string ProgressJson(const Progress& progress)
{
    pt::ptree tree;
    for(const auto& [uid, states] : progress)
        if(ValidProgressUid(uid))
            tree.push_back(pt::ptree::value_type(uid, pt::ptree(states)));
    std::ostringstream out;
    pt::write_json(out, tree, false);
    std::string json = out.str();
    while(!json.empty() && json.back() == '\n')
        json.pop_back();
    return json;
}

Progress MergeProgress(const Progress& a, const Progress& b)
{
    Progress result = a;
    for(const auto& [uid, states] : b)
    {
        std::string& merged = result[uid];
        if(merged.size() < states.size())
            merged.resize(states.size(), '0');
        for(unsigned i = 0; i < states.size(); ++i)
            merged[i] = std::max(merged[i], states[i]);
    }
    return result;
}

void StartProgressFetch()
{
#ifdef RTTR_WITH_WARPZONE
    auto& p = progressState();
    if(!Active() || p.fetchStarted)
        return;
    p.fetchStarted = true;
    startJob(Job::Fetch, [account = saveAccount, generation = p.generation] {
        // Offline the fetch fails and the local store's copy is used.
        auto before = take(wz_sync_get(acc(account), gameId, "campaigns"));
        if(const auto report = take(wz_sync_fetch(acc(account), gameId, nullptr)))
        {
            // A different remote value waits for a choice: take it; PollProgress merges the chapters of the
            // settings file and of the store before it back in, so no side's progress is lost.
            bool current;
            {
                std::lock_guard<std::mutex> lock(worker().mutex);
                current = progressState().generation == generation;
            }
            // Not for an account seat 1 left meanwhile: its next fetch decides, with its local chapters merged.
            if(current && report->find("\"needs_prompt\":true") != std::string::npos)
                wz_sync_resolve(acc(account), gameId, "use_remote", "campaigns");
        }
        auto value = take(wz_sync_get(acc(account), gameId, "campaigns"));
        auto& w = worker();
        std::lock_guard<std::mutex> lock(w.mutex);
        JobResult r;
        r.job = Job::Fetch;
        if(progressState().generation != generation)
            return r; // seat 1 picked another account meanwhile
        progressState().storeBefore = std::move(before);
        progressState().fetched = std::move(value);
        progressState().fetchDone = true;
        return r;
    });
#endif
}

void PollProgress()
{
#ifdef RTTR_WITH_WARPZONE
    if(!Active())
        return;
    auto& p = progressState();
    if(!p.applied)
    {
        std::optional<std::string> fetched, before;
        {
            auto& w = worker();
            std::lock_guard<std::mutex> lock(w.mutex);
            if(!p.fetchDone)
                return;
            fetched = p.fetched;
            before = p.storeBefore;
        }
        p.applied = true;
        // An unreadable store is never overwritten from the settings file alone.
        p.usable = fetched.has_value();
        if(!p.usable)
        {
            LOG.write("Warpzone: campaign progress store unreadable, not synced this time\n");
            return;
        }
        p.published = ParseProgress(*fetched);
        const Progress local = SETTINGS.campaigns.createSaveData();
        const Progress merged =
          MergeProgress(MergeProgress(local, ParseProgress(before.value_or("null"))), p.published);
        if(merged != local)
        {
            for(const auto& [uid, states] : merged)
                SETTINGS.campaigns.readSaveData(uid, states);
            SETTINGS.save();
            LOG.write("Warpzone: campaign progress from the account merged in\n");
        }
        p.frames = 1000; // write local-only chapters right away
    }
    // Cheap enough every second or so; a won mission shows up in the store soon after.
    if(!p.usable || ++p.frames < 60)
        return;
    p.frames = 0;
    Progress current = SETTINGS.campaigns.createSaveData();
    // Campaigns without any state are not worth a sync entry.
    for(auto it = current.begin(); it != current.end();)
        it = it->second.find_first_not_of('0') == std::string::npos ? current.erase(it) : std::next(it);
    const Progress next = MergeProgress(current, p.published);
    if(next == p.published)
        return; // nothing the store does not already have
    // Never waits: while the store is busy (only at start) it is simply tried again a second later.
    std::unique_lock<std::mutex> lock(syncMutex(), std::try_to_lock);
    if(!lock.owns_lock())
        return;
    if(wz_sync_set(acc(saveAccount), gameId, "campaigns", ProgressJson(next).c_str(), 0) == 0)
        p.published = next;
#endif
}

namespace {
#ifdef RTTR_WITH_WARPZONE
    /// The games saved since the start go into the store (copied); uploaded with the progress. Holds syncMutex.
    void offerSessionSaves()
    {
        namespace bfs = boost::filesystem;
        const bfs::path folder = RTTRCONFIG.expandPath(s25::folders::save);
        const std::string autosave = _("Auto-Save");
        std::vector<std::pair<std::time_t, bfs::path>> written;
        boost::system::error_code ec;
        for(bfs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec))
        {
            const bfs::path& path = it->path();
            boost::system::error_code timeError;
            const std::time_t time = bfs::last_write_time(path, timeError);
            // Autosaves would fill the account's space with copies nobody chose to keep.
            if(path.extension() != ".sav" || timeError || time < startTime
               || path.stem().string().find(autosave) != std::string::npos
               || path.stem().string().find("Auto-Save") != std::string::npos) // the name in another language
                continue;
            written.emplace_back(time, path);
        }
        // The newest few only: the account has limited room for saves.
        std::sort(written.begin(), written.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
        if(written.size() > 3)
            written.resize(3);
        for(const auto& [time, path] : written)
        {
            const auto entry = frontend::ReadSaveEntry(path);
            if(!entry)
                continue;
            pt::ptree meta;
            meta.put("title", path.stem().string());
            meta.put("progress", entry->map);
            std::ostringstream json;
            pt::write_json(json, meta, false);
            if(wz_sync_put_blob(acc(saveAccount), gameId, BlobName(path.stem().string()).c_str(), path.string().c_str(),
                                json.str().c_str())
               != 0)
                LOG.write("Warpzone: could not offer the save %1%: %2%\n") % path.stem().string() % lastError();
        }
    }
#endif
} // namespace

bool ProgressUploadQuestion()
{
#ifdef RTTR_WITH_WARPZONE
    auto& p = progressState();
    if(!Active() || !p.usable)
        return false;
    p.frames = 1000;
    PollProgress(); // the last chapters first
    stopWorker();   // a call still running is waited for; nothing else uses the store meanwhile
    std::lock_guard<std::mutex> lock(syncMutex());
    offerSessionSaves();
    if(wz_sync_has_local_changes(acc(saveAccount), gameId) != 1)
        return false;
    if(syncStatus("prefs.upload") == "always")
    {
        take(wz_sync_upload(acc(saveAccount), gameId, nullptr));
        p.uploaded = true;
        return false;
    }
    return true;
#else
    return false;
#endif
}

void AnswerProgressUpload(const UploadAnswer answer)
{
#ifdef RTTR_WITH_WARPZONE
    if(!Active() || answer == UploadAnswer::NotNow)
        return;
    std::lock_guard<std::mutex> lock(syncMutex());
    if(answer == UploadAnswer::Always)
        wz_sync_set_prefs(acc(saveAccount), gameId, "{\"upload\":\"always\"}");
    // Offline it stays queued and goes with the next start or the launcher.
    take(wz_sync_upload(acc(saveAccount), gameId, nullptr));
    progressState().uploaded = true;
#else
    (void)answer;
#endif
}

std::string BlobName(const std::string& fileStem)
{
    // The store takes 1-64 of A-Z a-z 0-9 . _ - (not starting with a dot). Names that had to change get a
    // short stable hash, so "Mission 3" and "Mission_3" stay two saves.
    std::string name;
    bool changed = fileStem.size() > 64 || fileStem.empty();
    for(const char c : fileStem)
    {
        const bool ok = ValidProgressUid(std::string(1, c)) && !(name.empty() && c == '.');
        changed |= !ok;
        name += ok ? c : '_';
    }
    if(!changed)
        return name;
    uint32_t hash = 2166136261u; // FNV-1a
    for(const char c : fileStem)
        hash = (hash ^ static_cast<uint8_t>(c)) * 16777619u;
    char suffix[8];
    std::snprintf(suffix, sizeof(suffix), "-%06x", hash & 0xffffffu);
    return name.substr(0, 57) + suffix;
}

std::string SafeSaveTitle(const std::string& title)
{
    if(title.empty() || title.size() > 80 || title.front() == '.' || title.back() == '.' || title.back() == ' ')
        return {};
    for(const char c : title)
    {
        const auto u = static_cast<unsigned char>(c);
        if(u < 0x20 || u == 0x7f || std::string("<>:\"/\\|?*").find(c) != std::string::npos)
            return {};
    }
    // Device names Windows will not take as files.
    std::string upper = title.substr(0, title.find('.'));
    for(char& c : upper)
        c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    static const std::array<const char*, 4> devices{"CON", "PRN", "AUX", "NUL"};
    if(std::find_if(devices.begin(), devices.end(), [&upper](const char* d) { return upper == d; }) != devices.end()
       || ((upper.rfind("COM", 0) == 0 || upper.rfind("LPT", 0) == 0) && upper.size() == 4))
        return {};
    return title;
}

long long SessionStart()
{
    return startTime;
}

std::vector<CloudSave> ParseCloudSaves(const std::string& json)
{
    std::vector<CloudSave> result;
    try
    {
        pt::ptree tree;
        std::istringstream in(json);
        pt::read_json(in, tree);
        for(const auto& [_, item] : tree)
        {
            const std::string state = text(item, "state");
            if(state != "cloud" && state != "cloud_newer")
                continue;
            CloudSave save;
            save.name = text(item, "name");
            if(!ValidProgressUid(save.name))
                continue;
            // The title becomes a file name here: only one that is safe on every system.
            save.title = SafeSaveTitle(item.get<std::string>("meta.title", ""));
            if(save.title.empty())
                save.title = save.name;
            save.map = item.get<std::string>("meta.progress", "");
            save.updatedAt = item.get<long long>(
              "meta.updated_at", item.get<long long>("cloud.updated_at", item.get<long long>("updated_at", 0)));
            save.newerThanLocal = state == "cloud_newer";
            result.push_back(std::move(save));
        }
    } catch(const pt::ptree_error&)
    {
        return {};
    }
    return result;
}

std::optional<std::vector<CloudSave>> CloudSaves()
{
#ifdef RTTR_WITH_WARPZONE
    if(!Active() || !progressState().usable)
        return std::vector<CloudSave>{};
    std::unique_lock<std::mutex> lock(syncMutex(), std::try_to_lock);
    if(!lock.owns_lock())
        return std::nullopt;
    const auto json = take(wz_sync_saves(acc(saveAccount), gameId));
    return json ? ParseCloudSaves(*json) : std::vector<CloudSave>{};
#else
    return std::vector<CloudSave>{};
#endif
}

bool StartDownload(const std::string& name)
{
#ifdef RTTR_WITH_WARPZONE
    {
        auto& w = worker();
        std::lock_guard<std::mutex> lock(w.mutex);
        w.results.erase(
          std::remove_if(w.results.begin(), w.results.end(), [](const JobResult& r) { return r.job == Job::Download; }),
          w.results.end());
    }
    return startJob(Job::Download, [name, account = saveAccount] {
        JobResult r;
        r.job = Job::Download;
        r.name = name;
        if(const auto path = take(wz_sync_download_blob(acc(account), gameId, name.c_str(), nullptr), &r.error))
        {
            try
            {
                pt::ptree tree;
                std::istringstream in("{\"p\":" + *path + "}");
                pt::read_json(in, tree);
                r.accountId = tree.get<std::string>("p");
                r.ok = !r.accountId.empty();
            } catch(const pt::ptree_error&)
            {
                r.ok = false;
            }
        }
        return r;
    });
#else
    (void)name;
    return false;
#endif
}

std::optional<std::string> SyncGet(const std::string& key)
{
#ifdef RTTR_WITH_WARPZONE
    if(!Active())
        return std::nullopt;
    std::unique_lock<std::mutex> lock(syncMutex(), std::try_to_lock);
    if(!lock.owns_lock())
        return std::nullopt;
    return take(wz_sync_get(acc(saveAccount), gameId, key.c_str()));
#else
    (void)key;
    return std::nullopt;
#endif
}

bool SyncSetQueued(const std::string& key, const std::string& json)
{
#ifdef RTTR_WITH_WARPZONE
    if(!Active())
        return false;
    std::lock_guard<std::mutex> lock(syncMutex());
    return wz_sync_set(acc(saveAccount), gameId, key.c_str(), json.c_str(), 1) == 0;
#else
    (void)key;
    (void)json;
    return false;
#endif
}

bool SyncReady()
{
    auto& p = progressState();
    if(!Active() || !p.fetchStarted)
        return true;
    auto& w = worker();
    std::lock_guard<std::mutex> lock(w.mutex);
    return p.fetchDone;
}


#ifdef RTTR_WITH_WARPZONE
namespace {
    namespace bfs = boost::filesystem;

    /// Copy a folder's files (and sub folders) into dest; false on the first error.
    bool copyTree(const bfs::path& from, const bfs::path& dest)
    {
        boost::system::error_code ec;
        if(!bfs::is_directory(from, ec))
            return true;
        bfs::create_directories(dest, ec);
        if(ec)
            return false;
        for(bfs::directory_iterator it(from, ec), end; !ec && it != end; it.increment(ec))
        {
            const bfs::path target = dest / it->path().filename();
            boost::system::error_code e;
            if(bfs::is_directory(it->path(), e))
            {
                if(!copyTree(it->path(), target))
                    return false;
            } else if(bfs::is_regular_file(it->path(), e))
            {
                bfs::copy_file(it->path(), target, bfs::copy_options::overwrite_existing, e);
                if(e)
                    return false;
            }
        }
        return !ec;
    }

    /// Savegames, replays and the account's settings move to `folder` (the game loop only).
    void applyScope(const std::string& account, const bfs::path& folder)
    {
        saveAccount = account;
        saveFolder = folder.string();
        RTTRCONFIG.overridePathMapping("ACCOUNT", folder);
        for(const char* dir : {s25::folders::save, s25::folders::replays})
        {
            boost::system::error_code ec;
            bfs::create_directories(RTTRCONFIG.expandPath(dir), ec);
        }
        SETTINGS.SetAccountFile(folder / "settings.ini");
        SETTINGS.LoadAccount();
    }

    /// Once per machine: the saves, replays, progress and options of the shared folder (older versions) become
    /// the first account's. The library copies them only once; the marker spares the copy at every start.
    /// false = not done (try again next start; until then this session stays on the shared folders, so CONFIG.INI
    /// keeps the old progress and options).
    bool adoptLegacy(const std::string& account)
    {
        const bfs::path userData = RTTRCONFIG.expandPath("<RTTR_USERDATA>");
        const bfs::path marker = userData / "account-saves-adopted";
        boost::system::error_code ec;
        if(bfs::exists(marker, ec))
            return true;
        // Still the shared folders: the scope is not applied yet.
        const bfs::path staging = userData / "account-legacy.tmp";
        bfs::remove_all(staging, ec);
        bfs::create_directories(staging, ec);
        if(!copyTree(RTTRCONFIG.expandPath(s25::folders::save), staging / "SAVE")
           || !copyTree(RTTRCONFIG.expandPath(s25::folders::replays), staging / "REPLAYS")
           || !SETTINGS.SaveAccountTo(staging / "settings.ini"))
        {
            LOG.write("Warpzone: could not collect the old saves for the account, trying again next start\n");
            bfs::remove_all(staging, ec);
            return false;
        }
        int r;
        {
            std::lock_guard<std::mutex> lock(libMutex());
            r = wz_accounts_adopt_legacy_saves(account.c_str(), gameId, staging.string().c_str());
        }
        bfs::remove_all(staging, ec);
        if(r < 0)
        {
            LOG.write("Warpzone: could not hand the old saves to the account (trying again next start): %1%\n")
              % lastError();
            return false;
        }
        if(r == 1)
            LOG.write("Warpzone: the saves and progress of earlier versions now belong to this account\n");
        bfs::ofstream out(marker);
        out << "1\n";
        return static_cast<bool>(out);
    }
} // namespace
#endif

void OpenSaveScope(const std::string& launchAccount)
{
#ifdef RTTR_WITH_WARPZONE
    if(!Active() || !saveAccount.empty())
        return;
    std::string account = launchAccount;
    std::optional<std::string> folder;
    {
        std::lock_guard<std::mutex> lock(libMutex());
        if(account.empty())
            account = take(wz_accounts_active()).value_or("primary");
        if(account.empty())
            account = "primary";
        folder = take(wz_accounts_save_dir(account.c_str(), gameId));
        if(!folder && account != "primary")
        {
            // An account the launcher knows but this home does not (removed meanwhile): the device's own one.
            LOG.write("Warpzone: no save folder for account %1% (%2%), using the primary one\n") % account
              % lastError();
            account = "primary";
            folder = take(wz_accounts_save_dir("primary", gameId));
        }
        refreshServerIds(); // replay headers name the players by server id (B11c) without waiting later
    }
    if(!folder)
    {
        LOG.write("Warpzone: no save folder for the account (%1%), keeping the shared one\n") % lastError();
        return;
    }
    if(!adoptLegacy(account))
        return;
    // Progress of a session that ran without a save folder is in CONFIG.INI: it goes to this account too.
    const Progress shared = SETTINGS.campaigns.createSaveData();
    applyScope(account, *folder);
    const Progress local = SETTINGS.campaigns.createSaveData();
    if(MergeProgress(local, shared) != local)
    {
        for(const auto& [uid, states] : MergeProgress(local, shared))
            SETTINGS.campaigns.readSaveData(uid, states);
        LOG.write("Warpzone: progress kept in the shared settings added to the account\n");
    }
    SETTINGS.save(); // CONFIG.INI now holds only the machine's settings
    LOG.write("Warpzone: save data of account %1% in %2%\n") % account % *folder;
#else
    (void)launchAccount;
#endif
}

bool FollowSeat1(const std::string& accountId)
{
#ifdef RTTR_WITH_WARPZONE
    if(!Active() || saveAccount.empty() || accountId.empty() || accountId == saveAccount)
        return false;
    std::optional<std::string> folder;
    {
        // Never waits for a running server call: the party page asks again next frame.
        std::unique_lock<std::mutex> lock(libMutex(), std::try_to_lock);
        if(!lock.owns_lock())
            return false;
        folder = take(wz_accounts_save_dir(accountId.c_str(), gameId));
        if(!folder)
        {
            LOG.write("Warpzone: no save folder for account %1%: %2%\n") % accountId % lastError();
            return false;
        }
        if(wz_accounts_set_active(accountId.c_str()) != 0)
            LOG.write("Warpzone: could not make %1% the current player: %2%\n") % accountId % lastError();
        refreshServerIds();
    }
    // Everything of the old account into its own folder and store first (waits for a running fetch: the player
    // asked for this switch).
    auto& p = progressState();
    if(p.usable)
    {
        const Progress next = MergeProgress(SETTINGS.campaigns.createSaveData(), p.published);
        if(next != p.published)
        {
            std::lock_guard<std::mutex> sync(syncMutex());
            wz_sync_set(acc(saveAccount), gameId, "campaigns", ProgressJson(next).c_str(), 0);
        }
    }
    SETTINGS.save();
    {
        // A fetch of the old account that has not started yet is not needed any more.
        auto& w = worker();
        std::lock_guard<std::mutex> lock(w.mutex);
        w.queue.erase(std::remove_if(w.queue.begin(), w.queue.end(),
                                     [](const auto& job) { return job.first == Job::Fetch; }),
                      w.queue.end());
        const unsigned generation = p.generation + 1;
        p = ProgressState{};
        p.generation = generation;
    }
    applyScope(accountId, *folder);
    LOG.write("Warpzone: seat 1 plays as %1%, save data in %2%\n") % accountId % *folder;
    StartProgressFetch();
    ResumeReplayUploads();
    return true;
#else
    (void)accountId;
    return false;
#endif
}

std::string SaveAccount()
{
    return saveAccount;
}

std::string SaveFolder()
{
    return saveFolder;
}

void CloseSaveScope()
{
    if(saveAccount.empty())
        return;
    SETTINGS.save();
    stopWorker();
    {
        auto& w = worker();
        std::lock_guard<std::mutex> lock(w.mutex);
        auto& p = progressState();
        const unsigned generation = p.generation + 1;
        p = ProgressState{};
        p.generation = generation;
    }
    saveAccount.clear();
    saveFolder.clear();
    RTTRCONFIG.overridePathMapping("ACCOUNT", {}); // follows USERDATA again
    SETTINGS.SetAccountFile({});
}


// ---- Replays in the account (B11c) ------------------------------------------------------------------------------

#ifdef RTTR_WITH_WARPZONE
namespace {
    std::mutex& indexMutex()
    {
        static std::mutex m;
        return m;
    }
    /// REPLAYS folders with uploads waiting, with the account they belong to (under worker().mutex).
    std::set<std::pair<std::string, std::string>>& uploadScopes()
    {
        static std::set<std::pair<std::string, std::string>> s;
        return s;
    }
    /// Paths given to libwarpzone are UTF-8
    std::string utf8(const bfs::path& p)
    {
#ifdef _WIN32
        return boost::nowide::narrow(p.wstring());
#else
        return p.string();
#endif
    }
    bfs::path replaysFolder()
    {
        return RTTRCONFIG.expandPath(s25::folders::replays);
    }

    /// Under libMutex: the server id of the account, read fresh (it may have been registered meanwhile).
    std::optional<int64_t> readServerId(const std::string& account)
    {
        refreshServerIds();
        return cachedServerId(account);
    }

    /// Names that failed this session for another reason than the network: counted once per session only.
    std::set<std::string>& failedThisSession()
    {
        static std::set<std::string> s;
        return s;
    }

    /// Worker, under replayMutex: everything waiting in one REPLAYS folder.
    void uploadFolder(const std::string& account, const bfs::path& folder)
    {
        std::vector<std::string> waiting;
        {
            std::lock_guard<std::mutex> lock(indexMutex());
            ReplayIndex index = ReadReplayIndex(folder);
            for(auto it = index.begin(); it != index.end();)
            {
                boost::system::error_code ec;
                if(!bfs::exists(folder / it->first, ec))
                    it = index.erase(it); // deleted by the player
                else
                {
                    if(it->second.id.empty() && it->second.tries < maxUploadTries
                       && !failedThisSession().count((folder / it->first).string()))
                        waiting.push_back(it->first);
                    ++it;
                }
            }
            WriteReplayIndex(folder, index);
        }
        if(waiting.empty())
            return;
        std::optional<int64_t> serverId;
        {
            std::lock_guard<std::mutex> lib(libMutex());
            serverId = readServerId(account);
        }
        if(!serverId)
        {
            LOG.write("Warpzone replays: account %1% has no server account yet, %2% replay(s) wait\n") % account
              % waiting.size();
            return;
        }
        for(const std::string& name : waiting)
        {
            if(stopping)
                return; // quitting: the rest is sent next time
            const bfs::path file = folder / name;
            ReplayIndexEntry result;
            bool offline = false;
            // The server takes it only from a participant: a recording made before the account was registered
            // (or by another account) never will be
            const auto player = replays::Player::open(file, {});
            const auto header = player ? replays::ParseHeader(player->Header()) : std::nullopt;
            if(!header || !header->accounts.count(*serverId))
            {
                result.tries = maxUploadTries;
                LOG.write("Warpzone replays: %1% is not a replay of account %2%, kept here only\n") % name % account;
            } else if(const auto info = take(wz_replay_upload(acc(account), gameId, utf8(file).c_str(), nullptr)))
            {
                try
                {
                    pt::ptree tree;
                    std::istringstream in(*info);
                    pt::read_json(in, tree);
                    result.id = text(tree, "id");
                } catch(const pt::ptree_error&)
                {}
                if(!ValidReplayId(result.id))
                {
                    result.id.clear();
                    result.tries = maxUploadTries;
                }
                LOG.write("Warpzone replays: %1% uploaded as %2%\n") % name % result.id;
            } else
            {
                const std::string error = lastError();
                // No network: not a try (it waits for the next start); a refusal counts once per session
                offline = error.rfind("network", 0) == 0;
                if(!offline)
                    failedThisSession().insert(file.string());
                LOG.write("Warpzone replays: upload of %1% failed: %2%\n") % name % error;
            }
            if(offline)
                return; // the others would fail the same way
            std::lock_guard<std::mutex> lock(indexMutex());
            ReplayIndex index = ReadReplayIndex(folder);
            auto it = index.find(name);
            if(it == index.end())
                continue;
            if(!result.id.empty() || result.tries)
                it->second = result;
            else
                ++it->second.tries;
            WriteReplayIndex(folder, index);
        }
    }

    void startUploads(const std::string& account, const bfs::path& folder)
    {
        if(!Active() || account.empty())
            return;
        {
            std::lock_guard<std::mutex> lock(worker().mutex);
            uploadScopes().emplace(account, folder.string());
        }
        // A queued upload job takes every scope waiting when it runs
        startJob(Job::ReplayUpload, [] {
            JobResult r;
            r.job = Job::ReplayUpload;
            while(true)
            {
                std::pair<std::string, std::string> scope;
                {
                    std::lock_guard<std::mutex> lock(worker().mutex);
                    auto& scopes = uploadScopes();
                    if(scopes.empty() || stopping)
                        break;
                    scope = *scopes.begin();
                    scopes.erase(scopes.begin());
                }
                uploadFolder(scope.first, scope.second);
            }
            r.ok = true;
            return r;
        });
    }
} // namespace
#endif

std::optional<int64_t> ServerAccountId(const std::string& localId)
{
#ifdef RTTR_WITH_WARPZONE
    if(!Active())
        return std::nullopt;
    if(const auto cached = cachedServerId(localId))
        return cached;
    std::unique_lock<std::mutex> lock(libMutex(), std::try_to_lock);
    if(!lock.owns_lock())
        return std::nullopt;
    return readServerId(localId.empty() ? std::string("primary") : localId);
#else
    (void)localId;
    return std::nullopt;
#endif
}

void QueueReplayUpload(const bfs::path& file)
{
#ifdef RTTR_WITH_WARPZONE
    if(!Active() || saveAccount.empty())
        return;
    const bfs::path folder = file.parent_path();
    {
        std::lock_guard<std::mutex> lock(indexMutex());
        ReplayIndex index = ReadReplayIndex(folder);
        index[file.filename().string()] = ReplayIndexEntry{}; // a new recording under a reused name starts afresh
        WriteReplayIndex(folder, index);
    }
    startUploads(saveAccount, folder);
#else
    (void)file;
#endif
}

void ResumeReplayUploads()
{
#ifdef RTTR_WITH_WARPZONE
    if(!Active() || saveAccount.empty())
        return;
    startUploads(saveAccount, replaysFolder());
#endif
}

ReplayIndex ReadReplayIndex(const bfs::path& folder)
{
    ReplayIndex index;
    bfs::ifstream in(folder / replayIndexFile);
    std::string line;
    while(std::getline(in, line))
    {
        std::istringstream fields(line);
        std::string name, id, tries;
        if(!std::getline(fields, name, '\t') || !std::getline(fields, id, '\t'))
            continue;
        std::getline(fields, tries, '\t');
        if(name.empty() || name.find('/') != std::string::npos || name.find('\\') != std::string::npos)
            continue;
        if(id == "-")
            id.clear();
        if(!id.empty() && !ValidReplayId(id))
            continue;
        ReplayIndexEntry entry{id, 0};
        if(!tries.empty() && std::all_of(tries.begin(), tries.end(), [](char c) { return c >= '0' && c <= '9'; }))
            entry.tries = static_cast<unsigned>(std::min<unsigned long>(std::stoul(tries.substr(0, 3)), 999));
        index[name] = entry;
    }
    return index;
}

void WriteReplayIndex(const bfs::path& folder, const ReplayIndex& index)
{
    boost::system::error_code ec;
    if(index.empty())
    {
        bfs::remove(folder / replayIndexFile, ec);
        return;
    }
    bfs::create_directories(folder, ec);
    const bfs::path tmp = folder / (std::string(replayIndexFile) + ".tmp");
    {
        bfs::ofstream out(tmp);
        for(const auto& [name, entry] : index)
        {
            if(name.find_first_of("\t\n\r") != std::string::npos)
                continue;
            out << name << '\t' << (entry.id.empty() ? "-" : entry.id) << '\t' << entry.tries << '\n';
        }
        if(!out)
            return;
    }
    bfs::rename(tmp, folder / replayIndexFile, ec);
}

bool ValidReplayId(const std::string& id)
{
    return id.size() == 32
           && std::all_of(id.begin(), id.end(), [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); });
}

std::vector<CloudReplay> ParseCloudReplays(const std::string& json)
{
    std::vector<CloudReplay> result;
    try
    {
        pt::ptree tree;
        std::istringstream in(json);
        pt::read_json(in, tree);
        for(const auto& [_, item] : tree)
        {
            CloudReplay r;
            r.id = text(item, "id");
            if(!ValidReplayId(r.id) || text(item, "game") != gameId)
                continue;
            r.version = text(item, "version");
            r.created = item.get<int64_t>("created", 0);
            r.durationTicks = item.get<uint64_t>("duration_ticks", 0);
            if(const auto players = item.get_child_optional("players"))
            {
                for(const auto& [__, p] : *players)
                {
                    const std::string name = text(p, "name");
                    if(!name.empty())
                        r.players += (r.players.empty() ? "" : ", ") + name;
                }
            }
            result.push_back(std::move(r));
        }
    } catch(const pt::ptree_error&)
    {
        return {};
    }
    return result;
}

#ifdef RTTR_WITH_WARPZONE
namespace {
    /// A new request of this kind replaces one still queued and the results nobody took (a closed window's)
    void dropQueuedAndResults(const Job job)
    {
        auto& w = worker();
        std::lock_guard<std::mutex> lock(w.mutex);
        w.queue.erase(std::remove_if(w.queue.begin(), w.queue.end(), [job](const auto& q) { return q.first == job; }),
                      w.queue.end());
        w.results.erase(
          std::remove_if(w.results.begin(), w.results.end(), [job](const JobResult& r) { return r.job == job; }),
          w.results.end());
    }
} // namespace
#endif

bool StartReplayList()
{
#ifdef RTTR_WITH_WARPZONE
    if(saveAccount.empty())
        return false;
    dropQueuedAndResults(Job::ReplayList);
    return startJob(Job::ReplayList, [account = saveAccount] {
        JobResult r;
        r.job = Job::ReplayList;
        r.accountId = account; // the window drops a list of another account (one that was running at a switch)
        if(const auto json = take(wz_replays_list(acc(account), gameId, 0, 0, nullptr), &r.error))
        {
            r.ok = true;
            r.name = *json;
        }
        return r;
    });
#else
    return false;
#endif
}

bool StartReplayDownload(const std::string& id)
{
#ifdef RTTR_WITH_WARPZONE
    if(saveAccount.empty() || !ValidReplayId(id))
        return false;
    dropQueuedAndResults(Job::ReplayDownload);
    return startJob(Job::ReplayDownload, [id, account = saveAccount, folder = replaysFolder()] {
        JobResult r;
        r.job = Job::ReplayDownload;
        r.name = id;
        const std::string fileName = id + replays::fileExtension;
        const bfs::path dest = folder / fileName;
        const bfs::path part = folder / (fileName + ".part");
        boost::system::error_code ec;
        bfs::create_directories(folder, ec);
        if(wz_replay_download(acc(account), id.c_str(), nullptr, utf8(part).c_str(), nullptr) != 0)
        {
            r.error = lastError();
            bfs::remove(part, ec);
            return r;
        }
        bfs::rename(part, dest, ec);
        if(ec)
        {
            r.error = ec.message();
            bfs::remove(part, ec);
            return r;
        }
        std::lock_guard<std::mutex> lock(indexMutex());
        ReplayIndex index = ReadReplayIndex(folder);
        index[fileName] = ReplayIndexEntry{id, 0};
        WriteReplayIndex(folder, index);
        r.ok = true;
        r.accountId = dest.string();
        return r;
    });
#else
    (void)id;
    return false;
#endif
}

} // namespace warpzone::accounts
