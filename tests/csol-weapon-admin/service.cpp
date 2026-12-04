// SPDX-License-Identifier: GPL-3.0-or-later
// Exact production administration bodies. Engine identity, map retirement and
// the already-tested delivery transaction are controlled boundaries here.
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <string>
#include <vector>
#include "../../native/csol/buy_menu.hpp"
#include "../../native/csol/weapons/weapon_slots.hpp"
class IBaseInterface { public: virtual ~IBaseInterface() = default; };
#include "../../native/include/goldcraft/csol_weapon_admin_api.hpp"

namespace
{
int checks{}, failures{}, deliveries{};
bool current = true, scenario = true, ready = true, deliveryReady = true;
bool delivered = true, retireOnGrant{}, replaceTargetOnGrant{};
void Check(bool value, const char* label)
{
    ++checks;
    if (!value) { ++failures; std::cerr << "FAIL " << label << '\n'; }
}
struct CBasePlayer
{
    bool has_disconnected{};
    int userid = 21;
    CBasePlayer* edict() { return this; }
} player;
struct ItemInfo { int iId{}; const char* pszName{}; };
std::array<ItemInfo, csol::WeaponIdLimit> infos;
std::array<int, 33> roles{};
bool zombieMode{};
std::uint32_t adminWeaponGeneration{1};
using CSOLScenarioSdkScopeDummy = int;
struct CSOLScenarioSdkScope
{
    bool Scenario() const { return scenario; }
    bool Current() const { return current; }
};
CBasePlayer* Player(int slot) { return slot == 2 ? &player : nullptr; }
int GETPLAYERUSERID(CBasePlayer* value) { return value->userid; }
const ItemInfo* CSOL_ItemInfo(int id)
{ return csol::ValidWeaponId(id) && infos[id].pszName ? &infos[id] : nullptr; }
const char* WeaponName(int id) { return CSOL_ItemInfo(id) ? infos[id].pszName : nullptr; }
bool CSOL_ExtendedWeapon(int id) { return csol::ExtendedWeaponId(id); }
bool CSOL_WeaponsReady() { return ready; }
bool CSOL_CanDeliverScenarioWeapon(CBasePlayer*, int) { return deliveryReady; }
bool CSOL_DeliverScenarioWeapon(CBasePlayer*, int) { ++deliveries; return delivered; }
bool CSOL_WithInternalWeaponGrant(CBasePlayer& value, bool (*grant)(void*), void* context)
{
    const auto userid = value.userid;
    if (retireOnGrant) current = false;
    if (replaceTargetOnGrant) ++value.userid;
    if (!current || value.userid != userid) return false;
    return grant(context);
}
#define Q_strlen std::strlen
#define Q_memcpy std::memcpy
#include "admin_service.inc"
}

int main()
{
    for (const auto& item : csol::buy::Catalog())
        if (csol::ExtendedWeaponId(item.id)) infos[item.id] = {item.id, item.alias};
    WeaponAdminService service;
    std::uint32_t generation{};
    int count = -1;
    Check(service.Catalog(generation, count) && generation && count > 10, "real catalog exposes integrated extended weapons");
    Check(service.UserId(2) == 21 && service.UserId(0) == 0 && service.UserId(33) == 0, "target userid uses exact live slot");
    player.has_disconnected = true;
    Check(service.UserId(2) == 0, "disconnected target has no live identity");
    player.has_disconnected = false;
    std::vector<int> seen;
    for (int i = 0; i < count; ++i)
    {
        csol::AdminWeaponInfo info;
        Check(service.Read(generation, i, info), "every catalog row is readable");
        const auto* item = csol::buy::Find(info.id);
        Check(item && item->source != csol::buy::WeaponSource::CounterStrike && csol::buy::IsWeapon(*item),
            "stock CS weapons, equipment and ammo are excluded by provenance");
        Check(item && std::string(info.title) == item->name, "menu label reuses the actual catalog title");
        Check(std::find(seen.begin(), seen.end(), info.id) == seen.end(), "catalog weapon ids are unique");
        seen.push_back(info.id);
    }
    csol::AdminWeaponInfo unchanged{123, 456, "unchanged"};
    Check(!service.Read(generation, -1, unchanged) && !service.Read(generation, count, unchanged) && unchanged.id == 123,
        "invalid ordinal leaves caller output untouched");
    const auto weapon = seen.front();
    for (const auto& item : csol::buy::Catalog())
        if (item.source == csol::buy::WeaponSource::CounterStrike || !csol::buy::IsWeapon(item))
            Check(!service.Give(generation, 2, 21, item.id), "forged stock/equipment/ammo id cannot bypass menu exclusion");
    Check(deliveries == 0, "rejected ids never reach inventory delivery");
    Check(!service.Give(generation, 2, 22, weapon) && !service.Give(generation, 3, 21, weapon), "stale target userid and reused slot are rejected");
    deliveryReady = false;
    Check(!service.Give(generation, 2, 21, weapon) && deliveries == 0, "weapon readiness remains authoritative");
    deliveryReady = true;
    delivered = false;
    Check(!service.Give(generation, 2, 21, weapon) && deliveries == 1, "delivery failure is preserved");
    delivered = true;
    Check(service.Give(generation, 2, 21, weapon) && deliveries == 2, "successful administrator request enters the normal grant transaction once");
    retireOnGrant = true;
    Check(!service.Give(generation, 2, 21, weapon) && deliveries == 2, "map retired at grant boundary does not deliver");
    retireOnGrant = false; current = true; replaceTargetOnGrant = true;
    Check(!service.Give(generation, 2, 21, weapon) && deliveries == 2, "recipient replaced at grant boundary does not deliver");
    replaceTargetOnGrant = false; player.userid = 21;
    const auto previous = generation;
    CSOL_ResetWeaponService();
    Check(!service.Read(previous, 0, unchanged) && !service.Give(previous, 2, 21, weapon), "registry reset invalidates old menu read and submission");
    Check(service.Catalog(generation, count) && generation != previous, "next map rebuilds its fixed catalog cache");
    ready = false;
    Check(!service.Catalog(generation, count), "unprepared weapon registry is unavailable");
    ready = true; scenario = false;
    Check(!service.Catalog(generation, count) && !service.Give(generation, 2, 21, weapon), "ordinary server is unaffected");
    scenario = true; current = false;
    Check(!service.Catalog(generation, count) && !service.Read(generation, 0, unchanged), "retired map cannot enumerate stale catalog");
    std::cout << "weapon-admin service " << checks << " checks " << failures << " failures\n";
    return failures ? 1 : 0;
}
