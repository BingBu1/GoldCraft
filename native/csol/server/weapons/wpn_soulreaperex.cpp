// SPDX-License-Identifier: GPL-3.0-or-later
#include "precompiled.h"
#include "../ammo_enchant.h"
#include "../ammo_enchant_effects.h"
#include "../../scenario/custom/ammo_enchant.hpp"
#include "wpn_soulreaperex.h"
#include "../../weapons/soulreaperex_resources.hpp"
#include "weapons.h"
#include "weapon_slots.h"
#include "weapon_call_guard.h"
#include "primary_purchase.h"
#include "skull_ballistics.h"
#include "ammo_registry.h"
#include "../scenario/core/scenario_runtime.h"
#include "../scenario/core/scenario_session.h"
#include "../scenario/core/scenario_player_runtime.h"
#include "../scenario/monsters/scenario_monster_pool.h"
#include "../scenario/monsters/scenario_monster_factory.h"
#include "../../../include/goldcraft/inventory_restore.hpp"
#include <bit>
#include <cstring>
#include <typeinfo>
#include <type_traits>

namespace
{
namespace s = csol::soul;
using Event = s::Event;
using Action = s::Action;
bool ready{};
int message{};
std::array<bool,33> guardVisible{};
constexpr int Reserve = 200;
enum class Attack { Fan, Orb, Ring, Strike, Shield };
struct Orb
{
    Vector position, direction;
    float distance{};
    std::size_t slot{};
    std::uint64_t lease{};
};
struct Saved
{
    s::State state;
    s::Shield shield;
    float autoAt{};
    bool deployed{}, notified{};
};
// GoldSrc Vector defines its own copy operations. Transaction storage is
// byte-addressed, so save the scalar fields, never the SDK object representation.
struct StoredOrb
{
    float position[3], direction[3];
    float distance;
    std::size_t slot;
    std::uint64_t lease;
};
struct PurchaseState
{
    Saved values;
    std::array<StoredOrb, 8> flights;
    int inFlight, life;
    std::uint64_t round;
};
static_assert(std::is_trivially_copyable_v<PurchaseState>);
static_assert(sizeof(PurchaseState) <= sizeof(goldcraft::inventory::Snapshot::data));
bool Alive(const CCSOLScenarioMonster* target, const CCSOLMonsterPool& pool, int team)
{
    return target && pool.Borrowed(*target) && target->Type() &&
        target->pev->deadflag == DEAD_NO && target->pev->health > 0 &&
        target->pev->takedamage != DAMAGE_NO && !(target->pev->flags & FL_KILLME) &&
        target->pev->team != team && (target->Type()->propensity == 0 ||
        (target->Type()->propensity == 2 && target->Type()->priority == 2 && target->Type()->skill >= 1000));
}
Vector MonsterCenter(const CCSOLScenarioMonster& monster)
{
    return monster.pev->origin + (monster.pev->mins + monster.pev->maxs) * .5f;
}
bool Clear(const Vector& a, const Vector& b, edict_t* owner)
{
    TraceResult trace{};
    UTIL_TraceLine(a, b, ignore_monsters, owner, &trace);
    return !trace.fStartSolid && !trace.fAllSolid && trace.flFraction == 1;
}
std::shared_ptr<CCSOLScenarioRuntime> Runtime()
{
    CSOLScenarioSdkScope scope;
    if (!scope.Scenario() || !scope.Current()) return {};
    auto rt = CSOL_ScenarioRuntimeForAccess(scope.EntityAccess().get());
    return rt && !rt->Closing() && rt->session ? rt : nullptr;
}
}

