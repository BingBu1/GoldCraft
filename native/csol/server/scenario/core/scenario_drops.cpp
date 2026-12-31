// SPDX-License-Identifier: GPL-3.0-or-later
#include "precompiled.h"
#include "scenario_drops.h"
#include "../special/raid.h"
#include "scenario_enchant_claims.hpp"
#include "scenario_enchant_drops.h"
#include "../../ammo_enchant_effects.h"
#include "scenario_entity_lookup.h"
#include "scenario_runtime.h"
#include "scenario_playerclip.h"
#include "scenario_inventory_capacity.h"
#include "../../weapons/weapon_service.h"
#include "../../buy_menu.h"
#include "../../../buy_menu.hpp"
#include "../../../weapons/scenario_arms_hud.hpp"
#include "../../weapons/ammo_registry.h"
#include "../../weapons/weapon_slots.h"
#include "../../weapons/wpn_cannon.h"
#include "../../weapons/wpn_scenario_arms.h"
#include "game_rules_gate.h"
#include "../../custom/gameplay_settings.h"
#include "../../custom/loot_coin_storage.h"
#include "entity_state.h"
#include "../../../scenario/core/loot_marker.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdlib>
#include <limits>

namespace
{
namespace marker = csol::scenario::loot_marker;
namespace enchant = csol::scenario::enchant;
namespace pickup = enchant::pickup;
bool pickupHalo{};
constexpr const char* EffectModel = "models/ef_special_box01.mdl";
constexpr const char* PickupSound = "zombi/Get_Box.wav";

// SV_RunThink clears nextthink before dispatch. Only a pending receipt
// needs another pass at the next physics update. Zero disables thinking.
float PickupThinkTime()
{
    return std::max(gpGlobals->time, std::numeric_limits<float>::min());
}

std::int16_t SignedShort(int value)
{
    return std::bit_cast<std::int16_t>(static_cast<std::uint16_t>(value));
}

bool CanReceive(CBasePlayer* player)
{
    // Original player vBC checks bit26 for the opaque reward lifecycle.
    return player && !(player->pev->flags & FL_SPECTATOR);
}

bool HumanSurvivor(const CBasePlayer* player)
{
    return player && !player->has_disconnected && player->m_iTeam == CT &&
        player->m_iJoiningState == JOINED && (player->pev->flags & FL_CLIENT) &&
        !(player->pev->flags & (FL_FAKECLIENT | FL_PROXY | FL_DORMANT | FL_KILLME | FL_SPECTATOR));
}

bool CoinDropsEnabled()
{
    return CSOL_CustomFeatureEnabled(csol::scenario::custom::Feature::LootCoins);
}

namespace loot = csol::scenario::loot;
}


// Public supplies have no player owner, expiry ticket or automatic payout.
// Keep their lifecycle separate from the original zbsitem removal callback.
namespace
{
namespace road = csol::scenario::supply;
int roadMessage{};

Vector ToVector(const road::Point& point)
{
    return Vector(point[0], point[1], point[2]);
}

struct RoadTrace
{
    const EHANDLE& player;
    const CSOLScenarioEntityAccess& access;
    Vector eye;
    std::span<const EHANDLE> clips, hazards;
    EHANDLE surface{};
    bool bound{}, worldFloor{};

    bool Clear(const road::Point& a, const road::Point& b) const
    {
        if (!access.Allowed() || !player.Get()) return false;
        TraceResult hit{};
        const auto start = ToVector(a), end = ToVector(b);
        UTIL_TraceHull(start, end, dont_ignore_monsters, human_hull, player.Get(), &hit);
        if (!access.Allowed() || hit.fAllSolid || hit.fStartSolid || hit.flFraction != 1) return false;
        // SV_TouchLinks tests the player's absolute box before the trigger
        // hull. Stay outside even a disabled volume that can be re-enabled
        // by a script after the crate has spawned.
        const auto overlaps = [&](const entvars_t& v) {
            for (int i = 0; i < 3; ++i)
            {
                const float radius = i == 2 ? 37.f : 17.f;
                if (std::max(a[i],b[i]) + radius < v.absmin[i] ||
                    std::min(a[i],b[i]) - radius > v.absmax[i]) return false;
            }
            return true;
        };
        for (const auto& trigger : hazards)
            if (const auto* ed = trigger.Get(); ed && !ed->free && !(ed->v.flags & FL_KILLME) &&
                overlaps(ed->v)) return false;

        // Scenario-only playerclip brushes participate in PM even though the
        // engine's generic hull sweep ignores their SOLID_NOT entities.
        for (const auto& brush : clips)
        {
            auto* ed = brush.Get();
            if (!ed || ed->free || (ed->v.flags & FL_KILLME) || ed->v.solid != SOLID_NOT ||
                ed->v.modelindex <= 0 || !g_engfuncs.pfnTraceModel) return false;
            // ReHLDS links the bounds before its SOLID_NOT early return.
            // A rotated or uninitialised box still needs an exact sweep.
            const auto& v = ed->v;
            if (v.angles == g_vecZero && v.absmin.x < v.absmax.x && v.absmin.y < v.absmax.y &&
                v.absmin.z < v.absmax.z && !overlaps(v)) continue;
            UTIL_TraceModel(start, end, human_hull, ed, &hit);
            if (!access.Allowed() || brush.Get() != ed || hit.fStartSolid ||
                hit.fAllSolid || hit.flFraction != 1) return false;
        }
        return true;
    }
    static bool StaticFloor(edict_t* entity)
    {
        return entity && !entity->free && entity->v.solid == SOLID_BSP &&
            !(entity->v.flags & FL_KILLME) && (FClassnameIs(&entity->v, "worldspawn") ||
                FClassnameIs(&entity->v, "func_wall"));
    }
    bool SolidBelow(const road::Point& a, const road::Point& b) const
    {
        if (!access.Allowed() || !player.Get()) return false;
        const float z = std::min(a[2], b[2]) - .5f;
        TraceResult hit{};
        UTIL_TraceLine(Vector(a[0],a[1],z), Vector(b[0],b[1],z), ignore_monsters, player.Get(), &hit);
        if (!access.Allowed() || !hit.fStartSolid || !hit.fAllSolid ||
            !StaticFloor(hit.pHit) || surface.Get() != hit.pHit) return false;

        // An all-solid trace can stop at the first solid/solid BSP split.
        // Check the interior too, including narrow seams between the probes.
        const float dx = b[0] - a[0], dy = b[1] - a[1];
        const int samples = static_cast<int>(std::ceil(std::sqrt(dx * dx + dy * dy)));
        for (int i = 1; i < samples; ++i)
        {
            const float t = float(i) / samples;
            const Vector p(a[0] + t * dx, a[1] + t * dy, z);
            if (worldFloor)
            {
                if (UTIL_PointContents(p) != CONTENTS_SOLID || !access.Allowed()) return false;
            }
            else
            {
                if (!player.Get()) return false;
                UTIL_TraceLine(p, p, ignore_monsters, player.Get(), &hit);
                if (!access.Allowed() || !hit.fStartSolid || !hit.fAllSolid ||
                    !hit.pHit || hit.pHit != surface.Get()) return false;
            }
        }
        if (!player.Get() || !surface.Get()) return false;
        if (a[2] == b[2])
        {
            // Reject a thin raised brush between nominally level samples.
            const float top = a[2] + .125f;
            UTIL_TraceLine(Vector(a[0],a[1],top), Vector(b[0],b[1],top), ignore_monsters, player.Get(), &hit);
            if (!access.Allowed() || hit.fStartSolid || hit.fAllSolid || hit.flFraction != 1) return false;
        }
        return true;
    }
    bool Support(road::Point& at, float range)
    {
        if (!access.Allowed() || !player.Get()) return false;
        TraceResult hit{};
        const auto start = ToVector(at);
        UTIL_TraceLine(start, start - Vector(0,0,range), ignore_monsters, player.Get(), &hit);
        if (!access.Allowed() || hit.fAllSolid || hit.fStartSolid || !(hit.flFraction < 1) ||
            !(hit.vecPlaneNormal.z >= .7f) || !StaticFloor(hit.pHit)) return false;
        // A narrow switch between the world and a separate floor brush
        // can conceal a lip even when both surfaces look flat in isolation.
        if (!bound)
        {
            surface.Set(hit.pHit);
            bound = true;
            worldFloor = FClassnameIs(&hit.pHit->v, "worldspawn");
        }
        else if (surface.Get() != hit.pHit) return false;
        at[2] = hit.vecEndPos.z;
        if (!std::isfinite(at[2])) return false;
        const auto contents = UTIL_PointContents(hit.vecEndPos + Vector(0,0,1));
        return access.Allowed() && contents == CONTENTS_EMPTY;
    }
    bool Visible(const road::Point& point) const
    {
        if (!access.Allowed() || !player.Get()) return false;
        TraceResult hit{};
        const auto center = ToVector(point) + Vector(0,0,8);
        UTIL_TraceLine(eye, center, ignore_monsters, player.Get(), &hit);
        if (!access.Allowed() || hit.fAllSolid || hit.fStartSolid || hit.flFraction != 1) return false;
        const auto contents = UTIL_PointContents(center);
        return access.Allowed() && contents == CONTENTS_EMPTY;
    }
};

struct BoolGuard
{
    bool& flag;
    explicit BoolGuard(bool& active) : flag(active) { flag = true; }
    ~BoolGuard() { flag = false; }
};

void NotifySupplyWeapon(CBasePlayer& player, int weapon)
{
    if (weapon == csol::scenario_arms::Svd)
    {
        hudtextparms_t gold{};
        gold.channel = 3;
        gold.x = -1.0f;
        gold.y = 0.30f;
        gold.r1 = 255;
        gold.g1 = 215;
        gold.b1 = 0;
        gold.holdTime = 3.0f;
        gold.fadeoutTime = 0.3f;
        UTIL_HudMessage(&player, gold, "【稀有补给】获得英雄武器：强化 SVD EX");
        return;
    }

    // Opening guns have HUD cards but no shop entry. Name the actual
    // granted ID, including a secondary even if the primary stays active.
    const char* title = nullptr;
    for (const auto& card : csol::scenario_arms::Cards)
        if (card.id == weapon) { title = card.title; break; }
    if (!title)
    {
        const auto* item = csol::buy::Find(weapon);
        if (item) title = item->name;
    }
    char message[128];
    if (title) Q_snprintf(message, sizeof(message), "【补给箱】获得武器：%s\n", title);
    else Q_snprintf(message, sizeof(message), "【补给箱】获得武器：#%d\n", weapon);
    ClientPrint(player.pev, HUD_PRINTTALK, message);
}

// Query and commit use the same caps. Never lower boosted values, fill an
// earned special meter, cancel an in-progress reload or mint HE grenades.
bool RoadAmmo(CBasePlayer& player, bool apply)
{
    bool changed{};
    for (const int slot : {PRIMARY_WEAPON_SLOT, PISTOL_SLOT})
        for (auto* item = player.m_rgpPlayerItems[slot]; item; item = item->m_pNext)
        {
            auto* weapon = dynamic_cast<CBasePlayerWeapon*>(item);
            if (!weapon || weapon->m_pPlayer != &player || weapon->pev->owner != player.edict() ||
                (weapon->pev->flags & FL_KILLME)) continue;
            const int ammo = weapon->m_iPrimaryAmmoType;
            if (ammo > 0 && ammo < CSOL_AmmoSlotCount() && !CSOL_ClipAmmo(weapon))
            {
                const int cap = weapon->iMaxAmmo1();
                if (cap > 0 && CSOL_AmmoCount(player, ammo) < cap)
                {
                    if (!apply) return true;
                    CSOL_SetAmmoCount(player, ammo, cap);
                    changed |= CSOL_AmmoCount(player, ammo) == cap;
                }
            }
            const int maxClip = weapon->iMaxClip();
            if (weapon->m_iClip >= 0 && weapon->m_iClip < maxClip && !weapon->m_fInSpecialReload)
            {
                if (!apply) return true;
                weapon->m_iClip = maxClip;
                changed = true;
            }
            const int grenades = CSOL_SvdGrenades(*weapon);
            if (grenades >= 0 && grenades < csol::scenario_arms::SvdGrenadeCapacity)
            {
                if (!apply) return true;
                changed |= CSOL_RefillSvdGrenades(*weapon);
            }
        }
    if (changed) CSOL_UpdateWeaponInventory(&player);
    return changed;
}
}

