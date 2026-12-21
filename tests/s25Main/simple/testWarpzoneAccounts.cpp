// Copyright (C) 2026 s25coop contributors
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "RttrConfig.h"
#include "Settings.h"
#include "files.h"
#include "frontend/PlayerProfiles.h"
#include "rttr/test/Fixture.hpp"
#include "warpzone/Accounts.h"
#include "warpzone/Achievements.h"
#include "warpzone/Replays.h"
#include "warpzone/Warp.h"
#include "warpzone/WarpSwitch.h"
#include "s25util/colors.h"
#include <boost/filesystem.hpp>
#include <boost/filesystem/fstream.hpp>
#include <boost/test/unit_test.hpp>
#include <chrono>
#include <set>
#include <cstdlib>
#include <thread>

using frontend::PlayerProfiles;
using Entry = PlayerProfiles::AccountEntry;

BOOST_AUTO_TEST_SUITE(WarpzoneAccountsTests)

BOOST_AUTO_TEST_CASE(ParseAccountList)
{
    const auto entries = warpzone::accounts::ParseAccounts(
      R"([{"id":"primary","key":"identity.key","username":"Ida","created":1,"last_used":0,"pending_name":null},)"
      R"({"id":"cc86","username":null,"pending_name":"Robin","name_conflict":true},)"
      R"({"id":"","username":"broken"},{"id":"dd01","username":null,"pending_name":null}])");
    BOOST_TEST_REQUIRE(entries.size() == 3u);
    BOOST_TEST(entries[0].id == "primary");
    BOOST_TEST(entries[0].name == "Ida");
    BOOST_TEST(!entries[0].nameConflict);
    BOOST_TEST(entries[1].name == "Robin");
    BOOST_TEST(entries[1].nameConflict);
    BOOST_TEST(entries[2].name.empty());

    Entry e;
    warpzone::accounts::ParseSettings("null", e);
    BOOST_TEST(!e.color);
    warpzone::accounts::ParseSettings(warpzone::accounts::SettingsJson(PLAYER_COLORS[3], Nation::Vikings), e);
    BOOST_TEST_REQUIRE(e.color.has_value());
    BOOST_TEST(*e.color == PLAYER_COLORS[3]);
    BOOST_TEST((e.nation == Nation::Vikings));
    Entry bad;
    warpzone::accounts::ParseSettings(R"({"color":"zz","nation":77})", bad);
    warpzone::accounts::ParseSettings("{broken", bad);
    BOOST_TEST(!bad.color);
    BOOST_TEST(!bad.nation);
}

BOOST_AUTO_TEST_CASE(MergeMigratesOnceAndFollowsIds)
{
    PlayerProfiles profiles;
    BOOST_TEST_REQUIRE(profiles.add("Anna", PLAYER_COLORS[4], Nation::Japanese));
    BOOST_TEST_REQUIRE(profiles.add("Ben", PLAYER_COLORS[2], Nation::Africans));
    profiles.SetLastHost("Anna");

    // First merge: "Anna" already is an account (by name), "Ben" is not and is offered for migration.
    std::vector<Entry> accounts{{"primary", "", false, {}, {}}, {"a1", "Anna", false, {}, {}}};
    auto toCreate = profiles.MergeAccounts(accounts, "Player");
    BOOST_TEST_REQUIRE(toCreate.size() == 1u);
    BOOST_TEST(toCreate[0].name == "Ben");
    BOOST_TEST_REQUIRE(profiles.size() == 3u); // primary, Anna, Ben (kept until it is an account)
    BOOST_TEST(profiles.get()[0].name == "Player");
    BOOST_TEST(profiles.get()[1].accountId == "a1");
    BOOST_TEST(profiles.get()[1].color == PLAYER_COLORS[4]); // the old profile's colour
    BOOST_TEST(profiles.GetLastHost() == "Anna");

    // Ben became an account; the second merge marks migration done.
    profiles.SetAccountsMigrated();
    accounts.push_back({"b2", "Ben", false, PLAYER_COLORS[2], Nation::Africans});
    toCreate = profiles.MergeAccounts(accounts, "Player");
    BOOST_TEST(toCreate.empty());
    BOOST_TEST_REQUIRE(profiles.size() == 3u);
    BOOST_TEST(profiles.get()[2].accountId == "b2");
    BOOST_TEST((profiles.get()[2].nation == Nation::Africans));

    // Renamed elsewhere (claimed under another name): same account, same colour, host follows.
    accounts[1].name = "Anna K";
    profiles.MergeAccounts(accounts, "Player");
    BOOST_TEST(profiles.get()[1].name == "Anna K");
    BOOST_TEST(profiles.get()[1].color == PLAYER_COLORS[4]);
    BOOST_TEST(profiles.GetLastHost() == "Anna K");

    // Removed elsewhere: gone, never recreated from the old profile.
    accounts.erase(accounts.begin() + 2);
    toCreate = profiles.MergeAccounts(accounts, "Player");
    BOOST_TEST(toCreate.empty());
    BOOST_TEST(profiles.size() == 2u);

    // Same names on two accounts stay apart.
    accounts.push_back({"c3", "Anna K", true, {}, {}});
    profiles.MergeAccounts(accounts, "Player");
    BOOST_TEST_REQUIRE(profiles.size() == 3u);
    BOOST_TEST(profiles.get()[2].name == "Anna K (2)");
    BOOST_TEST(profiles.get()[2].nameConflict);

    // The flag survives the settings file.
    PlayerProfiles loaded;
    for(const auto& [key, value] : profiles.CreateSaveData())
        loaded.ReadSaveData(key, value);
    BOOST_TEST(loaded.AccountsMigrated());
}

