// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "../scenario/custom/death_ray.hpp"
#include <cstdint>

class CBaseEntity;
class CBasePlayer;
class CBasePlayerWeapon;
class CCSOLScenarioMonster;
class CCSOLMonsterPool;
class Vector;
struct TraceResult;
struct entvars_s;
struct entity_state_s;

namespace csol::scenario::enchant::fx
{
struct Config;
struct Effects;
struct Slot
{
    std::uint64_t generation{}; // Connection generation, independent of respawn.
    int slot{}, id{}, level{}, branch{}; // slot 1/2, id 1..26, level 1..4, branch 0/1/2.
    float procMult{1}, powerMult{1};
    bool perShotOnly{};
    int pactShots{10};
    explicit operator bool() const noexcept
    { return generation && slot >= 1 && slot <= 2 && id >= 1 && id <= 26 && level >= 1 && level <= 4; }
};
struct Projectile
{
    Slot slot{};
    std::uint64_t epoch{}, serial{};
    int actor{}, life{}, weapon{}, clip{}, capacity{}, consumed{};
    bool charged{}, piercing{};
};
struct Policy
{
    const Config* effects{}; // Null when off, maintained for this map on the server thread.
    float vulnerabilityCap{2}, nukeCap{5000};
    int perSecond{8}, perFrame{16}, lights{4}, singularities{8}, pools{16};
};
enum class Cue { Medical, Blood, Jackpot, LastStand, Charged, Cleanse };
enum HudFlags : int { FinalClip=1, Frenzy=2, Charged=4, MarkedRound=8 };
struct Hud
{
    int stacks{}, charge{}, flags{}, weapon{};
    float shotTime{1}, reloadTime{1}; // Intervals, before mastery and prediction clamps.
};
struct Bounty
{
    float money{1}, chance{1}, coins{1};
    bool guaranteed{}, bag{};
    int bagCoins{};
};

namespace Host
{
// Provided by the scenario owner. No gameplay.json access on a hot path.
Policy Rules();
void StopDeathRay(CBasePlayer& player, const CBasePlayerWeapon& weapon);
void DeathRay(const ray::Volley& volley);
void DeathRayImpact(const ray::ImpactFx& hit);
void Laser(int actor, const Vector& from, const Vector& to, float width, bool split, bool fallback);
Slot SlotFor(CBasePlayer& player, const CBasePlayerWeapon* weapon, int slot = 0);
void GainXP(CBasePlayer& player, Slot owner, int xp);
void Feedback(CBasePlayer& player, Cue cue);
bool Stamina(CBasePlayer& player, float amount); // Return true when full including infinite noon.
float MaxArmor(CBasePlayer& player);
void ReduceKick(CBasePlayer& player, float seconds, float duration);
void Cleanse(CBasePlayer& player);
bool Night();
bool Charging(CCSOLScenarioMonster& monster); // Siren's sonic wind-up only.
void Interrupt(CCSOLScenarioMonster& monster);
}

// Bind once after map/round setup. Clear before revoking map access or on replay.
// Frame drives logical scene entities, expiry, movement and visual budgets.
void Precache();
void Bind(CCSOLMonsterPool& pool);
void Reset();
void Frame();
void Depart(int playerSlot);
void Died(int playerSlot);
void Changed(int playerSlot, int weaponSlot); // New enchant on this slot, not a gun swap.
void Retire(CCSOLScenarioMonster& monster); // Before pool release, after Killed.

// Raw hit after attack/mastery and hit group. Respect actual boss immunity gates.
// Preserve incoming damage for bypass logic before ResolvePreArmorDamage.
// Call Commit once after AllowDeath (before death dispatch), or after a special hit.
// Guarded damage never dispatches another proc.
class Hit final
{
public:
    Hit(CCSOLScenarioMonster& monster, entvars_s* attacker, float& damage, bool weapon = true);
    ~Hit();
    Hit(const Hit&) = delete;
    Hit& operator=(const Hit&) = delete;
    int SourceId() const;
    bool IgnoreArmor() const { return bypass_; }
    float ArmorFraction() const { return armor_; } // Fraction of normal absorption.
    bool ForceGib() const { return gib_; }
    void Critical(float& damage);
    float FinalDamage(float damage) const;
    void Commit(float dealt, bool lethal);
private:
    friend struct Effects;
    Hit* previous_{};
    void* state_{};
    float armor_{1};
    bool bypass_{}, gib_{}, committed_{};
};
void Killed(CCSOLScenarioMonster& victim, CBasePlayer* killer);
Bounty Loot(CCSOLScenarioMonster& victim, CBasePlayer* killer);
float WallDamage(CBaseEntity& wall, entvars_s* attacker, float damage);
bool ForceGib(CCSOLScenarioMonster& victim);
int SecondaryWeapon(CCSOLScenarioMonster& victim, entvars_s* attacker);
bool SecondaryHead(CCSOLScenarioMonster& victim);
bool DirectShot(const entvars_s* attacker);

// Multipliers are relative to the current host speed, never to a cached gait.
float MonsterSpeed(CCSOLScenarioMonster& monster);
bool Frozen(CCSOLScenarioMonster& monster);
void Contact(CCSOLScenarioMonster& monster, CBaseEntity* other);
void Pack(CCSOLScenarioMonster& monster, entity_state_s& state);
float PlayerSpeed(CBasePlayer& player);
float MeleeDamage(CBasePlayer& player, CCSOLScenarioMonster& target, float damage);
bool FuryActive(CBasePlayer& player);
bool HealthLocked(CBasePlayer& player) noexcept;
float IncomingScale(entvars_s* attacker);
float LethalDamage(CBasePlayer& player, float damage, bool swallowed);
Hud Status(CBasePlayer& player, const CBasePlayerWeapon& weapon);
bool FreeReload(CBasePlayer& player, const CBasePlayerWeapon& weapon);
void ReloadStarted(CBasePlayer& player, const CBasePlayerWeapon& weapon);
void Reloaded(CBasePlayer& player, CBasePlayerWeapon& weapon);
}

class CSOLAmmoEnchantDamageGuard final
{
public:
    CSOLAmmoEnchantDamageGuard();
    ~CSOLAmmoEnchantDamageGuard();
    CSOLAmmoEnchantDamageGuard(const CSOLAmmoEnchantDamageGuard&) = delete;
    CSOLAmmoEnchantDamageGuard& operator=(const CSOLAmmoEnchantDamageGuard&) = delete;
    static bool Active();
};

class CSOLAmmoEnchantShot final
{
public:
    CSOLAmmoEnchantShot(CBaseEntity* shooter, const Vector& source, const CBasePlayerWeapon* weapon = nullptr, int consumed = 1);
    CSOLAmmoEnchantShot(CBaseEntity* shooter, const Vector& source, const csol::scenario::enchant::fx::Projectile& saved);
    csol::scenario::enchant::fx::Projectile Capture() const;
    ~CSOLAmmoEnchantShot();
    CSOLAmmoEnchantShot(const CSOLAmmoEnchantShot&) = delete;
    CSOLAmmoEnchantShot& operator=(const CSOLAmmoEnchantShot&) = delete;
    void Pellet(const Vector& direction, float horizontal, float vertical) const;
    void Trace(CBaseEntity* target, float raw, const Vector& direction, const TraceResult* trace) const;
    bool Protects(const CBasePlayer& ally, const entvars_s* attacker) const;
    static const CSOLAmmoEnchantShot* Current();
private:
    friend struct csol::scenario::enchant::fx::Effects;
    const CSOLAmmoEnchantShot* previous_{};
    const entvars_s* weaponOwner_{};
    void* state_{};
};