class CCSOLRoadSupply final : public CBaseEntity
{
public:
    void Spawn() override
    {
        pev->movetype = MOVETYPE_NONE;
        pev->solid = SOLID_TRIGGER;
        SET_MODEL(edict(), road::BoxModel);
        UTIL_SetSize(pev, Vector(-13,-23,0), Vector(13,17,18));
        SetTouch(nullptr);
        SetThink(nullptr);
    }
    void OnDestroy() override
    {
        auto owner = std::move(m_owner);
        if (owner)
        {
            owner->m_markersDirty = true;
            --owner->m_registered;
        }
        m_receipt.reset();
        CBaseEntity::OnDestroy();
    }
    void EXPORT Pickup(CBaseEntity* other);
    void EXPORT CheckCredit();
private:
    friend class CCSOLScenarioDrops;
    std::shared_ptr<CCSOLScenarioDrops> m_owner;
    std::shared_ptr<const loot::PickupReceipt> m_receipt;
    EHANDLE m_creditRecipient;
    std::uint64_t m_creditGeneration{};
    int m_creditLife{};
    std::uint64_t m_round{};
    float m_retry{};
    bool m_claimed{};
    void Finish();
};
LINK_ENTITY_TO_CLASS(csol_road_supply, CCSOLRoadSupply, CCSEntity)

bool CCSOLScenarioDrops::SupplyCurrent(std::uint64_t round) const
{
    auto* rules = dynamic_cast<CHalfLifeMultiplay*>(g_pGameRules);
    return Active() && !m_removing && m_supplyClock.active && round == m_supplyClock.round &&
        m_session->Map().RoundGeneration() == round && rules && rules->IsGameStarted() &&
        !rules->IsFreezePeriod() && !rules->m_bRoundTerminating;
}

void CCSOLScenarioDrops::ClearSupplies()
{
    m_supplyClock = {};
    m_hazardsReady = false;
    const auto boxes = m_supplies;
    m_supplies = {};
    m_markersDirty = true;
    for (const auto& handle : boxes)
    {
        if (!SameMap()) return;
        auto* box = dynamic_cast<CCSOLRoadSupply*>(handle.Get<CBaseEntity>());
        if (!box || box->m_owner.get() != this || box->pev->flags & FL_KILLME) continue;
        box->SetTouch(nullptr);
        box->SetThink(nullptr);
        UTIL_Remove(box);
    }
}

void CCSOLScenarioDrops::PublishSupplies()
{
    if (!roadMessage || !m_markersDirty || !Active()) return;
    road::Snapshot snapshot;
    for (const auto& handle : m_supplies)
    {
        const auto* box = dynamic_cast<CCSOLRoadSupply*>(handle.Get<CBaseEntity>());
        if (!box || box->m_claimed || box->m_receipt || box->m_owner.get() != this || box->pev->flags & FL_KILLME) continue;
        const auto& pos = box->pev->origin;
        snapshot.boxes[snapshot.count++] = {pos.x, pos.y, pos.z};
    }
    m_markersDirty = false;
    MESSAGE_BEGIN(MSG_ALL, roadMessage);
    WRITE_BYTE(static_cast<int>(snapshot.count));
    for (std::size_t i = 0; i < snapshot.count; ++i)
        for (float value : snapshot.boxes[i]) WRITE_LONG(static_cast<int>(value * 8));
    MESSAGE_END();
}

void CCSOLScenarioDrops::UpdateSupplies(bool combat)
{
    if (!roadMessage || !Active() || Busy() || !gpGlobals || !std::isfinite(gpGlobals->time)) return;
    const auto keep = shared_from_this();
    BoolGuard guard(m_searching);
    const auto round = m_session->Map().RoundGeneration();
    if (m_supplyClock.active && (!combat || m_supplyClock.round != round)) ClearSupplies();
    if (!Active() || m_session->Map().RoundGeneration() != round) return;
    m_supplyClock.Begin(round, combat);
    const auto now = gpGlobals->time;
    if (m_supplyClock.Due(now) && SupplyCurrent(round) && g_engfuncs.pfnRandomLong)
    {
        auto index = m_supplies.size();
        for (std::size_t i = 0; i < m_supplies.size(); ++i)
        {
            auto* box = dynamic_cast<CCSOLRoadSupply*>(m_supplies[i].Get<CBaseEntity>());
            if (!box || box->m_owner.get() != this || box->pev->flags & FL_KILLME)
            { index = i; break; }
        }
        if (index == m_supplies.size() || SpawnSupply(index, round))
        {
            if (!SupplyCurrent(round)) return;
            const int delay = RANDOM_LONG(road::MinInterval, road::MaxInterval);
            if (!SupplyCurrent(round)) return;
            m_supplyClock.Schedule(now, delay);
        }
        else if (SupplyCurrent(round)) m_supplyClock.Blocked(now);
    }
    if (m_markersDirty) PublishSupplies();
}

