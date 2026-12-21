// Copyright (C) 2026 s25coop contributors
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "ModArchive.h"
#include "Mods.h"
#include "s25util/Log.h"
#include "RTTR_Version.h"
#include <boost/property_tree/json_parser.hpp>
#include <boost/property_tree/ptree.hpp>
#include <sstream>
#include <stdexcept>
#include <thread>
#ifdef RTTR_WITH_WARPZONE
#    include <warpzone.h>
#endif

namespace warpzone::mods {
namespace {
    namespace pt = boost::property_tree;

    std::mutex factoryMutex;
    std::function<std::unique_ptr<ArchiveBackend>()> factory;

#ifdef RTTR_WITH_WARPZONE
    constexpr const char* gameId = "s25coop";

    /// Takes a libwarpzone string; null = the call failed
    std::string take(char* s)
    {
        if(!s)
        {
            const char* e = wz_last_error();
            throw std::runtime_error(e && *e ? e : "Warpzone request failed");
        }
        std::string result(s);
        wz_string_free(s);
        return result;
    }

    class LibraryBackend final : public ArchiveBackend
    {
    public:
        std::string list(const std::string& category) override
        {
            return take(wz_mods_list(gameId, category.empty() ? nullptr : category.c_str(), nullptr, nullptr));
        }
        void add(const std::string& name) override
        {
            // [mods] install = "extract": the catalogs read the unpacked files/
            take(wz_mods_add(gameId, rttr::version::getVersion().c_str(), name.c_str(), 1, nullptr));
        }
        void remove(const std::string& name) override
        {
            take(wz_mods_remove(gameId, rttr::version::getVersion().c_str(), name.c_str(), 1, nullptr));
        }
    };
#endif
} // namespace

std::unique_ptr<ArchiveBackend> libraryBackend()
{
#ifdef RTTR_WITH_WARPZONE
    return std::make_unique<LibraryBackend>();
#else
    return nullptr;
#endif
}

void setBackendFactory(std::function<std::unique_ptr<ArchiveBackend>()> f)
{
    std::lock_guard<std::mutex> lock(factoryMutex);
    factory = std::move(f);
}

std::vector<ArchiveEntry> parseSummaries(const std::string& json)
{
    pt::ptree tree;
    try
    {
        std::istringstream in(json);
        pt::read_json(in, tree);
    } catch(const pt::ptree_error& e)
    {
        throw std::runtime_error(std::string("unexpected answer from the mod archive: ") + e.what());
    }
    std::vector<ArchiveEntry> result;
    for(const auto& item : tree)
    {
        const pt::ptree& m = item.second;
        ArchiveEntry e;
        e.name = m.get<std::string>("name", "");
        e.category = m.get<std::string>("category", "");
        if(e.name.empty()
           || (e.category != categoryMap && e.category != categoryScenario && e.category != categoryCampaign))
            continue;
        e.title = m.get<std::string>("title", e.name);
        e.author = m.get<std::string>("author", "");
        e.latest = m.get<std::string>("latest", "");
        e.description = m.get<std::string>("description", "");
        e.downloads = m.get<uint64_t>("downloads", 0);
        result.push_back(std::move(e));
    }
    return result;
}

Archive::Archive() : shared_(std::make_shared<Shared>())
{
    std::function<std::unique_ptr<ArchiveBackend>()> f;
    {
        std::lock_guard<std::mutex> lock(factoryMutex);
        f = factory;
    }
    backend_ = f ? f() : libraryBackend();
}

Archive::~Archive() = default;

bool Archive::Busy() const
{
    std::lock_guard<std::mutex> lock(shared_->mutex);
    return shared_->running || shared_->result;
}

bool Archive::Running() const
{
    std::lock_guard<std::mutex> lock(shared_->mutex);
    return shared_->running;
}

bool Archive::Start(const Job job, const std::string& arg)
{
    if(!backend_)
        return false;
    {
        std::lock_guard<std::mutex> lock(shared_->mutex);
        if(shared_->running || shared_->result)
            return false;
        shared_->running = true;
    }
    // Detached: owns what it uses (the backend and the shared state), never the page or this archive
    std::thread([job, arg, backend = backend_, shared = shared_] {
        Result r;
        r.job = job;
        r.arg = arg;
        try
        {
            switch(job)
            {
                case Job::List: r.entries = parseSummaries(backend->list(arg)); break;
                case Job::Add: backend->add(arg); break;
                case Job::Remove: backend->remove(arg); break;
            }
        } catch(const std::exception& e)
        {
            r.error = e.what();
            if(r.error.empty())
                r.error = "?";
        }
        if(!r.error.empty())
            LOG.write("Warpzone mod archive: %1% %2% failed: %3%\n")
              % (job == Job::List ? "list" : job == Job::Add ? "add" : "remove") % arg % r.error;
        // The active set changed even if nobody takes the result any more (page left meanwhile)
        if(job != Job::List)
            reload();
        std::lock_guard<std::mutex> lock(shared->mutex);
        shared->result = std::move(r);
        shared->running = false;
    }).detach();
    return true;
}

std::optional<Archive::Result> Archive::Take()
{
    std::optional<Result> r;
    {
        std::lock_guard<std::mutex> lock(shared_->mutex);
        if(shared_->running)
            return std::nullopt;
        r.swap(shared_->result);
    }
    if(r && r->job != Job::List)
        reload();
    return r;
}

} // namespace warpzone::mods
