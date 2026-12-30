// SPDX-License-Identifier: GPL-3.0-or-later
#include "precompiled.h"
#include "wpn_soulreaperex.h"
#include "ammo_registry.h"
#include "weapons.h"
#include "wpn_chainsaw.h"
#include "wpn_sfsniper.h"
#include "wpn_janus1.h"
#include "../../weapons/janus1.hpp"
#include "../../weapons/sfsniper.hpp"
#include "../../weapons/chainsaw.hpp"
#include "weapon_slots.h"
#include "../../weapons/weapon_slots.hpp"
#include "wpn_beamgun.h"
#include "wpn_cannon.h"
#include "wpn_k3.h"
#include "wpn_scenario_arms.h"
#include "wpn_melee.h"
#include "wpn_m249ex.h"
#include "wpn_machineguns.h"
#include "wpn_skull1.h"
#include "wpn_skull2.h"
#include "wpn_skull3.h"
#include "wpn_skull5.h"
#include "wpn_balrog11.h"
#include "wpn_balrog3.h"
#include "wpn_balrog5.h"
#include "wpn_balrog7.h"
#include "wpn_balrog1.h"
#include "wpn_balrog9.h"
#include "../../weapons/balrog1_state.hpp"
#include "../../weapons/balrog5_state.hpp"
#include "../../weapons/balrog7_state.hpp"
#include "../../weapons/m249ex.hpp"
#include "../../weapons/machineguns.hpp"
#include "../../weapons/skull1.hpp"
#include "../../weapons/skull2.hpp"
#include "../../weapons/skull3.hpp"
#include "../../weapons/skull5.hpp"
#include "../../weapons/balrog11.hpp"
#include "../../weapons/balrog_guns.hpp"
#include "melee_purchase.h"
#include "primary_purchase.h"
#include "guest_cof_host.hpp"
#include "guest_cof_arsenal.hpp"
#include "../../../guest/cof/arsenal.hpp"
#include "../../../guest/cof/catalog.hpp"
#include "../../weapons/melee_identity.hpp"
#include "../../weapons/melee_resources.hpp"
#include "weapon_service.h"
#include "../buy_menu.h"
#include "../../buy_menu.hpp"
#include "../characters.h"
#include "../scenario/core/game_rules_gate.h"
#include "../scenario/core/scenario_player_runtime.h"
#include "interface.h"
#include "../../../include/goldcraft/csol_weapon_api.hpp"
#include "../../../include/goldcraft/csol_weapon_admin_api.hpp"
#include <array>
#include <vector>