BOOST_AUTO_TEST_CASE(HostFollowsItsAccount)
{
    PlayerProfiles profiles;
    profiles.SetAccountsMigrated();
    std::vector<Entry> accounts{
      {"primary", "P", false, {}, {}}, {"a1", "A", false, {}, {}}, {"b2", "B", false, {}, {}}};
    profiles.MergeAccounts(accounts, "Player");
    profiles.SetLastHost("A");

    // Two names swapped in one sync: the host stays on its account.
    accounts[1].name = "B";
    accounts[2].name = "A";
    profiles.MergeAccounts(accounts, "Player");
    BOOST_TEST(profiles.GetLastHost() == "B");

    // Across a restart (ids are not in the file) and a rename meanwhile: found by the stored account id.
    PlayerProfiles loaded;
    for(const auto& [key, value] : profiles.CreateSaveData())
        loaded.ReadSaveData(key, value);
    accounts[1].name = "Anna";
    accounts[2].name = "B";
    loaded.MergeAccounts(accounts, "Player");
    BOOST_TEST(loaded.GetLastHost() == "Anna");
    // Picking another host forgets the stored one.
    loaded.SetLastHost("P");
    loaded.MergeAccounts(accounts, "Player");
    BOOST_TEST(loaded.GetLastHost() == "P");
}

BOOST_AUTO_TEST_CASE(ProgressMergesChapters)
{
    using warpzone::accounts::Progress;
    const Progress local{{"roman", "2210"}, {"africa", "1"}};
    const Progress remote{{"roman", "22221"}, {"world", "21"}};
    const Progress merged = warpzone::accounts::MergeProgress(local, remote);
    BOOST_TEST(merged.at("roman") == "22221"); // won on either side stays won, longer side kept
    BOOST_TEST(merged.at("africa") == "1");
    BOOST_TEST(merged.at("world") == "21");
    BOOST_TEST((warpzone::accounts::MergeProgress(merged, local) == merged));

    const std::string json = warpzone::accounts::ProgressJson(merged);
    BOOST_TEST((warpzone::accounts::ParseProgress(json) == merged));
    BOOST_TEST(warpzone::accounts::ParseProgress("null").empty());
    BOOST_TEST(warpzone::accounts::ParseProgress("{broken").empty());
    // Values that are not chapter states are dropped, not trusted.
    const Progress odd = warpzone::accounts::ParseProgress(R"({"a":"12x","b":"20","c":{"d":"1"}})");
    BOOST_TEST(odd.size() == 1u);
    BOOST_TEST(odd.at("b") == "20");
    BOOST_TEST(!warpzone::accounts::ValidProgressUid("r\xc3\xb6m"));
    BOOST_TEST(warpzone::accounts::ProgressJson({{"r\xc3\xb6m", "1"}, {"ok-1.x", "2"}}) == R"({"ok-1.x":"2"})");
}

