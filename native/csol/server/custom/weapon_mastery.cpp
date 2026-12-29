// SPDX-License-Identifier: GPL-3.0-or-later
#include "precompiled.h"
#include "weapon_mastery.h"
#include "../ammo_enchant.h"
#include "../ammo_enchant_effects.h"
#include "../ammo_enchant_weapon.h"
#include "../../scenario/custom/ammo_enchant.hpp"
#include "interface.h"
#include "goldcraft/csol_mastery_admin_api.hpp"
#include "../scenario/core/scenario_player_runtime.h"
#include "../scenario/core/scenario_runtime.h"
#include "../scenario/core/scenario_session.h"
#include "../weapons/weapons.h"
#include "../weapons/weapon_call_guard.h"
#include "../../weapons/balrog11.hpp"
#include "../../weapons/skull1.hpp"

#include <cmath>

namespace
{
using csol::scenario::custom::MasteryCredit;
using csol::scenario::custom::MasteryPlayer;
using csol::scenario::custom::MasteryModifiers;
struct TraceHit
{
    const CSOLMasteryWeaponAction* frame;
    CBaseEntity* target;
    bool consumed{};
};
struct Trigger
{
    const CBasePlayerWeapon* weapon;
    bool fired{};
};
thread_local Trigger* activeTrigger{};
thread_local const CSOLMasteryWeaponAction* activeFrame{};
thread_local TraceHit* activeTrace{};
thread_local CSOLMasteryHit* activeHit{};
int masteryMessage{}, masteryReloadMessage{};
// CoF deferred hand strikes and gun butts carry this damage tag.
constexpr int GuestMeleeDamage = 0x04001000;

template<class T> struct Scope
{
    T*& destination;
    T* previous;
    Scope(T*& slot, T* value) : destination(slot), previous(slot) { slot = value; }
    ~Scope() { destination = previous; }
};

const MasteryModifiers* Timing(const CBasePlayerWeapon& weapon)
{
    const auto* frame = CSOLMasteryWeaponAction::Current();
    return frame && frame->CurrentFor(weapon) ? &frame->modifiers : nullptr;
}
}

void csol::scenario::enchant::MarkShot(const CBasePlayerWeapon& weapon) noexcept
{
    if (activeTrigger && activeTrigger->weapon == &weapon) activeTrigger->fired = true;
}

void CSOL_ShowMasteryPromotion(CBasePlayer& player, unsigned tier)
{
    constexpr const char* messages[] = {
        nullptr,
        "武器熟练度升至一档，换弹加快",
        "武器熟练度升至二档，换弹进一步加快，伤害提高",
        "武器熟练度升至三档，射速和伤害提高",
    };
    if (tier > 0 && tier < std::size(messages)) UTIL_ShowMessage(messages[tier], &player, true);
}

