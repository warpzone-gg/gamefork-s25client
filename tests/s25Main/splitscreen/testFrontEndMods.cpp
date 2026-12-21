// Copyright (C) 2026 s25coop contributors
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "FakeModStore.h"
#include "MenuPadFixture.h"
#include "PadFixture.h"
#include "RttrConfig.h"
#include "controls/ctrlButton.h"
#include "controls/ctrlComboBox.h"
#include "controls/ctrlTable.h"
#include "controls/ctrlText.h"
#include "desktops/dskFrontEndCampaigns.h"
#include "desktops/dskFrontEndMaps.h"
#include "desktops/dskFrontEndModArchive.h"
#include "desktops/dskHome.h"
#include "driver/MouseCoords.h"
#include "files.h"
#include "frontend/CampaignCatalog.h"
#include "frontend/ScenarioCatalog.h"
#include "mygettext/mygettext.h"
#include "warpzone/ModArchive.h"
#include "warpzone/Mods.h"
#include "libsiedler2/ArchivItem_Map.h"
#include "libsiedler2/ArchivItem_Map_Header.h"
#include "rttr/test/ConfigOverride.hpp"
#include "rttr/test/TmpFolder.hpp"
#include <boost/nowide/fstream.hpp>
#include <boost/test/unit_test.hpp>
#include <algorithm>
#include <chrono>
#include <functional>
#include <stdexcept>
#include <thread>

namespace {
constexpr PadDeviceId pad = 97;
namespace mods = warpzone::mods;
namespace bfs = boost::filesystem;

void writeMap(const bfs::path& path, const std::string& name, uint8_t players = 2)
{
    bfs::create_directories(path.parent_path());
    auto header = std::make_unique<libsiedler2::ArchivItem_Map_Header>();
    header->setName(name);
    header->setAuthor("Mod author");
    header->setNumPlayers(players);
    header->setWidth(32);
    header->setHeight(32);
    libsiedler2::ArchivItem_Map map;
    map.init(std::move(header));
    boost::nowide::ofstream stream(path.string(), std::ios::binary);
    BOOST_TEST_REQUIRE(map.write(stream) == 0);
}

/// campaign.lua with `missions` missions (MissionN.SWD + MissionN.lua) in `folder`
void writeCampaign(const bfs::path& folder, const std::string& name, unsigned missions = 2)
{
    bfs::create_directories(folder);
    std::string maps;
    for(unsigned i = 1; i <= missions; ++i)
    {
        const std::string mission = "Mission" + std::to_string(i);
        writeMap(folder / (mission + ".SWD"), name + " " + mission, 3);
        boost::nowide::ofstream(folder / (mission + ".lua")) << "error('must not execute while browsing')\n";
        maps += (i > 1 ? "," : "") + ("'" + mission + ".SWD'");
    }
    boost::nowide::ofstream lua(folder / "campaign.lua");
    lua << "function getRequiredLuaVersion() return 1 end\ncampaign={uid='mod-" << name
        << "',version=1,author='Modder',name='" << name
        << "',shortDescription='Mod',longDescription='From the mod archive',maxHumanPlayers=1,difficulty='easy',"
           "chaptersEnabled={0},maps={"
        << maps << "}}\n";
    BOOST_TEST_REQUIRE(lua.good());
}

std::vector<std::string> names(const mods::ActiveSet& set)
{
    std::vector<std::string> result;
    for(const auto& mod : set.mods)
        result.push_back(mod.name);
    return result;
}

/// The mod archive as libwarpzone would serve it: listing from `mods`, add/remove change the fake store like
/// wz_mods_add/remove change the launcher's (installed + unpacked by `fill`, then active.lock.json)
struct FakeArchive
{
    struct Mod
    {
        std::string name, title, category;
        std::function<void(const bfs::path& files)> fill;
    };
    rttr::test::FakeModStore& store;
    std::vector<Mod> mods;
    std::vector<std::string> active;
    std::vector<std::string> calls;
    bool offline = false;

    explicit FakeArchive(rttr::test::FakeModStore& s) : store(s)
    {
        warpzone::mods::setBackendFactory([this] { return std::make_unique<Backend>(*this); });
    }
    ~FakeArchive() { warpzone::mods::setBackendFactory({}); }

