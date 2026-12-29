// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "../../scenario/custom/weapon_mastery.hpp"
#include <memory>

class CBasePlayer;
class CBasePlayerItem;
class CBasePlayerWeapon;
class CBaseEntity;
class CCSOLScenarioMonster;
class CCSOLScenarioRuntime;
struct entvars_s;
struct weapon_data_s;

void CSOL_LinkMasteryMessage();
void CSOL_ShowMasteryPromotion(CBasePlayer& player, unsigned tier);
void CSOL_SendMasteryPolicy(CBasePlayer& player, const csol::scenario::custom::WeaponMastery& mastery);
void CSOL_PackMasterySnapshot(CBasePlayer& player, weapon_data_s* data);

std::shared_ptr<CCSOLScenarioRuntime> CSOL_ScenarioMasteryRuntime();
csol::scenario::custom::MasteryCredit CSOL_MasteryPlayerCredit(CCSOLScenarioRuntime& runtime,
    CBasePlayer& player, int weapon);

// Capture the actual weapon at ItemPostFrame or at its own delayed callback.
// A pending burst or melee callback keeps its weapon even after a switch.
class CSOLMasteryWeaponAction final
{
public:
    explicit CSOLMasteryWeaponAction(CBasePlayerItem& item, bool deferred = false);
    ~CSOLMasteryWeaponAction();
    CSOLMasteryWeaponAction(const CSOLMasteryWeaponAction&) = delete;
    CSOLMasteryWeaponAction& operator=(const CSOLMasteryWeaponAction&) = delete;

    static const CSOLMasteryWeaponAction* Current();
    bool CurrentFor(const CBasePlayerWeapon& candidate) const;
    bool SameRound(const CCSOLScenarioRuntime& candidate) const;

    std::shared_ptr<CCSOLScenarioRuntime> runtime;
    CBasePlayerWeapon* weapon{};
    entvars_s* attacker{};
    csol::scenario::custom::MasteryCredit credit;
    csol::scenario::custom::MasteryModifiers modifiers;
    std::uint64_t round{};
    bool deferred{};
private:
    const CSOLMasteryWeaponAction* previous{};
};

float CSOL_MasteryReloadTime(const CBasePlayerWeapon& weapon, float duration);

// Scope the native SendWeaponAnim that presents a committed reload phase.
// The weapon identity prevents unrelated callbacks from inheriting the rate.
class CSOLMasteryReloadAnimation
{
public:
    CSOLMasteryReloadAnimation(const CBasePlayerWeapon& weapon, float timeScale)
        : previous_(current_), weapon_(&weapon), timeScale_(timeScale)
    {
        current_ = this;
    }
    ~CSOLMasteryReloadAnimation() { current_ = previous_; }
    CSOLMasteryReloadAnimation(const CSOLMasteryReloadAnimation&) = delete;
    CSOLMasteryReloadAnimation& operator=(const CSOLMasteryReloadAnimation&) = delete;

    static float TimeScale(const CBasePlayerWeapon& weapon)
    {
        return current_ && current_->weapon_ == &weapon ? current_->timeScale_ : 1.0f;
    }

private:
    static inline thread_local const CSOLMasteryReloadAnimation* current_{};
    const CSOLMasteryReloadAnimation* previous_;
    const CBasePlayerWeapon* weapon_;
    float timeScale_;
};

void CSOL_PlayMasteryReloadAnimation(CBasePlayerWeapon& weapon, int sequence, int skipLocal, float timeScale);
void CSOL_SendMasteryReloadAnimation(CBasePlayerWeapon& weapon, int sequence, float timeScale);
float CSOL_MasteryShotTime(const CBasePlayerWeapon& weapon, float duration);
void CSOL_MasteryScaleGuestShot(const CBasePlayerWeapon& weapon, float now, float& primary,
    float* secondary = nullptr, float* extra = nullptr);
bool CSOL_MasteryPrimaryAttack(CBasePlayerWeapon& weapon);

// Called from the actual multi-damage dispatch. Other direct TakeDamage
// calls with a player inflictor do not inherit the active weapon's credit.
void CSOL_MasteryTraceDamage(CBaseEntity& target, entvars_s* inflictor, entvars_s* attacker,
    float damage, int bits);

class CSOLMasteryHit
{
public:
    CSOLMasteryHit(CCSOLScenarioMonster& target, entvars_s* inflictor, entvars_s* attacker,
        bool independent, float& damage, int actionWeapon = 0);
    CSOLMasteryHit(CCSOLScenarioMonster& target, entvars_s* inflictor, entvars_s* attacker,
        bool independent, float& damage, int actionWeapon, bool ignoreMultiplier);
    ~CSOLMasteryHit();
    bool Enabled() const { return m_enabled; }
    CSOLMasteryHit(const CSOLMasteryHit&) = delete;
    CSOLMasteryHit& operator=(const CSOLMasteryHit&) = delete;

    static csol::scenario::custom::MasteryCredit Credit(const CCSOLScenarioMonster& target,
        const entvars_s* inflictor, const entvars_s* attacker);
private:
    CSOLMasteryHit* m_previous{};
    const CCSOLScenarioMonster* m_target{};
    const entvars_s* m_inflictor{};
    const entvars_s* m_attacker{};
    csol::scenario::custom::MasteryCredit m_credit;
    bool m_enabled{};
};
