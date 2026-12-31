// SPDX-License-Identifier: GPL-3.0-or-later
#include "map_resources.hpp"
#include "map_catalog.hpp"
#include "classic_survival.hpp"
#include "classic_maps.hpp"
#include "survival_events.hpp"
#include "../monsters/difficulty_monsters.hpp"

#include <algorithm>
#include <memory>
#include <utility>

namespace csol::scenario
{
namespace
{
std::string TablePath(bool classic, const char* prefix, const std::string& stem)
{
    return std::string(classic ? "maps/classic/" : "maps/") + prefix + stem + ".cso";
}

// Match the MP positional reader and every consumer of physical row 7+n.
// Trim only the newly loaded tables, preserving the metadata and source cells.
bool SelectChallengeRounds(RoundTable& table, const SurvivalMapVariant& map)
{
    auto& records = table.source.records;
    auto& rows = table.rows;
    if (table.headerRecord != 6 || rows.size() != map.sourceRounds ||
        records.size() != 7 + rows.size() || !map.firstRound || !map.rounds ||
        map.firstRound - 1 + map.rounds > map.sourceRounds) return false;
    for (std::size_t i = 0; i < rows.size(); ++i)
        if (rows[i].recordIndex != i + 7) return false;
    const auto skip = map.firstRound - 1;
    rows.resize(skip + map.rounds);
    records.resize(7 + skip + map.rounds);
    if (skip)
    {
        records.erase(records.begin() + 7, records.begin() + 7 + skip);
        rows.erase(rows.begin(), rows.begin() + skip);
        for (auto& row : rows) row.recordIndex -= skip;
    }
    return true;
}

bool MapNameValid(std::string_view name)
{
    return !name.empty() && name.size() <= 63 &&
        std::all_of(name.begin(), name.end(), [](unsigned char c)
        {
            return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                (c >= '0' && c <= '9') || c == '_' || c == '-';
        });
}

template<class Table, class Reader>
bool ReadFile(const std::string& path, ResourceFileApi files,
    Table& table, Reader reader, ResourceError& error)
{
    int length = 0;
    std::unique_ptr<unsigned char, decltype(files.release)> bytes(
        files.load(path.c_str(), &length), files.release);
    ConfigError detail;
    if (!bytes) detail.message = "scenario configuration file is missing";
    else if (length <= 0 || length > 8 * 1024 * 1024 || length % 8)
        detail.message = "invalid encrypted scenario configuration size";
    else if (reader(std::as_bytes(std::span(bytes.get(), static_cast<std::size_t>(length))),
        table, detail)) return true;
    error = {path, std::move(detail)};
    return false;
}
}

bool MapResources::LoadMapTriggerVolumes(ResourceFileApi files, TriggerVolumes& output, ResourceError& error) const
{
    error = {};
    if (mapName_.empty() || !files.load || !files.release)
    {
        error.detail.message = "MAP_TRG requires a scenario map session and file callbacks";
        return false;
    }
    const auto path = TablePath(rulesProfile_ == RulesProfile::Classic, "ZBS_MAP_TRG_", mapName_);
    int length = 0;
    std::unique_ptr<unsigned char, decltype(files.release)> bytes(files.load(path.c_str(), &length), files.release);
    ConfigError detail;
    TriggerVolumes candidate;
    if (!bytes)
        detail.message = "required scenario MAP_TRG file is missing";
    else if (length <= 0 || length > 8 * 1024 * 1024 || length % 8)
        detail.message = "invalid encrypted scenario configuration size";
    else if (ReadMapTriggerResource(std::as_bytes(std::span(bytes.get(), static_cast<std::size_t>(length))),
        candidate, detail))
    {
        // Host admission safety: the original unchecked loader can leave a
        // zero box for missing keys. Do not advertise required fallback
        // geometry as loaded when it cannot execute this map's TRG rules.
        // This does not alter TriggerProgram's original missing-key behavior
        // or merge external volumes into a nonempty BSP trigger table.
        if (tables_ && tables_->triggerRules)
        {
            for (const auto& rule : tables_->triggerRules->rows)
            {
                if (candidate.Find(rule.trigger)) continue;
                error = {path, {0, "required scenario MAP_TRG volume is missing: " +
                    std::to_string(rule.trigger)}};
                return false;
            }
        }
        output = std::move(candidate);
        return true;
    }
    error = {path, std::move(detail)};
    return false;
}

bool MapResources::BeginMapFromCatalog(std::string_view mapName, ResourceFileApi files, ResourceError& error)
{
    return BeginCatalogImpl(mapName, files, error, {});
}

bool MapResources::BeginMapFromCatalog(RulesProfile profile, std::string_view mapName,
    ResourceFileApi files, ResourceError& error, std::optional<int> selectedMapId)
{
    return BeginCatalogImpl(mapName, files, error, profile, selectedMapId);
}

bool MapResources::BeginCatalogImpl(std::string_view mapName, ResourceFileApi files,
    ResourceError& error, std::optional<RulesProfile> profile, std::optional<int> selectedMapId)
{
    std::string nextMap(mapName);
    Clear();
    error = {};
    if (profile && !OriginalServiceMode(*profile))
    {
        error.detail.message = "unsupported original scenario rules profile";
        return false;
    }
    if (!MapNameValid(nextMap))
    {
        error.detail.message = "scenario map name must contain 1..63 ASCII letters, digits, underscores or hyphens";
        return false;
    }
    mapName_ = std::move(nextMap);
    rulesProfile_ = profile;
    constexpr const char* path = "resource/maplist.csv";
    if (!files.load || !files.release)
    {
        error = {path, {0, "scenario file load and release callbacks are required"}};
        return false;
    }
    MapCatalog catalog;
    int scenarioType{};
    {
        int length = 0;
        std::unique_ptr<unsigned char, decltype(files.release)> bytes(files.load(path, &length), files.release);
        if (!bytes)
        {
            error = {path, {0, "CSOL map catalog is missing"}};
            return false;
        }
        if (length <= 0 || length > 8 * 1024 * 1024)
        {
            error = {path, {0, "invalid plain map catalog size"}};
            return false;
        }
        ConfigError detail;
        const bool read = ReadMapCatalog(std::string_view(reinterpret_cast<const char*>(bytes.get()),
            static_cast<std::size_t>(length)), catalog, detail);
        if (read) AppendHostEventMaps(catalog); // user-approved event-map identity
        // A numeric selection applies only to the file it names. A value left
        // over from an earlier map falls back to the unique-name lookup.
        const auto* variant = FindSurvivalMapVariant(selectedMapId.value_or(0));
        const auto* selectedRow = read && selectedMapId
            ? catalog.Find(variant ? variant->mapId : *selectedMapId) : nullptr;
        if (variant && mapName_ != variant->bsp) selectedRow = nullptr;
        if (selectedRow && selectedRow->fileName != mapName_) selectedRow = nullptr;
        if (!selectedRow) selectedMapId.reset();
        if (selectedRow) scenarioType = selectedRow->scenarioType;
        else if (!read || !catalog.ResolveScenarioType(mapName_, scenarioType, detail))
        {
            error = {path, std::move(detail)};
            return false;
        }
    }
    // Free the catalog buffer before requesting the map's table files.
    scenarioType_ = scenarioType;
    mapId_ = catalog.UniqueMapId(mapName_);
    if (selectedMapId) mapId_ = *selectedMapId; // validated against this file above
    if (rulesProfile_ == RulesProfile::Classic && mapId_ && *mapId_ >= 74 && *mapId_ <= 76)
        mapId_ = *mapId_ + 16000; // Direct BSP changes use the long ticket.
    if (mapId_)
    {
        int limit{};
        ConfigError detail;
        const auto* variant = FindSurvivalMapVariant(*mapId_);
        if (!catalog.DifficultyLimit(variant ? variant->mapId : *mapId_, limit, detail))
        { error = {path, std::move(detail)}; return false; }
        difficultyLimit_ = limit;
    }
    return Reload(files, error);
}

bool MapResources::BeginMap(std::string_view mapName, ResourceFileApi files, ResourceError& error,
    int scenarioType, std::optional<int> selectedMapId)
{
    return BeginMapImpl(mapName, files, error, scenarioType, selectedMapId, {});
}

bool MapResources::BeginMap(RulesProfile profile, std::string_view mapName,
    ResourceFileApi files, ResourceError& error, int scenarioType, std::optional<int> selectedMapId)
{
    return BeginMapImpl(mapName, files, error, scenarioType, selectedMapId, profile);
}

bool MapResources::BeginMapImpl(std::string_view mapName, ResourceFileApi files, ResourceError& error,
    int scenarioType, std::optional<int> selectedMapId, std::optional<RulesProfile> profile)
{
    // The caller may pass MapName() when restarting the same map.
    std::string nextMap(mapName);
    Clear();
    error = {};
    if (profile && !OriginalServiceMode(*profile))
    {
        error.detail.message = "unsupported original scenario rules profile";
        return false;
    }
    if (!MapNameValid(nextMap))
    {
        error.detail.message = "scenario map name must contain 1..63 ASCII letters, digits, underscores or hyphens";
        return false;
    }
    mapName_ = std::move(nextMap);
    rulesProfile_ = profile;
    if (selectedMapId && *selectedMapId <= 0)
    {
        error.detail.message = "scenario numeric map selection must be positive";
        return false;
    }
    scenarioType_ = scenarioType;
    mapId_ = selectedMapId;
    return Reload(files, error);
}

bool MapResources::Reload(ResourceFileApi files, ResourceError& error)
{
    error = {};
    if (mapName_.empty())
    {
        error.detail.message = "no scenario map session";
        return false;
    }
    if (!scenarioType_)
    {
        error = {"resource/maplist.csv", {0, "scenario subtype is unresolved; begin the catalog session again"}};
        return false;
    }
    if (!files.load || !files.release)
    {
        error.detail.message = "scenario file load and release callbacks are required";
        return false;
    }
    MapTables candidate;
    candidate.mapName = mapName_;
    candidate.scenarioType = *scenarioType_;
    const auto* variant = FindSurvivalMapVariant(mapId_.value_or(0));
    if (variant && mapName_ != variant->bsp)
    {
        error.detail.message = "survival ruleset does not match this BSP";
        return false;
    }
    const bool classic = rulesProfile_ == RulesProfile::Classic;
    const auto* original = classic ? FindClassicMap(mapId_.value_or(0)) : nullptr;
    if (classic && (!original || (!variant && mapName_ != original->stem)))
    {
        error.detail.message = "no classic rules for the selected map ticket";
        return false;
    }
    const std::string tableName = original ? original->stem : variant ? variant->Tables() : mapName_;
    candidate.mapId = variant ? std::optional<int>(variant->mapId) : mapId_;
    candidate.difficultyLimit = classic ? std::optional<int>{1} : difficultyLimit_;
    candidate.rulesProfile = rulesProfile_;
    const auto readRounds = [profile = rulesProfile_](std::span<const std::byte> encoded,
        RoundTable& table, ConfigError& detail)
    {
        // Absence is the separately selected legacy API, never the result of
        // a missing/invalid production rules selection (rejected at Begin).
        if (!profile) return ReadRoundResource(encoded, table, detail);
        const auto mode = OriginalServiceMode(*profile);
        if (!mode) { detail.message = "unsupported original scenario rules profile"; return false; }
        return ReadPositionalRoundResource(encoded, *mode, table, detail);
    };
    const std::string waveName = variant && !classic ? variant->Waves() : tableName;
    const auto readWaves = [&waveName](std::span<const std::byte> encoded,
        WaveTable& table, ConfigError& detail)
    { return ReadWaveResource(encoded, table, detail, waveName); };
    if (!ReadFile(TablePath(classic, "zbs_wave_", waveName), files,
        candidate.waves, readWaves, error) ||
        !ReadFile(TablePath(classic, "zbs_", tableName), files,
        candidate.rounds, readRounds, error) ||
        !ReadFile(TablePath(classic, "ZBS_ZT_", tableName), files,
        candidate.monsterTypes, ReadMonsterTypeResource, error)) return false;
    map_events::PrepareSurvival(candidate, mapId_.value_or(0));
    if (variant && variant->grade &&
        ((!classic && difficultyLimit_ && *difficultyLimit_ < variant->grade) ||
         !SelectChallengeRounds(candidate.rounds, *variant)))
    {
        error = {TablePath(classic, "zbs_", tableName), {0, "challenge grade or source rounds unavailable"}};
        return false;
    }
    if (original && candidate.rounds.rows.size() != original->rounds)
    {
        error.detail.message = "classic round sequence does not match this map";
        return false;
    }
    if (scenarioType_ == 1 || scenarioType_ == 3 || scenarioType_ == 4 || scenarioType_ == 10)
    {
        candidate.triggerRules.emplace();
        if (!ReadFile(TablePath(classic, "ZBS_TRG_", mapName_), files,
            *candidate.triggerRules, ReadTriggerRuleResource, error)) return false;
    }
    if (scenarioType_ == 4)
    {
        // MP1138B5D0/1138B5D7 loads TRG before RRR; 1138D2CF gates RRR
        // on subtype 4. The original file helper 1148E2F0 adds ".cso".
        candidate.chaosRoutes.emplace();
        if (!ReadFile(TablePath(classic, "ZBS_RRR_", mapName_), files,
            *candidate.chaosRoutes, ReadChaosRouteResource, error)) return false;
    }
    auto baseTypes = candidate.monsterTypes;
    tables_ = std::move(candidate);
    baseMonsterTypes_ = std::move(baseTypes);
    appliedDifficulty_.reset();
    return true;
}

bool MapResources::CheckDifficulty(const DifficultyResources& difficulty, ConfigError& error) const
{
    error = {};
    if (!tables_ || (tables_->rulesProfile == RulesProfile::Classic) != difficulty.Classic())
    {
        error.message = "monster difficulty requires loaded map types";
        return false;
    }
    auto candidate = baseMonsterTypes_;
    return ApplyMonsterDifficulty(candidate, difficulty, error);
}

bool MapResources::ApplyDifficulty(const DifficultyResources& difficulty, ConfigError& error)
{
    error = {};
    if (!tables_ || (tables_->rulesProfile == RulesProfile::Classic) != difficulty.Classic() ||
        tables_->monsterTypes.rows.size() != baseMonsterTypes_.rows.size())
    {
        error.message = "monster difficulty requires the original map type records";
        return false;
    }
    if (appliedDifficulty_ == difficulty.SelectedRow()) return true;
    auto candidate = baseMonsterTypes_;
    if (!ApplyMonsterDifficulty(candidate, difficulty, error)) return false;
    // Behaviors and model caches borrow records. Keep every record address
    // stable; only these two fields are scaled by the original loader.
    for (std::size_t i = 0; i < candidate.rows.size(); ++i)
    {
        tables_->monsterTypes.rows[i].health = candidate.rows[i].health;
        tables_->monsterTypes.rows[i].speed = candidate.rows[i].speed;
    }
    appliedDifficulty_ = difficulty.SelectedRow();
    return true;
}

void MapResources::Clear()
{
    tables_.reset();
    mapName_.clear();
    scenarioType_.reset();
    mapId_.reset();
    difficultyLimit_.reset();
    rulesProfile_.reset();
    baseMonsterTypes_ = {};
    appliedDifficulty_.reset();
}
}