    void activate()
    {
        std::vector<rttr::test::FakeModStore::Entry> entries;
        for(const auto& e : store.installed())
        {
            if(std::find(active.begin(), active.end(), e.name) != active.end())
                entries.push_back(e);
        }
        if(entries.empty())
            store.deactivate();
        else
            store.activate(entries);
    }

    struct Backend : warpzone::mods::ArchiveBackend
    {
        FakeArchive& a;
        explicit Backend(FakeArchive& archive) : a(archive) {}
        std::string list(const std::string& category) override
        {
            a.calls.push_back("list " + category);
            if(a.offline)
                throw std::runtime_error("connection refused");
            std::string json = "[";
            for(const auto& m : a.mods)
            {
                if(!category.empty() && m.category != category)
                    continue;
                json += std::string(json.size() > 1 ? "," : "") + R"({"game":"s25coop","name":")" + m.name + R"(","title":")"
                        + m.title + R"(","category":")" + m.category
                        + R"(","author":"Modder","latest":"1.0.0","description":"From the archive","downloads":7,)"
                          R"("updated":0,"tags":[]})";
            }
            // Categories of no use to this version are left out
            json += std::string(json.size() > 1 ? "," : "")
                    + R"({"name":"texture-pack","title":"Textures","category":"tileset","latest":"1.0.0"})";
            return json + "]";
        }
        void add(const std::string& name) override
        {
            a.calls.push_back("add " + name);
            const auto it =
              std::find_if(a.mods.begin(), a.mods.end(), [&name](const Mod& m) { return m.name == name; });
            if(it == a.mods.end())
                throw std::runtime_error("no such mod");
            it->fill(a.store.install(name, "1.0.0", it->category));
            a.active.push_back(name);
            a.activate();
        }
        void remove(const std::string& name) override
        {
            a.calls.push_back("remove " + name);
            a.active.erase(std::remove(a.active.begin(), a.active.end(), name), a.active.end());
            a.activate();
        }
    };
};

void settle(dskFrontEndModArchive& page)
{
    for(unsigned i = 0; i < 3000 && page.Busy(); ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    BOOST_TEST_REQUIRE(!page.Busy());
    page.Poll();
}

struct ModsFixture : rttr::test::MenuPadFixture
{
    rttr::test::TmpFolder data;
    rttr::test::FakeModStore store{data / "warpzone"};
    rttr::test::ConfigOverride userOverride{"USERDATA", data / "user"};
    rttr::test::ConfigOverride gameOverride{"GAME", data / "game"};
    const bfs::path originalWorld = RTTRCONFIG.expandPath(s25::folders::gamedata) / "world";
    rttr::test::ConfigOverride rttrOverride{"RTTR", data / "rttr"};

    ModsFixture()
    {
        const auto world = RTTRCONFIG.expandPath(s25::folders::gamedata) / "world";
        bfs::create_directories(world);
        for(bfs::directory_iterator it(originalWorld), end; it != end; ++it)
            bfs::copy_file(it->path(), world / it->path().filename());
    }
    // NOLINTNEXTLINE(bugprone-exception-escape)
    ~ModsFixture() override { dskHome::ForgetLastChoice(); }

    void focus(unsigned id)
    {
        for(unsigned i = 0; i < 20 && focusedId(0) != id; ++i)
            press(pad, focusedId(0) < id ? PadButton::RightShoulder : PadButton::LeftShoulder);
        BOOST_TEST_REQUIRE(focusedId(0) == id);
    }
    template<class Page>
    Page& enter(unsigned tile)
    {
        dskHome::ForgetLastChoice();
        WINDOWMANAGER.switchTo(dskHome::create());
        frame();
        pickUp(pad);
        focus(tile);
        press(pad, PadButton::A);
        frame();
        auto* page = desktopAs<Page>();
        BOOST_TEST_REQUIRE(page);
        return *page;
    }
    void category(dskFrontEndMaps& page, unsigned index)
    {
        focus(dskFrontEndMaps::ID_Category);
        auto* combo = page.getCtrl<ctrlComboBox>(dskFrontEndMaps::ID_Category);
        press(pad, PadButton::A);
        BOOST_TEST_REQUIRE(combo->IsListOpen());
        const unsigned current = *combo->getSelection();
        pressN(pad, index < current ? PadButton::DpadUp : PadButton::DpadDown,
               index < current ? current - index : index - current);
        press(pad, PadButton::A);
        BOOST_TEST_REQUIRE((*combo->getSelection() == index));
    }
    void click(const Window& control)
    {
        MouseCoords mouse(control.getDrawPos() + Position(control.getSize() / 2u));
        WINDOWMANAGER.msgMouseMove(mouse);
        mouse.ldown = true;
        WINDOWMANAGER.msgLeftDown(mouse);
        mouse.ldown = false;
        WINDOWMANAGER.msgLeftUp(mouse);
        frame();
    }
};
} // namespace

