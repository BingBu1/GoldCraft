// SPDX-License-Identifier: GPL-3.0-or-later
#include "precompiled.h"
#include "ammo_registry.h"

#include <algorithm>
#include <array>
#include <deque>
#include <map>
#include <string>

namespace
{
struct PlayerReserve
{
    int serial{};
    int rounds{};
};

struct ExtendedAmmo
{
    std::string name;
    AmmoInfo info{};
    std::array<PlayerReserve, MAX_CLIENTS + 1> players{};
};

struct AmmoNameLess
{
    bool operator()(const char* left, const char* right) const { return Q_stricmp(left, right) < 0; }
};

// The map owns one column per additional type. End insertion preserves the
// AmmoInfo addresses returned through ReGameDLL's API for this map.
std::deque<ExtendedAmmo> extra;
std::map<const char*, int, AmmoNameLess> names;

int* ExtendedSlot(const CBasePlayer& player, int index)
{
    if (index < MAX_AMMO_SLOTS || index >= CSOL_AmmoSlotCount() || !player.pev) return nullptr;
    const auto* edict = ENT(player.pev);
    if (!edict) return nullptr;
    const int slot = ENTINDEX(edict);
    if (slot < 1 || slot > MAX_CLIENTS) return nullptr;
    auto& stock = extra[index - MAX_AMMO_SLOTS].players[slot];
    if (stock.serial != edict->serialnumber) stock = {edict->serialnumber, 0};
    return &stock.rounds;
}
}

int CSOL_AmmoSlotCount()
{
    return MAX_AMMO_SLOTS + static_cast<int>(extra.size());
}

int CSOL_FindExtendedAmmo(const char* name)
{
    const auto it = names.find(name);
    return it == names.end() ? -1 : it->second;
}

void CSOL_RegisterAmmoName(int index, const char* name)
{
    if (index < MAX_AMMO_SLOTS)
    {
        CBasePlayerItem::m_AmmoInfoArray[index] = {name, index};
        return;
    }
    auto& ammo = extra.emplace_back();
    ammo.name = name;
    ammo.info = {ammo.name.c_str(), index};
    names.emplace(ammo.info.pszName, index);
}

AmmoInfo* CSOL_AmmoInfo(int index)
{
    if (index < 0 || index >= CSOL_AmmoSlotCount()) return nullptr;
    return index < MAX_AMMO_SLOTS ? &CBasePlayerItem::m_AmmoInfoArray[index] : &extra[index - MAX_AMMO_SLOTS].info;
}

void CSOL_ClearAmmoRegistry()
{
    names.clear();
    extra.clear();
}

void CSOL_ClearExtendedAmmo(const CBasePlayer& player)
{
    if (extra.empty() || !player.pev) return;
    const int slot = ENTINDEX(player.pev);
    if (slot < 1 || slot > MAX_CLIENTS) return;
    for (auto& ammo : extra) ammo.players[slot] = {};
}

int* CSOL_AmmoSlot(CBasePlayer& player, int index)
{
    if (static_cast<unsigned>(index) < MAX_AMMO_SLOTS) return &player.m_rgAmmo[index];
    return ExtendedSlot(player, index);
}

int CSOL_AmmoCount(const CBasePlayer& player, int index)
{
    if (static_cast<unsigned>(index) < MAX_AMMO_SLOTS) return player.m_rgAmmo[index];
    const int* rounds = ExtendedSlot(player, index);
    return rounds ? *rounds : 0;
}

void CSOL_SetAmmoCount(CBasePlayer& player, int index, int value)
{
    if (int* rounds = CSOL_AmmoSlot(player, index)) *rounds = value;
}

std::vector<int> CSOL_AmmoSnapshot(const CBasePlayer& player)
{
    std::vector<int> counts(CSOL_AmmoSlotCount());
    std::copy_n(player.m_rgAmmo, MAX_AMMO_SLOTS, counts.begin());
    for (int i = MAX_AMMO_SLOTS; i < static_cast<int>(counts.size()); ++i)
        counts[i] = CSOL_AmmoCount(player, i);
    return counts;
}
