// SPDX-License-Identifier: GPL-3.0-or-later
#include "precompiled.h"
#include "ammo_enchant_weapon.h"
#include "ammo_enchant.h"
#include "ammo_enchant_effects.h"
#include "scenario/core/game_rules_gate.h"
#include <array>
#include "weapons/weapon_slots.h"
#include "../weapons/balrog11.hpp"
#include "../weapons/balrog7_state.hpp"
#include "../weapons/balrog_guns.hpp"
#include "../weapons/cannon.hpp"
#include "../weapons/chainsaw.hpp"
#include "../weapons/k3.hpp"
#include "../weapons/mountgun.hpp"
#include "../weapons/m249ex.hpp"
#include "../weapons/machineguns.hpp"
#include "../weapons/scenario_arms.hpp"
#include "../weapons/sfsniper.hpp"
#include "../weapons/skull3.hpp"
#include "../weapons/skull5.hpp"
#include "../weapons/weapon_slots.hpp"
#include "../../guest/cof/arsenal.hpp"
#include "../../guest/cof/catalog.hpp"

namespace csol::scenario::enchant
{
namespace
{
enum Category { Sniper, Pistol, Rifle, Smg, Mg, Shotgun };

constexpr int Guest(guest::cof::Firearm weapon)
{
    return guest::cof::Firearms[static_cast<unsigned>(weapon)].hostId;
}

constexpr int PrimaryCategory(int id)
{
    using guest::cof::Firearm;
    switch (id)
    {
    case WEAPON_SCOUT: case WEAPON_AWP: case WEAPON_G3SG1: case WEAPON_SG550:
    case scenario_arms::Svd: case skull5::Id: case sfsniper::Id:
    case Guest(Firearm::G43): case guest::cof::arsenal::Rifle:
        return Sniper;
    case WEAPON_TMP: case WEAPON_MP5N: case WEAPON_P90: case WEAPON_MAC10: case WEAPON_UMP45:
    case scenario_arms::DualMP7: case scenario_arms::WaterGun: case skull3::Id: case skull3::DualId:
    case balrog::gun3::Id: case balrog::gun3::BId:
    case Guest(Firearm::TMP): case Guest(Firearm::MP5):
        return Smg;
    case WEAPON_M3: case WEAPON_XM1014: case balrog11::Id: case cannon::Id:
    case Guest(Firearm::Shotgun):
        return Shotgun;
    case WEAPON_M249: case k3::Id: case m249ex::Id: case mountgun::Id:
    case balrog::gun7::Id: case balrog::gun7::BId: case BeamgunId: case BeamgunLEId:
        return Mg;
    default:
        return machineguns::Find(id) ? Mg : Rifle;
    }
}
}

WeaponClass ClassifyScenarioEnchantWeapon(const CBasePlayerWeapon& weapon)
{
    const int id = weapon.m_iId;
    if (!ValidWeaponId(id) || id == chainsaw::Id || id == ThrowingKnifeId) return {};
    const auto* info = CSOL_ItemInfo(id);
    if (!info || !info->pszName || info->iId != id) return {};
    // ItemInfo uses zero-based HUD slots. SKULL-3's paired forms both
    // register in primary, irrespective of the displayed position.
    switch (info->iSlot)
    {
    case PRIMARY_WEAPON_SLOT - 1: return {1, PrimaryCategory(id)};
    case PISTOL_SLOT - 1: return {2, Pistol};
    default: return {};
    }
}
}

bool CSOL_FreeReload(const CBasePlayerWeapon& weapon)
{
    using namespace csol::scenario::enchant;
    return Enabled() && weapon.m_pPlayer && fx::FreeReload(*weapon.m_pPlayer, weapon);
}

int CSOL_ReloadAvailable(const CBasePlayerWeapon& weapon, int reserve)
{
    if (!CSOL_FreeReload(weapon)) return reserve;
    const int capacity = weapon.iMaxClip();
    return capacity > reserve ? capacity : reserve;
}

bool CSOL_HasReloadRoom(int clip, int capacity)
{
    // The scenario skill may expand the clip during a reload. The legacy
    // non-scenario host only tests equality and has no such skill.
    return clip < capacity || (clip > capacity && !csol::scenario::enchant::Enabled() && !CSOL_UsesScenarioRules());
}

namespace
{
// m_fInSpecialReload and m_flNextReload are predicted by the client. Neither
// tells us whether the pump was preceded by an actual shell transfer.
struct ShellReload
{
    EHANDLE owner, gun;
    int spawn{};
    bool inserted{};

    bool Current(const CBasePlayerWeapon& weapon) const
    {
        const auto* player = weapon.m_pPlayer;
        return player && owner.Get<CBasePlayer>() == player && gun.Get<CBasePlayerWeapon>() == &weapon &&
            player->m_pActiveItem == &weapon && player->m_iNumSpawns == spawn;
    }
};
std::array<ShellReload, MAX_CLIENTS + 1> shellReloads;

bool LoadsShells(const CBasePlayerWeapon& weapon)
{
    return weapon.m_iId == WEAPON_M3 || weapon.m_iId == WEAPON_XM1014 || weapon.m_iId == csol::balrog11::Id;
}
ShellReload* ReloadSlot(const CBasePlayerWeapon& weapon)
{
    auto* player = weapon.m_pPlayer;
    if (!player || !player->pev) return nullptr;
    const int slot = player->entindex();
    return slot > 0 && slot <= MAX_CLIENTS ? &shellReloads[slot] : nullptr;
}
}

void CSOL_ResetEnchantShellReloads()
{
    shellReloads = {};
}

void CSOL_EnchantShellInserted(const CBasePlayerWeapon& weapon)
{
    if (auto* state = ReloadSlot(weapon); state && state->Current(weapon))
        state->inserted = true;
}

void CSOL_EnchantReloadStart(const CBasePlayerWeapon& weapon)
{
    using namespace csol::scenario::enchant;
    if (LoadsShells(weapon))
    {
        auto* state = ReloadSlot(weapon);
        if (!state) return;
        *state = {};
        if (!Enabled() || weapon.m_pPlayer->m_pActiveItem != &weapon) return;
        *state = {EHANDLE(weapon.m_pPlayer), EHANDLE(&weapon), weapon.m_pPlayer->m_iNumSpawns};
    }
    if (Enabled() && weapon.m_pPlayer) fx::ReloadStarted(*weapon.m_pPlayer, weapon);
}

void CSOL_EnchantReloadEnd(CBasePlayerWeapon& weapon)
{
    using namespace csol::scenario::enchant;
    if (LoadsShells(weapon))
    {
        auto* state = ReloadSlot(weapon);
        if (!state || !state->Current(weapon)) return;
        const bool inserted = state->inserted;
        *state = {}; // Consume before the effect callback can re-enter.
        if (!inserted) return;
    }
    if (Enabled() && weapon.m_pPlayer) fx::Reloaded(*weapon.m_pPlayer, weapon);
}