namespace {
struct Role { int userid{}, value{}; };
std::array<Role, 33> roles{};
std::uint32_t adminWeaponGeneration{1};
bool zombieMode{};
bool ShopHuman(CBasePlayer* player)
{
    return CSOL_ZombieHuman(player) || (player && player->m_iTeam==CT && CSOL_ScenarioCanBuy());
}
// Touch/Deploy hooks may synchronously request another purchase. In particular,
// the original cannon is temporarily outside the inventory during replacement.
class WeaponPurchaseGuard {
public:
    explicit WeaponPurchaseGuard(int index)
    {
        if(index>0 && index<int(busy.size())) {
            flag=&busy[index];
            if(!*flag) { *flag=true;entered=true; }
        }
    }
    ~WeaponPurchaseGuard() { if(entered)*flag=false; }
    bool Allowed() const { return !flag || entered; }
private:
    inline static std::array<bool,33> busy{};
    bool* flag{};
    bool entered{};
};
CBasePlayer* Player(int index)
{
    if (index < 1 || index > gpGlobals->maxClients || index >= int(roles.size())) return nullptr;
    auto* player = static_cast<CBasePlayer*>(UTIL_PlayerByIndex(index));
    return player && !player->IsDormant() ? player : nullptr;
}
const char* WeaponName(int id)
{
    if(const auto* extra=guest::cof::arsenal::Find(id))return extra->classname;
    if(const auto* guest=::guest::cof::FindFirearm(id))return guest->classname.data();
    if(const auto* gun=csol::scenario_arms::Find(id))return gun->classname;
    if(const auto* gun=csol::machineguns::Find(id))return gun->classname;
    if(const auto* id9=csol::balrog::knife9::Find(id))return id9->classname.data();
    if(const auto* id1=csol::balrog::gun1::Find(id))return id1->classname.data();
    switch (id) {
    case WEAPON_KNIFE: return "weapon_knife";
    case CSOL_WEAPON_TKNIFEEX2: return "weapon_tknifeex2";
    case CSOL_WEAPON_BEAMGUN: return "weapon_beamgun";
    case csol::soul::Id: return csol::soul::Classname;
    case CSOL_WEAPON_BEAMGUNLE: return "weapon_beamgunle";
    case CSOL_WEAPON_CANNON: return "weapon_cannon";
    case CSOL_WEAPON_K3: return "weapon_k3";
    case csol::chainsaw::Id: return csol::chainsaw::Classname;
    case csol::sfsniper::Id: return csol::sfsniper::Classname;
    case csol::janus1::Id: return csol::janus1::Classname;
    case csol::m249ex::Id: return csol::m249ex::Classname;
    case csol::skull1::Id: return csol::skull1::Classname;
    case csol::skull2::Id: return csol::skull2::Classname;
    case csol::skull3::Id: return csol::skull3::Classname;
    case csol::skull5::Id: return csol::skull5::Classname;
    case csol::balrog11::Id: return csol::balrog11::Classname;
    case csol::balrog::gun3::Id: return csol::balrog::gun3::Classname;
    case csol::balrog::gun3::BId: return csol::balrog::gun3::BClassname;
    case csol::balrog::gun5::Id: case csol::balrog::gun5::BId: return csol::balrog::gun5::Find(id)->classname.data();
    case csol::balrog::gun7::Id: case csol::balrog::gun7::BId: return csol::balrog::gun7::Find(id)->classname.data();
    case csol::melee::DragonSwordId: return csol::melee::DragonSwordResources.classname;
    case csol::melee::SkullAxeId: return csol::melee::SkullAxeResources.classname;
    default: return nullptr;
    }
}
// A rejected replacement must not consume the cannon already owned by the
// buyer. Keep entity identities across plugin callbacks; never copy entvars or
// manufacture a replacement, which would lose the original ammunition/timers.
class CannonPurchaseBackup {
public:
    explicit CannonPurchaseBackup(CBasePlayer* player)
    {
        auto* item=player->GetItemById(static_cast<WeaponIdType>(CSOL_WEAPON_CANNON));
        if(!item || !item->IsWeapon() || !CSOL_ClipAmmo(static_cast<CBasePlayerWeapon*>(item)))return;
        auto* weapon=static_cast<CBasePlayerWeapon*>(item);
        buyer=player;
        original=weapon;active=player->m_pActiveItem;last=player->m_pLastItem;
        index=player->entindex();userid=GETPLAYERUSERID(player->edict());
        hiddenWeapons=player->m_iHideHUD & HIDEHUD_WEAPONS;
        // DropPlayerItem can deploy another gun even when the cannon was not
        // active. Preserve those timers as well as the cannon's own cooldown.
        for(int slot=0;slot<MAX_ITEM_TYPES;++slot)
            for(auto* held=player->m_rgpPlayerItems[slot];held;held=held->m_pNext)
                if(held->IsWeapon())timers.emplace_back(static_cast<CBasePlayerWeapon*>(held));
        clip=weapon->m_iClip;nextAttack=player->m_flNextAttack;
    }
    int Replace()
    {
        auto* player=Buyer();
        if(!player || !Live(original))return 0;
        edict_t* spawned=CREATE_NAMED_ENTITY(ALLOC_STRING("weapon_cannon"));
        if(FNullEnt(spawned))return 0;
        EHANDLE fresh{};fresh.Set(spawned);
        spawned->v.origin=player->pev->origin;
        spawned->v.spawnflags|=SF_NORESPAWN;
        DispatchSpawn(spawned);
        player=Buyer();
        auto* entity=Live(fresh);
        if(!player || !entity) { Discard(fresh);return 0; }

        EHANDLE dropped{};dropped=player->DropPlayerItem("weapon_cannon");
        player=Buyer();entity=Live(fresh);
        if(player && entity && !CSOL_HasWeapon(player,CSOL_WEAPON_CANNON))
            DispatchTouch(entity->edict(),player->edict());
        player=Buyer();entity=Live(fresh);
        if(!Acquired(player,entity))return Reject(fresh,dropped);
        std::vector<EHANDLE> otherPrimary;
        for(auto* held=player->m_rgpPlayerItems[PRIMARY_WEAPON_SLOT];held;held=held->m_pNext)
            if(held!=entity) { EHANDLE handle{};handle=held;otherPrimary.push_back(handle); }
        for(auto& handle:otherPrimary) {
            auto* held=Live(handle);
            if(held && Contains(player,held))player->DropPlayerItem(STRING(held->pev->classname));
            player=Buyer();entity=Live(fresh);
            if(!Acquired(player,entity))return Reject(fresh,dropped);
        }
        player->SelectItem("weapon_cannon");
        player=Buyer();entity=Live(fresh);
        if(!Acquired(player,entity))return Reject(fresh,dropped);
        CSOL_UpdateWeaponInventory(player);
        return 1;
    }
private:
    struct WeaponTimers {
        EHANDLE item{};
        float primary,secondary,idle,lastFire,previousAttack,decreaseShots,accuracy,nextReload;
        int shots,inReload,specialReload;
        bool delay;
        explicit WeaponTimers(CBasePlayerWeapon* weapon):
            primary(weapon->m_flNextPrimaryAttack),secondary(weapon->m_flNextSecondaryAttack),
            idle(weapon->m_flTimeWeaponIdle),lastFire(weapon->m_flLastFireTime),
            previousAttack(weapon->m_flPrevPrimaryAttack),decreaseShots(weapon->m_flDecreaseShotsFired),
            accuracy(weapon->m_flAccuracy),nextReload(weapon->m_flNextReload),shots(weapon->m_iShotsFired),
            inReload(weapon->m_fInReload),specialReload(weapon->m_fInSpecialReload),delay(weapon->m_bDelayFire)
        { item=weapon; }
        void Restore(CBasePlayer* player)
        {
            auto* entity=Live(item);
            if(!entity || !Contains(player,entity) || !static_cast<CBasePlayerItem*>(entity)->IsWeapon() ||
                entity->pev->owner!=player->edict())return;
            auto* weapon=static_cast<CBasePlayerWeapon*>(entity);
            weapon->m_flNextPrimaryAttack=primary;weapon->m_flNextSecondaryAttack=secondary;
            weapon->m_flTimeWeaponIdle=idle;weapon->m_flLastFireTime=lastFire;
            weapon->m_flPrevPrimaryAttack=previousAttack;weapon->m_flDecreaseShotsFired=decreaseShots;
            weapon->m_flAccuracy=accuracy;weapon->m_iShotsFired=shots;weapon->m_bDelayFire=delay;
            weapon->m_flNextReload=nextReload;weapon->m_fInReload=inReload;weapon->m_fInSpecialReload=specialReload;
        }
    };
    static CBaseEntity* Live(EHANDLE& handle)
    {
        auto* edict=handle.Get();
        if(!edict || edict->free || (edict->v.flags & FL_KILLME))return nullptr;
        return static_cast<CBaseEntity*>(handle);
    }
    CBasePlayer* Buyer()
    {
        auto* entity=Live(buyer);
        auto* player=Player(index);
        return player && entity==player && GETPLAYERUSERID(player->edict())==userid &&
            player->IsAlive() && ShopHuman(player) ? player : nullptr;
    }
    static bool Contains(CBasePlayer* player,CBaseEntity* entity)
    {
        for(int slot=0;slot<MAX_ITEM_TYPES;++slot)
            for(auto* item=player->m_rgpPlayerItems[slot];item;item=item->m_pNext)
                if(item==entity)return true;
        return false;
    }
    static bool InInventory(CBaseEntity* entity)
    {
        for(int i=1;i<=gpGlobals->maxClients;++i)
            if(auto* player=static_cast<CBasePlayer*>(UTIL_PlayerByIndex(i));player && Contains(player,entity))return true;
        return false;
    }
    static bool Acquired(CBasePlayer* player,CBaseEntity* entity)
    {
        return player && entity && Contains(player,entity) && static_cast<CBasePlayerItem*>(entity)->IsWeapon() &&
            CSOL_ClipAmmo(static_cast<CBasePlayerWeapon*>(entity)) &&
            player->GetItemById(static_cast<WeaponIdType>(CSOL_WEAPON_CANNON))==entity &&
            static_cast<CBasePlayerWeapon*>(entity)->m_pPlayer==player && entity->pev->owner==player->edict();
    }
    int Reject(EHANDLE& fresh,EHANDLE& dropped)
    {
        Discard(fresh);
        if(!Restore(dropped))
            SERVER_PRINT("CSOL: cannon purchase rejected; original weapon could not be fully restored\n");
        return 0;
    }
    void Discard(EHANDLE& fresh)
    {
        // AddPlayerItem hooks can reject after inserting the item, before
        // DefaultTouch attaches it. Unlink first, even for a pending removal.
        auto* edict=fresh.Get();
        auto* entity=edict && !edict->free ? static_cast<CBaseEntity*>(fresh) : nullptr;
        if(!entity || !FClassnameIs(entity->pev,"weapon_cannon"))return;
        auto* player=Buyer();
        if(player && Contains(player,entity)) {
            player->RemovePlayerItem(static_cast<CBasePlayerItem*>(entity));
            entity=Live(fresh);
        }
        if(!entity || InInventory(entity))return;
        // A hook may transfer the new gun to another player or a weaponbox.
        // Only remove the unowned item created by this purchase.
        if(entity->pev->owner && entity->pev->owner!=buyer.Get())return;
        UTIL_Remove(entity);
    }
    bool Restore(EHANDLE& dropped)
    {
        auto* player=Buyer();
        auto* entity=Live(original);
        if(!player || !entity || !FClassnameIs(entity->pev,"weapon_cannon"))return false;
        auto* weapon=static_cast<CBasePlayerWeapon*>(entity);
        const int slot=weapon->iItemSlot();
        if(!CSOL_ClipAmmo(weapon) || slot!=PRIMARY_WEAPON_SLOT)return false;
        if(!Contains(player,weapon)) {
            auto* container=Live(dropped);
            if(!container || !FClassnameIs(container->pev,"weaponbox") || InInventory(weapon) ||
                player->GetItemById(static_cast<WeaponIdType>(CSOL_WEAPON_CANNON)))return false;
            auto* box=static_cast<CWeaponBox*>(container);
            if(weapon->pev->owner!=box->edict() || box->m_rgpPlayerItems[slot]!=weapon || weapon->m_pNext)return false;
            // AddPlayerItem rewrites m_pNext and can call other plugins. The
            // box must not share that chain with the player's inventory.
            box->m_rgpPlayerItems[slot]=nullptr;
            player->AddPlayerItem(weapon);
            player=Buyer();entity=Live(original);container=Live(dropped);
            if(!entity)return false;
            weapon=static_cast<CBasePlayerWeapon*>(entity);
            if(!player || !Contains(player,weapon)) {
                // A refused AddToPlayer can still set m_pPlayer. Restore only
                // the unchanged, detached item, never a transferred entity.
                if(container && FClassnameIs(container->pev,"weaponbox") && !InInventory(weapon) &&
                    weapon->pev->owner==container->edict() && !weapon->m_pNext &&
                    !static_cast<CWeaponBox*>(container)->m_rgpPlayerItems[slot]) {
                    weapon->m_pPlayer=nullptr;
                    static_cast<CWeaponBox*>(container)->m_rgpPlayerItems[slot]=weapon;
                }
                return false;
            }
            if(weapon->m_pPlayer!=player ||
                (weapon->pev->owner!=dropped.Get() && weapon->pev->owner!=player->edict()))return false;
            weapon->AttachToPlayer(player);
            player=Buyer();entity=Live(original);container=Live(dropped);
            if(!player || !entity || !Contains(player,entity) || entity->pev->owner!=player->edict())return false;
            if(container && FClassnameIs(container->pev,"weaponbox") && static_cast<CWeaponBox*>(container)->IsEmpty())
                UTIL_Remove(container);
        }
        // Drop can fail after GetNextBestWeapon already changed the active
        // item. This path also restores that case without requiring a box.
        auto* previous=Live(active);
        if(previous && Contains(player,previous) && static_cast<CBasePlayerItem*>(previous)->IsWeapon() && previous->pev->owner==player->edict() &&
            player->m_pActiveItem!=previous)
            player->SwitchWeapon(static_cast<CBasePlayerItem*>(previous));
        player=Buyer();entity=Live(original);
        if(!player || !entity || !Contains(player,entity) || entity->pev->owner!=player->edict())return false;
        weapon=static_cast<CBasePlayerWeapon*>(entity);
        auto* previousLast=Live(last);
        if(!previousLast || (Contains(player,previousLast) && previousLast->pev->owner==player->edict()))
            player->m_pLastItem=static_cast<CBasePlayerItem*>(previousLast);
        weapon->m_iClip=clip;player->m_flNextAttack=nextAttack;
        for(auto& saved:timers)saved.Restore(player);
        player->m_iHideHUD=(player->m_iHideHUD & ~HIDEHUD_WEAPONS) | hiddenWeapons;
        CSOL_UpdateWeaponInventory(player);
        return !Live(active) || player->m_pActiveItem==Live(active);
    }
    EHANDLE buyer{},original{},active{},last{};
    std::vector<WeaponTimers> timers;
    int index{},userid{},clip{},hiddenWeapons{};
    float nextAttack{};
};
// The purchase has its own new entity, just like the original item grant.
// SDK/player handles are rechecked after Spawn, Touch, Drop and Deploy hooks.
int DeliverScenarioK3(CBasePlayer& buyer)
{
    CSOLScenarioSdkScope sdk;
    if (!sdk.Scenario() || !sdk.Current()) return 0;
    const auto players=CSOL_ScenarioPlayerAuthority(sdk.EntityAccess().get());
    const EHANDLE playerHandle(&buyer);
    const auto state=players ? players->Find(playerHandle) : nullptr;
    if (!state) return 0;
    const auto generation=state->generation;
    const int spawns=buyer.m_iNumSpawns;
    const auto current=[&]() {
        return sdk.Current() && players->Active() && players->Find(playerHandle)==state &&
            state->generation==generation && playerHandle.Get<CBaseEntity>()==&buyer &&
            !buyer.has_disconnected && buyer.m_iNumSpawns==spawns && buyer.IsAlive() &&
            buyer.m_iTeam==CT && !(buyer.pev->flags & (FL_KILLME|FL_DORMANT)) && CSOL_ScenarioCanBuy();
    };
    if (!current()) return 0;
    EHANDLE original(buyer.GetItemById(static_cast<WeaponIdType>(CSOL_WEAPON_K3)));
    EHANDLE fresh,box;
    const auto live=[&](EHANDLE& handle)->CBaseEntity* {
        if (!sdk.Current()) return nullptr;
        auto* entity=handle.Get<CBaseEntity>();
        return entity && !(entity->pev->flags & FL_KILLME) ? entity : nullptr;
    };
    const auto acquired=[&]() {
        if (!current()) return false;
        auto* weapon=dynamic_cast<CBasePlayerWeapon*>(live(fresh));
        return weapon && CSOL_K3EmptyMonsterKillCallbacks(*weapon) && weapon->m_pPlayer==&buyer &&
            weapon->pev->owner==playerHandle.Get() &&
            buyer.GetItemById(static_cast<WeaponIdType>(CSOL_WEAPON_K3))==weapon;
    };
    const auto rejected=[&]() {
        // Never remove an item transferred by a hook, nor revisit old-map entities.
        auto* entity=live(fresh);
        if (entity && current()) {
            // A rejected AddPlayerItem hook may already have inserted the gun
            // before DefaultTouch sets owner. Unlink it before removal/refund.
            bool held=false;
            for (int slot=0;slot<MAX_ITEM_TYPES;++slot)
                for (auto* item=buyer.m_rgpPlayerItems[slot];item;item=item->m_pNext)
                    held|=item==entity;
            if (held) buyer.RemovePlayerItem(static_cast<CBasePlayerItem*>(entity));
            if (!current()) return 0;
            entity=live(fresh);
        }
        if (entity) {
            auto* weapon=dynamic_cast<CBasePlayerWeapon*>(entity);
            if (weapon && (!weapon->m_pPlayer || weapon->m_pPlayer==&buyer) &&
                (!entity->pev->owner || entity->pev->owner==playerHandle.Get())) {
                // RemovePlayerItem itself is hookable. Never delete an entity
                // that a plugin left linked in any player's inventory.
                bool linked=false;
                for (int i=1;i<=gpGlobals->maxClients;++i)
                    if (auto* player=Player(i))
                        for (int slot=0;slot<MAX_ITEM_TYPES;++slot)
                            for (auto* item=player->m_rgpPlayerItems[slot];item;item=item->m_pNext)
                                linked|=item==entity;
                if (!linked) UTIL_Remove(entity);
            }
        }
        if (!current()) return 0;
        entity=live(original);
        auto* container=live(box);
        if (entity && container && entity->pev->owner==container->edict() &&
            FClassnameIs(container->pev,"weaponbox") &&
            !buyer.GetItemById(static_cast<WeaponIdType>(CSOL_WEAPON_K3)))
            DispatchTouch(container->edict(),playerHandle.Get());
        return 0;
    };
    const auto name=ALLOC_STRING("weapon_k3");
    if (!current()) return 0;
    auto* created=CREATE_NAMED_ENTITY(name);
    if (!current()) return 0;
    if (FNullEnt(created)) return 0;
    fresh=EHANDLE(created);
    created->v.origin=buyer.pev->origin;
    created->v.spawnflags|=SF_NORESPAWN;
    const int spawned=DispatchSpawn(created);
    if (!current()) return rejected();
    auto* weapon=dynamic_cast<CBasePlayerWeapon*>(live(fresh));
    if (spawned<0 || !weapon || !CSOL_ScenarioSetK3Identity(*weapon)) return rejected();
    if (live(original)) {
        box=buyer.DropPlayerItem("weapon_k3");
        if (!current() || !live(fresh) || buyer.GetItemById(static_cast<WeaponIdType>(CSOL_WEAPON_K3)))
            return rejected();
    }
    DispatchTouch(fresh.Get(),playerHandle.Get());
    if (!acquired()) return rejected();
    std::vector<EHANDLE> others;
    for(auto* item=buyer.m_rgpPlayerItems[PRIMARY_WEAPON_SLOT];item;item=item->m_pNext)
        if(item!=fresh.Get<CBaseEntity>())others.emplace_back(item);
    for(auto& handle:others) {
        auto* entity=live(handle);
        if (!entity || entity->pev->owner!=playerHandle.Get()) continue;
        buyer.DropPlayerItem(STRING(entity->pev->classname));
        if (!acquired()) return rejected();
    }
    buyer.SelectItem("weapon_k3");
    if (!acquired()) return rejected();
    CSOL_UpdateWeaponInventory(&buyer);
    return acquired() ? 1 : 0;
}
class WeaponService final : public csol::IWeaponService {
public:
    int CanBuy(int index, int weapon) override
    {
        return CanDeliver(index,weapon,false);
    }
    int CanDeliver(int index, int weapon, bool scenario)
    {
        auto* player = Player(index);
        const auto* info = CSOL_ItemInfo(weapon);
        const bool human=scenario ? (player && player->m_iTeam==CT && CSOL_ScenarioCanBuy()) : CSOL_ZombieHuman(player);
        return WeaponName(weapon) && player && player->IsAlive() && human &&
            info && info->pszName && ExtendedReady(*player, weapon, scenario);
    }
    static bool ExtendedReady(CBasePlayer& player, int weapon, bool scenario)
    {
        return CSOL_WeaponsReady() && CSOL_CanUseExtendedWeapons(&player) && !player.HasShield() &&
            (!guest::cof::arsenal::Find(weapon) || (scenario && CSOL_CofArsenalReady(player, weapon))) &&
            (!guest::cof::FindFirearm(weapon) || (scenario && CSOL_GuestCofCanUse(player, weapon))) &&
            (weapon != CSOL_WEAPON_CANNON || CSOL_CannonReady()) &&
            (weapon != CSOL_WEAPON_K3 || CSOL_K3Ready()) &&
            (!csol::scenario_arms::Find(weapon) || (scenario && CSOL_ScenarioArmReady(weapon))) &&
            (weapon != csol::m249ex::Id || CSOL_M249EXReady()) &&
            (!csol::machineguns::Find(weapon) || CSOL_MachinegunReady(weapon)) &&
            (weapon != csol::skull1::Id || CSOL_Skull1Ready()) &&
            (weapon != csol::skull2::Id || CSOL_Skull2Ready()) &&
            (!csol::skull3::IsWeapon(weapon) || CSOL_Skull3Ready()) &&
            (weapon != csol::skull5::Id || CSOL_Skull5Ready()) &&
            (weapon != csol::chainsaw::Id || CSOL_ChainsawReady()) &&
            (weapon != csol::sfsniper::Id || CSOL_SfsniperReady()) &&
            (weapon != csol::soul::Id || (scenario && CSOL_SoulReady())) &&
            (weapon != csol::janus1::Id || CSOL_Janus1Ready()) &&
            (weapon != csol::balrog11::Id || CSOL_Balrog11Ready()) &&
            ((weapon != csol::balrog::gun3::Id && weapon != csol::balrog::gun3::BId) || CSOL_Balrog3Ready()) &&
            (!csol::balrog::gun5::Find(weapon) || CSOL_Balrog5Ready()) &&
            (!csol::balrog::gun7::Find(weapon) || CSOL_Balrog7Ready()) &&
            (!csol::melee::IsInventoryWeapon(weapon) || CSOL_MeleeReady(weapon)) &&
            (!csol::balrog::gun1::Find(weapon) || CSOL_Balrog1Ready());
    }
    int Buy(int index, int weapon) override
    {
        return Deliver(index,weapon,false);
    }
    int Deliver(int index, int weapon, bool scenario)
    {
        if (!CanDeliver(index, weapon, scenario)) return 0;
        WeaponPurchaseGuard guard(index);
        if(!guard.Allowed())return 0;
        auto* player = Player(index);
        if(const auto* item=guest::cof::arsenal::Find(weapon))
            return item->Melee() ? CSOL_DeliverMeleeWeapon(*player,weapon) : CSOL_GiveCofArsenalGun(*player,weapon);
        if(guest::cof::FindFirearm(weapon))return CSOL_DeliverGuestCof(*player,weapon);
        if(csol::scenario_arms::Find(weapon))return CSOL_GiveScenarioArm(*player,weapon,false);
        if(csol::machineguns::Find(weapon))return CSOL_DeliverMachinegun(*player,weapon);
        if(weapon==csol::chainsaw::Id)return CSOL_DeliverChainsaw(*player);
        if(weapon==csol::sfsniper::Id)return CSOL_DeliverSfsniper(*player);
        if (weapon == csol::soul::Id) return CSOL_DeliverSoul(*player);
        if(weapon==csol::janus1::Id)return CSOL_DeliverJanus1(*player);
        if(weapon==csol::balrog::gun3::Id || weapon==csol::balrog::gun3::BId ||
            csol::balrog::gun5::Find(weapon) || csol::balrog::gun7::Find(weapon))
            return CSOL_DeliverSkullBalrog(*player,weapon);
        if(csol::balrog::gun1::Find(weapon))return CSOL_DeliverBalrog1(*player,weapon);
        if (weapon==WEAPON_KNIFE || csol::melee::IsInventoryWeapon(weapon)) return CSOL_DeliverMeleeWeapon(*player,weapon);
        if(weapon==csol::balrog::gun3::Id || weapon==csol::balrog::gun3::BId || weapon==csol::m249ex::Id || weapon==csol::balrog11::Id || weapon==csol::skull1::Id || weapon==csol::skull2::Id || weapon==csol::skull3::Id || weapon==csol::skull5::Id)
            return CSOL_DeliverSkullBalrog(*player,weapon);
        if(scenario && weapon==CSOL_WEAPON_K3) return DeliverScenarioK3(*player);
        const char* name = WeaponName(weapon);
        if(weapon==CSOL_WEAPON_CANNON && CSOL_HasWeapon(player,weapon))
            return CannonPurchaseBackup(player).Replace();
        CBaseEntity* entity;
        if (CSOL_HasWeapon(player, weapon)) {
            // Spawn before dropping the duplicate, so an allocation/spawn
            // failure cannot cost the current weapon. Use normal Touch and
            // DropPlayerItem: ZP hooks and weaponbox ammo rules still apply.
            edict_t* fresh = CREATE_NAMED_ENTITY(ALLOC_STRING(name));
            if (FNullEnt(fresh)) return 0;
            fresh->v.origin = player->pev->origin;
            fresh->v.spawnflags |= SF_NORESPAWN;
            DispatchSpawn(fresh);
            entity = GET_PRIVATE<CBaseEntity>(fresh);
            if (!entity || (fresh->v.flags & FL_KILLME)) return 0;
            player->DropPlayerItem(name);
            if (CSOL_HasWeapon(player, weapon)) { UTIL_Remove(entity); return 0; }
            DispatchTouch(fresh, player->edict());
            if (fresh->v.owner != player->edict()) {
                UTIL_Remove(entity);
                return 0;
            }
        } else {
            // For a different gun, deliver first; a rejected Touch keeps it.
            entity = player->GiveNamedItemEx(name);
        }
        auto* added = player->GetItemById(static_cast<WeaponIdType>(weapon));
        if (!entity || added != entity || !added->IsWeapon()) return 0;
        auto* item = player->m_rgpPlayerItems[added->iItemSlot()];
        while (item) {
            auto* next = item->m_pNext;
            if (item != added) player->DropPlayerItem(STRING(item->pev->classname));
            item = next;
        }
        player->SelectItem(name);
        CSOL_UpdateWeaponInventory(player);
        return 1;
    }
    void SetZombieMode(bool enabled) override
    {
        zombieMode = enabled;
        roles = {};
        CVAR_SET_FLOAT("csol_beam_damage_mode", enabled ? 1 : 0);
        for (int i = 1; i <= gpGlobals->maxClients; ++i)
            if (auto* player = Player(i)) CSOL_ResetBeamGuard(player);
    }
    void SetPlayerRole(int index, int role) override
    {
        auto* player = Player(index);
        if (!player) return;
        roles[index] = {GETPLAYERUSERID(player->edict()), role >= 0 && role <= 2 ? role : 0};
        CSOL_ResetBeamGuard(player);
        CSOL_CharacterRoleChanged(player);
    }
};
using csol::IWeaponService;
EXPOSE_SINGLE_INTERFACE(WeaponService, IWeaponService, csol::WeaponServiceVersion);
class WeaponAmmoService final : public csol::IWeaponAmmoService {
public:
    int Refill(int index) override
    {
        auto* player = Player(index);
        if (!player || !player->IsAlive() || !CSOL_ZombieHuman(player) ||
            !CSOL_WeaponsReady() || !CSOL_CanUseExtendedWeapons(player)) return 0;
        std::vector<bool> filled(CSOL_AmmoSlotCount());
        int added = 0;
        for (int slot = 0; slot < MAX_ITEM_TYPES; ++slot)
            for (auto* item = player->m_rgpPlayerItems[slot]; item; item = item->m_pNext) {
                if (!item->IsWeapon()) continue;
                auto* weapon = static_cast<CBasePlayerWeapon*>(item);
                if (!CSOL_IsWeapon(weapon)) continue;
                const auto* info = CSOL_ItemInfo(weapon->m_iId);
                const int ammo = weapon->m_iPrimaryAmmoType;
                int price = 0, count = 0;
                if (!info || !info->pszAmmo1 || ammo < 0 || static_cast<std::size_t>(ammo) >= filled.size() || filled[ammo] ||
                    !CSOL_AmmoPurchase(weapon->m_iId, price, count)) continue;
                filled[ammo] = true;
                if (CSOL_ClipAmmo(weapon)) {
                    added += CSOL_GiveClipAmmo(player, weapon, count);
                    continue;
                }
                const int before = CSOL_AmmoCount(*player, ammo);
                player->GiveAmmo(count, const_cast<char*>(info->pszAmmo1), info->iMaxAmmo1);
                added += Q_max(0, CSOL_AmmoCount(*player, ammo) - before);
            }
        if (added) CSOL_UpdateWeaponInventory(player);
        return added;
    }
};
using csol::IWeaponAmmoService;
EXPOSE_SINGLE_INTERFACE(WeaponAmmoService, IWeaponAmmoService, csol::WeaponAmmoServiceVersion);
}
bool CSOL_ZombieHuman(CBasePlayer* player)
{
    if (!zombieMode || !player || !player->IsAlive()) return false;
    const int index = player->entindex();
    return index > 0 && index < int(roles.size()) && roles[index].value == 1 &&
        roles[index].userid == GETPLAYERUSERID(player->edict());
}
bool CSOL_ZombiePlayer(CBasePlayer* player)
{
    if (!zombieMode || !player) return false;
    const int index = player->entindex();
    return index > 0 && index < int(roles.size()) && roles[index].value == 2 &&
        roles[index].userid == GETPLAYERUSERID(player->edict());
}
void CSOL_ResetWeaponService()
{
    zombieMode = false; roles = {};
    if (++adminWeaponGeneration == 0) ++adminWeaponGeneration;
}
bool CSOL_ZombieMode() { return zombieMode; }
bool CSOL_CanDeliverScenarioWeapon(CBasePlayer* player,int weapon)
{
    return player && CSOL_ScenarioCanBuy() && WeaponService{}.CanDeliver(player->entindex(),weapon,true);
}
bool CSOL_RestoreScenarioWeapon(CBasePlayer* player, int weapon)
{
    CSOLScenarioSdkScope sdk;
    if (!sdk.Scenario() || !sdk.Current() || !player || player->m_iTeam != CT ||
        player->has_disconnected || !player->IsAlive()) return false;

    // MP 114D9BD0 -> 114D8550 grants each saved, available ID through the
    // item path. The current map's purchase window is irrelevant to a spawn.
    const auto* info = CSOL_ItemInfo(weapon);
    if (!info || !info->pszName || info->iId != weapon ||
        (CSOL_ExtendedWeapon(weapon) && !WeaponService::ExtendedReady(*player, weapon, true))) return false;
    WeaponPurchaseGuard guard(player->entindex());
    if (!guard.Allowed()) return false;

    const EHANDLE owner(player);
    const int spawns = player->m_iNumSpawns;
    const auto current = [&] {
        return sdk.Current() && owner.Get<CBasePlayer>() == player &&
            !player->has_disconnected && player->m_iNumSpawns == spawns && player->IsAlive();
    };
    const auto name = ALLOC_STRING(info->pszName);
    if (!current()) return false;
    auto* entity = CREATE_NAMED_ENTITY(name);
    if (!current() || FNullEnt(entity)) return false;
    const EHANDLE item(entity);
    entity->v.origin = player->pev->origin;
    entity->v.spawnflags |= SF_NORESPAWN;
    // CoF firearms expose immediate acquisition only for one-shot grants.
    if (guest::cof::FindFirearm(weapon)) entity->v.iuser4 = 1;
    const int spawned = DispatchSpawn(entity);
    const auto failed = [&] {
        if (sdk.Current())
            if (auto* unowned = item.Get<CBaseEntity>(); unowned && !unowned->pev->owner &&
                !(unowned->pev->flags & FL_KILLME))
                UTIL_Remove(unowned);
        return false;
    };
    if (!current()) return failed();
    auto* gun = dynamic_cast<CBasePlayerWeapon*>(item.Get<CBaseEntity>());
    if (spawned < 0 || !gun || (gun->pev->flags & FL_KILLME) || gun->m_iId != weapon) return failed();
    if (weapon == CSOL_WEAPON_K3 && !CSOL_ScenarioSetK3Identity(*gun)) return failed();
    if ((weapon == WEAPON_KNIFE || csol::melee::IsInventoryWeapon(weapon)) &&
        !CSOL_ScenarioSetMeleeIdentity(*gun)) return failed();
    if (!current() || item.Get<CBaseEntity>() != gun) return failed();
    DispatchTouch(item.Get(), owner.Get());
    if (!current() || item.Get<CBaseEntity>() != gun || (gun->pev->flags & FL_KILLME) ||
        gun->m_pPlayer != player || gun->pev->owner != owner.Get() ||
        player->GetItemById(static_cast<WeaponIdType>(weapon)) != gun) return failed();
    return true;
}
CSOLSupplyGunPool CSOL_SupplyGuns(CBasePlayer& player)
{
    // Only implemented firearms with native inventory rollback. Exclude
    // sibling modes, already carried weapons, guest weapons and map gear.
    CSOLSupplyGunPool result;
    CSOLScenarioSdkScope scope;
    if (!scope.Scenario() || !scope.Current()) return result;
    const EHANDLE user(&player);
    const auto life = player.m_iNumSpawns;
    constexpr int candidates[]{
        csol::scenario_arms::AK, csol::scenario_arms::DualMP7, csol::scenario_arms::Svd, csol::scenario_arms::WaterGun,
        CSOL_WEAPON_K3, csol::m249ex::Id, csol::skull1::Id, csol::skull2::Id,
        csol::skull3::Id, csol::skull5::Id, csol::balrog::gun3::Id,
        csol::balrog::gun5::Id, csol::balrog::gun7::Id, csol::balrog11::Id,
        csol::sfsniper::Id, csol::janus1::Id
    };
    static_assert(std::size(candidates) + std::size(csol::machineguns::Variants) <= result.ids.size());
    const auto offer = [&](int id)
    {
        if (!scope.Current() || user.Get<CBaseEntity>() != &player || player.m_iNumSpawns != life) return;
        if (CSOL_HasWeapon(&player, id)) return;
        if (CSOL_CanDeliverScenarioWeapon(&player, id)) result.ids[result.count++] = id;
    };
    for (int id : candidates) offer(id);
    for (const auto& gun : csol::machineguns::Variants) offer(gun.id);
    return result;
}

