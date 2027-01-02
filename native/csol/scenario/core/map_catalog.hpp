// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "config.hpp"
#include <optional>

namespace csol::scenario
{
struct MapCatalogRow
{
    std::size_t recordIndex{};
    int id{};
    std::string nameToken;
    std::string fileName;
    int scenarioType{};
};

struct MapCatalog
{
    CsvDocument source;
    std::vector<MapCatalogRow> rows;
    // Original numeric-ID selection stops at the first matching data row.
    std::map<int, std::size_t> byId;
    const MapCatalogRow* Find(int id) const;
    // The host knows gpGlobals->mapname, not CSO's selected numeric map ID.
    // Accept only when every reachable row for that filename agrees on SubType.
    // This is a host adaptation, not CSO's numeric-ID selection algorithm.
    bool ResolveScenarioType(std::string_view fileName, int& output, ConfigError& error) const;
    // A shared filename can resolve a subtype without identifying one numeric
    // selection. Do not invent an ID in that case; combat needs an explicit
    // selection before evaluating map-specific death rules.
    std::optional<int> UniqueMapId(std::string_view fileName) const;
    // GameUI's first numeric-ID row, column102; absent field defaults to6,
    // nonpositive service results select the client's seven grade entries.
    // Reject malformed/out-of-range host data instead of indexing past them.
    bool DifficultyLimit(int mapId, int& output, ConfigError& error) const;
};

// Plain resource/maplist.csv, preserving CP949 bytes and the original header.
// Fixed columns 0/1/2/58 match the original CSV consumers. Strict schema and
// malformed-number rejection are local validation, not original CSV behavior.
bool ReadMapCatalog(std::string_view bytes, MapCatalog& output, ConfigError& error);

// USER DEVIATION (2026-11-08): the shipped maplist has no row for the
// Nightmare event variants, whose BSP/tables exist in common/maps. The user
// approved registering them with zs_nightmare's SubType. Each host row reuses
// the template's original CSV record (so column reads such as the column102
// difficulty limit are zs_nightmare's) under a host-only map ID above every
// original ID. Rows are added only when the template resolves to exactly one
// ID and the variant filename is absent; nothing in the original file changes.
struct HostEventMap { int id; const char* fileName; const char* nameToken; const char* templateFile; };
inline constexpr int TrapgateTicket = 60209;
inline constexpr HostEventMap HostEventMaps[]{
    {60101, "zs_nightmare_event", "#cso_nightmare_kr", "zs_nightmare"},
    {60102, "zs_nightmare_lightzombie", "#CSO_nightmare_lightzombie", "zs_nightmare"},
    // The supplied Trapgate map needs a survival template for modern grades.
    {TrapgateTicket, "zs_trapgate", "#CSO_zs_trapgate", "zs_trap"},
};
void AppendHostEventMaps(MapCatalog& catalog);
}