bool CCSOLScenarioDrops::SpawnSupply(std::size_t slot, std::uint64_t round)
{
    const auto access = m_session->Map().EntityAccess();
    const auto nav = m_session->ScenarioNavigation();
    if (!nav || !nav->World().Ready() || !g_engfuncs.pfnTraceHull || !g_engfuncs.pfnTraceLine ||
        !g_engfuncs.pfnPointContents || !g_engfuncs.pfnPEntityOfEntIndex ||
        gpGlobals->maxClients < 1 || gpGlobals->maxClients > 32) return false;
    const auto graph = nav->World().Generation();
    const auto runtime = CSOL_ScenarioRuntimeForAccess(access.get());
    if (!runtime || runtime->drops.get() != this || !runtime->playerClips) return false;
    const auto clips = runtime->playerClips;
    const auto valid = [&] { return SupplyCurrent(round) && nav->World().Ready() &&
        nav->World().Generation() == graph && runtime->playerClips == clips; };
    CCSOLScenarioPlayerClips::WalkClips obstacles;
    if (!clips->GetWalkClips(obstacles) || !valid()) return false;
    // Trigger brushes are not part of TraceHull. Enumerate authored
    // volumes once per round and retain serial-checked handles only.
    if (!m_hazardsReady)
    {
        m_supplyHazards.clear();
        for (const char* name : {"trigger_hurt", "trigger_push", "trigger_teleport",
                                 "trigger_changelevel", "trigger_nextmap"})
        {
            CBaseEntity* cursor{};
            for (;;)
            {
                const auto result = CSOL_LookupScenarioEntity(cursor, name, access);
                if (!result.valid || !valid()) return false;
                if (!result.entity) break;
                if (result.entity == cursor || m_supplyHazards.size() >= std::size_t(gpGlobals->maxEntities))
                    return false;
                cursor = result.entity;
                m_supplyHazards.emplace_back(cursor);
            }
        }
        m_hazardsReady = true;
    }
    const auto soundMessage = m_session->Messages().MessageId();
    if (soundMessage < 64 || soundMessage > 255 || !g_engfuncs.pfnMessageBegin ||
        !g_engfuncs.pfnWriteByte || !g_engfuncs.pfnWriteLong || !g_engfuncs.pfnMessageEnd) return false;
    std::array<EHANDLE, 32> team{};
    int count{};
    for (int i = 1; i <= gpGlobals->maxClients; ++i)
    {
        auto* player = dynamic_cast<CBasePlayer*>(CSOL_ScenarioPlayerEntity(i, access));
        if (!valid()) return false;
        if (HumanSurvivor(player) && player->IsAlive() && (player->pev->flags & FL_ONGROUND) &&
            m_players->Find(EHANDLE(player))) team[count++] = player;
    }
    if (!count) return false;
    const int first = RANDOM_LONG(0, count - 1);
    if (!valid() || first < 0 || first >= count) return false;
    Vector position;
    bool found{};
    // Work is bounded even in a sealed spawn room. The first ray follows
    // the player's facing and subsequent rays spread over the forward arc.
    for (int attempt = 0; attempt < 4 && !found; ++attempt)
    {
        const auto& who = team[(first + attempt) % count];
        int distance = RANDOM_LONG(144, 352);
        if (!valid()) return false;
        const int turn = attempt ? RANDOM_LONG(-68,68) : 0;
        if (!valid() || distance < 144 || distance > 352 || turn < -68 || turn > 68) return false;
        auto* player = dynamic_cast<CBasePlayer*>(who.Get<CBaseEntity>());
        if (!HumanSurvivor(player) || !player->IsAlive() || !(player->pev->flags & FL_ONGROUND) ||
            player->pev->movetype == MOVETYPE_NOCLIP || !m_players->Find(who)) continue;
        auto& v = *player->pev;
        const auto feet = v.origin + Vector(0,0,v.mins.z + 1);
        auto* from = nav->World().AreaAt(feet, 18.f);
        if (!from || !std::isfinite(v.v_angle.y)) continue;
        const float yaw = (v.v_angle.y + turn) * (3.14159265358979323846f / 180.f);
        RoadTrace traces{who, *access, v.origin + v.view_ofs,
            std::span(obstacles.entities).first(obstacles.count), m_supplyHazards};
        road::Point floor{};
        const road::Point start{v.origin.x, v.origin.y, v.origin.z + v.mins.z + 36.125f};
        const bool walkable = road::Road(traces, start, std::cos(yaw) * distance, std::sin(yaw) * distance, floor);
        if (!valid()) return false;
        if (!walkable || who.Get<CBaseEntity>() != player || !HumanSurvivor(player) ||
            !player->IsAlive() || !(v.flags & FL_ONGROUND) ||
            (v.origin + Vector(0,0,v.mins.z + 1) - feet).LengthSquared() != 0) continue;
        position = ToVector(floor);
        // A valid area on the other side of a one-way link is insufficient.
        // Check the actual floor layer and route in the player's direction.
        const auto& world = nav->World();
        auto* to = world.AreaAt(position + Vector(0,0,1), 18.f);
        if (!to || !world.CanWalkTo(from, to, position)) continue;
        found = true;
        for (const auto& handle : m_supplies)
            if (auto* existing = handle.Get<CBaseEntity>(); existing && !(existing->pev->flags & FL_KILLME) &&
                (existing->pev->origin - position).LengthSquared() < 96.f * 96.f) found = false;
    }
    if (!found || !valid()) return false;
    auto* entity = CREATE_NAMED_ENTITY(MAKE_STRING("csol_road_supply"));
    if (!SameMap() || !entity || entity->free) return false;
    const EHANDLE handle(entity);
    if (FNullEnt(entity) || !SameMap()) return false;
    auto* box = dynamic_cast<CCSOLRoadSupply*>(handle.Get<CBaseEntity>());
    const auto discard = [&]()
    {
        if (SameMap())
        {
            if (auto* live = handle.Get<CBaseEntity>(); live && live == box && !(live->pev->flags & FL_KILLME))
                UTIL_Remove(live);
            else if (!box && handle.Get() && !handle.Get()->pvPrivateData) REMOVE_ENTITY(handle.Get());
        }
        return false;
    };
    if (!valid() || !box) return discard();
    entity->v.origin = position;
    entity->v.angles = g_vecZero;
    entity->v.owner = nullptr;
    const int spawned = DispatchSpawn(entity);
    if (!valid() || spawned < 0 || handle.Get<CBaseEntity>() != box || box->pev->flags & FL_KILLME) return discard();
    UTIL_SetOrigin(box->pev, position);
    if (!valid() || handle.Get<CBaseEntity>() != box || box->pev->flags & FL_KILLME) return discard();
    box->m_owner = shared_from_this();
    box->m_round = round;
    ++m_registered;
    m_supplies[slot] = handle;
    m_markersDirty = true;
    box->SetTouch(&CCSOLRoadSupply::Pickup);
    // MP 114BCBF4 / client 02810834. Only the creation event plays a cue.
    // Later marker snapshots (including rejoin) carry no audio instruction.
    MESSAGE_BEGIN(MSG_BROADCAST, soundMessage, nullptr, static_cast<edict_t*>(nullptr));
    WRITE_BYTE(road::SoundOpcode);
    WRITE_BYTE(road::SpawnCue);
    MESSAGE_END();
    return true;
}

void CCSOLRoadSupply::Finish()
{
    m_claimed = true;
    SetTouch(nullptr);
    SetThink(nullptr);
    m_owner->m_markersDirty = true;
    UTIL_Remove(this);
}

void CCSOLRoadSupply::CheckCredit()
{
    auto owner = m_owner;
    CSOLScenarioSdkScope scope(CSOL_ScenarioOwnerRules(owner ? owner->m_session.get() : nullptr));
    if (!owner || !scope.Current() || !owner->SupplyCurrent(m_round) || !m_receipt || m_claimed) return;
    if (m_receipt->state == loot::PickupState::Saving)
    {
        pev->nextthink = PickupThinkTime();
        return;
    }
    const bool saved = m_receipt->state == loot::PickupState::Saved;
    const auto user = m_creditRecipient;
    const auto generation = m_creditGeneration;
    const int life = m_creditLife;
    m_creditRecipient = EHANDLE{};
    m_receipt.reset();
    if (saved)
    {
        Finish();
        auto* player = scope.Current() ? owner->Recipient(user, generation) : nullptr;
        if (HumanSurvivor(player) && player->IsAlive() && player->m_iNumSpawns == life)
            EMIT_SOUND_DYN(player->edict(), CHAN_ITEM, PickupSound, 1.0f, 0.8f, 0, 100);
        return;
    }
    pev->effects &= ~EF_NODRAW;
    owner->m_markersDirty = true;
    SetThink(nullptr);
    SetTouch(&CCSOLRoadSupply::Pickup);
}