namespace
{
MasteryPlayer RegisteredMasteryPlayer(CCSOLScenarioRuntime& runtime, CBasePlayer& player)
{
    if (player.m_iTeam != CT ||
        player.has_disconnected || (player.pev->flags & (FL_DORMANT | FL_FAKECLIENT | FL_KILLME)))
        return {};
    const auto players = runtime.players;
    if (!players || !g_engfuncs.pfnIndexOfEdict) return {};
    const EHANDLE owner(&player);
    const int slot = player.entindex();
    const auto* state = players->Find(owner, slot);
    return state ? MasteryPlayer{state->generation, state->slot} : MasteryPlayer{};
}

class MasteryAdmin final : public csol::IMasteryAdmin
{
public:
    int HeldWeapon(int slot, int userId, bool advance, csol::HeldMastery& result) override
    {
        const auto runtime = CSOL_ScenarioMasteryRuntime();
        if (!runtime || !gpGlobals || slot < 1 || slot > gpGlobals->maxClients || userId <= 0 ||
            !g_engfuncs.pfnGetPlayerUserId) return -1;
        auto* player = UTIL_PlayerByIndex(slot);
        if (!player || player->pev->deadflag != DEAD_NO || player->pev->health <= 0) return -1;
        const EHANDLE owner(player);
        if (GETPLAYERUSERID(player->edict()) != userId || owner.Get<CBaseEntity>() != player) return -1;
        const auto registration = RegisteredMasteryPlayer(*runtime, *player);
        if (!registration || owner.Get<CBaseEntity>() != player || CSOL_ScenarioMasteryRuntime() != runtime) return -1;
        auto& mastery = *runtime->session->Mastery();
        const unsigned promoted = advance ? mastery.AdvanceTier(registration) : 0;
        const unsigned tier = mastery.Tier(registration);
        const auto modifiers = mastery.Modifiers(tier);
        result = {int(tier), int(mastery.Kills(registration)), int(mastery.NextThreshold(tier)),
            modifiers.reloadTime, modifiers.damage, 1.0f / modifiers.shotInterval};
        if (promoted) CSOL_ShowMasteryPromotion(*player, promoted);
        return promoted ? 1 : 0;
    }
} masteryAdmin;

using csol::IMasteryAdmin;
EXPOSE_SINGLE_INTERFACE_GLOBALVAR(MasteryAdmin, IMasteryAdmin, csol::MasteryAdminVersion, masteryAdmin);
}

void CSOL_LinkMasteryMessage()
{
    using namespace csol::scenario::custom;
    if (!g_engfuncs.pfnRegUserMsg) return;
    masteryMessage = REG_USER_MSG(MasteryPolicyMessage, MasteryPolicySize);
    masteryReloadMessage = REG_USER_MSG(MasteryReloadMessage, MasteryReloadMessageSize);
    csol::scenario::enchant::LinkMessage();
}

void CSOL_SendMasteryPolicy(CBasePlayer& player, const csol::scenario::custom::WeaponMastery& mastery)
{
    if (!masteryMessage || player.has_disconnected || (player.pev->flags & FL_FAKECLIENT) ||
        !g_engfuncs.pfnGetInfoKeyBuffer || !g_engfuncs.pfnInfoKeyValue) return;
    const auto timing = mastery.Timing();
    const EHANDLE handle(&player);
    CSOLScenarioSdkScope scope;
    auto* info = GET_INFO_BUFFER(player.edict());
    if (!info || !scope.Current() || handle.Get<CBaseEntity>() != &player) return;
    const auto* version = GET_KEY_VALUE(info, csol::scenario::custom::MasteryPolicyKey);
    if (!scope.Current() || handle.Get<CBaseEntity>() != &player || !version || Q_strcmp(version, "1")) return;
    MESSAGE_BEGIN(MSG_ONE, masteryMessage, nullptr, player.pev);
    WRITE_LONG(std::bit_cast<std::int32_t>(timing.reloadFirst));
    WRITE_LONG(std::bit_cast<std::int32_t>(timing.reloadAdvanced));
    WRITE_LONG(std::bit_cast<std::int32_t>(timing.shotInterval));
    MESSAGE_END();
}

void CSOL_PlayMasteryReloadAnimation(CBasePlayerWeapon& weapon, int sequence, int skipLocal, float timeScale)
{
    const CSOLMasteryReloadAnimation presentation(weapon, timeScale);
    weapon.SendWeaponAnim(sequence, skipLocal);
}