BOOST_AUTO_TEST_CASE(CloudSavesListOnlyWhatIsNotHere)
{
    const auto saves = warpzone::accounts::ParseCloudSaves(
      R"([{"name":"Mission_3","state":"cloud","meta":{"title":"Mission 3","progress":"Roman 3","updated_at":17}},)"
      R"({"name":"mine","state":"synced","meta":{}},{"name":"old","state":"cloud_newer","meta":{"updated_at":5}},)"
      R"({"name":"here","state":"local","meta":{}},{"name":"evil","state":"cloud","meta":{"title":"../x"}}])");
    BOOST_TEST_REQUIRE(saves.size() == 3u);
    BOOST_TEST(saves[0].name == "Mission_3");
    BOOST_TEST(saves[0].title == "Mission 3");
    BOOST_TEST(saves[0].map == "Roman 3");
    BOOST_TEST(!saves[0].newerThanLocal);
    BOOST_TEST(saves[1].title == "old"); // no title: the name
    BOOST_TEST(saves[1].newerThanLocal);
    BOOST_TEST(saves[1].updatedAt == 5);
    BOOST_TEST(saves[2].title == "evil"); // a title that would leave the save folder is not used
    // The date may come from the cloud record instead of the meta data.
    const auto dated =
      warpzone::accounts::ParseCloudSaves(R"([{"name":"d","state":"cloud","cloud":{"updated_at":9}}])");
    BOOST_TEST_REQUIRE(dated.size() == 1u);
    BOOST_TEST(dated[0].updatedAt == 9);
    BOOST_TEST(warpzone::accounts::ParseCloudSaves("{broken").empty());
    using warpzone::accounts::BlobName;
    BOOST_TEST(BlobName("Mission_3") == "Mission_3");
    BOOST_TEST(BlobName("Mission 3").rfind("Mission_3-", 0) == 0u);
    BOOST_TEST(BlobName("Mission 3") != BlobName("Mission_3"));
    BOOST_TEST(BlobName("Mission 3") == BlobName("Mission 3")); // stable
    BOOST_TEST(BlobName(std::string(100, 'a')).size() == 64u);
    BOOST_TEST(BlobName(".hidden").front() == '_');
    using warpzone::accounts::SafeSaveTitle;
    BOOST_TEST(SafeSaveTitle("Römer Mission 3 (2)") == "Römer Mission 3 (2)");
    for(const char* bad : {"../x", "a/b", "a\\b", "con", "NUL.sav", "COM1", "x.", "x ", "a:b", "a?b", ""})
        BOOST_TEST(SafeSaveTitle(bad).empty(), bad);
    BOOST_TEST(SafeSaveTitle(std::string("a\0b", 3)).empty());
}

BOOST_AUTO_TEST_CASE(ReplayHeaderCarriesAccounts)
{
    using warpzone::replays::Recorder;
    warpzone::replays::StartState start;
    start.seed = 42;
    // Seat 0: two people (archon) with accounts, seat 1 a bot, seat 2 a person without an account
    const std::vector<Recorder::Seat> seats{{0, false, "Ada", {17, 23}}, {1, true, ""}, {2, false, "Bob"}};
    const std::string json = Recorder::HeaderJson(start, seats, 1000);
    BOOST_TEST(json.find(R"("participants":[{"seat":0,"account":17,"name":"Ada"},{"seat":0,"account":23},)"
                         R"({"seat":2,"name":"Bob"}])")
               != std::string::npos);
    const auto info = warpzone::replays::ParseHeader(json);
    BOOST_TEST_REQUIRE(info.has_value());
    BOOST_TEST(info->names.at(0) == "Ada");
    BOOST_TEST(info->names.at(2) == "Bob");
    BOOST_TEST(!info->names.count(1));
    BOOST_TEST((info->accounts == std::set<int64_t>{17, 23}));
    // Several names on one seat are joined; null names (property_tree's "null") dropped
    const auto joined = warpzone::replays::ParseHeader(
      R"({"game":"s25coop","seats":[],"participants":[{"seat":0,"name":"A"},{"seat":0,"name":"B"},)"
      R"({"seat":1,"name":null,"account":5}]})");
    BOOST_TEST_REQUIRE(joined.has_value());
    BOOST_TEST(joined->names.at(0) == "A & B");
    BOOST_TEST(!joined->names.count(1));
    BOOST_TEST(joined->accounts.count(5) == 1u);
}

BOOST_AUTO_TEST_CASE(ReplayHeaderDeclaresChartedSeats)
{
    using warpzone::replays::Recorder;
    warpzone::replays::StartState start;
    // B11d: only seats with a tribe get series; players are numbered from 1 in the keys
    Recorder::Seat tribe{0, false, "Ada"};
    tribe.charted = true;
    Recorder::Seat helper{1, true, ""};
    Recorder::Seat ai{2, true, ""};
    ai.charted = true;
    const std::string json = Recorder::HeaderJson(start, {tribe, helper, ai}, 1000);
    BOOST_TEST(json.find(R"("stats":[{"key":"p1-land"},{"key":"p1-soldiers"},{"key":"p1-buildings"},)"
                         R"({"key":"p3-land"},{"key":"p3-soldiers"},{"key":"p3-buildings"}]})")
               != std::string::npos);
    BOOST_TEST(Recorder::HeaderJson(start, {helper}, 1000).find(R"("stats":[]})") != std::string::npos);
    BOOST_TEST(Recorder::StatKey(7, "buildings") == "p8-buildings");
}

