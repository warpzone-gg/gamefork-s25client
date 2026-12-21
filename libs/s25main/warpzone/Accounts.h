// Copyright (C) 2026 s25coop contributors
//
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "frontend/PlayerProfiles.h"
#include <boost/filesystem/path.hpp>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

/// Warpzone accounts per seat (ROADMAP item 10, B2; docs/integration.md "Accounts per seat" of the platform).
///
/// Every Warpzone account on this machine is a profile on the party page: one controller, one player, one
/// account. Colour and nation are stored with the account (wz_accounts_settings, synced to the account), new
/// accounts work offline and claim their name once a server answers (wz_accounts_reconcile on a thread of its
/// own), and "enter link code" brings an account from another device here.
///
/// Only active once Enable() was called (the game's main does, never the tests) and when the game was built
/// with libwarpzone; otherwise every call is a no-op and the profiles stay this game's own.
namespace warpzone::accounts {

/// The descriptor id the account settings are stored under.
constexpr const char* gameId = "s25coop";

/// on = false only for tests.
void Enable(bool on = true);
/// Built with libwarpzone and enabled.
bool Active();
/// Wait for a running background call (at exit).
void shutdown();

/// Make SETTINGS-like profiles the accounts on this machine (migrating this game's old profiles into new
/// accounts once). false = not active or the accounts could not be read (the profiles stay as they are).
bool SyncProfiles(frontend::PlayerProfiles& profiles);

/// A new account (offline is fine); its id, or empty with the error in *error.
std::string create(const std::string& name, std::string* error = nullptr);
/// Before the name is claimed only.
bool Rename(const std::string& id, const std::string& name, std::string* error = nullptr);
/// What removing would lose (empty = nothing to warn about).
std::string RemoveWarning(const std::string& id);
bool remove(const std::string& id, std::string* error = nullptr);
bool IsPrimary(const std::string& id);
void Touch(const std::string& id);
void StoreSettings(const std::string& id, unsigned color, Nation nation);

/// Save data per account (Warpzone 0.3.24, 2026-11-06): savegames, replays, campaign progress and the game's
/// own options (Settings::SetAccountFile) live in wz_accounts_save_dir of the PRIMARY account: seat 1's account,
/// else the machine's current player. The account's sync store (progress, cloud saves, warp state) follows it.
/// At start (after Enable and warp::ReadLaunch, before StartProgressFetch): the launcher's first player, else
/// wz_accounts_active(). The old shared saves go to the first account once (wz_accounts_adopt_legacy_saves).
void OpenSaveScope(const std::string& launchAccount = {});
/// Seat 1 picked this account (empty = none: nothing changes). Saves to the old folder, switches, loads from the
/// new one, makes it the machine's current player and fetches its progress. true = it switched.
bool FollowSeat1(const std::string& accountId);
/// The account the save data belongs to ("primary" or a local id; empty = no scope, CONFIG.INI as before).
std::string SaveAccount();
/// The save folder of the current account (empty = no scope).
std::string SaveFolder();
/// Back to the shared folders and CONFIG.INI (tests).
void CloseSaveScope();

/// Background calls (they talk to the server): one at a time.
enum class Job
{
    None,
    Reconcile,
    Link,
    /// Campaign progress from the server (its result goes to PollProgress, not TakeResult).
    Fetch,
    /// A cloud save to this machine (accountId = the downloaded file).
    Download,
    /// Replays waiting in REPLAYS to the account (B11c; no result).
    ReplayUpload,
    /// The account's replays (result name = the JSON list).
    ReplayList,
    /// One of them to REPLAYS (name = its id, accountId = the file).
    ReplayDownload
};
/// Claim pending names (false = another call is running).
bool StartReconcile();
/// Add the account of a link code made on another device.
bool StartLink(const std::string& code);
Job Running();
struct JobResult
{
    Job job = Job::None;
    bool ok = false;
    /// Link: the new account's id. Download: the downloaded file.
    std::string accountId;
    /// Download: the blob's name.
    std::string name;
    std::string error;
};
/// The finished background call, once.
std::optional<JobResult> TakeResult();
/// Only a finished call of this kind (others stay for their page).
std::optional<JobResult> TakeResult(Job job);

/// Campaign progress follows this machine's primary Warpzone account (sync key "campaigns", B3).
/// At start it is fetched in the background; the server's chapters are merged into the local ones (a chapter
/// only ever moves forward: none -> playable -> won), so no progress is lost on either side and there is nothing
/// to choose. Local progress is written to the sync store as it changes; uploading it asks the player once per
/// quit (Upload / Not now / Always), as the platform wants for progress.
void StartProgressFetch();
/// Every frame on the game loop: applies fetched progress, writes changed progress to the store.
void PollProgress();
/// Before quitting: true = progress waits for the upload question (else it was sent or nothing changed).
bool ProgressUploadQuestion();
enum class UploadAnswer
{
    Upload,
    NotNow,
    Always
};
void AnswerProgressUpload(UploadAnswer answer);

/// Savegames in the account (B4): the games saved since the start are offered with the quit question; saves of
/// the account that are not on this machine are listed on the load page and downloaded when picked.
struct CloudSave
{
    std::string name;  // the blob's name (BlobName of the file name)
    std::string title; // the save's file name without .sav (what the player typed)
    std::string map;   // meta "progress"
    long long updatedAt = 0;
    bool newerThanLocal = false; // a local file of that name is older
};
/// nullopt = the store is busy right now (try again next frame); empty when not active.
std::optional<std::vector<CloudSave>> CloudSaves();
std::vector<CloudSave> ParseCloudSaves(const std::string& json);
/// Drops a finished download nobody took (a page that was left).
bool StartDownload(const std::string& name);
/// When this run of the game started (saves written since are offered for upload).
long long SessionStart();
/// A title from the account as a safe file name here (empty = not usable).
std::string SafeSaveTitle(const std::string& title);
/// A save's file name as a blob name (characters the store does not take become '_').
std::string BlobName(const std::string& fileStem);

using Progress = std::map<std::string, std::string>; // campaign uid -> chapter states ("0" none, "1", "2" won)
/// Campaign uids that go into the sync store (ASCII letters, digits, . _ -).
bool ValidProgressUid(const std::string& uid);
Progress ParseProgress(const std::string& json);
std::string ProgressJson(const Progress& progress);
/// Each chapter at the further state of both.
Progress MergeProgress(const Progress& a, const Progress& b);

/// The start's fetch is done (or there is nothing to wait for): synced values from other devices are here.
bool SyncReady();
/// A value of the primary account's sync store for this game (JSON; nullopt = unreadable or busy).
std::optional<std::string> SyncGet(const std::string& key);
/// Set it, queued for upload without asking (settings and reserved "_wz.*" keys). Blocks while the store is busy.
bool SyncSetQueued(const std::string& key, const std::string& json);

/// Replays in the account (ROADMAP B11c). Every game recorded here (warpzone/Replays) of at least a minute goes to
/// the save account at its end, in the background; offline it waits and is sent at the next start. The REPLAYS
/// folder's index (replayIndexFile) remembers which file is which replay on the server, so the Extras list shows
/// the account's other replays (played on another machine, or by a co-player who uploaded) as "(account)".
constexpr uint64_t minUploadTicks = 20 * 60; // a minute of game frames at normal speed
constexpr unsigned maxUploadTries = 3;
constexpr const char* replayIndexFile = "cloud-replays.txt";
/// The id on its server of a local account ("primary" or a local id), when it is registered. Never waits for a
/// running server call (nullopt then, unless it was read before).
std::optional<int64_t> ServerAccountId(const std::string& localId);
/// A recording that just finished (in the current REPLAYS folder): noted in the index, uploaded soon.
void QueueReplayUpload(const boost::filesystem::path& file);
/// Uploads still waiting in the current REPLAYS folder (at start; QueueReplayUpload does it too).
void ResumeReplayUploads();
/// The index: file name in REPLAYS -> replay id on the server (empty: not uploaded yet) and failed tries.
struct ReplayIndexEntry
{
    std::string id;
    unsigned tries = 0;
};
using ReplayIndex = std::map<std::string, ReplayIndexEntry>;
ReplayIndex ReadReplayIndex(const boost::filesystem::path& folder);
void WriteReplayIndex(const boost::filesystem::path& folder, const ReplayIndex& index);
/// A replay of the account on the server (wz_replays_list).
struct CloudReplay
{
    std::string id;
    std::string version;
    int64_t created = 0;
    uint64_t durationTicks = 0;
    std::string players; ///< names, joined with ", "
};
std::vector<CloudReplay> ParseCloudReplays(const std::string& json);
bool StartReplayList();
/// To <REPLAYS>/<id>.wzreplay (a valid id: 32 hex characters).
bool StartReplayDownload(const std::string& id);
bool ValidReplayId(const std::string& id);

/// Parse wz_accounts_list() JSON plus the settings JSON of each (exposed for tests).
std::vector<frontend::PlayerProfiles::AccountEntry> ParseAccounts(const std::string& listJson);
void ParseSettings(const std::string& settingsJson, frontend::PlayerProfiles::AccountEntry& entry);
std::string SettingsJson(unsigned color, Nation nation);

} // namespace warpzone::accounts