void CSOL_SendMasteryReloadAnimation(CBasePlayerWeapon& weapon, int sequence, float timeScale)
{
    using namespace csol::scenario::custom;
    auto* player = weapon.m_pPlayer;
    if (!masteryReloadMessage || !player || player->m_pActiveItem != &weapon ||
        player->has_disconnected || (player->pev->flags & (FL_FAKECLIENT | FL_DORMANT)) ||
        !player->pev->viewmodel || player->pev->weaponanim != sequence ||
        sequence < 0 || sequence > 255 || !ValidMasteryTimeScale(timeScale) ||
        !g_engfuncs.pfnGetInfoKeyBuffer || !g_engfuncs.pfnInfoKeyValue || !g_engfuncs.pfnModelIndex) return;
    const CSOLWeaponCall call(&weapon);
    auto* info = GET_INFO_BUFFER(player->edict());
    if (!info || !call.Current(true)) return;
    const auto* version = GET_KEY_VALUE(info, MasteryReloadKey);
    if (!call.Current(true) || !version || Q_strcmp(version, "1")) return;
    const int model = MODEL_INDEX(STRING(player->pev->viewmodel));
    if (!call.Current(true) || model <= 0 || model > 65535 || player->pev->weaponanim != sequence) return;
    MESSAGE_BEGIN(MSG_ONE, masteryReloadMessage, nullptr, player->pev);
    WRITE_SHORT(model);
    WRITE_BYTE(sequence);
    WRITE_LONG(std::bit_cast<std::int32_t>(timeScale));
    MESSAGE_END();
}

void CSOL_PackMasterySnapshot(CBasePlayer& player, weapon_data_t* data)
{
    const auto runtime = CSOL_ScenarioMasteryRuntime();
    if (!runtime) return;
    const auto owner = RegisteredMasteryPlayer(*runtime, player);
    auto* mastery = runtime->session->Mastery();
    if (!owner || !mastery) return;
    const float field = csol::scenario::custom::MasteryTierField(mastery->Tier(owner));
    for (int slot = 0; slot < csol::LegacyWeaponLimit; ++slot)
    {
        auto& item = data[slot];
        if (csol::ValidWeaponId(item.m_iId)) item.m_fReloadTime = field;
    }
}

MasteryCredit CSOL_MasteryPlayerCredit(CCSOLScenarioRuntime& runtime, CBasePlayer& player, int weapon)
{
    if (!csol::ValidWeaponId(weapon)) return {};
    const auto owner = RegisteredMasteryPlayer(runtime, player);
    return owner ? MasteryCredit{owner.registration, owner.slot, weapon} : MasteryCredit{};
}

CSOLMasteryWeaponAction::CSOLMasteryWeaponAction(CBasePlayerItem& item, bool isDeferred)
    : deferred(isDeferred), previous(activeFrame)
{
    activeFrame = nullptr;
    runtime = CSOL_ScenarioMasteryRuntime();
    if (!runtime) return;
    weapon = static_cast<CBasePlayerWeapon*>(item.GetWeaponPtr());
    if (!weapon || !weapon->m_pPlayer) return;
    auto& player = *weapon->m_pPlayer;
    if (!deferred && player.m_pActiveItem != weapon) return;
    const EHANDLE owner(&player), source(weapon);
    credit = CSOL_MasteryPlayerCredit(*runtime, player, weapon->m_iId);
    if (!credit || owner.Get<CBasePlayer>() != &player || source.Get<CBasePlayerWeapon>() != weapon ||
        weapon->m_pPlayer != &player || credit.weapon != weapon->m_iId ||
        (!deferred && player.m_pActiveItem != weapon)) return;
    const auto* mastery = runtime->session->Mastery();
    if (!mastery) return;
    attacker = player.pev;
    round = runtime->session->Map().RoundGeneration();
    // One tier per command or deferred attack. The killing hit that earns a
    // tier leaves the shot's remaining pellets and recovery time intact.
    modifiers = mastery->Modifiers(mastery->Tier(credit.Owner()));
    activeFrame = this;
}

CSOLMasteryWeaponAction::~CSOLMasteryWeaponAction() { activeFrame = previous; }

const CSOLMasteryWeaponAction* CSOLMasteryWeaponAction::Current() { return activeFrame; }

bool CSOLMasteryWeaponAction::SameRound(const CCSOLScenarioRuntime& candidate) const
{
    return runtime.get() == &candidate && !runtime->Closing() && runtime->session &&
        round == runtime->session->Map().RoundGeneration();
}

