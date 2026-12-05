// SPDX-License-Identifier: GPL-3.0-or-later
#include "precompiled.h"
#include "ammo_registry.h"
#include "goldcraft/inventory_restore.hpp"
#include "primary_purchase.h"
#include "../buy_menu.h"
#include "weapons.h"
#include "wpn_chainsaw.h"
#include "wpn_sfsniper.h"
#include "wpn_janus1.h"
#include "../../weapons/janus1.hpp"
#include "../../weapons/sfsniper.hpp"
#include "../../weapons/chainsaw.hpp"
#include "weapon_slots.h"
#include "weapon_service.h"
#include "wpn_m249ex.h"
#include "wpn_skull1.h"
#include "wpn_skull2.h"
#include "wpn_skull3.h"
#include "../paired_inventory.h"
#include "wpn_skull5.h"
#include "wpn_balrog11.h"
#include "wpn_balrog1.h"
#include "wpn_balrog3.h"
#include "wpn_balrog5.h"
#include "wpn_balrog7.h"
#include "../../weapons/balrog5_state.hpp"
#include "../../weapons/balrog7_state.hpp"
#include "../scenario/core/game_rules_gate.h"
#include "../scenario/core/scenario_player_runtime.h"
#include "../../weapons/m249ex.hpp"
#include "../../weapons/skull1.hpp"
#include "../../weapons/skull2.hpp"
#include "../../weapons/skull3.hpp"
#include "../../weapons/skull5.hpp"
#include "../../weapons/balrog11.hpp"
#include "../../weapons/balrog_guns.hpp"
#include <climits>
#include <vector>
#include <optional>
#include <string_view>