class CSoulReaperEX final : public CBasePlayerWeapon, public goldcraft::inventory::RestorableWeapon,
    public CSOLWeaponDamageSource, public CSOLWeaponMonsterKillCallbacks, public CSOLWeaponMonsterMelee,
    public CSOLWeaponLifecycle
{
public:
    int iItemSlot() override { return PRIMARY_WEAPON_SLOT; }
    float GetMaxSpeed() override { return 245.f; }
    BOOL UseDecrement() override { return TRUE; }
    BOOL IsUseable() override { return TRUE; }
    BOOL CanDeploy() override { return ready && CSOL_WeaponsReady() && CSOL_UsesScenarioRules(); }
    int DamageWeaponId() const override { return s::Id; }
    // Kill and assist credit is committed once, after both weapon callbacks.
    void ActiveMonsterKilled(CCSOLScenarioMonster&, CBaseEntity*) override {}
    void SourceMonsterKilled(CCSOLScenarioMonster&, CBaseEntity*) override {}
    std::uint8_t MonsterMeleeType() override { return 0; }
    std::uint8_t MonsterMeleeParameters(std::array<float,7>& out) override { out = {}; return 0; }
    void Precache() override;
    void Spawn() override;
    int AddToPlayer(CBasePlayer*) override;
    int GetItemInfo(ItemInfo*) override;
    BOOL Deploy() override;
    void Holster(int = 0) override;
    // The attempt can be vetoed. RemovePlayerItem resets on actual unlink.
    void BeforeWeaponDrop() override {}
    void WeaponReloadCompleted(int) override;
    void ItemPostFrame() override;
    void PrimaryAttack() override { Input(true, (m_pPlayer->pev->button & IN_ATTACK2) != 0, false); }
    void SecondaryAttack() override { Input((m_pPlayer->pev->button & IN_ATTACK) != 0, true, false); }
    void Reload() override { Input(false, false, true); }
    void WeaponIdle() override { Input(false, false, false); }
    bool SaveInventorySnapshot(goldcraft::inventory::Snapshot&) const noexcept override;
    bool RestoreInventoryBinding(CBasePlayer& player) noexcept override
        { return m_pPlayer == &player && pev->owner == player.edict(); }
    bool RestoreInventorySnapshot(const goldcraft::inventory::Snapshot&) noexcept override;
    void Advance(float seconds, std::uint64_t generation);
    void Reset(bool detached = false, bool spawn = false);
    bool CarryEnergy(std::uint64_t next) const;
    void Pull();
    void Push();
    void Notify(Event event, const Vector& from, const Vector& to, int flags = 0, bool personal = false);
    void Credited(CCSOLScenarioMonster&, CBaseEntity*);
    void CreditDeath(const CCSOLScenarioMonster&, bool direct);
    bool Block(float damage);
    Saved saved;
private:
    bool Allowed() const;
    void Input(bool left, bool right, bool reload);
    void Fire(const CSOLWeaponCall&, const Vector&, const Vector&);
    void Strike(const CSOLWeaponCall&, const Vector&, const Vector&, bool);
    int Area(const CSOLWeaponCall&, Attack, const Vector& start, const Vector& end);
    bool Launch(const CSOLWeaponCall&, bool automatic);
    void Fly(const CSOLWeaponCall&, float);
    void Protection(const CSOLWeaponCall&);
    // The original DEMs never have more than three jade orbs. Track flights
    // independently from the three stored charges, without extra edicts.
    std::array<Orb, 8> flights{};
    std::array<std::uint64_t, CCSOLMonsterPool::CombatCapacity> credit{};
    bool firing{}, hit{}, committed{}, refresh{};
    int inFlight{};
    int life{};
    std::uint64_t round{};
};
LINK_ENTITY_TO_CLASS(weapon_soulreaperex, CSoulReaperEX, CCSPlayerWeapon)