BOOST_AUTO_TEST_CASE(ReplayIndexAndCloudList)
{
    namespace bfs = boost::filesystem;
    using namespace warpzone::accounts;
    const bfs::path folder = bfs::temp_directory_path() / bfs::unique_path("wzreplayidx-%%%%%%%%");
    BOOST_TEST(ReadReplayIndex(folder).empty()); // no folder, no file
    const std::string id(32, 'a');
    ReplayIndex index{{"one.wzreplay", {"", 0}}, {"two.wzreplay", {id, 0}}, {"three.wzreplay", {"", 2}},
                      {"bad\tname", {"", 0}}};
    WriteReplayIndex(folder, index);
    auto read = ReadReplayIndex(folder);
    BOOST_TEST_REQUIRE(read.size() == 3u); // the name with a tab is not written
    BOOST_TEST(read.at("one.wzreplay").id.empty());
    BOOST_TEST(read.at("two.wzreplay").id == id);
    BOOST_TEST(read.at("three.wzreplay").tries == 2u);
    // Damaged or hostile lines are skipped
    {
        bfs::ofstream out(folder / replayIndexFile, std::ios::app);
        out << "../evil.wzreplay\t-\t0\nx.wzreplay\tNOTANID\t0\nnoid\nbig.wzreplay\t-\t99999999999999\n";
    }
    read = ReadReplayIndex(folder);
    BOOST_TEST(read.size() == 4u);
    BOOST_TEST(read.at("big.wzreplay").tries == 999u);
    // An empty index removes the file
    WriteReplayIndex(folder, {});
    BOOST_TEST(!bfs::exists(folder / replayIndexFile));
    bfs::remove_all(folder);

    BOOST_TEST(ValidReplayId(id));
    BOOST_TEST(!ValidReplayId(std::string(32, 'A')));
    BOOST_TEST(!ValidReplayId(std::string(64, 'a')));
    BOOST_TEST(!ValidReplayId("../" + std::string(29, 'a')));

    const auto list = ParseCloudReplays(
      R"([{"id":")" + id + R"(","game":"s25coop","version":"0.1.58","created":1700000000,"duration_ticks":2400,)"
      R"("players":[{"seat":0,"account":17,"name":"Ada"},{"seat":0,"account":23,"name":"Bob"},{"seat":1,"name":"bot"}]},)"
      R"({"id":"x","game":"s25coop"},{"id":")" + std::string(32, 'b') + R"(","game":"other"}])");
    BOOST_TEST_REQUIRE(list.size() == 1u);
    BOOST_TEST(list[0].id == id);
    BOOST_TEST(list[0].version == "0.1.58");
    BOOST_TEST(list[0].created == 1700000000);
    BOOST_TEST(list[0].durationTicks == 2400u);
    BOOST_TEST(list[0].players == "Ada, Bob, bot");
    BOOST_TEST(ParseCloudReplays("{broken").empty());
    BOOST_TEST(ParseCloudReplays("[]").empty());
}

BOOST_AUTO_TEST_CASE(WarpStatePerPlayerSet)
{
    using namespace warpzone::warp;
    std::string state = WithSave("null", "abc.1", "Mission 3.sav", 10);
    state = WithSave(state, "other", "B.sav", 11);
    BOOST_TEST(SaveOf(state, "abc.1") == "Mission 3.sav"); // keys with dots are one key
    BOOST_TEST(SaveOf(state, "other") == "B.sav");
    BOOST_TEST(SaveOf(state, "missing").empty());
    BOOST_TEST(SaveOf(WithSave(state, "other", "C.sav", 12), "other") == "C.sav");
    BOOST_TEST(SaveOf("{broken", "abc.1").empty());
    // Only a file of the save folder.
    BOOST_TEST(SaveOf(R"({"k":{"save":"../x.sav"}})", "k").empty());
    BOOST_TEST(SaveOf(R"({"k":{"save":"x.txt"}})", "k").empty());
}

BOOST_AUTO_TEST_CASE(WarpNewGameKeepsTheSave)
{
    using namespace warpzone::warp;
    // A new match replaces the save; a later save keeps the match's map and computer level.
    std::string state = WithSave("null", "k", "Old.sav", 1);
    state = WithNewGame(state, "k", NewGame{"<RTTR_RTTR>/MAPS/NEW/Trio.swd", "", 2}, 2);
    BOOST_TEST(SaveOf(state, "k").empty());
    BOOST_TEST(NewGameOf(state, "k").map == "<RTTR_RTTR>/MAPS/NEW/Trio.swd");
    BOOST_TEST(NewGameOf(state, "k").aiLevel == 2u);
    state = WithSave(state, "k", "Trio (Warp).sav", 3);
    BOOST_TEST(SaveOf(state, "k") == "Trio (Warp).sav");
    BOOST_TEST(NewGameOf(state, "k").map == "<RTTR_RTTR>/MAPS/NEW/Trio.swd");
    BOOST_TEST(NewGameOf(R"({"k":{"map":"m","ai":99}})", "k").aiLevel == 4u); // 4 = no computers, the most
    BOOST_TEST(NewGameOf("{broken", "k").map.empty());
}