namespace {
bool Contains(const CBasePlayer& player, const CBaseEntity* wanted)
{
    int remaining=gpGlobals->maxEntities;
    for(auto* first:player.m_rgpPlayerItems)
        for(auto* item=first;item && remaining-->0;item=item->m_pNext)
            if(item==wanted)return true;
    return false;
}
bool Linked(const CSOLScenarioSdkScope& sdk, const CBaseEntity* wanted)
{
    if(!sdk.Current())return true;
    for(int i=1;i<=gpGlobals->maxClients;++i) {
        auto* entity=UTIL_PlayerByIndex(i);
        if(!sdk.Current())return true;
        auto* player=dynamic_cast<CBasePlayer*>(entity);
        if(!player)continue;
        int remaining=gpGlobals->maxEntities;
        for(auto* first:player->m_rgpPlayerItems)
            for(auto* item=first;item;item=item->m_pNext)
                if(--remaining<=0 || item==wanted)return true;
    }
    return false;
}
bool Identity(const CBasePlayerWeapon& weapon,int id)
{
    if (id==csol::chainsaw::Id) return CSOL_IsChainsaw(weapon);
    if (id==csol::sfsniper::Id) return CSOL_IsSfsniper(weapon);
    if (id==csol::janus1::Id) return CSOL_IsJanus1(weapon);
    if (csol::balrog::gun5::Find(id)) return CSOL_Balrog5ItemId(weapon)==id;
    if (csol::balrog::gun7::Find(id)) return CSOL_Balrog7ItemId(weapon)==id;
    if (id==csol::balrog::gun3::Id || id==csol::balrog::gun3::BId)
        return CSOL_IsBalrog3(weapon) && CSOL_Balrog3ItemId(weapon)==id;
    return id==csol::skull1::Id ? CSOL_Skull1EmptyMonsterKillCallbacks(weapon) &&
        FClassnameIs(weapon.pev,csol::skull1::Classname) :
        id==csol::skull2::Id ? CSOL_IsSkull2(weapon) && FClassnameIs(weapon.pev,csol::skull2::Classname) :
        csol::skull3::IsWeapon(id) ? CSOL_IsSkull3(weapon) && weapon.m_iId==id :
        id==csol::skull5::Id ? CSOL_IsSkull5(weapon) && FClassnameIs(weapon.pev,csol::skull5::Classname) :
        id==csol::m249ex::Id ? CSOL_M249EXEmptyMonsterKillCallbacks(weapon) &&
        FClassnameIs(weapon.pev,csol::m249ex::Classname) :
        id==csol::balrog11::Id && CSOL_Balrog11EmptyMonsterKillCallbacks(weapon) &&
        FClassnameIs(weapon.pev,csol::balrog11::Classname);
}
bool Deployed(const CBasePlayerWeapon& weapon,int id)
{
    if (id==csol::chainsaw::Id) return CSOL_ChainsawDeploymentComplete(weapon);
    if (id==csol::sfsniper::Id) return CSOL_SfsniperDeploymentComplete(weapon);
    if (id==csol::janus1::Id) return CSOL_Janus1DeploymentComplete(weapon);
    if (csol::balrog::gun5::Find(id)) return CSOL_Balrog5DeploymentComplete(weapon);
    if (csol::balrog::gun7::Find(id)) return CSOL_Balrog7DeploymentComplete(weapon);
    if (id==csol::balrog::gun3::Id || id==csol::balrog::gun3::BId)
        return CSOL_Balrog3DeploymentComplete(weapon);
    return id==csol::skull1::Id ? CSOL_Skull1DeploymentComplete(weapon) :
        id==csol::skull2::Id ? CSOL_Skull2DeploymentComplete(weapon) :
        csol::skull3::IsWeapon(id) ? CSOL_Skull3DeploymentComplete(weapon) :
        id==csol::skull5::Id ? CSOL_Skull5DeploymentComplete(weapon) :
        id==csol::m249ex::Id ? CSOL_M249EXDeploymentComplete(weapon) :
        id==csol::balrog11::Id && CSOL_Balrog11DeploymentComplete(weapon);
}
// Restore surviving weapons after the automatic Select/Deploy calls made by
// native DropPlayerItem and AddPlayerItem, without resetting their cooldowns.
struct Timers {
    EHANDLE handle;
    float primary,secondary,idle,lastFire,lastAttempt,previousAttack,decreaseShots,accuracy,nextReload;
    int shots,inReload,specialReload;
    bool delay;
    CSOLSkull2PurchaseState skull2;
    CSOLSkull3PurchaseState skull3;
    std::optional<goldcraft::inventory::Snapshot> custom;
    bool captured{true};
    explicit Timers(CBasePlayerWeapon& w):handle(&w),
        primary(w.m_flNextPrimaryAttack),secondary(w.m_flNextSecondaryAttack),idle(w.m_flTimeWeaponIdle),
        lastFire(w.m_flLastFireTime),lastAttempt(w.m_flLastFire),previousAttack(w.m_flPrevPrimaryAttack),decreaseShots(w.m_flDecreaseShotsFired),
        accuracy(w.m_flAccuracy),nextReload(w.m_flNextReload),shots(w.m_iShotsFired),inReload(w.m_fInReload),
        specialReload(w.m_fInSpecialReload),delay(w.m_bDelayFire),skull2(CSOL_SaveSkull2PurchaseState(w)),
        skull3(CSOL_SaveSkull3PurchaseState(w)) {
        if(auto* restore=dynamic_cast<goldcraft::inventory::RestorableWeapon*>(&w)) {
            custom.emplace();captured=restore->SaveInventorySnapshot(*custom);
        }
    }
    bool Restore(CBasePlayer& player) const
    {
        auto* w=dynamic_cast<CBasePlayerWeapon*>(handle.Get<CBaseEntity>());
        if(!w || (w->pev->flags&FL_KILLME) || !Contains(player,w) ||
            w->m_pPlayer!=&player || w->pev->owner!=player.edict())return true;
        w->m_flNextPrimaryAttack=primary;w->m_flNextSecondaryAttack=secondary;w->m_flTimeWeaponIdle=idle;
        w->m_flLastFireTime=lastFire;w->m_flLastFire=lastAttempt;w->m_flPrevPrimaryAttack=previousAttack;w->m_flDecreaseShotsFired=decreaseShots;
        w->m_flAccuracy=accuracy;w->m_flNextReload=nextReload;w->m_iShotsFired=shots;
        w->m_fInReload=inReload;w->m_fInSpecialReload=specialReload;w->m_bDelayFire=delay;
        CSOL_RestoreSkull2PurchaseState(*w,skull2);
        CSOL_RestoreSkull3PurchaseState(*w,skull3);
        if(custom) {
            auto* restore=dynamic_cast<goldcraft::inventory::RestorableWeapon*>(w);
            if(!restore||!restore->RestoreInventorySnapshot(*custom))return false;
        }
        return true;
    }
};
// AddPlayerItem's post hook can return FALSE after insertion; removal can
// also be vetoed. Compensate only the new entity owned by this transaction.
bool UnlinkFresh(CBasePlayer& player,CBasePlayerWeapon& weapon)
{
    int remaining=gpGlobals->maxEntities;
    for(auto& first:player.m_rgpPlayerItems) {
        auto** link=&first;
        while(*link) {
            if(--remaining<=0)return false;
            if(*link==&weapon) {*link=weapon.m_pNext;break;}
            link=&(*link)->m_pNext;
        }
    }
    if(Contains(player,&weapon))return false;
    if(player.m_pActiveItem==&weapon) {
        player.m_pActiveItem=nullptr;
        player.pev->viewmodel=player.pev->weaponmodel=0;
    }
    if(player.m_pLastItem==&weapon)player.m_pLastItem=nullptr;
    if(player.m_pClientActiveItem==&weapon)player.m_pClientActiveItem=nullptr;
    weapon.m_pNext=nullptr;
    return true;
}
}