void CCSOLRoadSupply::Pickup(CBaseEntity* other)
{
    const auto owner = m_owner;
    const auto round = m_round;
    CSOLScenarioSdkScope scope(CSOL_ScenarioOwnerRules(owner ? owner->m_session.get() : nullptr));
    if (!owner || !scope.Current() || owner->Busy() || !owner->SupplyCurrent(round) ||
        m_receipt || m_claimed || (pev->flags & FL_KILLME) || gpGlobals->time < m_retry ||
        !g_engfuncs.pfnRandomLong) return;
    auto* player = dynamic_cast<CBasePlayer*>(other);
    if (!HumanSurvivor(player) || !player->IsAlive()) return;
    const EHANDLE self(this), user(player);
    const auto state = owner->m_players->Find(user);
    if (!state) return;
    const auto generation = state->generation;
    const int life = player->m_iNumSpawns;
    BoolGuard claim(owner->m_claiming);
    const auto live = [&] {
        return scope.Current() && owner->SupplyCurrent(round) &&
            self.Get<CBaseEntity>() == this && !(pev->flags & FL_KILLME) && !m_claimed;
    };
    const auto recipient = [&] {
        return scope.Current() && owner->Recipient(user, generation) == player &&
            player->m_iNumSpawns == life && HumanSurvivor(player) && player->IsAlive();
    };
    const auto current = [&] { return live() && recipient(); };
    // Touch can be called repeatedly in the same frame or reenter through
    // a purchase hook. No nested pickup or account write may win the race.
    m_retry = gpGlobals->time + .5f;
    const auto armor = float(CSOL_PlayerArmorCapacity(player));
    if (!current()) return;
    const auto health = player->pev->max_health;
    const auto canHeal = [&] {
        return player->pev->health < health && !enchant::fx::HealthLocked(*player);
    };
    road::Choices choices;
    using Kind = road::Reward;
    choices.Offer(Kind::Ammo, RoadAmmo(*player, false));
    if (!current()) return;
    choices.Offer(Kind::HealthArmor, player->pev->armorvalue < armor || canHeal());
    const auto guns = CSOL_SupplyGuns(*player);
    if (!current()) return;
    choices.Offer(Kind::Weapon, guns.count > 0);
    const auto limits = CSOL_ReadLootCoinRange(owner->m_session->Difficulty().SelectedRow());
    const auto balance = owner->CoinBalance(*player);
    if (!current()) return;
    choices.Offer(Kind::Coins, limits[0] > 0 && limits[1] >= limits[0] && balance &&
        *balance <= 9'000'000'000'000'000LL - limits[1]);
    if (!choices.count) return;
    const auto reward = choices.Pick(RANDOM_LONG(1, choices.count));
    if (!current()) return;
    bool granted{};
    bool armorOnly{};
    int credited{};
    int weapon{};
    switch (reward)
    {
    case Kind::Ammo:
        granted = RoadAmmo(*player, true);
        break;
    case Kind::HealthArmor:
        if (canHeal()) player->pev->health = health;
        else if (!(player->pev->armorvalue < armor)) return;
        else armorOnly = player->pev->health < health;
        if (player->pev->armorvalue < armor)
        {
            player->pev->armorvalue = armor;
            player->m_iKevlar = ARMOR_VESTHELM;
        }
        granted = true;
        break;
    case Kind::Weapon:
    {
        const road::WeaponDraw draw(guns.ids.data(), guns.count, csol::scenario_arms::Svd);
        const int index = draw.Index(RANDOM_LONG(0, draw.Tickets() - 1));
        if (!current() || index < 0 || index >= guns.count) return;
        weapon = guns.ids[index];
        struct Grant { CBasePlayer* player; int weapon; } grant{player,weapon};
        granted = CSOL_WithInternalWeaponGrant(*player, +[](void* data)
        {
            const auto& request = *static_cast<const Grant*>(data);
            return CSOL_DeliverScenarioWeapon(request.player,request.weapon);
        }, &grant);
        break;
    }
    case Kind::Coins:
    {
        const int amount = RANDOM_LONG(limits[0], limits[1]);
        if (!current() || amount < limits[0] || amount > limits[1]) return;
        if (loot::Persistent())
        {
            auto receipt = loot::Credit(*player, owner->m_session->Map().EntityAccess(), amount,
                loot::PickupSource::RoadSupply);
            if (!receipt || !live()) return;
            m_receipt = std::move(receipt);
            m_creditRecipient = user;
            m_creditGeneration = generation;
            m_creditLife = life;
            pev->effects |= EF_NODRAW;
            owner->m_markersDirty = true;
            SetTouch(nullptr);
            SetThink(&CCSOLRoadSupply::CheckCredit);
            pev->nextthink = PickupThinkTime();
            return;
        }
        credited = owner->CreditLocal(*player, amount).value_or(0);
        granted = credited > 0;
        break;
    }
    default: return;
    }
    if (!granted || !live()) return;
    const bool notify = recipient();
    Finish();
    if (!notify || !recipient()) return;
    EMIT_SOUND_DYN(player->edict(), CHAN_ITEM, PickupSound, 1.0f, 0.8f, 0, 100);
    if (!recipient()) return;
    switch (reward)
    {
    case Kind::Ammo: ClientPrint(player->pev, HUD_PRINTTALK, "【补给箱】主副武器弹药已补满\n"); break;
    case Kind::HealthArmor:
        ClientPrint(player->pev, HUD_PRINTTALK, armorOnly ?
            "【补给箱】护甲已补满\n" : "【补给箱】生命值与护甲已补满\n");
        break;
    case Kind::Weapon: NotifySupplyWeapon(*player, weapon); break;
    case Kind::Coins: loot::NotifyCredit(*player, credited, loot::PickupSource::RoadSupply); break;
    default: break;
    }
}

// Personal zbsitem tickets belong to one owner. Each cooperative pickup has
// its own connection-aware ledger and never submits an opaque item reward.
class CCSOLEnchantPickup final : public CBaseEntity
{
public:
    void Spawn() override
    {
        // Keep the class inert until the owner has fenced every spawn callback.
        pev->movetype = MOVETYPE_NONE;
        pev->solid = SOLID_NOT;
        pev->effects |= EF_NODRAW;
        pev->nextthink = PickupThinkTime();
    }
    void OnDestroy() override
    {
        // Private SDK allocations are released without a C++ destructor.
        auto owner = std::move(m_owner);
        for (auto& receipt : m_receipts) receipt.reset();
        if (owner) --owner->m_registered;
        CBaseEntity::OnDestroy();
    }
    int ObjectCaps() override { return Current() ? FCAP_IMPULSE_USE : 0; }
    void Use(CBaseEntity* actor, CBaseEntity* caller, USE_TYPE type, float value) override
    {
        if (actor && actor == caller && type == USE_SET && value == 1) Touch(actor);
    }
    void Touch(CBaseEntity* other) override;
    void Think() override;
    bool Available(edict_t& viewer) const;

private:
    friend class CCSOLScenarioDrops;
    bool Current() const
    {
        return m_owner && m_owner->Active() && !(pev->flags & FL_KILLME) &&
            m_epoch == m_owner->m_pickupGeneration && m_owner->m_pickups[m_slot].Get<CBaseEntity>() == this &&
            gpGlobals && gpGlobals->time < m_deadline && enchant::Enabled() && (!m_coins || CoinDropsEnabled());
    }
    void RetireIfClaimed();
    std::shared_ptr<CCSOLScenarioDrops> m_owner;
    pickup::Claims m_claims;
    std::array<std::shared_ptr<const loot::PickupReceipt>, 33> m_receipts;
    std::array<float, 33> m_retry{};
    std::uint64_t m_epoch{}, m_serial{};
    std::size_t m_slot{};
    float m_deadline{}, m_nextScan{};
    int m_coins{};
};
LINK_ENTITY_TO_CLASS(zbs_enchant_core, CCSOLEnchantPickup, CCSEntity)
LINK_ENTITY_TO_CLASS(zbs_enchant_bounty, CCSOLEnchantPickup, CCSEntity)

bool CCSOLEnchantPickup::Available(edict_t& viewer) const
{
    if (!Current()) return false;
    const auto* player = dynamic_cast<const CBasePlayer*>(static_cast<const CBaseEntity*>(viewer.pvPrivateData));
    if (!HumanSurvivor(player) || player->pev->deadflag != DEAD_NO || player->pev->health <= 0) return false;
    const auto state = m_owner->m_players->Find(EHANDLE(&viewer));
    return state && m_claims.Open(state->slot, state->generation);
}

void CCSOLEnchantPickup::RetireIfClaimed()
{
    if (m_claims.Pending() || !m_claims.AnyClaimed()) return;
    const auto owner = m_owner;
    const EHANDLE self(this);
    m_nextScan = gpGlobals->time + 1;
    for (int index = 1; index <= gpGlobals->maxClients; ++index)
    {
        const auto* ed = INDEXENT(index);
        if (!owner->Active() || self.Get<CBaseEntity>() != this || !Current()) return;
        if (!ed || ed->free || !ed->pvPrivateData) continue;
        const auto* player = dynamic_cast<const CBasePlayer*>(static_cast<const CBaseEntity*>(ed->pvPrivateData));
        // A temporarily dead teammate may still claim its share after respawn.
        if (!player || player->has_disconnected || player->m_iTeam != CT || player->m_iJoiningState != JOINED ||
            !(ed->v.flags & FL_CLIENT) || (ed->v.flags & (FL_FAKECLIENT | FL_PROXY | FL_DORMANT | FL_KILLME))) continue;
        if (const auto* state = owner->m_players->Find(EHANDLE(ed), index);
            state && !m_claims.Claimed(index, state->generation)) return;
    }
    UTIL_Remove(this);
}

void CCSOLEnchantPickup::Touch(CBaseEntity* other)
{
    auto* player = dynamic_cast<CBasePlayer*>(other);
    if (!HumanSurvivor(player) || !player->IsAlive() || !Current() || m_owner->Busy() ||
        !g_engfuncs.pfnTraceLine) return;
    const auto owner = m_owner;
    CSOLScenarioSdkScope scope(CSOL_ScenarioOwnerRules(owner->m_session.get()));
    if (scope.Scenario() && !scope.Current()) return;
    const EHANDLE who(player), self(this);
    const auto state = owner->m_players->Find(who);
    if (!state || !m_claims.Open(state->slot, state->generation)) return;
    const int slot = state->slot;
    const auto generation = state->generation;
    const auto now = gpGlobals->time;
    const float distance = (player->pev->origin - pev->origin).LengthSquared();
    if (now < m_retry[slot] || !(distance <= MAX_PLAYER_USE_RADIUS * MAX_PLAYER_USE_RADIUS)) return;
    const auto valid = [&] {
        return owner->Active() && self.Get<CBaseEntity>() == this && Current() &&
            (!scope.Scenario() || scope.Current());
    };
    BoolGuard busy(owner->m_claiming);
    // PlayerUse does not universally check walls. AABB Touch can also span
    // thin glass. Both entry points share the same line and identity checks.
    TraceResult hit{};
    UTIL_TraceLine(player->pev->origin + player->pev->view_ofs, pev->origin,
        ignore_monsters, player->edict(), &hit);
    if (!valid() || hit.fAllSolid || hit.fStartSolid || hit.flFraction != 1 ||
        owner->Recipient(who, generation) != player || !HumanSurvivor(player) || !player->IsAlive() ||
        !m_claims.Begin(slot, generation)) return;

    if (m_coins && loot::Persistent())
    {
        auto receipt = loot::Credit(*player, owner->m_session->Map().EntityAccess(),
            m_coins, loot::PickupSource::Personal);
        if (!valid()) return;
        if (receipt)
        {
            m_receipts[slot] = std::move(receipt);
            pev->nextthink = PickupThinkTime();
            return;
        }
        m_claims.Finish(slot, false);
        m_retry[slot] = now + .5f;
        return;
    }
    const int credited = m_coins ? owner->CreditLocal(*player, m_coins).value_or(0) : 0;
    const bool granted = m_coins ? credited > 0 : enchant::GrantCore(*player);
    if (!valid()) return;
    m_claims.Finish(slot, granted);
    if (!granted)
    {
        m_retry[slot] = now + .5f;
        return;
    }
    if (credited) loot::NotifyCredit(*player, credited, loot::PickupSource::Personal);
    if (valid()) RetireIfClaimed();
}

void CCSOLEnchantPickup::Think()
{
    const auto owner = m_owner;
    CSOLScenarioSdkScope scope(CSOL_ScenarioOwnerRules(owner ? owner->m_session.get() : nullptr));
    if (scope.Scenario() && !scope.Current()) return;
    if (!Current())
    {
        if ((!owner || owner->SameMap()) && !(pev->flags & FL_KILLME)) UTIL_Remove(this);
        return;
    }
    const auto now = gpGlobals->time;
    bool changed{};
    for (auto bits = m_claims.Pending(); bits; bits &= bits - 1)
    {
        const int slot = 1 + std::countr_zero(bits);
        auto& receipt = m_receipts[slot];
        if (!receipt || receipt->state == loot::PickupState::Saving) continue;
        const bool saved = receipt->state == loot::PickupState::Saved;
        m_claims.Finish(slot, saved);
        if (!saved) m_retry[slot] = now + .5f;
        receipt.reset();
        changed = true;
    }
    pev->nextthink = m_claims.Pending() ? PickupThinkTime() : std::min(m_deadline, now + 1);
    if (changed || now >= m_nextScan) RetireIfClaimed();
}

void CCSOLScenarioDrops::ClearEnchantItems()
{
    if (m_clearingPickups) return;
    auto keep = shared_from_this();
    BoolGuard busy(m_clearingPickups);
    ++m_pickupGeneration;
    const auto handles = m_pickups;
    m_pickups = {};
    for (const auto& handle : handles)
    {
        if (!SameMap()) return;
        auto* item = dynamic_cast<CCSOLEnchantPickup*>(handle.Get<CBaseEntity>());
        if (item && item->m_owner.get() == this && !(item->pev->flags & FL_KILLME))
            UTIL_Remove(item);
    }
}

bool CCSOLScenarioDrops::DropEnchantCore(CSOLMonsterDeathCall& call)
{
    return call.CombatDeath() && SpawnEnchantItem(&call, nullptr, 0);
}

bool CCSOLScenarioDrops::SpawnTestCore(CBasePlayer& at)
{
    return SpawnEnchantItem(nullptr, &at, 0);
}

bool CCSOLScenarioDrops::SpawnBounty(CBasePlayer& at, int coins)
{
    return coins > 0 && coins <= 1000 && CoinDropsEnabled() && SpawnEnchantItem(nullptr, &at, coins);
}

void CCSOLScenarioDrops::RiftLoot(CBasePlayer& player, const Vector& at)
{
    const auto epoch = m_pickupGeneration;
    const EHANDLE recipient(&player);
    const auto valid = [&] {
        return Active() && m_pickupGeneration == epoch && recipient.Get<CBasePlayer>() == &player &&
            HumanSurvivor(&player) && player.IsAlive();
    };
    if (!valid()) return;
    if (!SpawnEnchantItem(nullptr, &player, 0, &at) && valid())
        ALERT(at_warning, "[Raid] Could not place the rift core.\n");
    constexpr int offsets[][2] = {{52,0},{26,45},{-26,45},{-52,0},{-26,-45},{26,-45}};
    for (const auto& offset : offsets)
    {
        if (!valid() || !CoinDropsEnabled()) return;
        const Vector point = at + Vector(offset[0], offset[1], 12);
        if (!SpawnEnchantItem(nullptr, &player, 3, &point)) return;
    }
}

bool CCSOLScenarioDrops::PlaceEnchantItem(CSOLMonsterDeathCall* call, const EHANDLE& at, Vector& result,
    const Vector* requested)
{
    const auto epoch = m_pickupGeneration;
    const auto valid = [&] {
        return Active() && m_pickupGeneration == epoch && (call ? call->Current() != nullptr : at.Get() != nullptr);
    };
    if (!g_engfuncs.pfnTraceLine || !g_engfuncs.pfnTraceHull || !g_engfuncs.pfnPointContents || !valid())
        return false;
    const auto access = m_session->Map().EntityAccess();
    const auto runtime = CSOL_ScenarioRuntimeForAccess(access.get());
    CCSOLScenarioPlayerClips::WalkClips obstacles;
    if (runtime && runtime->playerClips)
    {
        const auto clips = runtime->playerClips;
        if (!clips->GetWalkClips(obstacles) || !valid() || runtime->playerClips != clips) return false;
    }

    // Position owns the original navigation fallback. Never place on nav data
    // alone: the monster may be above a pit or inside a player-only clip.
    const auto safe = [&](const Vector& point, edict_t* ignore) {
        if (!std::isfinite(point.x) || !std::isfinite(point.y) || !std::isfinite(point.z)) return false;
        TraceResult hit{};
        const auto top = point + Vector(0, 0, 4);
        UTIL_TraceLine(top, top - Vector(0, 0, 8192), ignore_monsters, ignore, &hit);
        if (!valid() || hit.fAllSolid || hit.fStartSolid || !(hit.flFraction < 1) ||
            !(hit.vecPlaneNormal.z >= .7f) || !RoadTrace::StaticFloor(hit.pHit)) return false;
        const auto center = hit.vecEndPos + Vector(0, 0, pickup::Height);
        if (!std::isfinite(center.x) || !std::isfinite(center.y) || !std::isfinite(center.z) ||
            UTIL_PointContents(center) != CONTENTS_EMPTY || !valid() ||
            UTIL_PointContents(hit.vecEndPos + Vector(0,0,1)) != CONTENTS_EMPTY || !valid()) return false;
        // head_hull is CS's crouching player. Its bounds include the entire
        // trigger. Static BSP and player-only brushes must both be clear.
        UTIL_TraceHull(center, center, ignore_monsters, head_hull, ignore, &hit);
        if (!valid() || hit.fAllSolid || hit.fStartSolid || hit.flFraction != 1) return false;
        for (std::size_t i = 0; i < obstacles.count; ++i)
        {
            auto* brush = obstacles.entities[i].Get();
            if (!brush || !g_engfuncs.pfnTraceModel) return false;
            UTIL_TraceModel(center, center, head_hull, brush, &hit);
            if (!valid() || brush != obstacles.entities[i].Get() || hit.fAllSolid || hit.fStartSolid ||
                hit.flFraction != 1) return false;
        }
        result = center;
        return true;
    };
    if (!call)
    {
        if (requested && safe(*requested, at.Get())) return true;
        return valid() && safe(at.Get()->v.origin, at.Get());
    }

    const auto source = call->Current()->pev->origin;
    Vector anchor;
    if (std::isfinite(source.x) && std::isfinite(source.y) && std::isfinite(source.z) &&
        Position(*call, source, {}, 0, anchor) && valid() && safe(anchor, call->Current()->edict())) return true;
    // A moving or outsized boss can die on the edge of a ledge. Try the
    // actual origin and a short ring before falling back to a survivor.
    constexpr int offsets[][2] = {{0,0},{32,0},{0,32},{-32,0},{0,-32},{32,32},{-32,32},{32,-32},{-32,-32}};
    for (const auto& offset : offsets)
    {
        if (!valid()) return false;
        if (safe(source + Vector(offset[0], offset[1], 0), call->Current()->edict())) return true;
    }
    for (int index = 1; index <= gpGlobals->maxClients; ++index)
    {
        if (!valid()) return false;
        auto* player = dynamic_cast<CBasePlayer*>(CSOL_ScenarioPlayerEntity(index, access));
        if (!valid()) return false;
        if (HumanSurvivor(player) && player->IsAlive() && m_players->Find(EHANDLE(player), index) &&
            safe(player->pev->origin, player->edict())) return true;
    }
    return false;
}

bool CCSOLScenarioDrops::SpawnEnchantItem(CSOLMonsterDeathCall* call, CBasePlayer* at, int coins, const Vector* point)
{
    if (!enchant::Enabled() || !Active() || Busy() || !gpGlobals || !std::isfinite(gpGlobals->time) ||
        (call && (!call->BelongsTo(m_session->Map()) || !call->Current()))) return false;
    const auto keep = shared_from_this();
    const EHANDLE player(at);
    const auto state = at ? m_players->Find(player) : nullptr;
    const auto generation = state ? state->generation : 0;
    const auto epoch = m_pickupGeneration;
    const auto valid = [&] {
        if (!Active() || epoch != m_pickupGeneration || !enchant::Enabled()) return false;
        if (call) return call->Current() != nullptr;
        return Recipient(player, generation) == at && HumanSurvivor(at) && at->IsAlive();
    };
    BoolGuard spawning(m_spawningPickup);
    Vector position;
    if (!valid() || !PlaceEnchantItem(call, player, position, point) || !valid()) return false;
    const float lifetime = coins ? 30.f : enchant::CoreSeconds();
    const int limit = coins ? pickup::MaxBags : enchant::CoreLimit();
    static_assert(pickup::MaxCores == pickup::MaxBags);
    if (!std::isfinite(lifetime) || lifetime <= 0 || limit < 1 || limit > pickup::MaxCores) return false;
    auto* entity = CREATE_NAMED_ENTITY(MAKE_STRING(coins ? pickup::BountyClass : pickup::CoreClass));
    if (!SameMap() || !entity || entity->free) return false;
    const EHANDLE handle(entity);
    if (FNullEnt(entity) || !SameMap()) return false;
    auto* item = dynamic_cast<CCSOLEnchantPickup*>(handle.Get<CBaseEntity>());
    const auto discard = [&] {
        if (SameMap())
        {
            if (auto* live = handle.Get<CBaseEntity>(); live && live == item && !(live->pev->flags & FL_KILLME))
                UTIL_Remove(live);
            else if (!item && handle.Get() && !handle.Get()->pvPrivateData) REMOVE_ENTITY(handle.Get());
        }
        return false;
    };
    const auto ready = [&] {
        return valid() && item && handle.Get<CBaseEntity>() == item && !(item->pev->flags & FL_KILLME);
    };
    if (!ready()) return discard();
    entity->v.origin = position;
    entity->v.owner = nullptr;
    if (DispatchSpawn(entity) < 0 || !ready()) return discard();
    const bool halo = !coins && pickupHalo;
    SET_MODEL(entity, halo ? marker::Sprite : marker::BoxModel);
    if (!ready()) return discard();
    const auto color = coins ? pickup::BountyColor : pickup::CoreColor;
    entity->v.rendercolor = Vector(color.r, color.g, color.b);
    entity->v.renderfx = halo ? kRenderFxNone : kRenderFxGlowShell;
    entity->v.rendermode = halo ? kRenderTransAdd : kRenderNormal;
    entity->v.renderamt = halo ? 150 : 8;
    entity->v.scale = halo ? .22f : 1.f;
    entity->v.solid = SOLID_TRIGGER;
    UTIL_SetSize(&entity->v, Vector(-15,-15,-18), Vector(15,15,18));
    if (!ready()) return discard();
    UTIL_SetOrigin(&entity->v, position);
    if (!ready()) return discard();

    // Keep the old item if a new candidate fails any of the engine callbacks.
    // A lowered live limit evicts the oldest entries, independent of slot.
    const std::size_t base = coins ? pickup::MaxCores : 0;
    std::array<std::uint64_t, pickup::MaxCores> serials{};
    int occupied{};
    for (std::size_t i = 0; i < serials.size(); ++i)
    {
        const auto* old = dynamic_cast<const CCSOLEnchantPickup*>(m_pickups[base + i].Get<CBaseEntity>());
        if (!old || (old->pev->flags & FL_KILLME)) continue;
        serials[i] = old->m_serial;
        ++occupied;
    }
    while (occupied >= limit)
    {
        const auto oldest = pickup::Oldest(serials);
        if (oldest >= serials.size()) return discard();
        if (auto* old = m_pickups[base + oldest].Get<CBaseEntity>(); old && !(old->pev->flags & FL_KILLME))
            UTIL_Remove(old);
        if (!ready()) return discard();
        serials[oldest] = 0;
        --occupied;
    }
    const auto slot = base + std::size_t(std::find(serials.begin(), serials.end(), 0) - serials.begin());
    item->m_owner = keep;
    item->m_epoch = epoch;
    item->m_serial = ++m_pickupSerial;
    item->m_slot = slot;
    item->m_deadline = gpGlobals->time + lifetime;
    item->m_coins = csol::raid::Triple() ? std::min(coins * 3, loot::MaxPickupCoins) : coins;
    m_pickups[slot] = handle;
    ++m_registered;
    entity->v.effects &= ~EF_NODRAW;
    entity->v.nextthink = std::min(item->m_deadline, gpGlobals->time + 1);
    if (!coins)
    {
        for (int index = 1; index <= gpGlobals->maxClients; ++index)
        {
            auto* viewer = dynamic_cast<CBasePlayer*>(CSOL_ScenarioPlayerEntity(index, m_session->Map().EntityAccess()));
            if (!ready()) return false;
            if (HumanSurvivor(viewer) && viewer->IsAlive() && m_players->Find(EHANDLE(viewer), index))
                enchant::CoreDropped(*viewer);
            if (!ready()) return false;
        }
    }
    return true;
}

// EXPORT member-function definitions must have external linkage in the SDK.
class CCSOLScenarioDropItem final : public CBaseEntity
{
public:
    void Precache() override { CCSOLScenarioDrops::Precache(); }
    void Spawn() override;
    void OnDestroy() override;
    void EXPORT ItemThink();
    void EXPORT ItemTouch(CBaseEntity* other);
    bool Configure(std::shared_ptr<CCSOLScenarioDrops> owner, const EHANDLE& player,
        std::uint64_t generation, const csol::scenario::DropItemRule& rule, bool coinsOnly);
    void Removing();
    bool OwnerIs(edict_t& viewer) const;

private:
    bool m_coinsOnly{};
    float m_coinMultiplier{1};
    // Retain the first valid draw across slow authentication, busy queues
    // and journal errors. This belongs to the entity, never to a player slot.
    int m_boxCoins{};
    unsigned m_boxBonus{};
    void CompletePickup(CBasePlayer* recipient, bool creditCoins = false, int localCredit = 0);
    friend class CCSOLScenarioDrops;
    std::shared_ptr<CCSOLScenarioDrops> m_owner;
    EHANDLE m_player;
    std::uint64_t m_generation{}, m_ticket{};
    std::shared_ptr<const loot::PickupReceipt> m_coinReceipt;
    int m_creditLife{};
    float m_deadline{}, m_nextCoinAttempt{};
    bool m_claimed{}, m_removing{}, m_destroying{};
};

LINK_ENTITY_TO_CLASS(zbsitem, CCSOLScenarioDropItem, CCSEntity)

void CCSOLScenarioDrops::Precache()
{
    roadMessage = 0;
    if (g_engfuncs.pfnGetFileSize && g_engfuncs.pfnRegUserMsg &&
        g_engfuncs.pfnPrecacheSound && g_engfuncs.pfnPrecacheModel &&
        CSOL_SupplyResourcesReady() &&
        PRECACHE_MODEL(const_cast<char*>(road::BoxModel)) > 0 &&
        PRECACHE_SOUND(const_cast<char*>(road::SpawnSound)) > 0)
    {
        const int id = REG_USER_MSG(road::Message, -1);
        if (id >= 64 && id <= 255) roadMessage = id;
    }
    PRECACHE_MODEL(const_cast<char*>(marker::BoxModel));
    PRECACHE_MODEL(const_cast<char*>(EffectModel));
    PRECACHE_SOUND(const_cast<char*>(PickupSound));
    pickupHalo = g_engfuncs.pfnGetFileSize && GET_FILE_SIZE(marker::Sprite) > 0 &&
        PRECACHE_MODEL(const_cast<char*>(marker::Sprite)) > 0;
}

bool CCSOLScenarioDrops::Active() const
{
    return m_active && !m_closing && m_session && m_players && m_players->Active() &&
        SameMap() &&
        m_session->State() == CSOLScenarioSessionState::Active;
}

bool CCSOLScenarioDrops::SameMap() const
{
    return m_session && m_session->Map().EntityAccessAllowed() &&
        m_mapGeneration == m_session->Map().SpawnPoints().Generation();
}

bool CCSOLScenarioDrops::Activate()
{
    if (m_active || m_closing || !m_session || !m_players || !m_players->Active() ||
        m_session->State() != CSOLScenarioSessionState::Active) return false;
    m_mapGeneration = m_session->Map().SpawnPoints().Generation();
    m_active = true;
    return true;
}

CBasePlayer* CCSOLScenarioDrops::Recipient(const EHANDLE& player, std::uint64_t generation) const
{
    if (!Active() || !generation) return nullptr;
    const auto state = m_players->Find(player);
    if (!state || state->generation != generation) return nullptr;
    auto* entity = dynamic_cast<CBasePlayer*>(player.Get<CBaseEntity>());
    return entity;
}

std::optional<std::int64_t> CCSOLScenarioDrops::CoinBalance(CBasePlayer& player) const
{
    if (!Active() || !CoinDropsEnabled() || !HumanSurvivor(&player)) return {};
    const auto state = m_players->Find(EHANDLE(&player));
    if (!state || state->slot < 1 || state->slot >= m_coins.size()) return {};
    if (loot::Persistent()) return loot::ReadBalance(player, m_session->Map().EntityAccess());
    const auto& row = m_coins[state->slot];
    return row.generation == state->generation ? row.amount : 0;
}

std::optional<int> CCSOLScenarioDrops::CreditLocal(CBasePlayer& player, int amount)
{
    if (!Active()) return {};
    const auto state = m_players->Find(EHANDLE(&player));
    if (!state || state->slot < 1 || state->slot >= m_coins.size()) return {};
    auto& row = m_coins[state->slot];
    if (row.generation != state->generation) row = {state->generation};
    constexpr std::int64_t BalanceCap = 9'000'000'000'000'000LL;
    const int credited = static_cast<int>(std::min<std::int64_t>(amount, BalanceCap - row.amount - row.reserved));
    row.amount += credited;
    return credited;
}

std::uint64_t CCSOLScenarioDrops::RegisterReward(const EHANDLE& player, std::uint64_t generation,
    std::int32_t reward)
{
    if (!Active() || m_removing || !generation || !Recipient(player, generation) ||
        m_sequence == std::numeric_limits<std::uint64_t>::max()) return 0;
    const auto ticket = m_sequence + 1;
    m_pendingRewards.emplace(ticket, CSOLScenarioDropReward{ticket, generation, player, reward});
    m_sequence = ticket;
    return ticket;
}

bool CCSOLScenarioDrops::SubmitReward(std::uint64_t ticket)
{
    // A previously issued ticket remains valid while pickup/removal unwinds,
    // even after a nested Deactivate or player disconnect. No edict is read.
    const auto found = m_pendingRewards.find(ticket);
    if (found == m_pendingRewards.end()) return false;
    m_rewards.push_back(found->second);
    m_pendingRewards.erase(found);
    return true; // Queued only; commercial/account reward is not delivered.
}

void CCSOLScenarioDrops::DiscardReward(std::uint64_t ticket)
{
    m_pendingRewards.erase(ticket);
}

bool CCSOLScenarioDrops::Acknowledge(std::uint64_t sequence, std::uint64_t playerGeneration,
    CSOLScenarioDropReward::Status status)
{
    if (status == CSOLScenarioDropReward::Status::AwaitingHandler) return false;
    const auto found = std::find_if(m_rewards.begin(), m_rewards.end(), [&](const auto& request)
    { return request.sequence == sequence && request.playerGeneration == playerGeneration; });
    if (found == m_rewards.end() || found->status != CSOLScenarioDropReward::Status::AwaitingHandler)
        return false;
    found->status = status;
    return true;
}

void CCSOLScenarioDrops::RemoveItems()
{
    auto keepAlive = shared_from_this();
    if (m_removing) return;
    m_removing = true;
    struct RemovalScope
    {
        CCSOLScenarioDrops& owner;
        ~RemovalScope()
        {
            owner.m_removing = false;
            if (owner.m_closing) owner.m_active = false;
        }
    } scope{*this};
    // Detach the container before engine callbacks; raw-free can reenter.
    if (m_supplyClock.active) ClearSupplies();
    ClearEnchantItems();
    auto items = std::move(m_items);
    m_items.clear();
    for (const auto& handle : items)
    {
        // Player/profile invalidation and a nested close must not abandon
        // remaining boxes. Only the map fence authorizes reading their edicts.
        if (!SameMap()) break;
        if (auto* item = dynamic_cast<CCSOLScenarioDropItem*>(handle.Get<CBaseEntity>());
            item && item->m_owner.get() == this && !(item->pev->flags & FL_KILLME))
            UTIL_Remove(item);
    }
}

void CCSOLScenarioDrops::Deactivate()
{
    auto keepAlive = shared_from_this();
    if (!m_active) return;
    m_closing = true; // Reject new creation/pickup before the first callback.
    if (m_removing) return; // The existing removal scope completes this close.
    RemoveItems();
    m_active = false;
}

void CCSOLScenarioDropItem::Spawn()
{
    // Both models and the sound were precached by the session during worldspawn.
    // A death can create this entity long after the engine closes precaching.
    pev->movetype = MOVETYPE_TOSS;
    pev->solid = SOLID_TRIGGER;
    SetThink(nullptr);
    SetTouch(nullptr);
    SET_MODEL(edict(), marker::BoxModel);
}

bool CCSOLScenarioDropItem::Configure(std::shared_ptr<CCSOLScenarioDrops> owner,
    const EHANDLE& player, std::uint64_t generation, const csol::scenario::DropItemRule& rule, bool coinsOnly)
{
    if (m_owner || m_removing || m_destroying || !owner || !owner->Active() || rule.dropEffect != 0)
        return false;
    m_coinsOnly = coinsOnly;
    const auto ticket = coinsOnly ? 0 : owner->RegisterReward(player, generation, rule.rewardId);
    if (!coinsOnly && !ticket) return false;
    m_owner = owner;
    ++owner->m_registered;
    m_player = player;
    m_generation = generation;
    m_ticket = ticket;
    m_deadline = gpGlobals->time + SignedShort(rule.removeSeconds);
    const EHANDLE self(this);
    UTIL_SetSize(pev, Vector(-32, -32, 0), Vector(32, 32, 32));
    if (!owner->Active() || self.Get<CBaseEntity>() != this || m_removing) return false;
    SetThink(&CCSOLScenarioDropItem::ItemThink);
    SetTouch(&CCSOLScenarioDropItem::ItemTouch);
    pev->nextthink = gpGlobals->time;
    return true;
}

void CCSOLScenarioDropItem::ItemTouch(CBaseEntity* other)
{
    CSOLScenarioSdkScope scope(CSOL_ScenarioOwnerRules(m_owner ? m_owner->m_session.get() : nullptr));
    if ((scope.Scenario() && !scope.Current()) || !m_owner || m_claimed || m_removing ||
        m_destroying || m_coinReceipt) return;
    const auto owner = m_owner;
    auto* recipient = owner->Recipient(m_player, m_generation);
    if (recipient != other || !HumanSurvivor(recipient) || !recipient->IsAlive()) return;
    const bool creditCoins = m_coinsOnly || CoinDropsEnabled();
    if (creditCoins)
    {
        if (m_nextCoinAttempt > gpGlobals->time || !g_engfuncs.pfnRandomLong) return;
        const EHANDLE self(this);
        const auto player = m_player;
        const auto generation = m_generation;
        const auto limits = CSOL_ReadLootCoinRange(owner->m_session->Difficulty().SelectedRow());
        m_nextCoinAttempt = gpGlobals->time + 0.5f;
        const auto current = [&]()
        {
            return owner->Active() && self.Get<CBaseEntity>() == this && !m_claimed && !m_removing &&
                !m_destroying && !m_coinReceipt && owner->Recipient(player, generation) == recipient &&
                HumanSurvivor(recipient) && recipient->IsAlive();
        };
        if (!m_boxCoins)
        {
            const int coins = RANDOM_LONG(limits[0], limits[1]);
            if (!current() || coins < limits[0] || coins > limits[1]) return;
            const int ticket = loot::Persistent() ? RANDOM_LONG(1, 40) : 40;
            if (!current() || ticket < 1 || ticket > 40) return;
            m_boxCoins = pickup::CoinAmount(coins, m_coinMultiplier, loot::MaxPickupCoins);
            m_boxBonus = loot::BonusForTicket(ticket);
        }
        const int amount = m_boxCoins;
        if (loot::Persistent())
        {
            const int life = recipient->m_iNumSpawns;
            auto receipt = loot::Credit(*recipient, owner->m_session->Map().EntityAccess(), amount,
                loot::PickupSource::Personal, m_boxBonus);
            if (!receipt || !owner->Active() || self.Get<CBaseEntity>() != this || m_removing) return;
            // Reserve this box immediately, but retain its ticket until the
            // journal confirms the credit. A failed write reopens this box.
            m_coinReceipt = std::move(receipt);
            m_creditLife = life;
            pev->effects |= EF_NODRAW;
            SetTouch(nullptr);
            pev->nextthink = PickupThinkTime();
            return;
        }
        const auto credited = owner->CreditLocal(*recipient, amount);
        if (credited) CompletePickup(recipient, true, *credited);
        return;
    }
    CompletePickup(recipient);
}

void CCSOLScenarioDropItem::CompletePickup(CBasePlayer* recipient, bool creditCoins, int localCredit)
{
    const auto owner = m_owner;
    const auto ticket = m_ticket;
    const EHANDLE self(this);
    const EHANDLE player(recipient);
    m_claimed = true;
    SetTouch(nullptr);
    if (creditCoins) owner->DiscardReward(ticket);
    else owner->SubmitReward(ticket);
    if (CanReceive(recipient))
        EMIT_SOUND_DYN(recipient->edict(), CHAN_ITEM, PickupSound, 1.0f, 0.8f, 0, 100);
    if (localCredit > 0 && owner->Active() && player.Get<CBasePlayer>() == recipient && owner->Active())
        loot::NotifyCredit(*recipient, localCredit, loot::PickupSource::Personal);
    if (owner->SameMap() && self.Get<CBaseEntity>() == this && !m_removing)
        UTIL_Remove(this);
}

bool CCSOLScenarioDropItem::OwnerIs(edict_t& viewer) const
{
    if (!m_owner || m_claimed || m_coinReceipt || m_removing || m_player.Get() != &viewer) return false;
    auto* player = m_owner->Recipient(m_player, m_generation);
    return HumanSurvivor(player) && player->IsAlive();
}

void CSOL_PackScenarioDropMarker(const edict_t& box, edict_t& viewer, entity_state_t& state)
{
    if (box.v.solid != SOLID_TRIGGER) return;
    const char* name = STRING(box.v.classname);
    if (FStrEq(name, pickup::CoreClass) || FStrEq(name, pickup::BountyClass))
    {
        const auto* item = dynamic_cast<const CCSOLEnchantPickup*>(static_cast<const CBaseEntity*>(box.pvPrivateData));
        if (!item || !item->Available(viewer))
        {
            state.effects |= EF_NODRAW;
            state.modelindex = 0;
        }
        return;
    }
    if (!FStrEq(name, "zbsitem")) return;
    state.iuser4 &= ~marker::OwnerBit;
    const auto* item = dynamic_cast<const CCSOLScenarioDropItem*>(static_cast<const CBaseEntity*>(box.pvPrivateData));
    if (!(box.v.flags & FL_KILLME) && item && item->OwnerIs(viewer))
        state.iuser4 |= marker::OwnerBit;
}

void CCSOLScenarioDropItem::ItemThink()
{
    CSOLScenarioSdkScope scope(CSOL_ScenarioOwnerRules(m_owner ? m_owner->m_session.get() : nullptr));
    if (scope.Scenario() && !scope.Current()) return;
    if (!m_owner || m_claimed || m_removing || m_destroying) return;
    auto owner = m_owner;
    if (!owner->Active()) return;
    if (m_coinReceipt)
    {
        if (m_coinReceipt->state == loot::PickupState::Saving)
        {
            pev->nextthink = PickupThinkTime();
            return;
        }
        const bool saved = m_coinReceipt->state == loot::PickupState::Saved;
        m_coinReceipt.reset();
        if (saved)
        {
            auto* player = owner->Recipient(m_player, m_generation);
            const bool notify = HumanSurvivor(player) && player->IsAlive() && player->m_iNumSpawns == m_creditLife;
            CompletePickup(notify ? player : nullptr, true);
            return;
        }
        pev->effects &= ~EF_NODRAW;
        SetTouch(&CCSOLScenarioDropItem::ItemTouch);
    }
    pev->nextthink = gpGlobals->time + 1.0f;
    if (m_deadline > gpGlobals->time) return;
    auto* recipient = owner->Recipient(m_player, m_generation);
    if (!m_coinsOnly && !CoinDropsEnabled() && CanReceive(recipient) && !(recipient->pev->flags & FL_DORMANT))
        CompletePickup(recipient);
    else
    {
        // Invalidate the saved identity before removal so a replacement in
        // the same player slot cannot inherit the timed-out reward.
        m_generation = 0;
        owner->DiscardReward(m_ticket);
        m_ticket = 0;
        UTIL_Remove(this);
    }
}

void CCSOLScenarioDropItem::Removing()
{
    CSOLScenarioSdkScope scope(CSOL_ScenarioOwnerRules(m_owner ? m_owner->m_session.get() : nullptr));
    if (m_removing) return;
    m_removing = true;
    SetTouch(nullptr);
    SetThink(nullptr);
    auto owner = m_owner;
    if (owner && !m_claimed)
    {
        m_claimed = true;
        if (m_coinsOnly || m_coinReceipt || CoinDropsEnabled()) owner->DiscardReward(m_ticket);
        else owner->SubmitReward(m_ticket);
    }
}

void CCSOLScenarioDropItem::OnDestroy()
{
    CSOLScenarioSdkScope scope(CSOL_ScenarioOwnerRules(m_owner ? m_owner->m_session.get() : nullptr));
    if (m_destroying) return;
    m_destroying = true;
    Removing();
    // GoldSrc frees pvPrivateData directly; it does not run this C++ destructor.
    auto owner = std::move(m_owner);
    m_coinReceipt.reset();
    if (owner) --owner->m_registered;
    CBaseEntity::OnDestroy();
    owner.reset();
}

bool CSOL_ScenarioItemRemoving(CBaseEntity* entity)
{
    auto* item = dynamic_cast<CCSOLScenarioDropItem*>(entity);
    if (!item) return true;
    const EHANDLE handle(item);
    item->Removing();
    return handle.Get<CBaseEntity>() == item && !(item->pev->flags & FL_KILLME);
}

bool CCSOLScenarioDrops::Position(CSOLMonsterDeathCall& call, const Vector& source,
    const EHANDLE& recipient, std::size_t created, Vector& result)
{
    #pragma clang fp contract(off)
    const auto navigation = m_session->ScenarioNavigation();
    if (!navigation || !navigation->World().Ready()) return false;
    const auto generation = navigation->World().Generation();
    const auto valid = [&] { return Active() && call.Current() &&
        navigation->World().Ready() && navigation->World().Generation() == generation; };
    const auto nearby = [&](const Vector& anchor, Vector& candidate)
    {
        candidate = anchor;
        if (created)
        {
            constexpr int directions[8][2] = {{1,0},{-1,0},{0,1},{0,-1},{1,1},{1,-1},{-1,1},{-1,-1}};
            const auto index = created - 1;
            const float distance = (static_cast<float>(index / 8) * 0.35f + 0.7f) * 39.3699989f;
            candidate.x += directions[index % 8][0] * distance;
            candidate.y += directions[index % 8][1] * distance;
        }
        if (navigation->World().AreaAt(candidate, 120.0f)) return valid();
        for (int attempt = 0; attempt < 20 && valid(); ++attempt)
        {
            const int x = std::rand() % 4 + 1;
            const int signX = (std::rand() & 1) ? -1 : 1;
            const int y = std::rand() % 4 + 1;
            const int signY = (std::rand() & 1) ? -1 : 1;
            candidate = anchor + Vector(x * signX * 19.6849995f, y * signY * 19.6849995f, 0);
            if (navigation->World().AreaAt(candidate, 120.0f)) return valid();
        }
        return false;
    };
    auto* player = dynamic_cast<CBasePlayer*>(recipient.Get<CBaseEntity>());
    if (!player || (player->pev->origin - source).Length() <= 2362.199951171875f)
        if (nearby(source, result)) return true;
    if (!valid()) return false;
    player = dynamic_cast<CBasePlayer*>(recipient.Get<CBaseEntity>());
    if (!player) { result = source; return true; }
    Vector forward, right;
    AngleVectors(player->pev->angles, forward, right, nullptr);
    const float side = (std::rand() & 1) ? -196.84999084472656f : 196.84999084472656f;
    const Vector anchor = player->pev->origin + forward * 196.84999084472656f +
        right * side + Vector(0, 0, 16);
    if (!nearby(anchor, result)) result = anchor;
    return valid();
}

bool CCSOLScenarioDrops::SpawnItem(CSOLMonsterDeathCall& call,
    const csol::scenario::DropItemRule& rule, const EHANDLE& recipient, std::size_t& created, bool coinsOnly,
    float coinMultiplier)
{
    auto* monster = call.Current();
    if (!Active() || !monster) return false;
    const auto state = m_players->Find(recipient);
    if (!state) return false;
    const auto generation = state->generation;
    Vector position;
    if (!Position(call, monster->pev->origin, recipient, created, position)) return false;
    // SDK Create returns its original private pointer even when DispatchSpawn
    // frees it. Capture the handle before that callback and re-resolve it.
    auto* edict = CREATE_NAMED_ENTITY(MAKE_STRING("zbsitem"));
    if (!SameMap()) return false;
    const EHANDLE handle(edict);
    const bool missing = FNullEnt(edict);
    // OFFSET is an engine callback too; it may retire the edict array.
    if (!SameMap()) return false;
    if (missing) return true; // Failed creation still consumes this recipient.
    const auto removeCandidate = [&]
    {
        if (!SameMap()) return;
        auto* candidate = dynamic_cast<CCSOLScenarioDropItem*>(handle.Get<CBaseEntity>());
        if (candidate && !(candidate->pev->flags & FL_KILLME) &&
            (!candidate->m_owner || candidate->m_owner.get() == this)) UTIL_Remove(candidate);
    };
    if (!Active() || !call.Current())
    {
        removeCandidate();
        return false;
    }
    auto* item = dynamic_cast<CCSOLScenarioDropItem*>(handle.Get<CBaseEntity>());
    if (!item)
    {
        if (auto* entity = handle.Get<CBaseEntity>()) UTIL_Remove(entity);
        else if (auto* captured = handle.Get()) REMOVE_ENTITY(captured);
        return Active() && call.Current();
    }
    item->pev->owner = nullptr;
    item->pev->origin = position;
    item->pev->angles = g_vecZero;
    const int spawnResult = DispatchSpawn(edict);
    if (!Active() || !call.Current())
    {
        removeCandidate();
        return false;
    }
    item = dynamic_cast<CCSOLScenarioDropItem*>(handle.Get<CBaseEntity>());
    if (!item || item->pev->flags & FL_KILLME) return true;
    if (spawnResult < 0)
    {
        UTIL_Remove(item);
        return Active() && call.Current();
    }
    item->m_coinMultiplier = coinMultiplier * (csol::raid::Triple() ? 3.f : 1.f);
    if (!Active() || m_removing || !call.Current() ||
        !item->Configure(shared_from_this(), recipient, generation, rule, coinsOnly))
    {
        removeCandidate();
        return false;
    }
    if (!Active() || !call.Current() || handle.Get<CBaseEntity>() != item ||
        item->pev->flags & FL_KILLME)
    {
        removeCandidate();
        return false;
    }
    // Compact handles opportunistically; an indefinitely running map must
    // not retain one dead handle for every box it has ever spawned.
    std::erase_if(m_items, [](const EHANDLE& entry)
    { auto* value = entry.Get<CBaseEntity>(); return !value || (value->pev->flags & FL_KILLME); });
    m_items.push_back(handle);
    TraceResult trace{};
    UTIL_TraceLine(item->pev->origin, item->pev->origin - Vector(0, 0, 8192),
        ignore_monsters, item->edict(), &trace);
    if (!Active() || !call.Current() || handle.Get<CBaseEntity>() != item || item->pev->flags & FL_KILLME)
    {
        removeCandidate();
        return false;
    }
    if (trace.flFraction != 1.0f)
    {
        UTIL_SetOrigin(item->pev, trace.vecEndPos);
        if (!Active() || !call.Current() || handle.Get<CBaseEntity>() != item || item->pev->flags & FL_KILLME)
        {
            removeCandidate();
            return false;
        }
        item->pev->flags |= FL_ONGROUND;
        item->pev->groundentity = trace.pHit;
    }
    item->pev->groundentity = nullptr;
    ++created;
    return true;
}

bool CCSOLScenarioDrops::DropSpecialCoins(CSOLMonsterDeathCall& call)
{
    if (!CoinDropsEnabled()) return true;
    auto* killer = dynamic_cast<CBasePlayer*>(call.Attacker());
    if (!HumanSurvivor(killer)) return true;
    if (!Active() || m_removing || !call.Current() || !call.BelongsTo(m_session->Map())) return false;
    csol::scenario::DropItemRule box{};
    box.removeSeconds = 30;
    std::size_t created{};
    const float multiplier = call.CombatDeath() && enchant::Enabled() ?
        enchant::fx::Loot(*call.Current(), killer).coins : 1.f;
    return SpawnItem(call, box, EHANDLE(killer), created, true, multiplier) && created == 1;
}

bool CCSOLScenarioDrops::MonsterKilled(CSOLMonsterDeathCall& call, int aliveCt, int totalCt,
    csol::scenario::ConfigError& error)
{
    #pragma clang fp contract(off)
    auto keepAlive = shared_from_this();
    auto* monster = call.Current();
    if (!Active() || m_removing || !monster || !monster->Type()) return false;
    // Local mode15 is hosted by a dedicated server. This is its explicit
    // policy, not an assumed CSO engine-table ABI offset.
    const bool dedicated = IS_DEDICATED_SERVER() != 0;
    if (!Active() || !(monster = call.Current())) return false;
    if (!dedicated) return true;
    enchant::fx::Bounty bounty;
    EHANDLE killer;
    if (call.CombatDeath() && enchant::Enabled() && CoinDropsEnabled())
    {
        if (auto* player = dynamic_cast<CBasePlayer*>(call.Attacker()); HumanSurvivor(player))
        {
            killer = player;
            bounty = enchant::fx::Loot(*monster, player);
        }
    }
    bool killerBox{};
    const auto ids = monster->Type()->dropItems;
    std::size_t created{};
    for (const auto id : ids)
    {
        const auto found = m_session->DropRules().Find(SignedShort(id));
        // Engine callbacks may unload the old table while this call unwinds.
        const std::vector<csol::scenario::DropItemRule> rows(found.begin(), found.end());
        for (const auto& rule : rows)
        {
            if (!Active() || m_removing || !call.Current()) return false;
            const int random = std::rand() % 10000;
            if (!pickup::PassesRoll(random, rule.probability, bounty.chance) || aliveCt == 0) continue;
            if (aliveCt < 0 || aliveCt > 32 || totalCt < 0 || totalCt > 32 ||
                !gpGlobals || gpGlobals->maxClients < 1 || gpGlobals->maxClients > 32)
            { error.message = "scenario drop recipient count is invalid"; return false; }
            if (rule.dropEffect != 0)
            { error.message = "scenario drop model effect has no verified client consumer"; return false; }
            int start = 1, quota = 1, skip = 0;
            if (rule.ownerType == 0)
            {
                if (auto* attacker = call.Attacker()) start = attacker->entindex();
                if (!Active() || !call.Current()) return false;
                if (start < 1 || start > gpGlobals->maxClients) start = 1;
            }
            else if (rule.ownerType == 1) skip = std::rand() % aliveCt;
            else quota = totalCt;
            if (quota <= 0)
            { error.message = "scenario drop total CT snapshot is empty"; return false; }
            for (int scanned = 0; scanned < gpGlobals->maxClients; ++scanned)
            {
                auto* edict = INDEXENT((start - 1 + scanned) % gpGlobals->maxClients + 1);
                if (!Active() || !call.Current()) return false;
                if (!edict || edict->free || !edict->pvPrivateData) continue;
                auto* player = dynamic_cast<CBasePlayer*>(CBaseEntity::Instance(edict));
                if (!player || SignedShort(player->m_iNumSpawns) <= 0 ||
                    !HumanSurvivor(player)) continue;
                if (skip > 0) { --skip; continue; }
                const EHANDLE recipient(player);
                const auto before = created;
                for (int count = 0; count < rule.count; ++count)
                    if (!SpawnItem(call, rule, recipient, created, false, bounty.coins)) return false;
                if (created != before && bounty.guaranteed && killer.Get() == edict) killerBox = true;
                if (--quota == 0) break;
            }
        }
    }
    // The special-infected path already grants one personal box. A chapter
    // boss may have no drop rows at all, or only award boxes to teammates.
    if (bounty.guaranteed && !killerBox && aliveCt > 0 && Active() && call.Current() &&
        killer.Get<CBaseEntity>() && killer.Get<CBaseEntity>() == call.Attacker())
    {
        csol::scenario::DropItemRule box{};
        box.removeSeconds = 30;
        if (!SpawnItem(call, box, killer, created, true, bounty.coins)) return false;
    }
    return Active() && call.Current();
}