BOOST_AUTO_TEST_SUITE(FrontEndModsTests)

BOOST_AUTO_TEST_CASE(TheActiveSetFollowsTheLockfileOrderAndIsolatesUnusableMods)
{
    rttr::test::TmpFolder data;
    rttr::test::FakeModStore store(data / "warpzone");
    BOOST_TEST(mods::storeDir() == store.root());
    // No lockfile: no mods, nothing wrong
    BOOST_TEST(mods::active().mods.empty());
    BOOST_TEST(mods::active().failures.empty());

    store.install("maps", "1.2.0", mods::categoryMap);
    store.install("campaign", "2.0.0", mods::categoryCampaign);
    store.install("other-sha", "1.0.0", mods::categoryMap, "installed-sha");
    store.install("archive-only", "1.0.0", mods::categoryMap, "", false);
    store.install("scenario", "0.1.0", mods::categoryScenario);
    auto entries = store.installed();
    entries[2].sha256 = "lockfile-sha";
    entries.push_back({"not-installed", "1.0.0", mods::categoryMap, "x"});
    entries.push_back({"../escape", "1.0.0", mods::categoryMap, "x"});
    // Load order differs from the install order
    std::rotate(entries.begin(), entries.begin() + 1, entries.end());
    store.activate(entries);

    const auto set = mods::active();
    BOOST_TEST((names(set) == std::vector<std::string>{"campaign", "scenario", "maps"}));
    BOOST_TEST(set.mods[2].files == store.versionDir("maps", "1.2.0") / "files");
    BOOST_TEST(set.mods[2].version == "1.2.0");
    BOOST_TEST_REQUIRE(set.failures.size() == 4u);
    BOOST_TEST(set.failures[0].mod == "other-sha");
    BOOST_TEST(set.failures[1].mod == "archive-only");
    BOOST_TEST(set.failures[2].mod == "not-installed");
    BOOST_TEST(set.failures[3].mod == "../escape");
    BOOST_TEST((mods::mapFolders(set) == std::vector<bfs::path>{set.mods[2].files}));
    BOOST_TEST((mods::campaignSources(set) == std::vector<bfs::path>{set.mods[0].files, set.mods[1].files}));

    // active() keeps what it read until reload()
    bfs::remove(store.root() / "active.lock.json");
    BOOST_TEST(mods::active().mods.size() == 3u);
    mods::reload();
    BOOST_TEST(mods::active().mods.empty());

    boost::nowide::ofstream(store.root() / "active.lock.json") << "{ broken";
    mods::reload();
    BOOST_TEST(mods::active().mods.empty());
    BOOST_TEST(mods::active().failures.size() == 1u);

    store.activate(store.installed(), "another-game");
    BOOST_TEST(mods::active().mods.empty());
    BOOST_TEST(mods::active().failures.size() == 1u);
}

BOOST_AUTO_TEST_CASE(AModFolderIsOneCampaignOrAFolderOfCampaigns)
{
    rttr::test::TmpFolder data;
    writeCampaign(data / "direct", "Direct");
    writeCampaign(data / "pack" / "first", "First");
    writeCampaign(data / "pack" / "second", "Second", 1);
    // A source that is a campaign is not also searched for campaigns inside it
    writeCampaign(data / "direct" / "nested", "Nested");
    const auto catalog = frontend::ScanCampaigns({data / "direct", data / "pack", data / "direct"});
    BOOST_TEST(catalog.failures.empty());
    BOOST_TEST_REQUIRE(catalog.entries.size() == 3u);
    BOOST_TEST(catalog.entries[0].folder == data / "direct");
    BOOST_TEST(catalog.entries[1].description.name == "First");
    BOOST_TEST(catalog.entries[2].description.name == "Second");
    const auto scenarios = frontend::ScanScenarios({data / "direct", data / "pack"});
    BOOST_TEST_REQUIRE(scenarios.entries.size() == 1u);
    BOOST_TEST(scenarios.entries[0].folder == data / "pack" / "second");
    // A broken mod campaign is a failure, not the end of the list
    boost::nowide::ofstream(data / "direct" / "campaign.lua") << "campaign={}";
    const auto broken = frontend::ScanCampaigns({data / "direct", data / "pack"});
    BOOST_TEST(broken.entries.size() == 2u);
    BOOST_TEST_REQUIRE(broken.failures.size() == 1u);
    BOOST_TEST(broken.failures[0].path == data / "direct");
}