namespace {
struct PairPurchase
{
    int primary;
    bool (*current)(void*);
    void* context;
    EHANDLE secondary;
};
bool DeliverBlindBoxGun(CBasePlayer& buyer, int id, int slot, const PairPurchase& pair);

bool DeliverGun(CBasePlayer& buyer, int weaponId, const CSOLGunPurchaseAdapter* adapter,
    const PairPurchase* pair = nullptr)
{
    CSOLScenarioSdkScope sdk;
    if(!sdk.Current() || !gpGlobals ||
        (!adapter && !csol::balrog::gun5::Find(weaponId) && !csol::balrog::gun7::Find(weaponId) && weaponId!=csol::balrog::gun3::Id && weaponId!=csol::balrog::gun3::BId && weaponId!=csol::m249ex::Id && weaponId!=csol::balrog11::Id && weaponId!=csol::skull1::Id &&
         weaponId!=csol::skull2::Id && weaponId!=csol::skull3::Id && weaponId!=csol::skull5::Id))return false;
    const int slot=adapter?adapter->slot:
        weaponId==csol::skull1::Id||weaponId==csol::skull2::Id?PISTOL_SLOT:PRIMARY_WEAPON_SLOT;
    const EHANDLE playerHandle(&buyer);
    const int userid=GETPLAYERUSERID(buyer.edict()),spawns=buyer.m_iNumSpawns;
    const auto players=sdk.Scenario()?CSOL_ScenarioPlayerAuthority(sdk.EntityAccess().get()):nullptr;
    const auto state=players?players->Find(playerHandle):nullptr;
    if(!sdk.Current() || (sdk.Scenario() && !state))return false;
    const auto generation=state?state->generation:0;
    const auto samePlayer=[&]() {
        if(!sdk.Current() || playerHandle.Get<CBaseEntity>()!=&buyer)return false;
        const int now=GETPLAYERUSERID(buyer.edict());
        return sdk.Current() && playerHandle.Get<CBaseEntity>()==&buyer && now==userid &&
            !buyer.has_disconnected && buyer.m_iNumSpawns==spawns && !(buyer.pev->flags&(FL_KILLME|FL_DORMANT));
    };
    const auto current=[&]() {
        return samePlayer() && buyer.IsAlive() && !buyer.HasShield() && CSOL_WeaponsReady() &&
            CSOL_CanUseExtendedWeapons(&buyer) &&
            (adapter?adapter->ready(buyer,weaponId):csol::balrog::gun5::Find(weaponId)?CSOL_Balrog5Ready():
             csol::balrog::gun7::Find(weaponId)?CSOL_Balrog7Ready():weaponId==csol::skull1::Id?CSOL_Skull1Ready():weaponId==csol::skull2::Id?CSOL_Skull2Ready():
             weaponId==csol::skull3::Id?CSOL_Skull3Ready():weaponId==csol::skull5::Id?CSOL_Skull5Ready():
             weaponId==csol::balrog::gun3::Id||weaponId==csol::balrog::gun3::BId?CSOL_Balrog3Ready():
             weaponId==csol::m249ex::Id?CSOL_M249EXReady():CSOL_Balrog11Ready()) &&
            (sdk.Scenario()?players->Active() && players->Find(playerHandle)==state &&
                state->generation==generation && buyer.m_iTeam==CT && CSOL_ScenarioCanBuy():CSOL_ZombieHuman(&buyer)) && samePlayer();
    };
    const auto identity=[&](const CBasePlayerWeapon& weapon,int id) {
        const EHANDLE handle(const_cast<CBasePlayerWeapon*>(&weapon));
        const bool result=adapter?adapter->identity(weapon,id):Identity(weapon,id);
        return samePlayer()&&handle.Get<CBaseEntity>()==&weapon&&result;
    };
    const auto deployed=[&](const CBasePlayerWeapon& weapon,int id) {
        const EHANDLE handle(const_cast<CBasePlayerWeapon*>(&weapon));
        const bool result=adapter?adapter->deployed(weapon,id):Deployed(weapon,id);
        return samePlayer()&&handle.Get<CBaseEntity>()==&weapon&&result;
    };
    if(!current())return false;
    struct Prior { EHANDLE handle; CBasePlayerWeapon* object; };
    std::vector<Prior> prior;
    for(auto* item=buyer.m_rgpPlayerItems[slot];item;item=item->m_pNext) {
        auto* w=dynamic_cast<CBasePlayerWeapon*>(item);
        if(!w || prior.size()>=2 || w->m_pPlayer!=&buyer || w->pev->owner!=playerHandle.Get() ||
            (!prior.empty() && !CSOL_SameWeaponGroup(prior.front().object,w)))return false;
        if(adapter && w->m_iId==weaponId)return false;
        prior.push_back({EHANDLE(w),w});
    }
    EHANDLE active(buyer.m_pActiveItem),last(buyer.m_pLastItem),box;
    const float nextAttack=buyer.m_flNextAttack;
    const int hidden=buyer.m_iHideHUD&HIDEHUD_WEAPONS;
    const auto slotPosition=buyer.m_csolSlotPos[slot-1],validPosition=buyer.m_csolValidSlotPos[slot-1];
    int priorMask{};
    for(const auto& old:prior)priorMask|=CSOL_LegacyWeaponMask(old.object->m_iId);
    const int priorMaskValue=buyer.pev->weapons&priorMask;
    const auto* info=CSOL_ItemInfo(weaponId);
    if(!info)return false;
    const auto* first=prior.empty()?nullptr:prior.front().object;
    const int ammoSlots[]{info->pszAmmo1?buyer.GetAmmoIndex(info->pszAmmo1):-1,
        info->pszAmmo2?buyer.GetAmmoIndex(info->pszAmmo2):-1,
        first?first->m_iPrimaryAmmoType:-1,first?first->m_iSecondaryAmmoType:-1};
    int savedAmmo[4]{};
    for(int i=0;i<4;++i)
        if(ammoSlots[i]>=0 && ammoSlots[i]<CSOL_AmmoSlotCount())savedAmmo[i]=CSOL_AmmoCount(buyer, ammoSlots[i]);
    std::vector<Timers> timers;
    int remaining=gpGlobals->maxEntities;
    for(auto* head:buyer.m_rgpPlayerItems)
        for(auto* item=head;item && remaining-->0;item=item->m_pNext)
            if(auto* w=dynamic_cast<CBasePlayerWeapon*>(item))timers.emplace_back(*w);
    if(remaining<=0||std::any_of(timers.begin(),timers.end(),[](const Timers& value){return !value.captured;}))return false;
    const auto live=[&](const EHANDLE& handle)->CBaseEntity* {
        if(!sdk.Current())return nullptr;
        auto* entity=handle.Get<CBaseEntity>();
        return entity && !(entity->pev->flags&FL_KILLME)?entity:nullptr;
    };
    struct Fresh { int id; const char* classname; EHANDLE handle; CBaseEntity* object{}; };
    const char* classname=adapter?adapter->classname:
        csol::balrog::gun5::Find(weaponId)?csol::balrog::gun5::Find(weaponId)->classname.data():
        csol::balrog::gun7::Find(weaponId)?csol::balrog::gun7::Find(weaponId)->classname.data():
        weaponId==csol::balrog::gun3::Id?csol::balrog::gun3::Classname:
        weaponId==csol::balrog::gun3::BId?csol::balrog::gun3::BClassname:
        weaponId==csol::skull1::Id?csol::skull1::Classname:
        weaponId==csol::skull2::Id?csol::skull2::Classname:weaponId==csol::skull3::Id?csol::skull3::Classname:
        weaponId==csol::skull5::Id?csol::skull5::Classname:
        weaponId==csol::m249ex::Id?csol::m249ex::Classname:csol::balrog11::Classname;
    std::array<Fresh,2> fresh{{{weaponId,classname,{}},{csol::skull3::DualId,csol::skull3::DualClassname,{}}}};
    const int freshCount=!adapter && weaponId==csol::skull3::Id?2:1;
    const auto acquired=[&]() {
        if(!current())return false;
        int count{};
        for(auto* item=buyer.m_rgpPlayerItems[slot];item;item=item->m_pNext) {
            if(++count>freshCount)return false;
            bool found{};
            for(int i=0;i<freshCount;++i)found|=item==live(fresh[i].handle) && item==fresh[i].object;
            if(!found)return false;
        }
        if(count!=freshCount)return false;
        for(int i=0;i<freshCount;++i) {
            auto* w=dynamic_cast<CBasePlayerWeapon*>(live(fresh[i].handle));
            if(!w || !identity(*w,fresh[i].id) || w->m_pPlayer!=&buyer || w->pev->owner!=playerHandle.Get())return false;
        }
        return true;
    };
    const auto ownedFresh=[&](const Fresh& entry)->CBasePlayerWeapon* {
        const bool same=samePlayer();
        auto* w=sdk.Current()?dynamic_cast<CBasePlayerWeapon*>(entry.handle.Get<CBaseEntity>()):nullptr;
        return w && w==entry.object && ((!w->m_pPlayer && !w->pev->owner) ||
            (same && (!w->m_pPlayer || w->m_pPlayer==&buyer) &&
                (!w->pev->owner || w->pev->owner==playerHandle.Get())))?w:nullptr;
    };
    bool dropAttempted{};
    const auto reject=[&]() {
        for(int i=freshCount-1;i>=0;--i) {
            const auto& entry=fresh[i];
            auto* w=ownedFresh(entry);
            if(w && samePlayer() && Contains(buyer,w))buyer.RemovePlayerItem(w);
            w=ownedFresh(entry);
            if(w && samePlayer())UnlinkFresh(buyer,*w);
            w=ownedFresh(entry);
            if(w && !Linked(sdk,w) && ownedFresh(entry)==w) {
                w->SetTouch(nullptr);w->SetThink(nullptr);w->pev->nextthink=0;w->pev->solid=SOLID_NOT;
                if(!(w->pev->flags&FL_KILLME))UTIL_Remove(w);
            }
        }
        if(!current())return false;
        // Return only original surviving entities still in our drop box or
        // detached by its RemovePlayerItem hook. Never steal a transferred gun.
        for(auto it=prior.rbegin();dropAttempted && it!=prior.rend();++it) {
            auto* old=dynamic_cast<CBasePlayerWeapon*>(live(it->handle));
            auto* container=dynamic_cast<CWeaponBox*>(live(box));
            if(!old || old!=it->object || Contains(buyer,old) || Linked(sdk,old) || !current() || live(it->handle)!=old)continue;
            bool slotCompatible=true;int bound=gpGlobals->maxEntities;
            for(auto* item=buyer.m_rgpPlayerItems[slot];item;item=item->m_pNext) {
                if(--bound<=0){slotCompatible=false;break;}
                bool original{};for(const auto& saved:prior)original|=item==live(saved.handle);
                if(!original){slotCompatible=false;break;}
            }
            if(!slotCompatible)continue;
            bool detached=old->m_pPlayer==&buyer && old->pev->owner==playerHandle.Get();
            if(container && live(box)==container && old->pev->owner==container->edict()) {
                auto** link=&container->m_rgpPlayerItems[slot];bound=gpGlobals->maxEntities;
                while(*link && *link!=old && --bound>0)link=&(*link)->m_pNext;
                if(*link==old){*link=old->m_pNext;detached=true;}
            }
            if(!detached)continue;
            old->m_pNext=buyer.m_rgpPlayerItems[slot];buyer.m_rgpPlayerItems[slot]=old;
            old->m_pPlayer=&buyer;
            if(auto* restore=dynamic_cast<goldcraft::inventory::RestorableWeapon*>(old)) {
                if(!restore->RestoreInventoryBinding(buyer))return false;
            } else old->AttachToPlayer(&buyer);
            if(!current())return false;
        }
        // Drop hooks can revoke guest binding even when removal is vetoed.
        for(const auto& saved:prior) {
            auto* old=dynamic_cast<CBasePlayerWeapon*>(live(saved.handle));
            if(old&&Contains(buyer,old)&&old->m_pPlayer==&buyer)
                if(auto* restore=dynamic_cast<goldcraft::inventory::RestorableWeapon*>(old)) {
                    const bool rebound=restore->RestoreInventoryBinding(buyer);
                    if(!current()||!rebound)return false;
                }
        }
        if(!current())return false;
        auto* container=dynamic_cast<CWeaponBox*>(live(box));
        if(container) {
            // Only remove an empty container owned by this transaction.
            // Saved ammo below compensates native ammodrop and new extraction.
            bool weapons{};for(auto* item:container->m_rgpPlayerItems)weapons|=item!=nullptr;
            if(!weapons) {
                for(int i=0;i<MAX_AMMO_SLOTS;++i){container->m_rgAmmo[i]=0;container->m_rgiszAmmo[i]=0;}
                UTIL_Remove(container);
            }
        }
        auto* previous=dynamic_cast<CBasePlayerItem*>(live(active));
        if(previous && Contains(buyer,previous) && previous->pev->owner==playerHandle.Get() && buyer.m_pActiveItem!=previous)
            buyer.SwitchWeapon(previous);
        if(!current())return false;
        auto* previousLast=dynamic_cast<CBasePlayerItem*>(live(last));
        if(!previousLast || (Contains(buyer,previousLast) && previousLast->pev->owner==playerHandle.Get()))buyer.m_pLastItem=previousLast;
        bool retained{};
        for(const auto& saved:prior)if(auto* old=live(saved.handle);old && Contains(buyer,old) && old->pev->owner==playerHandle.Get())retained=true;
        if(retained)buyer.pev->weapons=(buyer.pev->weapons&~priorMask)|priorMaskValue;
        buyer.m_bHasPrimary=buyer.m_rgpPlayerItems[PRIMARY_WEAPON_SLOT]!=nullptr;
        buyer.m_flNextAttack=nextAttack;
        buyer.m_iHideHUD=(buyer.m_iHideHUD&~HIDEHUD_WEAPONS)|hidden;
        for(int i=0;i<4;++i)if(ammoSlots[i]>=0 && ammoSlots[i]<CSOL_AmmoSlotCount())CSOL_SetAmmoCount(buyer, ammoSlots[i], savedAmmo[i]);
        for(const auto& saved:timers) {
            const bool restored=saved.Restore(buyer);
            if(!current()||!restored)return false;
        }
        buyer.m_csolSlotPos[slot-1]=slotPosition;buyer.m_csolValidSlotPos[slot-1]=validPosition;
        CSOL_UpdateWeaponInventory(&buyer);
        return false;
    };
    // Allocate both entities before displacing the old slot. Acquisition
    // remains in the original A->D order and uses normal native Touch hooks.
    for(int i=0;i<freshCount;++i) {
        auto& entry=fresh[i];const auto name=ALLOC_STRING(entry.classname);
        if(!current())return reject();
        auto* created=CREATE_NAMED_ENTITY(name);
        if(!current() || FNullEnt(created))return reject();
        entry.handle=EHANDLE(created);
        // Capture private data before Spawn so a rejecting spawn can also be
        // reclaimed, without treating a later reused edict as our allocation.
        entry.object=CBaseEntity::Instance(created);
        created->v.origin=buyer.pev->origin;created->v.spawnflags|=SF_NORESPAWN;
        if(adapter && adapter->oneShotTouch)created->v.iuser4=1;
        const int spawned=DispatchSpawn(created);
        if(!current())return reject();
        auto* w=dynamic_cast<CBasePlayerWeapon*>(live(entry.handle));
        if(spawned<0 || !w || w!=entry.object || !identity(*w,entry.id))return reject();
        if (pair && entry.id == CSOL_WEAPON_K3 && !CSOL_ScenarioSetK3Identity(*w)) return reject();
        if (!current()) return reject();
    }
    if(!prior.empty()) {
        auto* old=prior.front().object;
        if(live(prior.front().handle)!=old || !Contains(buyer,old) || old->pev->owner!=playerHandle.Get())return reject();
        dropAttempted=true;box=buyer.DropPlayerItem(STRING(old->pev->classname));
        if(!current() || buyer.m_rgpPlayerItems[slot])return reject();
        auto* container=dynamic_cast<CWeaponBox*>(live(box));
        if(!container)return reject();
        for(const auto& saved:prior) {
            auto* item=live(saved.handle);
            if(!item || item!=saved.object || item->pev->owner!=container->edict())return reject();
        }
    }
    for(int i=0;i<freshCount;++i) {
        if(!current() || !live(fresh[i].handle))return reject();
        DispatchTouch(fresh[i].handle.Get(),playerHandle.Get());
        if(!current())return reject();
        auto* w=dynamic_cast<CBasePlayerWeapon*>(live(fresh[i].handle));
        if(!w || w!=fresh[i].object || !Contains(buyer,w) || w->m_pPlayer!=&buyer || w->pev->owner!=playerHandle.Get())return reject();
    }
    if(!acquired())return reject();
    if(!adapter && weaponId==csol::skull3::Id) {
        // MP114CE4A0 -> 114BB9D0: each normal AddPlayerItem decides whether
        // to switch. A and D have equal weight, and auto-switch can be off.
        // A successful purchase must not override that choice afterward.
        for(int i=0;i<freshCount;++i) {
            auto* w=dynamic_cast<CBasePlayerWeapon*>(live(fresh[i].handle));
            if(!w || (buyer.m_pActiveItem==w && !deployed(*w,fresh[i].id)))return reject();
        }
    } else {
        buyer.SelectItem(classname);
        if(!acquired())return reject();
        auto* w=dynamic_cast<CBasePlayerWeapon*>(live(fresh[0].handle));
        if(!w || buyer.m_pActiveItem!=w || !deployed(*w,weaponId))return reject();
    }
    if (!current()) return reject();
    CSOL_UpdateWeaponInventory(&buyer);
    if (!acquired()) return reject();
    if (pair)
    {
        if (!pair->current(pair->context) || !acquired()) return reject();
        if (slot == PISTOL_SLOT)
        {
            const PairPurchase next{pair->primary, pair->current, pair->context, fresh.front().handle};
            if (!DeliverBlindBoxGun(buyer, next.primary, PRIMARY_WEAPON_SLOT, next)) return reject();
        }
        else
        {
            auto* secondary = dynamic_cast<CBasePlayerWeapon*>(live(pair->secondary));
            if (!secondary || buyer.m_rgpPlayerItems[PISTOL_SLOT] != secondary || secondary->m_pNext ||
                secondary->m_pPlayer != &buyer || secondary->pev->owner != playerHandle.Get()) return reject();
        }
    }
    return true;
}

bool BlindBoxIdentity(const CBasePlayerWeapon& weapon, int id) noexcept
{
    if (weapon.m_iId != id || !CSOL_IsWeapon(&weapon)) return false;
    switch (id)
    {
    case CSOL_WEAPON_TKNIFEEX2: return CSOL_TKnifeEmptyMonsterKillCallbacks(weapon);
    case CSOL_WEAPON_K3: return CSOL_K3EmptyMonsterKillCallbacks(weapon);
    case CSOL_WEAPON_CANNON: return CSOL_CannonEmptyMonsterKillCallbacks(weapon);
    case CSOL_WEAPON_BEAMGUN:
    case CSOL_WEAPON_BEAMGUNLE: return CSOL_BeamEmptyMonsterKillCallbacks(weapon);
    default: return false;
    }
}

bool BlindBoxDeployment(const CBasePlayerWeapon& weapon, int) noexcept
{
    const auto* world = CSOL_WorldModel(&weapon);
    if (!world || !weapon.m_pPlayer) return false;
    const auto& vars = *weapon.m_pPlayer->pev;
    const std::string_view view = STRING(vars.viewmodel);
    const std::string_view held = STRING(vars.weaponmodel);
    constexpr std::string_view prefix = "models/w_";
    const std::string_view model = world;
    return model.starts_with(prefix) && view.starts_with("models/v_") && held.starts_with("models/p_") &&
        view.substr(prefix.size()) == model.substr(prefix.size()) &&
        held.substr(prefix.size()) == model.substr(prefix.size());
}

bool DeliverBlindBoxGun(CBasePlayer& buyer, int id, int slot, const PairPurchase& pair)
{
    const auto* info = CSOL_ItemInfo(id);
    if (!info || !info->pszName || info->iSlot + 1 != slot || !CSOL_CanDeliverScenarioWeapon(&buyer, id))
        return false;
    if (id == csol::skull1::Id || id == csol::skull2::Id || id == csol::skull3::Id ||
        id == csol::skull5::Id || id == csol::balrog11::Id || id == csol::m249ex::Id ||
        id == csol::balrog::gun3::Id || id == csol::balrog::gun3::BId ||
        csol::balrog::gun5::Find(id) || csol::balrog::gun7::Find(id))
        return DeliverGun(buyer, id, nullptr, &pair);
    if (id == csol::janus1::Id) { const auto adapter=CSOL_Janus1PurchaseAdapter();return DeliverGun(buyer,id,&adapter,&pair); }
    if (id == csol::chainsaw::Id || id == csol::sfsniper::Id)
    {
        const auto adapter = id == csol::chainsaw::Id ? CSOL_ChainsawPurchaseAdapter() : CSOL_SfsniperPurchaseAdapter();
        return DeliverGun(buyer, id, &adapter, &pair);
    }
    if (slot == PISTOL_SLOT)
    {
        const auto pistol = CSOL_Balrog1PurchaseAdapter(id);
        if (pistol.classname) return DeliverGun(buyer, id, &pistol, &pair);
    }
    const CSOLGunPurchaseAdapter adapter{id, slot, info->pszName,
        [](CBasePlayer& player, int weapon) noexcept { return CSOL_CanDeliverScenarioWeapon(&player, weapon); },
        BlindBoxIdentity, BlindBoxDeployment};
    return DeliverGun(buyer, id, &adapter, &pair);
}
}