bool CSOL_IsSoul(const CBasePlayerWeapon& w)
{
    return w.m_iId == s::Id && typeid(w) == typeid(CSoulReaperEX) && FClassnameIs(w.pev, s::Classname);
}
namespace
{
CSoulReaperEX* Equipped(CBasePlayer& player)
{
    for (auto* item = player.m_rgpPlayerItems[PRIMARY_WEAPON_SLOT]; item; item = item->m_pNext)
        if (item->m_iId == s::Id && !(item->pev->flags & FL_KILLME) && item->m_pPlayer == &player)
            return dynamic_cast<CSoulReaperEX*>(item);
    return nullptr;
}
void PostThink(CBasePlayer& player, float seconds, std::uint64_t round)
{
    auto* weapon = Equipped(player);
    const int index = player.entindex();
    if (index > 0 && index < int(guardVisible.size()) && guardVisible[index] &&
        (!weapon || !weapon->saved.notified))
    {
        guardVisible[index] = false;
        MESSAGE_BEGIN(MSG_ONE, message, nullptr, player.pev);
        WRITE_BYTE(index); WRITE_BYTE(static_cast<int>(Event::ShieldLost)); WRITE_BYTE(0); WRITE_BYTE(0);
        for (int i = 0; i < 6; ++i) WRITE_SHORT(0);
        MESSAGE_END();
        return; // Messages may invoke code that removes the item.
    }
    if (weapon) weapon->Advance(seconds, round);
}
void Credit(CBasePlayer& player, CCSOLScenarioMonster& monster, CBaseEntity* source)
{
    if (auto* weapon = Equipped(player)) weapon->Credited(monster, source);
}
void Reward(CBasePlayer& player, CCSOLScenarioMonster& monster, int source)
{
    auto mask = monster.HostState().soulContributors;
    monster.HostState().soulContributors = 0;
    const int index = player.entindex();
    if (index >= 1 && index <= 32)
    {
        const auto bit = 1u << (index - 1);
        if (source == s::Id || (mask & bit))
            if (auto* weapon = Equipped(player)) weapon->CreditDeath(monster, source == s::Id);
        mask &= ~bit;
    }
    while (mask)
    {
        const int slot = 1 + std::countr_zero(mask);
        mask &= mask - 1;
        auto* other = static_cast<CBasePlayer*>(UTIL_PlayerByIndex(slot));
        if (other && !other->has_disconnected && other->pev->deadflag == DEAD_NO)
            if (auto* weapon = Equipped(*other)) weapon->CreditDeath(monster, false);
    }
}
bool Resources()
{
    for (auto* path : {s::View, s::World, s::Player}) if (GET_FILE_SIZE(path) <= 0) return false;
    for (auto* path : s::Visuals) if (GET_FILE_SIZE(path) <= 0) return false;
    for (auto* path : s::HudFiles) if (GET_FILE_SIZE(path) <= 0) return false;
    for (auto* path : s::Gauges) if (GET_FILE_SIZE(path) <= 0) return false;
    for (const auto& overlay : s::Overlays)
        if (GET_FILE_SIZE(overlay.path) != 40 + overlay.frames * (128 + 1024*768)) return false;
    for (auto* sound : s::Sounds)
    {
        char name[96];
        Q_snprintf(name, sizeof(name), "sound/%s", sound);
        if (GET_FILE_SIZE(name) <= 0) return false;
    }
    return true;
}
}
void CSOL_PrecacheSoul()
{
    ready = false;
    guardVisible.fill(false);
    s::OnPostThink = nullptr;
    s::OnHit = nullptr;
    s::OnKill = nullptr;
    if (!Resources()) return;
    if (!message) message = REG_USER_MSG(s::Message, s::EventBytes);
    if (!message) return;
    UTIL_PrecacheOtherWeapon(s::Classname);
    const auto* info = CSOL_ItemInfo(s::Id);
    if (!info || !info->pszName || Q_strcmp(info->pszName, s::Classname)) return;
    ready = true;
    s::OnPostThink = PostThink;
    s::OnHit = Credit;
    s::OnKill = Reward;
}
void CSoulReaperEX::Precache()
{
    for (auto* model : {s::View, s::Player, s::World}) PRECACHE_MODEL(const_cast<char*>(model));
    for (auto* path : s::Visuals) PRECACHE_MODEL(const_cast<char*>(path));
    for (auto* path : s::Sounds) PRECACHE_SOUND(const_cast<char*>(path));
    for (auto* path : s::HudFiles) PRECACHE_GENERIC(const_cast<char*>(path));
    for (auto* path : s::Gauges) PRECACHE_GENERIC(const_cast<char*>(path));
    for (const auto& overlay : s::Overlays) PRECACHE_GENERIC(const_cast<char*>(overlay.path));
}
bool CSOL_SoulReady() { return ready; }
bool CSOL_DeliverSoul(CBasePlayer& player)
{
    const CSOLGunPurchaseAdapter adapter{s::Id, PRIMARY_WEAPON_SLOT, s::Classname,
        [](CBasePlayer&, int) noexcept { return ready && CSOL_UsesScenarioRules(); },
        [](const CBasePlayerWeapon& w, int) noexcept { return CSOL_IsSoul(w); },
        [](const CBasePlayerWeapon& w, int) noexcept
            { return CSOL_IsSoul(w) && static_cast<const CSoulReaperEX&>(w).saved.deployed; }};
    return CSOL_DeliverAdaptedGun(player, adapter);
}
int CSoulReaperEX::GetItemInfo(ItemInfo* info)
{
    info->pszName = s::Classname;
    info->pszAmmo1 = "soulreaperex"; info->iMaxAmmo1 = Reserve;
    info->pszAmmo2 = "soulreaperex_c"; info->iMaxAmmo2 = s::MaxEnergy;
    info->iMaxClip = s::Clip; info->iSlot = 0; info->iPosition = 1;
    info->iId = m_iId = s::Id; info->iFlags = ITEM_FLAG_NOAUTOSWITCHEMPTY;
    info->iWeight = 20;
    return 1;
}
void CSoulReaperEX::Spawn()
{
    if (!CanDeploy()) { UTIL_Remove(this); return; }
    Precache();
    m_iId = s::Id;
    SET_MODEL(edict(), s::World);
    m_iDefaultAmmo = s::Clip;
    FallInit();
    CBasePlayerWeapon::Spawn();
}
bool CSoulReaperEX::CarryEnergy(std::uint64_t next) const
{
    // The scenario advances the map generation before respawning survivors.
    // A replay unlinks the old inventory. Never transfer state by player slot.
    return round && next == round + 1 && m_pPlayer && m_pPlayer->m_bNotKilled &&
        !m_pPlayer->has_disconnected && m_pPlayer->pev->deadflag == DEAD_NO && m_pPlayer->pev->health > 0 &&
        pev->owner == m_pPlayer->edict() && Equipped(*m_pPlayer) == this;
}
void CSoulReaperEX::Reset(bool detached, bool spawn)
{
    bool carry = false;
    if (spawn && !detached && round && m_pPlayer && !m_pPlayer->m_iNumSpawns)
        if (const auto rt = Runtime()) carry = CarryEnergy(rt->session->Map().RoundGeneration());
    const int energy = carry ? saved.state.energy : 0;
    saved = {};
    saved.state.energy = energy;
    saved.shield.Reset(gpGlobals->time);
    firing = hit = committed = false;
    // Native Spawn can preserve the active item without calling Deploy.
    // Refresh remote jade and mode state once the new life is established.
    refresh = carry;
    inFlight = life = 0;
    round = 0;
    flights = {};
    // A purchase can reattach this very edict without AddToPlayer. Only
    // that rollback keeps the assist leases. Every pickup or life clears them.
    if (!detached) credit.fill(0);
}
int CSoulReaperEX::AddToPlayer(CBasePlayer* player)
{
    if (!CanDeploy()) return FALSE;
    const int result = CBasePlayerWeapon::AddToPlayer(player);
    if (result)
    {
        Reset();
        Pull();
        Push();
    }
    return result;
}
void CSoulReaperEX::Pull()
{
    auto& v = saved.state;
    v.clip = m_iClip;
    v.primary = m_flNextPrimaryAttack;
    v.secondary = m_flNextSecondaryAttack;
    v.idle = m_flTimeWeaponIdle;
    v.reloading = m_fInReload != FALSE;
}
void CSoulReaperEX::Push()
{
    const auto& v = saved.state;
    m_iClip = v.clip;
    m_flNextPrimaryAttack = v.primary;
    m_flNextSecondaryAttack = v.secondary;
    m_flTimeWeaponIdle = v.idle;
    m_fInReload = v.reloading;
    pev->skin = v.Skin();
    if (!m_pPlayer) return;
    if (CSOL_AmmoCount(*m_pPlayer, m_iSecondaryAmmoType) != v.energy)
        CSOL_SetAmmoCount(*m_pPlayer, m_iSecondaryAmmoType, v.energy);
    if (CSOL_AmmoCount(*m_pPlayer, m_iPrimaryAmmoType) != Reserve)
        CSOL_SetAmmoCount(*m_pPlayer, m_iPrimaryAmmoType, Reserve);
}
void CSoulReaperEX::Notify(Event event, const Vector& from, const Vector& to, int flags, bool personal)
{
    if (!message || !m_pPlayer) return;
    const int owner = m_pPlayer->entindex(), jade = saved.state.jade;
    const Vector a = from, b = to;
    // The entvars_t overload calls ENT unconditionally, including for MSG_ALL.
    if (personal) MESSAGE_BEGIN(MSG_ONE, message, nullptr, m_pPlayer->pev);
    else MESSAGE_BEGIN(MSG_ALL, message);
    WRITE_BYTE(owner); WRITE_BYTE(static_cast<int>(event)); WRITE_BYTE(jade); WRITE_BYTE(flags);
    for (int i = 0; i < 3; ++i) WRITE_SHORT(s::Position(a[i], s::PositionScale(event, false)));
    for (int i = 0; i < 3; ++i) WRITE_SHORT(s::Position(b[i], s::PositionScale(event, true)));
    MESSAGE_END();
}
BOOL CSoulReaperEX::Deploy()
{
    const CSOLWeaponCall call(*this);
    if (!call.Current()) return FALSE;
    Pull();
    saved.deployed = false;
    saved.state.Deploy();
    m_iShotsFired = 0;
    if (!DefaultDeploy(const_cast<char*>(s::View), const_cast<char*>(s::Player), s::Draw,
            const_cast<char*>("ak47"), UseDecrement()) || !call.Current()) return FALSE;
    m_pPlayer->m_flNextAttack = s::DrawTime;
    saved.deployed = true;
    refresh = false;
    Push();
    Notify(Event::Draw, m_pPlayer->pev->origin, g_vecZero, saved.notified);
    return call.Current() ? TRUE : FALSE;
}
void CSoulReaperEX::Holster(int skip)
{
    const CSOLWeaponCall call(*this);
    if (!call.Current(false)) return;
    Pull();
    saved.state.Holster();
    saved.deployed = false;
    refresh = false;
    Push();
    Notify(Event::Holster, m_pPlayer->pev->origin, g_vecZero);
    if (call.Current(false)) CBasePlayerWeapon::Holster(skip);
}
bool CSoulReaperEX::SaveInventorySnapshot(goldcraft::inventory::Snapshot& out) const noexcept
{
    out.kind = s::Id;
    out.bytes = sizeof(PurchaseState);
    auto copy = saved;
    copy.state.primary = m_flNextPrimaryAttack;
    copy.state.secondary = m_flNextSecondaryAttack;
    copy.state.idle = m_flTimeWeaponIdle;
    copy.state.clip = m_iClip;
    copy.state.reloading = m_fInReload != FALSE;
    PurchaseState snapshot{copy, {}, inFlight, life, round};
    for (int i = 0; i < inFlight; ++i)
    {
        const auto& o = flights[i];
        snapshot.flights[i] = {{o.position.x, o.position.y, o.position.z},
            {o.direction.x, o.direction.y, o.direction.z}, o.distance, o.slot, o.lease};
    }
    std::memcpy(out.data.data(), &snapshot, sizeof(snapshot));
    return true;
}
bool CSoulReaperEX::RestoreInventorySnapshot(const goldcraft::inventory::Snapshot& in) noexcept
{
    if (in.kind != s::Id || in.bytes != sizeof(PurchaseState) || !m_pPlayer) return false;
    PurchaseState snapshot{};
    std::memcpy(&snapshot, in.data.data(), sizeof(snapshot));
    if (snapshot.inFlight < 0 || snapshot.inFlight > int(flights.size())) return false;
    saved = snapshot.values;
    inFlight = snapshot.inFlight;
    for (int i = 0; i < inFlight; ++i)
    {
        const auto& o = snapshot.flights[i];
        flights[i] = {Vector(o.position), Vector(o.direction), o.distance, o.slot, o.lease};
    }
    // Drop/Deploy can already have emitted an empty draw. Correct the
    // presentation after the transaction has left the inventory walk.
    refresh = saved.deployed && m_pPlayer->m_pActiveItem == this;
    life = snapshot.life;
    round = snapshot.round;
    Push();
    return true;
}