bool CSOLMasteryWeaponAction::CurrentFor(const CBasePlayerWeapon& candidate) const
{
    return weapon == &candidate && credit.weapon == candidate.m_iId &&
        candidate.m_pPlayer && candidate.m_pPlayer->pev == attacker &&
        (deferred || candidate.m_pPlayer->m_pActiveItem == weapon) && SameRound(*runtime);
}

float CSOL_MasteryReloadTime(const CBasePlayerWeapon& weapon, float duration)
{
    using namespace csol::scenario::enchant;
    const auto* modifiers = Timing(weapon);
    float scale = modifiers ? modifiers->reloadTime : 1.0f;
    if (Enabled() && weapon.m_pPlayer)
        scale = CombinedTime(scale, fx::Status(*weapon.m_pPlayer, weapon).reloadTime);
    return duration * scale;
}

float CSOL_MasteryShotTime(const CBasePlayerWeapon& weapon, float duration)
{
    using namespace csol::scenario::enchant;
    const auto* modifiers = Timing(weapon);
    float scale = modifiers ? modifiers->shotInterval : 1.0f;
    if (Enabled() && weapon.m_pPlayer)
        scale = CombinedTime(scale, fx::Status(*weapon.m_pPlayer, weapon).shotTime);
    return duration * scale;
}

void CSOL_MasteryScaleGuestShot(const CBasePlayerWeapon& weapon, float now, float& primary,
    float* secondary, float* extra)
{
    const float interval = CSOL_MasteryShotTime(weapon, 1.0f);
    if (interval == 1.0f) return;
    const auto scale = [now, interval](float& deadline)
    {
        if (deadline > now) deadline = now + (deadline - now) * interval;
    };
    scale(primary);
    if (secondary) scale(*secondary);
    if (extra) scale(*extra);
}

bool CSOL_MasteryPrimaryAttack(CBasePlayerWeapon& weapon)
{
    const float interval = CSOL_MasteryShotTime(weapon, 1.0f);
    if (interval == 1.0f || weapon.m_iId == csol::balrog11::Id ||
        weapon.m_iId == csol::skull1::Id ||
        weapon.m_iId == csol::BeamgunId || weapon.m_iId == csol::BeamgunLEId)
    {
        weapon.PrimaryAttack();
        return true;
    }

    // Observe ammunition inside PrimaryAttack, after native reload completion
    // and before ItemPostFrame can refill infinite ammunition or run WeaponIdle.
    const CSOLWeaponCall call(&weapon);
    if (!call.Current(true)) return false;
    const int clip = weapon.m_iClip;
    const float primary = weapon.m_flNextPrimaryAttack;
    // A real round can be refunded before PrimaryAttack returns. A dry
    // trigger, spin-up or failed launch must never shorten the cooldown.
    Trigger trigger{&weapon};
    const Scope scopedTrigger(activeTrigger, &trigger);
    weapon.PrimaryAttack();
    if (!call.Current(true)) return false;
    if (clip <= weapon.m_iClip && !trigger.fired) return true;

    const float now = UTIL_WeaponTimeBase();
    const float deadline = weapon.m_flNextPrimaryAttack;
    if (deadline > now && deadline != primary)
    {
        const float adjusted = now + (deadline - now) * interval;
        weapon.m_flNextPrimaryAttack = adjusted;
        if (weapon.m_flNextSecondaryAttack == deadline)
            weapon.m_flNextSecondaryAttack = adjusted;
    }
    return true;
}

void CSOL_MasteryTraceDamage(CBaseEntity& target, entvars_t* inflictor, entvars_t* attacker,
    float damage, int bits)
{
    const auto* frame = activeFrame;
    if (!frame && !activeTrace)
    {
        target.TakeDamage(inflictor, attacker, damage, bits);
        return;
    }
    TraceHit hit{frame, &target};
    const bool direct = frame && frame->credit && inflictor == frame->attacker &&
        attacker == inflictor && ((bits & (DMG_BULLET | DMG_BURN)) ||
            (frame->deferred && (bits & GuestMeleeDamage) == GuestMeleeDamage));
    const Scope scope(activeTrace, direct ? &hit : nullptr);
    target.TakeDamage(inflictor, attacker, damage, bits);
}