BOOST_FIXTURE_TEST_CASE(TheMapsPageListsTheActiveModsMapsUnderModsAndAll, ModsFixture)
{
    writeMap(RTTRCONFIG.expandPath(s25::folders::mapsOwn) / "own.swd", "Own map");
    const auto files = store.install("island-pack", "1.0.0", mods::categoryMap);
    writeMap(files / "island.SWD", "Mod island", 4);
    writeMap(files / "lagoon.wld", "Mod lagoon", 2);
    // Maps of a campaign mod are its missions, not maps of their own
    writeCampaign(store.install("coop-campaign", "1.0.0", mods::categoryCampaign), "Mod campaign");
    store.activate();

    auto& page = enter<dskFrontEndMaps>(dskHome::ID_Maps);
    BOOST_TEST_REQUIRE(page.GetCatalog().entries.size() == 3u);
    category(page, dskFrontEndMaps::modCategory);
    BOOST_TEST_REQUIRE(page.GetCatalog().entries.size() == 2u);
    BOOST_TEST(page.GetCatalog().entries[0].name == "Mod island");
    BOOST_TEST(page.GetCatalog().entries[1].name == "Mod lagoon");
    BOOST_TEST(page.GetSelectedPath() == files / "island.SWD");
    BOOST_TEST(page.getCtrl<ctrlButton>(dskFrontEndMaps::ID_Continue)->getEnabled());
    BOOST_TEST(page.getCtrl<ctrlTable>(dskFrontEndMaps::ID_Maps)->getItemText(0, 1) == "4");

    // The launcher switched the mod off: Refresh reads the store again
    store.deactivate();
    store.activate({store.installed()[1]});
    click(*page.getCtrl<Window>(dskFrontEndMaps::ID_Refresh));
    BOOST_TEST(page.GetCatalog().entries.empty());
    category(page, 0);
    BOOST_TEST(page.GetCatalog().entries.size() == 1u);
}

BOOST_FIXTURE_TEST_CASE(CampaignAndScenarioModsAppearBesideTheInstalledOnes, ModsFixture)
{
    writeCampaign(RTTRCONFIG.expandPath(s25::folders::campaignsUser) / "own", "Own campaign");
    const auto direct = store.install("big-campaign", "3.0.0", mods::categoryCampaign);
    writeCampaign(direct, "Big campaign", 3);
    const auto pack = store.install("scenario-pack", "1.0.0", mods::categoryScenario);
    writeCampaign(pack / "duel", "Duel", 1);
    writeCampaign(pack / "siege", "Siege", 1);
    store.activate();

    auto& grid = enter<dskFrontEndCampaigns>(dskHome::ID_Campaigns);
    const auto& entries = grid.GetCatalog().entries;
    BOOST_TEST(grid.GetCatalog().failures.empty());
    BOOST_TEST_REQUIRE(entries.size() == 4u);
    BOOST_TEST(entries[0].description.name == "Big campaign");
    BOOST_TEST(entries[0].folder == direct);
    BOOST_TEST(entries[0].maps.size() == 3u);
    BOOST_TEST(entries[2].description.name == "Own campaign");

    press(pad, PadButton::B);
    frame();
    auto& maps = enter<dskFrontEndMaps>(dskHome::ID_Maps);
    category(maps, dskFrontEndMaps::scenarioCategory);
    BOOST_TEST_REQUIRE(maps.GetCatalog().entries.size() == 2u);
    BOOST_TEST(maps.GetSelectedScenarioFolder() == pack / "duel");
    BOOST_TEST(maps.getCtrl<ctrlButton>(dskFrontEndMaps::ID_Continue)->getEnabled());
}