bool CSOL_DeliverSkullBalrog(CBasePlayer& player,int weaponId) {return DeliverGun(player,weaponId,nullptr);}

bool CSOL_DeliverBlindBoxPair(CBasePlayer& player, int primary, int secondary,
    bool (*current)(void*), void* context)
{
    const PairPurchase pair{primary, current, context, {}};
    return DeliverBlindBoxGun(player, secondary, PISTOL_SLOT, pair);
}
bool CSOL_DeliverAdaptedGun(CBasePlayer& player,const CSOLGunPurchaseAdapter& request)
{
    const auto adapter=request;
    if(!CSOL_ExtendedWeapon(adapter.id) || (adapter.slot!=PRIMARY_WEAPON_SLOT && adapter.slot!=PISTOL_SLOT) ||
       !adapter.classname || !*adapter.classname || !adapter.ready || !adapter.identity || !adapter.deployed)return false;
    return DeliverGun(player,adapter.id,&adapter);
}
namespace {
bool ScenarioStockGunRegistered(CBasePlayer& player, int weaponId) noexcept
{
    if (CSOL_ExtendedWeapon(weaponId) || player.HasShield() ||
        (!IsPrimaryWeapon(weaponId) && !IsSecondaryWeapon(weaponId)) ||
        !CSOL_CanBuyScenarioNativeWeapon(player.m_iTeam, weaponId)) return false;
    const auto* info = GetWeaponInfo(weaponId);
    const auto* item = CSOL_ItemInfo(weaponId);
    return info && info->entityName && item && item->pszName && !Q_strcmp(item->pszName, info->entityName);
}
}
bool CSOL_CanDeliverScenarioStockGun(CBasePlayer& player, int weaponId) noexcept
{
    return ScenarioStockGunRegistered(player, weaponId) &&
        !player.HasRestrictItem(static_cast<ItemID>(weaponId), ITEM_TYPE_BUYING);
}
bool CSOL_DeliverScenarioStockGun(CBasePlayer& player, int weaponId)
{
    const auto* info = GetWeaponInfo(weaponId);
    if (!info || !info->entityName) return false;
    const CSOLGunPurchaseAdapter adapter{
        weaponId, IsPrimaryWeapon(weaponId) ? PRIMARY_WEAPON_SLOT : PISTOL_SLOT,
        info->entityName, ScenarioStockGunRegistered,
        [](const CBasePlayerWeapon& weapon, int id) noexcept {
            const auto* expected = GetWeaponInfo(id);
            return weapon.m_iId == id && expected && expected->entityName && FClassnameIs(weapon.pev, expected->entityName);
        },
        [](const CBasePlayerWeapon& weapon, int) noexcept {
            return weapon.m_pPlayer && !FStringNull(weapon.m_pPlayer->pev->viewmodel);
        }
    };
    return DeliverGun(player, weaponId, &adapter);
}