CSOLMasteryHit::CSOLMasteryHit(CCSOLScenarioMonster& target, entvars_t* inflictor,
    entvars_t* attacker, bool independent, float& damage, int actionWeapon)
    : CSOLMasteryHit(target, inflictor, attacker, independent, damage, actionWeapon, false)
{
}

CSOLMasteryHit::CSOLMasteryHit(CCSOLScenarioMonster& target, entvars_t* inflictor,
    entvars_t* attacker, bool independent, float& damage, int actionWeapon, bool ignoreMultiplier)
    : m_previous(activeHit), m_target(&target), m_inflictor(inflictor), m_attacker(attacker)
{
    activeHit = this;
    if ((independent && !actionWeapon) || !attacker || !inflictor || !(damage > 0)) return;
    const auto runtime = CSOL_ScenarioMasteryRuntime();
    if (!runtime || target.Pool() != &runtime->session->Monsters()) return;
    auto& session = *runtime->session;
    auto* mastery = session.Mastery();
    if (!mastery) return;
    m_enabled = true;
    if (actionWeapon)
    {
        auto* player = dynamic_cast<CBasePlayer*>(CBaseEntity::Instance(attacker));
        if (player) m_credit = CSOL_MasteryPlayerCredit(*runtime, *player, actionWeapon);
    }
    else if (inflictor == attacker)
    {
        auto* trace = activeTrace;
        if (!trace || trace->consumed || trace->target != &target ||
            trace->frame->attacker != attacker || !trace->frame->SameRound(*runtime)) return;
        trace->consumed = true;
        m_credit = trace->frame->credit;
    }
    else
    {
        auto* player = dynamic_cast<CBasePlayer*>(CBaseEntity::Instance(attacker));
        auto* source = CBaseEntity::Instance(inflictor);
        if (!player || !source || (source->pev->flags & FL_KILLME)) return;
        if (auto* weapon = dynamic_cast<const CBasePlayerWeapon*>(source))
        {
            if (weapon->m_pPlayer != player) return;
            m_credit = CSOL_MasteryPlayerCredit(*runtime, *player, weapon->m_iId);
        }
        else if (const auto* projectile = dynamic_cast<const CSOLWeaponDamageSource*>(source))
            m_credit = CSOL_MasteryPlayerCredit(*runtime, *player, projectile->DamageWeaponId());
        else if (const auto weapons = session.Weapons())
        {
            const auto launched = weapons->HeMasteryCredit(*source);
            if (launched)
            {
                const auto current = CSOL_MasteryPlayerCredit(*runtime, *player, launched.weapon);
                if (launched.playerSlot == current.playerSlot && launched.registration == current.registration)
                    m_credit = current;
            }
        }
    }
    if (m_credit && !ignoreMultiplier)
    {
        const auto* frame = activeFrame;
        const float multiplier = frame && frame->attacker == attacker && frame->SameRound(*runtime) &&
            frame->credit.registration == m_credit.registration && frame->credit.weapon == m_credit.weapon
            ? frame->modifiers.damage : mastery->Modifiers(mastery->Tier(m_credit.Owner())).damage;
        if (const float scaled = damage * multiplier; std::isfinite(scaled))
            damage = scaled;
    }
}

CSOLMasteryHit::~CSOLMasteryHit() { activeHit = m_previous; }

MasteryCredit CSOLMasteryHit::Credit(const CCSOLScenarioMonster& target,
    const entvars_t* inflictor, const entvars_t* attacker)
{
    const auto* hit = activeHit;
    return hit && hit->m_target == &target && hit->m_inflictor == inflictor &&
        hit->m_attacker == attacker ? hit->m_credit : MasteryCredit{};
}