BOOST_FIXTURE_TEST_CASE(GetMoreInstallsAMapFromTheArchiveThatPlaysAtOnce, ModsFixture)
{
    FakeArchive archive(store);
    archive.mods.push_back({"island-pack", "Island pack", mods::categoryMap, [](const bfs::path& files) {
                                writeMap(files / "island.SWD", "Mod island", 4);
                            }});
    archive.mods.push_back({"big-campaign", "Big campaign", mods::categoryCampaign,
                            [](const bfs::path& files) { writeCampaign(files, "Big campaign", 2); }});

    auto& maps = enter<dskFrontEndMaps>(dskHome::ID_Maps);
    click(*maps.getCtrl<Window>(dskFrontEndMaps::ID_GetMore));
    auto* page = desktopAs<dskFrontEndModArchive>();
    BOOST_TEST_REQUIRE(page);
    settle(*page);
    // The Maps page asks for maps only
    BOOST_TEST((archive.calls == std::vector<std::string>{"list map"}));
    BOOST_TEST_REQUIRE(page->GetEntries().size() == 1u);
    BOOST_TEST(page->GetSelected()->name == "island-pack");
    BOOST_TEST(page->GetSelected()->downloads == 7u);
    BOOST_TEST(!page->getCtrl<ctrlButton>(dskFrontEndModArchive::ID_Play)->getEnabled());

    // A on the list installs the selected mod; then A plays it
    focus(dskFrontEndModArchive::ID_Mods);
    press(pad, PadButton::A);
    settle(*page);
    BOOST_TEST(archive.calls.back() == "add island-pack");
    BOOST_TEST(dskFrontEndModArchive::IsActive("island-pack"));
    BOOST_TEST(page->getCtrl<ctrlTable>(dskFrontEndModArchive::ID_Mods)->getItemText(0, 2) == _("Yes"));
    BOOST_TEST_REQUIRE(page->getCtrl<ctrlButton>(dskFrontEndModArchive::ID_Play)->getEnabled());
    click(*page->getCtrl<Window>(dskFrontEndModArchive::ID_Play));
    auto* played = desktopAs<dskFrontEndMaps>();
    BOOST_TEST_REQUIRE(played);
    BOOST_TEST(*played->getCtrl<ctrlComboBox>(dskFrontEndMaps::ID_Category)->getSelection()
               == dskFrontEndMaps::modCategory);
    BOOST_TEST(played->GetSelectedPath() == store.versionDir("island-pack", "1.0.0") / "files" / "island.SWD");
    BOOST_TEST(played->getCtrl<ctrlButton>(dskFrontEndMaps::ID_Continue)->getEnabled());

    // Back on the archive page: Remove takes it out of the active set again
    press(pad, PadButton::B);
    frame();
    page = desktopAs<dskFrontEndModArchive>();
    BOOST_TEST_REQUIRE(page);
    settle(*page);
    click(*page->getCtrl<Window>(dskFrontEndModArchive::ID_Install));
    settle(*page);
    BOOST_TEST(archive.calls.back() == "remove island-pack");
    BOOST_TEST(!dskFrontEndModArchive::IsActive("island-pack"));
}

