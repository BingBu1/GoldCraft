// SPDX-License-Identifier: GPL-3.0-or-later
// This fixture supplies in-memory tables. Resource parsing and unrelated
// damage-number messages are outside its scope; accidental use must fail.
#include "precompiled.h"
#include "../../native/csol/server/damage_numbers.h"
#include "../../native/csol/server/scenario/core/scenario_zombie_gibs.h"
#include "../../native/csol/scenario/core/upgrade_tables.hpp"
#include <cstdlib>
#include <iostream>
namespace
{
[[noreturn]] void Unrelated(const char* edge)
{ std::cerr << "UNEXPECTED XP TEST EDGE " << edge << '\n'; std::abort(); }
}
// The message adapter also owns blood and gib effects. An upgrade must never fire them.
int g_Language{}, g_sModelIndexBloodSpray{}, g_sModelIndexBloodDrop{};
CGameRules* g_pGameRules{};

TraceResult UTIL_GetGlobalTrace() { Unrelated("global trace"); }
void UTIL_TraceLine(const Vector&, const Vector&, IGNORE_MONSTERS, edict_t*, TraceResult*)
{ Unrelated("blood trace"); }
void UTIL_BloodDecalTrace(TraceResult*, int) { Unrelated("blood decal trace"); }
void UTIL_DecalTraceByIndex(TraceResult*, int) { Unrelated("indexed decal"); }
BOOL UTIL_ShouldShowBlood(int) { Unrelated("blood visibility"); }
void UTIL_BloodDrips(const Vector&, int, int) { Unrelated("blood drips"); }
std::array<const char*, 3> CSOL_ScenarioGibModelNames(const std::array<int, 3>&, int)
{ Unrelated("gib models"); }
void CGib::Spawn(const char*) { Unrelated("gib spawn"); }
void MAKE_STRING_CLASS(const char*, entvars_t*) { Unrelated("entity classname"); }
void CBaseEntity::SUB_Remove() { Unrelated("delayed entity removal"); }
void UTIL_Remove(CBaseEntity*) { Unrelated("entity removal"); }

bool CSOLWriteDamageNumber(int, edict_t*, CSOLDamageNumber)
{ Unrelated("damage-number message"); }
namespace csol::scenario
{
bool ReadCsv(std::string_view, CsvDocument&, ConfigError&)
{ Unrelated("CSV parsing"); }
bool ReadUpgradeLevelResource(std::span<const std::byte>, UpgradeLevels&, ConfigError&)
{ Unrelated("level resource"); }
bool ReadUpgradeClassResource(std::span<const std::byte>, UpgradeClasses&, ConfigError&)
{ Unrelated("class resource"); }
}