BOOST_AUTO_TEST_CASE(WarpSwitchMessages)
{
    using warpzone::switching::MessageType;
    BOOST_TEST(MessageType(R"({"type":"prepare","switch":"s","to":"x","room":""})") == "prepare");
    BOOST_TEST(MessageType(R"({"switch":"s"})").empty());
    BOOST_TEST(MessageType("not json").empty());
    // The hand-off's players are a JSON list (the library refuses an object).
    const std::string players = warpzone::warp::HandoffPlayersJson();
    BOOST_TEST(players.front() == '[');
    BOOST_TEST(players.back() == ']');
    BOOST_TEST(players.find(R"("seat":0)") != std::string::npos);
}

BOOST_AUTO_TEST_CASE(WarpMenuBindingsAndSwitchList)
{
    using namespace warpzone::warp;
    const auto b = ParseMenuBindings(
      R"({"bindings":[{"action":"resume","label":"Weiter","button":"south","key":"key:esc","hold":false},)"
      R"({"action":"quit","label":"Beenden","button":"east","key":"key:q","hold":true},{"label":"x"}],"hold_ms":800})");
    BOOST_TEST_REQUIRE(b.size() == 2u);
    BOOST_TEST(b[0].label == "Weiter");
    BOOST_TEST(b[1].hold);
    BOOST_TEST(ParseMenuBindings("{broken").empty());
    const auto g = ParseSwitchable(
      R"([{"id":"s25coop","name":"Us","installed":true},{"id":"tetrinet","name":"Tetrinet","installed":false}])");
    BOOST_TEST_REQUIRE(g.size() == 1u); // never ourselves
    BOOST_TEST(g[0].id == "tetrinet");
    BOOST_TEST(!g[0].installed);
}

#ifdef RTTR_WITH_WARPZONE
#    include <warpzone.h>
BOOST_AUTO_TEST_CASE(WarpLaunchOnline)
{
    using namespace warpzone::warp;
    namespace bfs = boost::filesystem;
    const bfs::path home = bfs::temp_directory_path() / bfs::unique_path("wzwarp-%%%%%%");
    bfs::create_directories(home);
    setenv("WARPZONE_HOME", home.string().c_str(), 1);
    const auto handoff = [&home](const std::string& room) {
        const bfs::path file = home / "handoff.json";
        bfs::ofstream(file) << R"({"from":"other","to":"s25coop","players":[{"account":"primary","device":"keyboard",)"
                            << R"("seat":0}],"room":)" << room << R"(,"created":1})";
        return file.string();
    };
    ReadLaunch({"s25client", "--warpzone-warp", "--warpzone-host"});
    BOOST_TEST(TakeLaunchRequest()); // warp AND host: an online warp match, no menus
    BOOST_TEST((LaunchRole() == OnlineRole::Host));
    ReadLaunch({"s25client", "--warpzone-warp", "--warpzone-join", "abc#s"});
    BOOST_TEST(TakeLaunchRequest());
    BOOST_TEST((LaunchRole() == OnlineRole::Join));
    BOOST_TEST(LaunchRoom() == "abc#s");
    BOOST_TEST(!LaunchIsHandoff());
    ReadLaunch({"s25client", "--warpzone-warp", "--warpzone-handoff", handoff(R"({"id":"","host":true})")});
    BOOST_TEST((LaunchRole() == OnlineRole::Host));
    BOOST_TEST(LaunchIsHandoff());
    ReadLaunch({"s25client", "--warpzone-warp", "--warpzone-handoff", handoff(R"({"id":"r1","host":false})")});
    BOOST_TEST((LaunchRole() == OnlineRole::Join));
    BOOST_TEST(LaunchRoom() == "r1");
    // A seamless guest learns the room from the host later.
    ReadLaunch({"s25client", "--warpzone-warp", "--warpzone-handoff", handoff(R"({"id":"","host":false})")});
    BOOST_TEST((LaunchRole() == OnlineRole::Join));
    BOOST_TEST(LaunchRoom().empty());
    SetLaunchRoom("r2#sec", "CODE12");
    BOOST_TEST(LaunchRoom() == "r2#sec");
    BOOST_TEST(LaunchRoomCode() == "CODE12");
    ReadLaunch({"s25client", "--warpzone-warp", "--warpzone-handoff", handoff("null")});
    BOOST_TEST((LaunchRole() == OnlineRole::None));
    ReadLaunch({"s25client"});
    BOOST_TEST((LaunchRole() == OnlineRole::None));
    TakeLaunchRequest();
    rttr::test::resetWarpzoneHome();
    boost::system::error_code ec;
    bfs::remove_all(home, ec);
}