BOOST_FIXTURE_TEST_CASE(GetMoreOnTheCampaignsPageInstallsACampaign, ModsFixture)
{
    FakeArchive archive(store);
    archive.mods.push_back({"big-campaign", "Big campaign", mods::categoryCampaign,
                            [](const bfs::path& files) { writeCampaign(files, "Big campaign", 2); }});
    archive.mods.push_back({"scenarios", "Duels", mods::categoryScenario,
                            [](const bfs::path& files) { writeCampaign(files / "duel", "Duel", 1); }});

    auto& grid = enter<dskFrontEndCampaigns>(dskHome::ID_Campaigns);
    const auto before = grid.GetCatalog().entries.size();
    click(*grid.getCtrl<Window>(dskFrontEndCampaigns::ID_GetMore));
    auto* page = desktopAs<dskFrontEndModArchive>();
    BOOST_TEST_REQUIRE(page);
    settle(*page);
    BOOST_TEST_REQUIRE(page->GetEntries().size() == 1u);
    click(*page->getCtrl<Window>(dskFrontEndModArchive::ID_Install));
    settle(*page);
    click(*page->getCtrl<Window>(dskFrontEndModArchive::ID_Play));
    auto* campaigns = desktopAs<dskFrontEndCampaigns>();
    BOOST_TEST_REQUIRE(campaigns);
    BOOST_TEST(campaigns->GetCatalog().entries.size() == before + 1);
    const auto& entries = campaigns->GetCatalog().entries;
    BOOST_TEST(std::any_of(entries.begin(), entries.end(), [&](const frontend::CampaignEntry& e) {
        return e.folder == store.versionDir("big-campaign", "1.0.0") / "files";
    }));

    // Scenarios: Play opens the scenario list on the new one
    press(pad, PadButton::B);
    frame();
    page = desktopAs<dskFrontEndModArchive>();
    BOOST_TEST_REQUIRE(page);
    settle(*page);
    auto* combo = page->getCtrl<ctrlComboBox>(dskFrontEndModArchive::ID_Category);
    combo->setSelection(2);
    page->msgComboSelectItem(dskFrontEndModArchive::ID_Category, 2);
    BOOST_TEST_REQUIRE((*combo->getSelection() == 2u));
    settle(*page);
    BOOST_TEST(archive.calls.back() == "list scenario");
    BOOST_TEST_REQUIRE(page->GetEntries().size() == 1u);
    click(*page->getCtrl<Window>(dskFrontEndModArchive::ID_Install));
    settle(*page);
    click(*page->getCtrl<Window>(dskFrontEndModArchive::ID_Play));
    auto* maps = desktopAs<dskFrontEndMaps>();
    BOOST_TEST_REQUIRE(maps);
    BOOST_TEST(maps->GetSelectedScenarioFolder() == store.versionDir("scenarios", "1.0.0") / "files" / "duel");
}

BOOST_FIXTURE_TEST_CASE(AnUnreachableArchiveSaysSoAndNothingChanges, ModsFixture)
{
    FakeArchive archive(store);
    archive.offline = true;
    auto& maps = enter<dskFrontEndMaps>(dskHome::ID_Maps);
    click(*maps.getCtrl<Window>(dskFrontEndMaps::ID_GetMore));
    auto* page = desktopAs<dskFrontEndModArchive>();
    BOOST_TEST_REQUIRE(page);
    settle(*page);
    BOOST_TEST(page->GetEntries().empty());
    const auto status = page->getCtrl<ctrlText>(dskFrontEndModArchive::ID_Status)->getText();
    BOOST_TEST(status.find("connection refused") != std::string::npos);
    BOOST_TEST(!page->getCtrl<ctrlButton>(dskFrontEndModArchive::ID_Install)->getEnabled());
    // Retry once it is back
    archive.offline = false;
    archive.mods.push_back({"island-pack", "Island pack", mods::categoryMap, [](const bfs::path&) noexcept {}});
    click(*page->getCtrl<Window>(dskFrontEndModArchive::ID_Refresh));
    settle(*page);
    BOOST_TEST(page->GetEntries().size() == 1u);
}

BOOST_AUTO_TEST_CASE(TheArchiveListKeepsOnlyThisGamesCategories)
{
    const auto entries = mods::parseSummaries(
      R"([{"name":"a","title":"A","category":"map","latest":"2.0.0","downloads":3},)"
      R"({"name":"b","category":"tileset"},{"name":"c","title":"C","category":"campaign"},{"title":"no name"}])");
    BOOST_TEST_REQUIRE(entries.size() == 2u);
    BOOST_TEST(entries[0].name == "a");
    BOOST_TEST(entries[0].latest == "2.0.0");
    BOOST_TEST(entries[0].downloads == 3u);
    BOOST_TEST(entries[1].title == "C");
    BOOST_CHECK_THROW(mods::parseSummaries("{ not json"), std::runtime_error);
}