// The client MP lacks the authoritative B/C/guard bodies. The geometry
// and committed-damage bookkeeping below are the documented scenario port.
void CSoulReaperEX::Credited(CCSOLScenarioMonster& target, CBaseEntity* source)
{
    if ((source != this && !(firing && source == m_pPlayer)) || !target.Pool() ||
        target.Slot() >= credit.size()) return;
    if (firing) hit = true;
    if (source == this) committed = true;
    const int index = m_pPlayer->entindex();
    if (index < 1 || index > 32) return;
    credit[target.Slot()] = target.Pool()->Lease(target);
    target.HostState().soulContributors |= 1u << (index - 1);
}
void CSoulReaperEX::CreditDeath(const CCSOLScenarioMonster& target, bool direct)
{
    if (!target.Pool() || target.Slot() >= credit.size()) return;
    auto& entry = credit[target.Slot()];
    const bool assisted = entry && entry == target.Pool()->Lease(target);
    entry = 0;
    if (direct || assisted) saved.state.Gain(1);
}
namespace
{
void Control(CCSOLScenarioMonster& monster, Attack kind, const Vector& center, const Vector& point)
{
    const auto* type = monster.Type();
    auto& host = monster.HostState();
    if (!type || type->priority != 0 || !CSOL_AppliesOrdinaryMonsterPhaseRules(*type) ||
        host.knockbackBlocked || host.frozenRemaining > 0 || kind == Attack::Fan) return;
    const float now = gpGlobals->time;
    auto& c = host.soulControl;
    if (kind == Attack::Strike)
    {
        const auto delta = center - point;
        c.Slow(now, 2.f, 50.f, monster.pev->gravity, 2.f);
        c.Impulse(now, delta.x, delta.y, delta.Length2D() / .3f, .3f);
    }
    else
    {
        const auto delta = point - center;
        if (kind == Attack::Shield) c.Slow(now, 2.5f, 100.f, monster.pev->gravity, 1.f);
        c.Impulse(now, delta.x, delta.y, kind == Attack::Shield ? 500.f : 200.f,
            kind == Attack::Ring ? .25f : .5f);
        monster.pev->velocity.z = 100.f;
        monster.pev->flags &= ~FL_ONGROUND;
    }
    monster.pev->velocity.x = c.dx;
    monster.pev->velocity.y = c.dy;
}
}
int CSoulReaperEX::Area(const CSOLWeaponCall& call, Attack kind, const Vector& start, const Vector& end)
{
    const bool active = kind != Attack::Orb && kind != Attack::Shield;
    const auto rt = Runtime();
    if (!rt || !call.Current(active)) return 0;
    const auto session = rt->session;
    auto& pool = session->Monsters();
    const auto generation = pool.Generation();
    const Vector delta = end - start;
    const float length = delta.Length();
    const Vector axis = length > 0 ? delta / length : g_vecZero;
    const float range = kind == Attack::Fan ? s::FanRange : kind == Attack::Strike ? s::StrikeRadius :
        kind == Attack::Orb ? s::OrbRadius : kind == Attack::Ring ? s::RingRadius : s::ShieldRadius;
    const int damage = kind == Attack::Fan ? s::FanDamage : kind == Attack::Strike ? s::StrikeDamage :
        kind == Attack::Orb ? s::OrbDamage : kind == Attack::Ring ? s::RingDamage : s::ShieldDamage;
    struct Mark { std::size_t slot; std::uint64_t lease; };
    std::array<Mark, CCSOLMonsterPool::CombatCapacity> marks;
    int count = 0, affected = 0;
    const int team = int(m_pPlayer->m_iTeam);
    // Complete the bounded broad phase before any trace or damage can spawn
    // replacements in other pool slots. Range checks reject before ray tests.
    for (std::size_t i = 0; i < marks.size(); ++i)
    {
        const auto* target = pool.At(i);
        if (!Alive(target, pool, team)) continue;
        const Vector direction = MonsterCenter(*target) - start;
        const float along = DotProduct(axis, direction);
        Vector offset = direction;
        if (kind == Attack::Strike)
        {
            if (along < 0 || along > length) continue;
            offset = direction - axis * along;
        }
        const float d2 = DotProduct(offset, offset);
        if (d2 > range * range || (kind == Attack::Fan && along < std::sqrt(d2) * s::FanCos)) continue;
        marks[count++] = {i, pool.Lease(*target)};
    }
    for (int i = 0; i < count; ++i)
    {
        const auto [slot, lease] = marks[i];
        auto* target = pool.ResolveLease(slot, lease, true);
        if (!Alive(target, pool, team)) continue;
        const auto point = MonsterCenter(*target);
        const Vector origin = kind == Attack::Strike ? start + axis * DotProduct(point - start, axis) : start;
        const bool visible = Clear(origin, point, m_pPlayer->edict());
        if (!call.Current(active) || pool.Generation() != generation) return affected;
        if (!visible || pool.ResolveLease(slot, lease, true) != target || !Alive(target, pool, team)) continue;
        committed = false;
        target->TakeDamage(pev, m_pPlayer->pev, float(damage), DMG_GENERIC);
        if (!call.Current(active) || pool.Generation() != generation) return affected;
        if (!committed) continue;
        ++affected;
        if (pool.ResolveLease(slot, lease, true) == target && Alive(target, pool, team))
            Control(*target, kind, origin, point);
    }
    return affected;
}
void CSoulReaperEX::Fire(const CSOLWeaponCall& call, const Vector& from, const Vector& aim)
{
    m_bDelayFire = true;
    ++m_iShotsFired;
    m_pPlayer->pev->effects |= EF_MUZZLEFLASH;
    m_pPlayer->m_iWeaponVolume = NORMAL_GUN_VOLUME;
    m_pPlayer->m_iWeaponFlash = BRIGHT_GUN_FLASH;
    hit = false;
    firing = true;
    CSOL_FireSoulBullet(*m_pPlayer, from, aim, s::BulletDamage);
    if (!call.Current(false)) return;
    if (call.Current()) Area(call, Attack::Fan, from, from + aim * s::FanRange);
    if (!call.Current(false)) return;
    firing = false;
    if (hit) saved.shield.Hit();
    if (!call.Current()) return;
    if (!(m_pPlayer->pev->flags & FL_ONGROUND)) KickBack(.32f, .22f, .22f, .022f, 3.1f, 2.1f, 7);
    else if (m_pPlayer->pev->velocity.Length2D() > 0) KickBack(.22f, .12f, .12f, .012f, 2.1f, 1.1f, 9);
    else if (m_pPlayer->pev->flags & FL_DUCKING) KickBack(.18f, .08f, .08f, .008f, 1.9f, .9f, 10);
    else KickBack(.2f, .1f, .1f, .01f, 2.f, 1.f, 10);
    if (call.Current())
    {
        const Vector origin = m_pPlayer->pev->origin;
        Notify(Event::Fire, origin, origin + aim * s::FanRange);
    }
}
void CSoulReaperEX::Strike(const CSOLWeaponCall& call, const Vector& from, const Vector& aim, bool first)
{
    TraceResult wall{};
    UTIL_TraceLine(from, from + aim * s::StrikeRange, ignore_monsters, m_pPlayer->edict(), &wall);
    if (!call.Current()) return;
    const auto end = wall.vecEndPos;
    if (first)
    {
        Notify(Event::Activate, m_pPlayer->pev->origin, end, (m_pPlayer->pev->flags & FL_DUCKING) != 0);
        if (!call.Current()) return;
        Area(call, Attack::Ring, from, from);
        if (!call.Current()) return;
    }
    Notify(Event::Strike, from, end, first);
    if (call.Current() && !wall.fAllSolid && !wall.fStartSolid) Area(call, Attack::Strike, from, end);
}
bool CSoulReaperEX::Launch(const CSOLWeaponCall& call, bool automatic)
{
    if (inFlight >= int(flights.size())) return false;
    const auto rt = Runtime();
    if (!rt || !call.Current()) return false;
    const auto session = rt->session;
    auto& pool = session->Monsters();
    const Vector eye = m_pPlayer->GetGunPosition();
    if (!call.Current()) return false;
    Orb orb{};
    orb.position = eye;
    Vector destination;
    if (automatic)
    {
        float best = s::AutoRadius * s::AutoRadius;
        const int team = int(m_pPlayer->m_iTeam);
        for (std::size_t i = 0; i < CCSOLMonsterPool::CombatCapacity; ++i)
        {
            const auto* target = pool.At(i);
            if (!Alive(target, pool, team)) continue;
            const auto point = MonsterCenter(*target), diff = point - eye;
            const float d2 = DotProduct(diff, diff);
            if (d2 > best) continue;
            const auto lease = pool.Lease(*target);
            const bool visible = Clear(eye, point, m_pPlayer->edict());
            if (!call.Current()) return false;
            if (!visible || pool.ResolveLease(i, lease, true) != target) continue;
            orb.slot = i; orb.lease = lease; best = d2; destination = point;
        }
        if (!orb.lease || !saved.state.AutoOrb()) return false;
        orb.direction = (destination - eye).Normalize();
    }
    else
    {
        UTIL_MakeVectors(m_pPlayer->pev->v_angle + m_pPlayer->pev->punchangle);
        if (!call.Current()) return false;
        orb.direction = gpGlobals->v_forward;
        TraceResult tr{};
        UTIL_TraceLine(eye, eye + orb.direction * 8192.f, dont_ignore_monsters, m_pPlayer->edict(), &tr);
        if (!call.Current()) return false;
        destination = tr.vecEndPos;
    }
    flights[inFlight++] = orb;
    saved.autoAt = gpGlobals->time + s::AutoCycle;
    Notify(Event::Launch, eye, destination, automatic);
    return true;
}
void CSoulReaperEX::Fly(const CSOLWeaponCall& call, float seconds)
{
    const auto rt = Runtime();
    if (!rt || !call.Current(false)) return;
    const auto session = rt->session;
    auto& pool = session->Monsters();
    for (int i = inFlight - 1; i >= 0; --i)
    {
        Orb orb = flights[i];
        float travel = std::min(8192.f - orb.distance, seconds * s::OrbSpeed);
        bool explode = false;
        if (orb.lease)
        {
            auto* target = pool.ResolveLease(orb.slot, orb.lease, true);
            if (Alive(target, pool, int(m_pPlayer->m_iTeam)))
            {
                const auto delta = MonsterCenter(*target) - orb.position;
                const float distance = delta.Length();
                orb.direction = delta.Normalize();
                if (distance <= travel + s::Metre)
                {
                    travel = std::max(0.f, distance - s::Metre);
                    explode = true;
                }
            }
            else orb.lease = 0;
        }
        const auto next = orb.position + orb.direction * travel;
        TraceResult tr{};
        UTIL_TraceLine(orb.position, next, dont_ignore_monsters, m_pPlayer->edict(), &tr);
        if (!call.Current(false) || i >= inFlight) return;
        orb.distance += travel;
        if (tr.flFraction < 1 || tr.fStartSolid || tr.fAllSolid)
        {
            explode = true;
            orb.position = tr.vecEndPos + tr.vecPlaneNormal;
        }
        else orb.position = next;
        if (!explode && orb.distance < 8192.f) { flights[i] = orb; continue; }
        flights[i] = flights[--inFlight];
        if (!explode) continue;
        Notify(Event::Explode, orb.position, orb.position);
        if (!call.Current(false)) return;
        Area(call, Attack::Orb, orb.position, orb.position);
        if (!call.Current(false) || i > inFlight) return;
    }
}