bool CSOL_DeliverScenarioWeapon(CBasePlayer* player,int weapon)
{
    return CSOL_CanDeliverScenarioWeapon(player,weapon) && WeaponService{}.Deliver(player->entindex(),weapon,true);
}

namespace
{
bool AdminCatalogItem(const csol::buy::Item& item)
{
    const auto* info = CSOL_ItemInfo(item.id);
    return item.source != csol::buy::WeaponSource::CounterStrike && csol::buy::IsWeapon(item) &&
        CSOL_ExtendedWeapon(item.id) && WeaponName(item.id) && info && info->pszName && info->iId == item.id;
}

class WeaponAdminService final : public csol::IWeaponAdminService
{
public:
    int UserId(int slot) const override
    {
        auto* player = Player(slot);
        return player && !player->has_disconnected ? GETPLAYERUSERID(player->edict()) : 0;
    }
    bool Catalog(std::uint32_t& generation, int& count) override
    {
        CSOLScenarioSdkScope sdk;
        if (!sdk.Scenario() || !sdk.Current() || !Prepare()) return false;
        generation = adminWeaponGeneration;
        count = count_;
        return true;
    }
    bool Read(std::uint32_t generation, int index, csol::AdminWeaponInfo& output) override
    {
        CSOLScenarioSdkScope sdk;
        if (!sdk.Scenario() || !sdk.Current() || generation != adminWeaponGeneration ||
            !Prepare() || index < 0 || index >= count_) return false;
        const auto& item = *items_[index];
        csol::AdminWeaponInfo value{item.id, item.category};
        const auto length = Q_strlen(item.name);
        if (length >= sizeof(value.title)) return false;
        Q_memcpy(value.title, item.name, length);
        output = value;
        return true;
    }
    bool Give(std::uint32_t generation, int target, int userid, int weapon) override
    {
        CSOLScenarioSdkScope sdk;
        const auto* item = csol::buy::Find(weapon);
        auto* player = Player(target);
        if (!sdk.Scenario() || !sdk.Current() || generation != adminWeaponGeneration || userid <= 0 ||
            !item || !AdminCatalogItem(*item) || !player || player->has_disconnected ||
            GETPLAYERUSERID(player->edict()) != userid || !CSOL_CanDeliverScenarioWeapon(player, weapon))
            return false;
        struct Grant { CBasePlayer* player; int weapon; } grant{player, weapon};
        // Retain the normal slot replacement, identity binding and rollback
        // paths, without recording an administrator grant as a paid rebuy.
        return CSOL_WithInternalWeaponGrant(*player, +[](void* context)
        {
            const auto& value = *static_cast<Grant*>(context);
            return CSOL_DeliverScenarioWeapon(value.player, value.weapon);
        }, &grant);
    }
private:
    bool Prepare()
    {
        if (!CSOL_WeaponsReady()) return false;
        if (generation_ == adminWeaponGeneration) return true;
        count_ = 0;
        for (const auto& item : csol::buy::Catalog())
            if (AdminCatalogItem(item))
            {
                if (count_ == items_.size()) return false;
                items_[count_++] = &item;
            }
        generation_ = adminWeaponGeneration;
        return true;
    }
    std::array<const csol::buy::Item*, csol::WeaponIdLimit> items_{};
    std::uint32_t generation_{};
    int count_{};
};
}
using csol::IWeaponAdminService;
EXPOSE_SINGLE_INTERFACE(WeaponAdminService, IWeaponAdminService, csol::WeaponAdminServiceVersion);