/// The real libwarpzone against tools/coop/fake-mod-archive.py (set S25COOP_FAKE_ARCHIVE to its URL; skipped without)
BOOST_FIXTURE_TEST_CASE(TheLibraryInstallsFromAWarpzoneServer, ModsFixture)
{
    const char* url = boost::nowide::getenv("S25COOP_FAKE_ARCHIVE");
    if(!url || !*url || !mods::libraryBackend())
    {
        BOOST_TEST_MESSAGE("S25COOP_FAKE_ARCHIVE not set: skipped");
        return;
    }
    const std::string oldServer = boost::nowide::getenv("WARPZONE_SERVER") ? boost::nowide::getenv("WARPZONE_SERVER") : "";
    boost::nowide::setenv("WARPZONE_SERVER", url, 1);
    auto& maps = enter<dskFrontEndMaps>(dskHome::ID_Maps);
    click(*maps.getCtrl<Window>(dskFrontEndMaps::ID_GetMore));
    auto* page = desktopAs<dskFrontEndModArchive>();
    BOOST_TEST_REQUIRE(page);
    settle(*page);
    BOOST_TEST_MESSAGE(page->getCtrl<ctrlText>(dskFrontEndModArchive::ID_Status)->getText());
    BOOST_TEST_REQUIRE(!page->GetEntries().empty());
    const std::string name = page->GetSelected()->name;
    click(*page->getCtrl<Window>(dskFrontEndModArchive::ID_Install));
    settle(*page);
    BOOST_TEST_MESSAGE(page->getCtrl<ctrlText>(dskFrontEndModArchive::ID_Status)->getText());
    BOOST_TEST(dskFrontEndModArchive::IsActive(name));
    const auto target = dskFrontEndModArchive::PlayTarget(name);
    BOOST_TEST(!target.empty());
    BOOST_TEST(bfs::exists(target));
    BOOST_TEST(!mods::active().hash.empty());
    click(*page->getCtrl<Window>(dskFrontEndModArchive::ID_Play));
    auto* played = desktopAs<dskFrontEndMaps>();
    BOOST_TEST_REQUIRE(played);
    BOOST_TEST(played->GetSelectedPath() == target);
    BOOST_TEST(played->getCtrl<ctrlButton>(dskFrontEndMaps::ID_Continue)->getEnabled());
    // And out again
    press(pad, PadButton::B);
    frame();
    page = desktopAs<dskFrontEndModArchive>();
    BOOST_TEST_REQUIRE(page);
    settle(*page);
    click(*page->getCtrl<Window>(dskFrontEndModArchive::ID_Install));
    settle(*page);
    BOOST_TEST(!dskFrontEndModArchive::IsActive(name));
    if(oldServer.empty())
        boost::nowide::unsetenv("WARPZONE_SERVER");
    else
        boost::nowide::setenv("WARPZONE_SERVER", oldServer.c_str(), 1);
}

BOOST_FIXTURE_TEST_CASE(TheArchiveCategoryWorksWithAController, ModsFixture)
{
    FakeArchive archive(store);
    archive.mods.push_back({"island-pack", "Island pack", mods::categoryMap, [](const bfs::path&) noexcept {}});
    archive.mods.push_back({"big-campaign", "Big campaign", mods::categoryCampaign, [](const bfs::path&) noexcept {}});
    enter<dskFrontEndMaps>(dskHome::ID_Maps);
    focus(dskFrontEndMaps::ID_GetMore);
    press(pad, PadButton::A);
    frame();
    auto* page = desktopAs<dskFrontEndModArchive>();
    BOOST_TEST_REQUIRE(page);
    settle(*page);
    // The list arrived: the entry focus moves to it (as long as the player did not navigate yet)
    frame();
    BOOST_TEST(focusedId(0) == dskFrontEndModArchive::ID_Mods);
    focus(dskFrontEndModArchive::ID_Category);
    BOOST_TEST_REQUIRE(desktopAs<dskFrontEndModArchive>() == page);
    BOOST_TEST_REQUIRE(focused(0) == page->getCtrl<Window>(dskFrontEndModArchive::ID_Category));
    auto* combo = page->getCtrl<ctrlComboBox>(dskFrontEndModArchive::ID_Category);
    press(pad, PadButton::A);
    BOOST_TEST_REQUIRE(desktopAs<dskFrontEndModArchive>() == page);
    BOOST_TEST_REQUIRE(combo->IsListOpen());
    pressN(pad, PadButton::DpadUp, 1);
    press(pad, PadButton::A);
    BOOST_TEST_REQUIRE((*combo->getSelection() == 0u));
    settle(*page);
    BOOST_TEST(page->GetEntries().size() == 2u);
}

BOOST_AUTO_TEST_SUITE_END()