BOOST_AUTO_TEST_CASE(SyncWithTheLibrary)
{
    // A throw-away Warpzone home: the real library, offline (nothing listens on port 9).
    namespace bfs = boost::filesystem;
    const bfs::path home = bfs::temp_directory_path() / bfs::unique_path("wzacc-%%%%%%");
    bfs::create_directories(home);
    setenv("WARPZONE_HOME", home.string().c_str(), 1);
    setenv("WARPZONE_SERVER", "http://127.0.0.1:9", 1);
    BOOST_TEST(!warpzone::accounts::Active());
    PlayerProfiles profiles;
    BOOST_TEST_REQUIRE(profiles.add("Anna", PLAYER_COLORS[4], Nation::Japanese));
    BOOST_TEST(!warpzone::accounts::SyncProfiles(profiles)); // not enabled: untouched
    BOOST_TEST(profiles.get()[0].accountId.empty());

    warpzone::accounts::Enable();
    BOOST_TEST_REQUIRE(warpzone::accounts::SyncProfiles(profiles));
    BOOST_TEST(profiles.AccountsMigrated());
    BOOST_TEST_REQUIRE(profiles.size() == 2u); // the primary account, Anna as a new account
    BOOST_TEST(profiles.get()[0].accountId == "primary");
    const auto* anna = profiles.find("Anna");
    BOOST_TEST_REQUIRE(anna);
    BOOST_TEST(!anna->accountId.empty());
    BOOST_TEST(anna->color == PLAYER_COLORS[4]);
    BOOST_TEST((anna->nation == Nation::Japanese));

    // Colour stored with the account comes back after a fresh read; a new account appears.
    warpzone::accounts::StoreSettings(anna->accountId, PLAYER_COLORS[1], Nation::Vikings);
    const std::string robin = warpzone::accounts::create("Robin");
    BOOST_TEST_REQUIRE(!robin.empty());
    PlayerProfiles again;
    again.SetAccountsMigrated();
    BOOST_TEST_REQUIRE(warpzone::accounts::SyncProfiles(again));
    BOOST_TEST_REQUIRE(again.size() == 3u);
    BOOST_TEST(again.find("Anna")->color == PLAYER_COLORS[1]);
    BOOST_TEST(again.FindAccount(robin)->name == "Robin");

    // Not claimed yet: renaming works; removing leaves this machine only.
    BOOST_TEST(warpzone::accounts::Rename(robin, "Robyn"));
    BOOST_TEST(!warpzone::accounts::remove("primary"));
    BOOST_TEST(warpzone::accounts::remove(robin));
    BOOST_TEST_REQUIRE(warpzone::accounts::SyncProfiles(again));
    BOOST_TEST(again.size() == 2u);

    // Name claims fail offline but report back; a link asked for meanwhile waits for its turn, a second one not.
    BOOST_TEST_REQUIRE(warpzone::accounts::StartReconcile());
    BOOST_TEST_REQUIRE(warpzone::accounts::StartLink("ABCD2345"));
    BOOST_TEST((warpzone::accounts::Running() == warpzone::accounts::Job::Link));
    BOOST_TEST(!warpzone::accounts::StartLink("ABCD2345"));
    warpzone::accounts::StoreSettings(again.find("Anna")->accountId, PLAYER_COLORS[2], Nation::Romans);
    std::vector<warpzone::accounts::JobResult> results;
    for(int i = 0; i < 300 && results.size() < 2u; ++i)
    {
        if(auto r = warpzone::accounts::TakeResult())
            results.push_back(*r);
        else
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    BOOST_TEST_REQUIRE(results.size() == 2u);
    BOOST_TEST((results[0].job == warpzone::accounts::Job::Reconcile));
    BOOST_TEST((results[1].job == warpzone::accounts::Job::Link));
    BOOST_TEST(!results[1].ok);
    warpzone::accounts::shutdown();
    BOOST_TEST((warpzone::accounts::Running() == warpzone::accounts::Job::None));
    // The colour chosen while the server was asked was written after it.
    BOOST_TEST_REQUIRE(warpzone::accounts::SyncProfiles(again));
    BOOST_TEST(again.find("Anna")->color == PLAYER_COLORS[2]);

    // Achievements (B10): earned once per account here, shown once; muted while watching; unknown ids ignored.
    namespace ach = warpzone::achievements;
    const std::string annaId = again.find("Anna")->accountId;
    ach::SetSeatAccounts({{0u, std::string("primary")}, {1u, annaId}}); // two tribes here
    ach::OnChapterCompleted();
    auto shown = ach::TakeNewlyEarned();
    BOOST_TEST_REQUIRE(shown.size() == 1u);
    BOOST_TEST(shown[0] == "First mission won");
    ach::OnChapterCompleted();
    BOOST_TEST(ach::TakeNewlyEarned().empty()); // already earned
    ach::SetMuted(true);
    ach::OnWin({1}, false);
    BOOST_TEST(ach::TakeNewlyEarned().empty());
    ach::SetMuted(false);
    // Anna's tribe beat the primary's: only Anna wins, and alone.
    ach::OnWin({1}, false);
    BOOST_TEST(ach::TakeNewlyEarned().size() == 1u);
    auto list = [](const char* account) {
        char* l = wz_achievements_list("s25coop", account);
        std::string s = l ? l : "";
        wz_string_free(l);
        return s;
    };
    BOOST_TEST(list(annaId.c_str()).find("first-win") != std::string::npos);
    BOOST_TEST(list(nullptr).find("first-win") == std::string::npos);
    // Both on one winning tribe: won together.
    ach::SetSeatAccounts({{0u, std::string("primary")}, {0u, annaId}});
    ach::OnWin({0}, false);
    BOOST_TEST(ach::TakeNewlyEarned().size() == 2u); // the primary's first win + won together
    ach::Unlock("no-such-thing");
    BOOST_TEST(ach::TakeNewlyEarned().empty());
    ach::OnCampaignCompleted("roman2");
    BOOST_TEST(ach::TakeNewlyEarned().size() == 1u);
    ach::SetSeatAccounts({});
    // Without Warpzone accounts (tests, tools) nothing is recorded.
    warpzone::accounts::Enable(false);
    ach::OnCampaignCompleted("world");
    BOOST_TEST(ach::TakeNewlyEarned().empty());
    warpzone::accounts::Enable();

    warpzone::accounts::Enable(false);
    rttr::test::resetWarpzoneHome();
    unsetenv("WARPZONE_SERVER");
    boost::system::error_code ec; // the library may still be closing a file in it
    bfs::remove_all(home, ec);
}
BOOST_AUTO_TEST_CASE(SaveDataPerAccount)
{
    // Two accounts on one machine: each has its own savegames, progress and options; the old shared ones go to
    // the first account once; seat 1 picking another account switches everything (Warpzone 0.3.24).
    namespace bfs = boost::filesystem;
    const bfs::path root = bfs::temp_directory_path() / bfs::unique_path("wzsave-%%%%%%");
    const bfs::path home = root / "home", userData = root / "user";
    bfs::create_directories(home);
    bfs::create_directories(userData / "SAVE");
    setenv("WARPZONE_HOME", home.string().c_str(), 1);
    setenv("WARPZONE_SERVER", "http://127.0.0.1:9", 1);
    // Test_simple has no config fixture: set the paths up here, and put the working directory back afterwards.
    struct Restore
    {
        bfs::path cwd = bfs::current_path(), root;
        ~Restore()
        {
            // Also when a check fails: later tests must not save into this account or folder.
            warpzone::accounts::shutdown();
            warpzone::accounts::CloseSaveScope();
            warpzone::accounts::Enable(false);
            SETTINGS.campaigns = CampaignSettings{};
            SETTINGS.interface.autosaveInterval = 0;
            rttr::test::resetWarpzoneHome();
            unsetenv("WARPZONE_SERVER");
            boost::system::error_code ec;
            bfs::current_path(cwd, ec);
            bfs::remove_all(root, ec);
        }
    } restore;
    restore.root = root;
    BOOST_TEST_REQUIRE(RTTRCONFIG.init());
    RTTRCONFIG.overridePathMapping("USERDATA", userData);
    auto touch = [](const bfs::path& p) { bfs::ofstream(p) << "x"; };
    const auto saveDir = [] { return RTTRCONFIG.expandPath(s25::folders::save); };

    // An older version's data: one save, some progress and an option, all in the shared folder and CONFIG.INI.
    touch(userData / "SAVE" / "old.sav");
    SETTINGS.campaigns = CampaignSettings{};
    SETTINGS.campaigns.readSaveData("world", "21");
    SETTINGS.interface.autosaveInterval = 5;
    SETTINGS.save();

    warpzone::accounts::Enable();
    warpzone::accounts::OpenSaveScope();
    BOOST_TEST_REQUIRE(warpzone::accounts::SaveAccount() == "primary");
    const bfs::path primaryDir = warpzone::accounts::SaveFolder();
    BOOST_TEST(primaryDir.string().find(home.string()) == 0u);
    BOOST_TEST(saveDir() == primaryDir / "SAVE");
    BOOST_TEST(bfs::exists(primaryDir / "SAVE" / "old.sav")); // adopted
    BOOST_TEST(bfs::exists(userData / "account-saves-adopted"));
    BOOST_TEST(!bfs::exists(userData / "account-legacy.tmp"));
    BOOST_TEST(SETTINGS.campaigns.createSaveData().at("world") == "21");
    BOOST_TEST(SETTINGS.interface.autosaveInterval == 5u);

    // Seat 1 plays as Robin: nothing of the primary's.
    const std::string robin = warpzone::accounts::create("ZzSaveRobin");
    BOOST_TEST_REQUIRE(!robin.empty());
    BOOST_TEST_REQUIRE(warpzone::accounts::FollowSeat1(robin));
    BOOST_TEST(!warpzone::accounts::FollowSeat1(robin)); // already
    const bfs::path robinDir = warpzone::accounts::SaveFolder();
    BOOST_TEST(robinDir != primaryDir);
    BOOST_TEST(saveDir() == robinDir / "SAVE");
    BOOST_TEST(bfs::is_directory(saveDir()));
    BOOST_TEST(!bfs::exists(saveDir() / "old.sav"));
    BOOST_TEST(SETTINGS.campaigns.createSaveData().count("world") == 0u);
    BOOST_TEST(SETTINGS.interface.autosaveInterval == 0u);
    {
        char* active = wz_accounts_active();
        BOOST_TEST(std::string(active ? active : "") == robin); // the launcher and the next start follow
        wz_string_free(active);
    }
    touch(saveDir() / "robin.sav");
    SETTINGS.campaigns.readSaveData("roman", "1");
    SETTINGS.interface.autosaveInterval = 2;
    SETTINGS.save();
    // CONFIG.INI is the machine's: no account's progress in it.
    {
        bfs::ifstream in(userData / "CONFIG.INI");
        const std::string config((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        BOOST_TEST(config.find("world") == std::string::npos);
        BOOST_TEST(config.find("roman") == std::string::npos);
    }

    // Back to the primary account: its data again, Robin's kept apart.
    BOOST_TEST_REQUIRE(warpzone::accounts::FollowSeat1("primary"));
    BOOST_TEST(saveDir() == primaryDir / "SAVE");
    BOOST_TEST(bfs::exists(saveDir() / "old.sav"));
    BOOST_TEST(!bfs::exists(saveDir() / "robin.sav"));
    BOOST_TEST(SETTINGS.campaigns.createSaveData().at("world") == "21");
    BOOST_TEST(SETTINGS.campaigns.createSaveData().count("roman") == 0u);
    BOOST_TEST(SETTINGS.interface.autosaveInterval == 5u);

    // A new start as Robin (the launcher names him): his data; the old saves are not handed out twice.
    warpzone::accounts::CloseSaveScope();
    warpzone::accounts::OpenSaveScope(robin);
    BOOST_TEST(warpzone::accounts::SaveFolder() == robinDir.string());
    BOOST_TEST(bfs::exists(saveDir() / "robin.sav"));
    BOOST_TEST(!bfs::exists(saveDir() / "old.sav"));
    BOOST_TEST(SETTINGS.campaigns.createSaveData().at("roman") == "1");
    BOOST_TEST(SETTINGS.interface.autosaveInterval == 2u);

    // A broken settings file of an account is kept aside, never overwritten with the defaults.
    const std::string broken = warpzone::accounts::create("ZzSaveBroken");
    BOOST_TEST_REQUIRE(!broken.empty());
    char* brokenDir = wz_accounts_save_dir(broken.c_str(), "s25coop");
    BOOST_TEST_REQUIRE(brokenDir);
    const bfs::path brokenFolder = brokenDir;
    wz_string_free(brokenDir);
    bfs::ofstream(brokenFolder / "settings.ini") << "[interface]\nnot an ini file at all";
    BOOST_TEST_REQUIRE(warpzone::accounts::FollowSeat1(broken));
    BOOST_TEST(SETTINGS.campaigns.createSaveData().empty());
    BOOST_TEST(bfs::exists(brokenFolder / "settings.ini.bad"));
    SETTINGS.save();
    BOOST_TEST(bfs::exists(brokenFolder / "settings.ini"));
    BOOST_TEST(!bfs::exists(brokenFolder / "settings.new.ini"));
}
#endif

BOOST_AUTO_TEST_SUITE_END()
