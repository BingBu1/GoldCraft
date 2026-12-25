// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "resources.hpp"
#include "../monsters/monster_types.hpp"
#include "trigger_rules.hpp"
#include "chaos_routes.hpp"
#include "rules_profile.hpp"

#include <optional>

namespace csol::scenario
{
class DifficultyResources;
// Signatures match GoldSrc pfnLoadFileForMe / pfnFreeFile. The reported length
// excludes the engine's extra NUL; release every non-null returned allocation.
struct ResourceFileApi
{
    unsigned char* (*load)(const char* path, int* length){};
    void (*release)(void* bytes){};
};

struct ResourceError
{
    std::string path;
    ConfigError detail;
};

struct MapTables
{
    std::string mapName;
    int scenarioType{};
    WaveTable waves;
    RoundTable rounds;
    MonsterTypeTable monsterTypes;
    // Only manager subtypes 1/3/4/10 load this file in the original engine.
    // Presence means loaded successfully, not that all its commands are supported.
    std::optional<TriggerRuleTable> triggerRules;
    // MP1138D260: subtype 4 only. This is the immutable route catalog;
    // loading it neither chooses a route nor rewrites the original TRG rows.
    std::optional<ChaosRouteTable> chaosRoutes;
    // Host selection identity, distinct from the manager subtype. Missing
    // means the filename was ambiguous or the caller supplied only a subtype.
    std::optional<int> mapId;
    // Captured with the catalog identity, retained across table reloads.
    // Direct subtype-only callers have no catalog authority for a menu.
    std::optional<int> difficultyLimit;
    // Selected by the owning rules, independently of the catalog subtype.
    // The legacy named-column reader has no original rule identity.
    std::optional<RulesProfile> rulesProfile;
};

// Own one map session. BeginMap always drops the old session, even when the
// same map is restarted or the new files fail. Reload preserves the working
// tables on failure. All subtype-required TRG/RRR tables commit together.
// This loads data, without activating gameplay.
class MapResources
{
public:
    // scenarioType is the manager's resolved subtype, not the public game-mode
    // number. Its selection belongs to GameRules; do not infer it from filenames
    // or silently apply a trigger table to every scenario map. selectedMapId
    // is an explicit positive numeric selection; omission leaves it unknown.
    bool BeginMap(std::string_view mapName, ResourceFileApi files, ResourceError& error,
        int scenarioType = 0, std::optional<int> selectedMapId = {});
    // Production CSO path: a valid explicit rule profile selects the original
    // positional table reader. Invalid profiles never fall back to names.
    bool BeginMap(RulesProfile profile, std::string_view mapName, ResourceFileApi files,
        ResourceError& error, int scenarioType, std::optional<int> selectedMapId = {});
    // Resolve the subtype from resource/maplist.csv on each new map session.
    // No archive scan or stale previous-map fallback. Reload keeps that session's
    // resolved subtype and optional numeric ID; explicit numeric selection
    // can use BeginMap above. Reload never re-reads a changed map catalog.
    bool BeginMapFromCatalog(std::string_view mapName, ResourceFileApi files, ResourceError& error);
    bool BeginMapFromCatalog(RulesProfile profile, std::string_view mapName,
        ResourceFileApi files, ResourceError& error, std::optional<int> selectedMapId = {});
    bool Reload(ResourceFileApi files, ResourceError& error);
    // MP1139D35A: only after the BSP zbstrigger map is empty. Host admission
    // rejects missing files/required geometry, preserving output on failure.
    bool LoadMapTriggerVolumes(ResourceFileApi files, TriggerVolumes& output, ResourceError& error) const;
    // Recalculate from immutable source attributes, never from a previous
    // difficulty's scaled values. Call only after old monsters are retired.
    bool ApplyDifficulty(const DifficultyResources& difficulty, ConfigError& error);
    bool CheckDifficulty(const DifficultyResources& difficulty, ConfigError& error) const;
    void Clear();
    std::string_view MapName() const { return mapName_; }
    std::optional<std::uint16_t> AppliedDifficulty() const { return appliedDifficulty_; }
    const MapTables* Tables() const { return tables_ ? &*tables_ : nullptr; }
    // Unlike the combat identity, this includes the selected survival variant.
    std::optional<int> LoadedTicket() const { return tables_ ? mapId_ : std::nullopt; }

private:
    bool BeginMapImpl(std::string_view mapName, ResourceFileApi files, ResourceError& error,
        int scenarioType, std::optional<int> selectedMapId, std::optional<RulesProfile> profile);
    bool BeginCatalogImpl(std::string_view mapName, ResourceFileApi files, ResourceError& error,
        std::optional<RulesProfile> profile, std::optional<int> selectedMapId = {});
    std::string mapName_;
    std::optional<int> scenarioType_;
    std::optional<int> mapId_;
    std::optional<int> difficultyLimit_;
    std::optional<RulesProfile> rulesProfile_;
    std::optional<MapTables> tables_;
    MonsterTypeTable baseMonsterTypes_;
    std::optional<std::uint16_t> appliedDifficulty_;
};
}