bool CSoulReaperEX::Allowed() const
{
    return m_pPlayer && m_pPlayer->pev->health > 0 && m_pPlayer->pev->deadflag == DEAD_NO &&
        !m_pPlayer->m_bIsDefusing && m_pPlayer->m_bCanShoot && g_pGameRules &&
        !g_pGameRules->IsFreezePeriod() && saved.deployed && m_pPlayer->m_flNextAttack <= 0;
}
void CSoulReaperEX::WeaponReloadCompleted(int)
{
    m_iShotsFired = 0;
    m_bDelayFire = false;
    saved.state.reloading = false;
    CSOL_SetAmmoCount(*m_pPlayer, m_iPrimaryAmmoType, Reserve);
}
void CSoulReaperEX::ItemPostFrame()
{
    if (!m_pPlayer || !saved.deployed) return;
    if (m_fInReload)
    {
        if (m_pPlayer->m_flNextAttack > 0) return;
        const CSOLWeaponCall call(*this);
        if (!call.Current()) return;
        const int loaded = std::max(0, s::Clip - m_iClip);
        m_iClip += loaded;
        m_fInReload = FALSE;
        m_pPlayer->TabulateAmmo();
        if (!call.Current() || !CSOL_ScenarioSkillReload(*this) || !call.Current()) return;
        CSOL_WeaponReloadCompleted(*this, loaded);
        if (!call.Current()) return;
    }
    const int buttons = m_pPlayer->pev->button;
    Input((buttons & IN_ATTACK) != 0, (buttons & IN_ATTACK2) != 0, (buttons & IN_RELOAD) != 0);
}
void CSoulReaperEX::Input(bool left, bool right, bool reload)
{
    if (!Allowed()) return;
    Pull();
    auto& v = saved.state;
    const auto step = v.Input(left, right, reload);
    // This weapon bypasses CBasePlayerWeapon::ItemPostFrame. Only its
    // ordinary shot uses the gun interval, never the energy attacks.
    if (step.action == Action::Shoot && csol::scenario::enchant::Enabled())
    {
        using namespace csol::scenario::enchant;
        v.primary = v.secondary = s::Cycle * CombinedTime(1.f, fx::Status(*m_pPlayer, *this).shotTime);
    }
    if (!left)
    {
        m_iShotsFired = 0;
        ResetEmptySound();
    }
    if (step.action == Action::None) return;
    const CSOLWeaponCall call(*this);
    if (!call.Current()) return;
    if (step.action == Action::Reload)
    {
        if (!DefaultReload(s::Clip, step.animation, 2.f) || !call.Current()) return;
        m_flTimeWeaponIdle = m_pPlayer->m_flNextAttack + .03f;
        m_pPlayer->SetAnimation(PLAYER_RELOAD);
        return;
    }
    if (step.action == Action::Manual && !Launch(call, false))
    {
        if (call.Current()) { v.jade += s::JadeCost; v.strikeLock = 0; Pull(); }
        return;
    }
    if (!call.Current()) return;
    Push();
    if (step.action == Action::Empty) { PlayEmptySound(); return; }
    if (step.animation >= 0) SendWeaponAnim(step.animation, UseDecrement());
    if (!call.Current() || step.action == Action::Idle) return;
    m_pPlayer->SetAnimation(PLAYER_ATTACK1);
    if (!call.Current() || step.action == Action::Manual) return;
    UTIL_MakeVectors(m_pPlayer->pev->v_angle + m_pPlayer->pev->punchangle);
    if (!call.Current()) return;
    const Vector aim = gpGlobals->v_forward;
    const Vector from = m_pPlayer->GetGunPosition();
    if (!call.Current()) return;
    if (step.action == Action::Shoot) Fire(call, from, aim);
    else Strike(call, from, aim, step.action == Action::Start);
}
void CSoulReaperEX::Advance(float seconds, std::uint64_t generation)
{
    if (!m_pPlayer || m_pPlayer->pev->deadflag != DEAD_NO || m_pPlayer->pev->health <= 0 ||
        !ready || !(seconds > 0)) return;
    if (life != m_pPlayer->m_iNumSpawns || round != generation)
    {
        const bool stale = life || round;
        if (stale)
        {
            // Some hosts advance without invoking native Spawn. The ordinary
            // spawn path already cleared life and round and skips this branch.
            const int energy = CarryEnergy(generation) ? saved.state.energy : 0;
            Reset();
            saved.state.energy = energy;
        }
        saved.deployed = m_pPlayer->m_pActiveItem == this;
        life = m_pPlayer->m_iNumSpawns;
        round = generation;
        if (stale)
        {
            const CSOLWeaponCall call(*this);
            if (!call.Current(false)) return;
            Notify(Event::State, m_pPlayer->pev->origin, g_vecZero, 1);
            if (!call.Current(false)) return;
        }
    }
    Pull();
    const auto step = saved.state.Advance(seconds);
    Push();
    const float now = gpGlobals->time;
    const bool automatic = saved.state.HasOrb() && now >= saved.autoAt && Allowed();
    const bool shield = saved.shield.Ready(now) && !saved.notified;
    if (!inFlight && !automatic && !shield && step.animation < 0 && !refresh) return;
    const CSOLWeaponCall call(*this);
    if (!call.Current(false)) return;
    if (refresh)
    {
        refresh = false;
        if (call.Current())
        {
            Notify(Event::Draw, m_pPlayer->pev->origin, g_vecZero,
                (saved.notified ? s::DrawShield : 0) | (saved.state.striking ? s::DrawStrike : 0));
            if (!call.Current(false)) return;
        }
    }
    if (step.animation >= 0 && call.Current())
    {
        SendWeaponAnim(step.animation, UseDecrement());
        if (!call.Current(false)) return;
        Notify(Event::State, m_pPlayer->pev->origin, g_vecZero);
        if (!call.Current(false)) return;
    }
    if (shield)
    {
        saved.notified = true;
        const int index = m_pPlayer->entindex();
        if (index > 0 && index < int(guardVisible.size())) guardVisible[index] = true;
        Notify(Event::ShieldReady, m_pPlayer->pev->origin, g_vecZero, 0, true);
        if (!call.Current(false)) return;
    }
    if (inFlight)
    {
        Fly(call, seconds);
        if (!call.Current(false)) return;
    }
    if (automatic && call.Current())
    {
        saved.autoAt = now + s::AutoCycle;
        Launch(call, true);
    }
}
void CSoulReaperEX::Protection(const CSOLWeaponCall& call)
{
    const auto rt = Runtime();
    if (!rt || !rt->players || !call.Current(false)) return;
    const auto players = rt->players;
    const auto origin = m_pPlayer->pev->origin;
    const EHANDLE handle(m_pPlayer);
    players->RemoveMonsterFrost(handle);
    if (!call.Current(false)) return;
    Notify(Event::Protect, origin, origin);
    if (!call.Current(false)) return;
    const int count = Area(call, Attack::Shield, origin, origin);
    if (!count || !call.Current(false)) return;
    CSOLPlayerRecoveryCall recovery(rt, handle, [](const void* p)
        { return static_cast<const CSOLWeaponCall*>(p)->Current(false); }, &call);
    csol::scenario::ConfigError error;
    bool applied{};
    if (!players->ApplyRecovery(recovery, float(s::Shield::Heal(count)), applied, error) &&
        call.Current(false) && !error.message.empty())
        ALERT(at_error, "[CSOL] soul recovery: %s\n", error.message.c_str());
}
bool CSoulReaperEX::Block(float damage)
{
    if (!m_pPlayer || m_pPlayer->pev->deadflag != DEAD_NO || life != m_pPlayer->m_iNumSpawns) return false;
    const auto result = saved.shield.Damage(gpGlobals->time, damage, m_pPlayer->pev->health);
    if (result == s::Shield::Result::Accept) return false;
    if (result == s::Shield::Result::Counter)
    {
        saved.notified = false;
        const int index = m_pPlayer->entindex();
        if (index > 0 && index < int(guardVisible.size())) guardVisible[index] = false;
        const CSOLWeaponCall call(*this);
        if (call.Current(false)) Protection(call);
    }
    return true;
}
bool CSOL_SoulGuardBlocks(CBasePlayer& player, float damage)
{
    if (ready && damage > 0)
        if (auto* weapon = Equipped(player)) return weapon->Block(damage);
    return false;
}
void CSOL_ResetSoul(CBasePlayerWeapon& w, bool detached)
{
    if (CSOL_IsSoul(w)) static_cast<CSoulReaperEX&>(w).Reset(detached, !detached);
}
void CSOL_PackSoul(CBasePlayerWeapon& w, weapon_data_s& data)
{
    if (!CSOL_IsSoul(w)) return;
    auto& weapon = static_cast<CSoulReaperEX&>(w);
    weapon.Pull();
    s::Write(weapon.saved.state, data);
}
