// SPDX-License-Identifier: GPL-3.0-or-later
// Actual server adapter, Store/worker/JSON and CreateInterface registry. Only
// named engine/mode edges, the kick policy are controlled here.
#include "precompiled.h"
#include "../../native/csol/server/custom/gameplay_settings.h"
#include "../../native/csol/server/custom/body_stains.h"
#include "../../native/csol/scenario/monsters/monster_types.hpp"
#include "goldcraft/csol_gameplay_settings_api.hpp"

#include <chrono>
#include <cstdarg>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <limits>
#include <map>
#include <stdexcept>
#include <thread>
#include <vector>

enginefuncs_t g_engfuncs{};
globalvars_t* gpGlobals{};
// Exact SDK globals.cpp:13 default consumed by precompiled inline bot guards.
// The settings fixture never installs/executes the bot subsystem.
bool g_bAllowedCSBot = false;
namespace test
{
namespace custom = csol::scenario::custom;
namespace fs = std::filesystem;
int checks{}, failures{}, mode{2}, registrations{}, sets{}, userQueries{}, callbackQueries{};
bool timeReady{true}; // Explicit current-map resource/engine readiness boundary.
bool stainDeltaReady{}, stainsActive{};
float stainRadius{};
DWORD ownerThread{};
fs::path root;
globalvars_t globals{};
std::array<edict_t, 33> edicts;
std::array<int, 33> userids;
struct Cvar { cvar_t* native{}; std::string text; };
std::map<std::string, Cvar> cvars;
std::vector<bool> policies;
std::vector<std::string> alerts;
std::function<void()> onCvarSet, onUserid;
csol::IGameplaySettingsService* service{};
void Check(bool value, const char* text)
{ ++checks; if (!value) { ++failures; std::cerr << "FAIL " << text << '\n'; } }
void Require(bool value, const char* text)
{ Check(value, text); if (!value) throw std::runtime_error(text); }
void EngineThread()
{ Check(GetCurrentThreadId() == ownerThread, "engine callback is never invoked by the disk worker"); }
std::string Bytes(const fs::path& path)
{ std::ifstream file(path, std::ios::binary); Require(bool(file), "actual settings file exists"); return {std::istreambuf_iterator<char>(file), {}}; }
fs::path Target() { return root / "addons/goldcraft/config/gameplay.json"; }
void Alert(ALERT_TYPE, const char* format, ...)
{
    EngineThread(); char text[2048]; va_list args; va_start(args, format); std::vsnprintf(text, sizeof(text), format, args); va_end(args);
    alerts.emplace_back(text);
}
void Set(const char* name, const char* text)
{
    EngineThread(); ++sets;
    auto found = cvars.find(name); Require(found != cvars.end(), "only actual registered CVARs can be changed");
    auto& record = found->second; record.text = text;
    record.native->string = record.text.data(); record.native->value = std::strtof(record.text.c_str(), nullptr);
    const auto callback = onCvarSet; if (callback) callback();
}
void Prepare(bool existing)
{
    ownerThread = GetCurrentThreadId();
    if (existing) Require(fs::is_directory(root), "reopen process uses the exact existing isolated root");
    else { Require(!fs::exists(root), "fresh isolated test game root is required"); fs::create_directories(root); }
    globals.maxClients = 32; globals.time = 10; gpGlobals = &globals;
    for (int i = 0; i <= 32; ++i)
    { edicts[i] = {}; edicts[i].free = TRUE; edicts[i].serialnumber = 1; edicts[i].v.pContainingEntity = &edicts[i]; }
    edicts[1].free = FALSE; edicts[1].v.flags = FL_CLIENT; edicts[1].v.health = 0; userids[1] = 71;
    g_engfuncs.pfnGetGameDir = [](char* output)
    { EngineThread(); const auto text = root.string(); Require(text.size() < 4096, "controlled engine directory fits actual adapter buffer"); std::strcpy(output, text.c_str()); };
    g_engfuncs.pfnCVarRegister = [](cvar_t* variable)
    {
        EngineThread(); ++registrations;
        Require(variable && variable->name && variable->string, "actual CVAR registration has stable name/default storage");
        auto [found, added] = cvars.try_emplace(variable->name, Cvar{variable, variable->string});
        Require(added, "every descriptor registers exactly one CVAR");
        variable->string = found->second.text.data(); variable->value = std::strtof(variable->string, nullptr);
    };
    g_engfuncs.pfnCVarSetString = Set;
    g_engfuncs.pfnCVarSetFloat = [](const char* name, float value)
    { char text[64]; std::snprintf(text, sizeof(text), "%.9g", double(value)); Set(name, text); };
    g_engfuncs.pfnAlertMessage = Alert;
    g_engfuncs.pfnPEntityOfEntIndex = [](int index) -> edict_t*
    { EngineThread(); return index >= 0 && index <= 32 ? &edicts[index] : nullptr; };
    g_engfuncs.pfnGetPlayerUserId = [](edict_t* entity)
    {
        EngineThread(); ++userQueries;
        Require(entity >= edicts.data() && entity < edicts.data() + edicts.size(), "userid query uses a real controlled edict");
        const int result = userids[entity - edicts.data()]; const auto callback = onUserid; if (callback) callback(); return result;
    };
    int code{};
    Require(CreateInterface("CSOLGameplaySettings999", &code) == nullptr && code == IFACE_FAILED, "real factory rejects an unknown interface version");
    service = static_cast<csol::IGameplaySettingsService*>(CreateInterface(csol::GameplaySettingsServiceVersion, &code));
    Require(service && code == IFACE_OK, "actual InterfaceReg resolves the production settings service");
}
csol::GameplaySettingsStatus Status()
{
    csol::GameplaySettingsStatus status;
    Require(service->Status(status), status.error); return status;
}
void CheckMirrors()
{
    const auto current = CSOL_CustomSettings(); Require(bool(current), "actual adapter owns a published immutable snapshot");
    for (const auto& descriptor : custom::Features())
    {
        const auto found = cvars.find(std::string(descriptor.cvar));
        Require(found != cvars.end(), "feature CVAR uses actual descriptor identity");
        Check(found->second.native->value == (current->Enabled(descriptor.id) ? 1 : 0), "feature mirror matches published snapshot");
    }
    for (const auto& descriptor : custom::Settings())
    {
        const auto found = cvars.find(std::string(descriptor.cvar)); Require(found != cvars.end(), "numeric CVAR uses actual descriptor identity");
        const auto number = current->Number(descriptor.id);
        Check(found->second.native->value == (number ? static_cast<float>(*number) : -1.0f), "numeric mirror/unknown sentinel matches actual snapshot");
    }
}
custom::SnapshotPtr Disk()
{
    custom::SnapshotPtr result; custom::Error error;
    Require(custom::Parse(Bytes(Target()), result, error), "actual persisted JSON validates through the production parser"); return result;
}
void Init()
{
    csol::GameplaySettingsStatus unavailable;
    Check(!service->Status(unavailable), "registered service is unavailable before startup");
    CSOL_InitGameplaySettings();
    const auto state = Status();
    Require(state.count == int(custom::FeatureCount + custom::SettingCount) && state.revision == 1 && !state.busy,
        "actual store initialization exposes the complete descriptor count and first revision");
    Check(registrations == int(custom::FeatureCount + custom::SettingCount), "all feature and numeric CVARs register once");
    const int before = registrations; CSOL_InitGameplaySettings();
    Check(registrations == before, "duplicate initialization does not recreate file owner or CVARs");
    CheckMirrors();
    for (int id = 0; id < state.count; ++id)
    {
        csol::GameplaySetting field; Require(service->Read(id, field), "real service exposes each typed descriptor");
        Check(field.id == id && field.key[0] && field.cvar[0] && field.comment[0], "every service field retains identity and explanation");
        if (id < int(custom::FeatureCount))
            Check(field.available == (id == int(custom::Feature::Kick) || id == int(custom::Feature::TimeCycle) || id == int(custom::Feature::DamageRefundCap) ||
                id == int(custom::Feature::NightPlayerLights) || id == int(custom::Feature::CofSprint) ||
                id == int(custom::Feature::DuskBuff) || id == int(custom::Feature::NightBuff) ||
                id == int(custom::Feature::ZombiePopulation) || id == int(custom::Feature::RandomHorde) ||
                id == int(custom::Feature::ZombieGibs) || id == int(custom::Feature::ZombieKillMoneyCap) ||
                id == int(custom::Feature::NightEquipment) || id == int(custom::Feature::AmmoRefill) ||
                id == int(custom::Feature::LootCoins) || id == int(custom::Feature::CofStart) ||
                (id == int(custom::Feature::Blood) && stainDeltaReady)),
                "only integrated feature capability is reported available");
    }
    csol::GameplaySetting field;
    for (const auto& descriptor : custom::Settings())
        if (descriptor.feature == custom::Feature::DuskBuff || descriptor.feature == custom::Feature::NightBuff)
            Check(service->Read(int(custom::FeatureCount) + int(descriptor.id), field) &&
                field.available && !field.nextMap, "monster buff numbers are editable in the current map");
    Check(!service->Read(-1, field) && !service->Read(state.count, field), "unknown field indices are rejected");
    Check(Disk()->Enabled(custom::Feature::Kick) == CSOL_CustomSettings()->Enabled(custom::Feature::Kick), "sole gameplay file and initial snapshot agree");
}
void Wait(std::uint32_t previous, bool success)
{
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(15);
    while (std::chrono::steady_clock::now() < deadline)
    {
        CSOL_PollGameplaySettings(); const auto state = Status();
        if (!state.busy && state.result != csol::GameplayEditResult::Queued)
        {
            Check(state.result == (success ? csol::GameplayEditResult::Saved : csol::GameplayEditResult::Failed), "real worker result reaches adapter without forced success");
            Check(state.revision == previous + (success ? 1 : 0), "revision advances only after a successful real file commit"); return;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    throw std::runtime_error("actual store worker did not complete within bounded fixture wait");
}
void Negative()
{
    const auto before = Status(); const auto snapshot = CSOL_CustomSettings(); const auto bytes = Bytes(Target());
    using Result = csol::GameplayEditResult;
    for (const int actor : {0, -1, 33}) Check(service->Edit(actor, 71, before.revision, 0, 0) == Result::Failed, "invalid/console actor cannot edit");
    for (const int userid : {0, -1, 72}) Check(service->Edit(1, userid, before.revision, 0, 0) == Result::Failed, "invalid or stale userid cannot edit");
    Check(service->Edit(1, 71, before.revision + 1, 0, 0) == Result::Stale, "CAS rejects stale revision before submission");
    for (const int id : {-1, before.count}) Check(service->Edit(1, 71, before.revision, id, 0) == Result::Failed, "unknown entry cannot edit");
    for (const double value : {std::numeric_limits<double>::infinity(), std::numeric_limits<double>::quiet_NaN(), .5})
        Check(service->Edit(1, 71, before.revision, 0, value) == Result::Failed, "boolean edit rejects nonfinite and nonboolean inputs");
    Check(service->Edit(1, 71, before.revision, int(custom::Feature::Mastery), 1) == Result::Unavailable,
        "uninstalled feature refuses activation instead of reporting gameplay ready");
    Check(service->Edit(1, 71, before.revision, int(custom::Feature::Blood), 1) == Result::Unavailable,
        "missing stain delta keeps the effect unavailable");
    csol::GameplaySetting sprint;
    Check(service->Read(int(custom::Feature::CofSprint), sprint) && sprint.available && sprint.nextMap,
        "admin can configure the installed sprint capability for the next map");
    timeReady = false;
    Check(service->Edit(1, 71, before.revision, int(custom::Feature::TimeCycle), 1) == Result::Unavailable,
        "missing prepared time resources cannot be activated through the menu");
    timeReady = true;
    Check(service->Edit(1, 71, before.revision, int(custom::FeatureCount) + int(custom::Setting::MiddaySeconds), 1.5) == Result::Failed,
        "real adapter preserves pure parser integer requirement");
    mode = 1; Check(service->UserId(1) == 0 && service->Edit(1, 71, before.revision, 0, 0) == Result::Failed, "other mode cannot enter custom edits"); mode = 2;
    for (const int flag : {FL_FAKECLIENT, FL_DORMANT, FL_KILLME})
    { edicts[1].v.flags |= flag; Check(service->UserId(1) == 0, "fake dormant and retiring entities are excluded"); edicts[1].v.flags &= ~flag; }
    edicts[1].free = TRUE; Check(service->UserId(1) == 0, "free player slot has no authoritative userid"); edicts[1].free = FALSE;
    userids[1] = 0; Check(service->Edit(1, 71, before.revision, 0, 0) == Result::Failed, "native userid zero cannot match a claimed live actor"); userids[1] = 71;
    onUserid = [] { if (++callbackQueries == 1) userids[1] = 72; };
    Check(service->Edit(1, 71, before.revision, 0, 0) == Result::Failed, "second real engine userid query rejects reuse before Store Submit");
    onUserid = {}; userids[1] = 71;
    const auto after = Status();
    Check(after.revision == before.revision && !after.busy && CSOL_CustomSettings() == snapshot && Bytes(Target()) == bytes,
        "all rejected requests preserve real disk snapshot revision and idle state");
}
void Writer()
{
    Init(); Negative();
    constexpr auto boost = custom::Feature::SpecialBoost;
    constexpr auto devices = custom::Feature::RaidDevices;
    const auto autoSpawn = CSOL_CustomFeatureEnabled(custom::Feature::SpecialInfected);
    Check(CSOL_CustomFeatureEnabled(boost) && CSOL_CustomFeatureEnabled(devices),
        "both raid options start enabled independently of automatic spawning");
    for (auto feature : {boost, devices})
    {
        csol::GameplaySetting field;
        const auto version = Status().revision;
        const int id = static_cast<int>(feature);
        Require(service->Read(id, field) && field.available && !field.nextMap && field.value == 1 &&
            field.type == csol::GameplayValueType::Boolean, "live raid control is an available boolean");
        Require(service->Edit(1, 71, version, id, 0) == csol::GameplayEditResult::Queued,
            "administrator can persist a raid switch");
        Wait(version, true);
        Check(!Disk()->Enabled(feature) && !CSOL_CustomFeatureEnabled(feature) &&
            CSOL_CustomFeatureEnabled(devices) == (feature == boost) &&
            CSOL_CustomFeatureEnabled(custom::Feature::SpecialInfected) == autoSpawn,
            "saving one option preserves the other option and director");
    }
    Set("csol_custom_special_boost", "1");
    Check(CSOL_CustomFeatureEnabled(boost) && !CSOL_CustomFeatureEnabled(devices) && !Disk()->Enabled(boost),
        "temporary special boost does not enable devices or change disk");
    Set("csol_custom_special_boost", "0");
    Check(CSOL_ReadAmmoRefillPrice() == 2000, "ammo offer is enabled at its default price");
    Set("csol_custom_ammo_refill_price", "2500");
    Check(CSOL_ReadAmmoRefillPrice() == 2500, "valid live ammo price is applied immediately");
    Set("csol_custom_ammo_refill", "0");
    Check(!CSOL_ReadAmmoRefillPrice(), "disabling the service turns off the ammo offer");
    Set("csol_custom_ammo_refill", "1");
    Set("csol_custom_ammo_refill_price", "2000");
    using csol::scenario::MonsterType;
    const MonsterType ordinary{.skill = 3, .eventClass = 149, .propensity = 3};
    const std::array exempt{
        MonsterType{.id = 99, .skill = 3, .eventClass = 150},
        MonsterType{.id = 102, .skill = 9, .eventClass = 182},
        MonsterType{.id = 100, .skill = 8, .eventClass = 181},
        MonsterType{.skill = 3, .eventClass = 121, .champion = true},
        MonsterType{.id = 32800, .skill = 1000},
        MonsterType{.id = 30200, .skill = 1002, .eventClass = 170, .propensity = 2},
    };
    constexpr std::array killMoneyLimits{50, 100, 150, 200, 250, 300, 350};
    for (std::uint16_t row = 1; row <= killMoneyLimits.size(); ++row)
    {
        const int limit = killMoneyLimits[row - 1];
        for (const int amount : {-20, 0, limit - 1, limit})
            Check(CSOL_LimitZombieKillMoney(ordinary, amount, row) == amount,
                "difficulty cap preserves rewards at or below its limit");
        Check(CSOL_LimitZombieKillMoney(ordinary, limit + 1, row) == limit,
            "ordinary kill money follows the seven difficulty limits");
        for (const auto& type : exempt)
            Check(CSOL_LimitZombieKillMoney(type, 1000, row) == 1000,
                "special map, champion and boss records receive their full award at every difficulty");
    }
    Set("csol_custom_zombie_kill_money_limit", "75");
    Check(CSOL_LimitZombieKillMoney(ordinary, 500, 1) == 75 &&
        CSOL_LimitZombieKillMoney(ordinary, 500, 2) == 125 &&
        CSOL_LimitZombieKillMoney(ordinary, 500, 7) == 375,
        "a live entry-limit edit keeps the fixed increment of 50");
    Set("csol_custom_zombie_kill_money_limit", "0");
    Check(CSOL_LimitZombieKillMoney(ordinary, 500, 1) == 0 &&
        CSOL_LimitZombieKillMoney(ordinary, 500, 2) == 50,
        "zero entry limit is valid and the next difficulty adds 50");
    Set("csol_custom_zombie_kill_money_cap", "0");
    Check(CSOL_LimitZombieKillMoney(ordinary, 500, 1) == 500 &&
        CSOL_LimitZombieKillMoney(ordinary, 500, 7) == 500, "the disabled cap grants the full award");
    Set("csol_custom_zombie_kill_money_limit", "50");
    Set("csol_custom_zombie_kill_money_cap", "1");

    constexpr std::array coinRanges{
        std::array{1, 10}, std::array{10, 50}, std::array{25, 100}, std::array{50, 200},
        std::array{100, 350}, std::array{150, 600}, std::array{250, 1000},
    };
    for (unsigned row = 1; row <= coinRanges.size(); ++row)
        Check(CSOL_ReadLootCoinRange(row) == coinRanges[row - 1], "each difficulty selects its registered coin range");
    Set("csol_custom_loot_coins_min_5", "123");
    Set("csol_custom_loot_coins_max_5", "234");
    Check(CSOL_ReadLootCoinRange(5) == std::array{123, 234} &&
        CSOL_ReadLootCoinRange(4) == coinRanges[3] && CSOL_ReadLootCoinRange(6) == coinRanges[5],
        "a live coin range edit applies only to its difficulty");
    Set("csol_custom_loot_coins_max_5", "1");
    Check(CSOL_ReadLootCoinRange(5) == coinRanges[4], "an inverted live range falls back to its defaults");
    Set("csol_custom_loot_coins_min_5", "100");
    Set("csol_custom_loot_coins_max_5", "350");
    for (const auto* invalid : {"-1", "2500.5", "32001"})
    {
        Set("csol_custom_ammo_refill_price", invalid);
        Check(!CSOL_ReadAmmoRefillPrice(), "invalid temporary ammo quotes cannot use the saved price");
    }
    Set("csol_custom_ammo_refill_price", "0");
    Check(CSOL_ReadAmmoRefillPrice() == 0, "configured free refill remains a valid offer");
    Set("csol_custom_ammo_refill_price", "32000");
    Check(CSOL_ReadAmmoRefillPrice() == 32000, "the maximum in-range ammo price remains valid");
    Set("csol_custom_ammo_refill_price", "2000");
    const auto legacy = CSOL_CustomSettings();
    const auto revision = Status().revision;
    const auto beforeLegacy = Bytes(Target());
    csol::GameplaySetting retired;
    const int switchId = static_cast<int>(custom::Feature::BlindBox);
    Check(service->Read(switchId, retired) && !retired.available,
        "an enabled old switch is readable for migration and unavailable to gameplay");
    for (int enabled : {0, 1})
    {
        Set("csol_custom_blind_box", enabled ? "1" : "0");
        Check(!CSOL_CustomFeatureEnabled(custom::Feature::BlindBox),
            "a legacy CVAR cannot resurrect a cash draw");
        Check(service->Edit(1, 71, revision, switchId, enabled) == csol::GameplayEditResult::Unavailable,
            "a retired switch edit cannot publish a new snapshot");
    }
    for (const auto& box : custom::BlindBoxes())
    {
        const auto id = static_cast<int>(custom::FeatureCount) + static_cast<int>(box.price);
        Check(service->Read(id, retired) && !retired.available && retired.value == legacy->Integer(box.price),
            "stored prices remain readable and unavailable to the admin menu");
        Check(service->Edit(1, 71, revision, id, retired.value + 1) == csol::GameplayEditResult::Unavailable,
            "retired prices cannot be changed through the admin API");
    }
    Set("csol_custom_blind_box_price_2", "6001");
    Check(!CSOL_CustomFeatureEnabled(custom::Feature::BlindBox) && !Status().busy &&
        Status().revision == revision && CSOL_CustomSettings() == legacy && Bytes(Target()) == beforeLegacy,
        "legacy settings keep the store idle and the saved file intact");
    Set("csol_custom_blind_box_price_2", "6000");
    Set("csol_custom_blind_box", legacy->Enabled(custom::Feature::BlindBox) ? "1" : "0");
    const auto savedTime = CSOL_CustomSettings();
    const auto savedFile = Bytes(Target());
    custom::TimeCycleControls controls;
    Require(CSOL_ReadTimeCycleControls(controls) && !controls.enabled && controls.duration == custom::PhaseConfig{},
        "live time controls initially match registered JSON defaults");
    Set("csol_custom_time_cycle", "1"); Set("csol_custom_midday_seconds", "30"); Set("csol_custom_dusk_seconds", "40");
    Require(CSOL_ReadTimeCycleControls(controls) && controls.enabled && controls.duration == custom::PhaseConfig{30,40},
        "direct CVAR edits reach typed live controls without changing the JSON snapshot");
    Check(CSOL_CustomSettings() == savedTime && Bytes(Target()) == savedFile,
        "temporary console edits do not claim permanent persistence");
    for (const char* invalid : {"0", "1.5", "86401", "nan"})
    {
        Set("csol_custom_midday_seconds", invalid);
        Check(!CSOL_ReadTimeCycleControls(controls) && controls.duration == custom::PhaseConfig{30,40},
            "invalid live duration leaves the caller's last validated controls unchanged");
    }
    Set("csol_custom_time_cycle", "0"); Set("csol_custom_midday_seconds", "180"); Set("csol_custom_dusk_seconds", "120");
    const auto originalFile = Bytes(Target());
    Set("csol_custom_kick", "0"); CSOL_PollGameplaySettings();
    Check(!CSOL_CustomFeatureEnabled(custom::Feature::Kick) && !policies.back() && CSOL_CustomSettings()->Enabled(custom::Feature::Kick) && Bytes(Target()) == originalFile,
        "temporary console CVAR disables policy without silently persisting it");
    Set("csol_custom_kick", "1"); CSOL_PollGameplaySettings();
    Check(policies.back() && CSOL_CustomFeatureEnabled(custom::Feature::Kick), "temporary console override is reversible");
    const auto previous = Status(); const auto snapshot = CSOL_CustomSettings();
    bool reentered{}, busyObserved{};
    onCvarSet = [&]
    {
        if (reentered) return; reentered = true;
        busyObserved = service->Edit(1, 71, previous.revision, 0, 1) == csol::GameplayEditResult::Busy;
    };
    Require(service->Edit(1, 71, previous.revision, 0, 0) == csol::GameplayEditResult::Queued, "actual typed edit queues real asynchronous file persistence");
    Check(CSOL_CustomSettings() == snapshot && policies.back() && cvars.at("csol_custom_kick").native->value == 1,
        "worker cannot publish snapshot or engine policy before owner Poll");
    Wait(previous.revision, true); onCvarSet = {};
    Check(reentered && busyObserved, "actual publication CVAR callback cannot reenter an edit transaction");
    Check(!Disk()->Enabled(custom::Feature::Kick) && !CSOL_CustomSettings()->Enabled(custom::Feature::Kick) &&
        !CSOL_CustomFeatureEnabled(custom::Feature::Kick) && !policies.back(), "disk snapshot CVAR and real policy output all reflect committed off");
    CheckMirrors();
    const auto next = Status();
    Require(service->Edit(1, 71, next.revision, int(custom::FeatureCount) + int(custom::Setting::MiddaySeconds), 240) == csol::GameplayEditResult::Queued,
        "typed numeric edit uses same real store transaction");
    Wait(next.revision, true);
    Check(Disk()->Integer(custom::Setting::MiddaySeconds) == 240 && CSOL_CustomSettings()->Integer(custom::Setting::MiddaySeconds) == 240,
        "real serialized numeric value agrees with published snapshot");
    const auto captured = CSOL_CustomSettings();
    csol::GameplaySetting timeField;
    Require(service->Read(int(custom::Feature::TimeCycle), timeField) && timeField.available && !timeField.nextMap &&
        timeField.type == csol::GameplayValueType::Boolean && timeField.value == 0,
        "menu service exposes installed time stages with immediate application");
    for (const bool enabled : {true, false, true})
    {
        const auto beforeTime = Status();
        Require(service->Edit(1, 71, beforeTime.revision, int(custom::Feature::TimeCycle), enabled ? 1 : 0) ==
            csol::GameplayEditResult::Queued, "time toggle enters the real persistent administrator edit route");
        Wait(beforeTime.revision, true);
        Check(Disk()->Enabled(custom::Feature::TimeCycle) == enabled &&
            CSOL_CustomSettings()->Enabled(custom::Feature::TimeCycle) == enabled &&
            CSOL_CustomFeatureEnabled(custom::Feature::TimeCycle) == enabled &&
            cvars.at("csol_custom_time_cycle").native->value == (enabled ? 1 : 0),
            "saved time toggle agrees across JSON snapshot and registered CVAR");
        Require(service->Read(int(custom::Feature::TimeCycle), timeField), "menu reads committed time setting");
        Check(timeField.value == (enabled ? 1 : 0) && timeField.available && !timeField.nextMap,
            "subsequent menu reads keep time editable and disclose its application boundary");
        Check(!captured->Enabled(custom::Feature::TimeCycle),
            "published snapshots stay immutable while the rules observe new controls");
    }
    auto lights = Status();
    Require(service->Edit(1, 71, lights.revision, int(custom::Feature::NightPlayerLights), 0) == csol::GameplayEditResult::Queued,
        "night-light toggle uses the same verified persistent edit route");
    Wait(lights.revision, true);
    Check(!Disk()->Enabled(custom::Feature::NightPlayerLights) && !CSOL_CustomSettings()->Enabled(custom::Feature::NightPlayerLights),
        "night-light off is committed to the sole JSON and current immutable policy");
    lights = Status();
    Require(service->Edit(1, 71, lights.revision, int(custom::FeatureCount) + int(custom::Setting::NightPlayerLightRadius), 192) == csol::GameplayEditResult::Queued,
        "night-light numeric parameter uses the same real atomic store");
    Wait(lights.revision, true);
    lights = Status();
    Require(service->Edit(1, 71, lights.revision, int(custom::Feature::NightPlayerLights), 1) == csol::GameplayEditResult::Queued,
        "installed client-light consumer can be reenabled without opening incomplete features");
    Wait(lights.revision, true);
    Check(Disk()->Enabled(custom::Feature::NightPlayerLights) && Disk()->Number(custom::Setting::NightPlayerLightRadius) == 192,
        "light toggle and radius are durable before process shutdown");
    const auto beforeBuff = Status();
    Require(service->Edit(1, 71, beforeBuff.revision, int(custom::Feature::NightBuff), 1) ==
        csol::GameplayEditResult::Queued, "night buff uses the persistent administrator toggle");
    Wait(beforeBuff.revision, true);
    const auto beforeDamage = Status();
    Require(service->Edit(1, 71, beforeDamage.revision,
        int(custom::FeatureCount) + int(custom::Setting::NightDamageMultiplier), 1.5) ==
        csol::GameplayEditResult::Queued, "night damage uses the persistent administrator numeric edit");
    Wait(beforeDamage.revision, true);
    Check(Disk()->Enabled(custom::Feature::NightBuff) &&
        Disk()->Number(custom::Setting::NightDamageMultiplier) == 1.5 &&
        CSOL_ReadMonsterPhaseBuff(custom::Phase::Night).damageMultiplier == 1.5f &&
        CSOL_ReadMonsterPhaseBuff(custom::Phase::Dusk).damageMultiplier == 1,
        "saved night settings take effect in the night controls only");
    using Setting = custom::Setting;
    const int blood = int(custom::Feature::Blood);
    const int splash = int(custom::FeatureCount) + int(Setting::BloodSplashRadius);
    stainDeltaReady = true;
    csol::GameplaySetting bloodField;
    Require(service->Read(blood, bloodField) && bloodField.available && !bloodField.nextMap && bloodField.value == 0,
        "ready blood delta unlocks the current map setting");
    const auto beforeBlood = Status();
    Require(service->Edit(1, 71, beforeBlood.revision, blood, 1) == csol::GameplayEditResult::Queued,
        "administrator enables the blood effect through the existing store");
    Wait(beforeBlood.revision, true);
    CSOL_UpdateGameplayBodyStains();
    Check(stainsActive && stainRadius == 128, "frame consumes the documented splash radius");
    const auto beforeSplash = Status();
    Require(service->Edit(1, 71, beforeSplash.revision, splash, 96) == csol::GameplayEditResult::Queued,
        "administrator edits the splash radius on the current map");
    Wait(beforeSplash.revision, true);
    CSOL_UpdateGameplayBodyStains();
    Check(stainsActive && stainRadius == 96 && Disk()->Number(Setting::BloodSplashRadius) == 96,
        "persisted radius immediately reaches the frame consumer");
    Set("csol_custom_blood", "0");
    CSOL_UpdateGameplayBodyStains();
    Check(!stainsActive && Disk()->Enabled(custom::Feature::Blood), "temporary CVAR hides active stains without changing disk");
    Check(fs::exists(Target().parent_path() / "gameplay.json.bak1") && fs::exists(Target().parent_path() / "gameplay.json.bak2"), "actual Store creates bounded prior-file backups");
    CSOL_ShutdownGameplaySettings();
    Check(!CSOL_CustomSettings() && !policies.back(), "explicit cold shutdown drains worker and revokes policy");
}
void Reader()
{
    Init();
    Check(!CSOL_CustomFeatureEnabled(custom::Feature::SpecialBoost) &&
        !CSOL_CustomFeatureEnabled(custom::Feature::RaidDevices) &&
        !Disk()->Enabled(custom::Feature::SpecialBoost) && !Disk()->Enabled(custom::Feature::RaidDevices),
        "fresh service restores both raid switches from the same gameplay document");
    Check(!CSOL_CustomSettings()->Enabled(custom::Feature::Kick) && !CSOL_CustomFeatureEnabled(custom::Feature::Kick) && !policies.back(),
        "independent second process initializes policy from persisted off value");
    Check(CSOL_CustomSettings()->Integer(custom::Setting::MiddaySeconds) == 240 &&
        cvars.at("csol_custom_midday_seconds").native->value == 240, "second process restores actual persisted numeric configuration");
    Check(Disk()->Integer(custom::Setting::MiddaySeconds) == 240, "second process verifies the same sole target file");
    Check(CSOL_CustomSettings()->Enabled(custom::Feature::TimeCycle) &&
        CSOL_CustomFeatureEnabled(custom::Feature::TimeCycle) && Disk()->Enabled(custom::Feature::TimeCycle) &&
        cvars.at("csol_custom_time_cycle").native->value == 1,
        "independent process restores the permanent time toggle and its native CVAR");
    Check(CSOL_CustomSettings()->Enabled(custom::Feature::NightPlayerLights) &&
        CSOL_CustomSettings()->Number(custom::Setting::NightPlayerLightRadius) == 192 &&
        cvars.at("csol_custom_night_player_light_radius").native->value == 192,
        "independent second process restores permanent light settings and cvar initialization");
    Check(CSOL_CustomFeatureEnabled(custom::Feature::NightBuff) &&
        cvars.at("csol_custom_night_damage_multiplier").native->value == 1.5f &&
        CSOL_ReadMonsterPhaseBuff(custom::Phase::Night).damageMultiplier == 1.5f,
        "independent second process restores the saved night buff and damage multiplier");
    stainDeltaReady = true;
    CSOL_UpdateGameplayBodyStains();
    Check(stainsActive && stainRadius == 96 && Disk()->Enabled(custom::Feature::Blood) &&
        cvars.at("csol_custom_blood_splash_radius").native->value == 96,
        "fresh process applies the blood configuration after the delta becomes available");
}
void Failure()
{
    Init(); const auto previous = Status(); const auto snapshot = CSOL_CustomSettings(); const auto bytes = Bytes(Target());
    const int previousSets = sets;
    HANDLE block = CreateFileW(Target().c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    Require(block != INVALID_HANDLE_VALUE, "real deny-delete file handle controls actual disk failure");
    Require(service->Edit(1, 71, previous.revision, 0, 0) == csol::GameplayEditResult::Queued, "candidate enters real worker even when destination is denied replacement");
    Wait(previous.revision, false); CloseHandle(block);
    Check(CSOL_CustomSettings() == snapshot && Bytes(Target()) == bytes && cvars.at("csol_custom_kick").native->value == 1 &&
        policies.back() && sets == previousSets, "failed persistence publishes neither candidate snapshot CVAR nor policy");
    Check(!alerts.empty(), "actual adapter reports the file failure through its engine alert boundary");
}
void InvalidStartup()
{
    fs::create_directories(Target().parent_path());
    { std::ofstream file(Target(), std::ios::binary); file << "{invalid operator configuration}"; }
    CSOL_InitGameplaySettings(); csol::GameplaySettingsStatus status;
    Check(!service->Status(status) && status.error[0] && registrations == 0 && !CSOL_CustomSettings() && !policies.back(),
        "invalid existing file leaves service unavailable and kick policy disabled");
    Check(Bytes(Target()) == "{invalid operator configuration}", "invalid startup file is retained without forced defaults");
}
}
int CSOL_LockedGameMode() { return test::mode; }
bool CSOL_ScenarioTimeCycleReady() { return test::timeReady; }
bool CSOL_BodyStainDeltaReady() noexcept { return test::stainDeltaReady; }
void CSOL_SetBodyStainPolicy(bool enabled, float radius) noexcept
{
    test::stainRadius = radius;
    test::stainsActive = enabled;
}
void CSOL_SetHumanKickPolicy(bool value)
{
    test::EngineThread(); test::policies.push_back(value);
    test::Check(value == CSOL_CustomFeatureEnabled(csol::scenario::custom::Feature::Kick), "controlled kick output equals actual effective policy");
}
int main(int argc, char** argv)
{
    static_assert(sizeof(void*) == 4);
    try
    {
        test::Require(argc == 3, "explicit group and isolated root required");
        const std::string group = argv[1]; test::root = std::filesystem::absolute(argv[2]);
        test::Prepare(group == "reader");
        if (group == "writer") test::Writer();
        else if (group == "reader") test::Reader();
        else if (group == "failure") test::Failure();
        else if (group == "invalid") test::InvalidStartup();
        else if (group == "no-engine")
        {
            g_engfuncs.pfnGetGameDir = nullptr; CSOL_InitGameplaySettings(); csol::GameplaySettingsStatus status;
            test::Check(!test::service->Status(status) && status.error[0] && test::registrations == 0 && !test::policies.back(),
                "missing real game-directory API fails startup without enabling kick");
        }
        else throw std::runtime_error("unknown adapter fixture group");
        CSOL_ShutdownGameplaySettings();
    }
    catch (const std::exception& error)
    { ++test::failures; std::cerr << "ERROR " << error.what() << '\n'; CSOL_ShutdownGameplaySettings(); }
    std::cout << "pid=" << GetCurrentProcessId() << " checks=" << test::checks << " failures=" << test::failures << '\n';
    return test::failures ? 1 : 0;
}
