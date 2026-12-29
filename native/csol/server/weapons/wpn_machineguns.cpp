// SPDX-License-Identifier: GPL-3.0-or-later
#include "precompiled.h"
#include "../ammo_enchant_weapon.h"
#include "ammo_registry.h"
#include "goldcraft/inventory_restore.hpp"
#include "goldcraft/resource_sync_hash.hpp"
#include "primary_purchase.h"
#include "recipient_clock.h"
#include "../../weapons/machinegun_prediction.hpp"
#include "skull_ballistics.h"
#include "weapon_call_guard.h"
#include "weapon_damage_mode.h"
#include "../scenario/core/game_rules_gate.h"
#include "weapon_service.h"
#include "weapon_slots.h"
#include "weapons.h"
#include "wpn_machineguns.h"
#include "../../weapons/machinegun_control.hpp"
#include "../../weapons/machinegun_flash.hpp"
#include "studio.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <span>
#include <string>

namespace
{
namespace mg = csol::machineguns;
using Sequence = mg::RotarySequence;

struct Resources
{
    unsigned short fireEvent{}, spinEvent{};
    bool ready{};
};
std::array<Resources, std::size(mg::Variants)> resources{};
int spinSoundMessage{};
const Resources& For(const mg::Variant& v) { return resources[&v - mg::Variants]; }

auto Sounds(const mg::Variant& v) -> std::span<const char* const>
{
    return mg::Rotary(v) ? std::span<const char* const>(mg::M134ReloadSounds) :
        std::span<const char* const>(mg::Mg3ReloadSounds);
}
const char* FireSound(const mg::Variant& v) { return mg::Rotary(v) ? mg::M134Fire : mg::Mg3Fire; }

bool File(const char* path, int minimum = 1)
{
    if (g_engfuncs.pfnGetFileSize && GET_FILE_SIZE(path) >= minimum) return true;
    ALERT(at_warning, "[CSOL] Machine gun resource unavailable: %s\n", path);
    return false;
}
bool SoundFile(const char* name) { return File((std::string("sound/") + name).c_str()); }

// Only admit the original Studio 20/21 inputs checked by the resource
// collector. The engine and client own the actual Studio load and validation.
bool VerifiedStudioInput(const char* path, int version, const void* bytes, int size)
{
    struct Input { const char* name; int version; const char* digest; };
    static constexpr Input inputs[]{
#include "../../weapons/machinegun_models.inc"
    };
    for (const auto& input : inputs)
    {
        if (version != input.version || std::strcmp(path, input.name)) continue;
        goldcraft::resource_sync::Hasher hash;
        goldcraft::resource_sync::Digest actual{};
        if (!hash.Update(bytes, size) || !hash.Finish(actual)) return false;
        constexpr char hex[] = "0123456789abcdef";
        if (std::strlen(input.digest) != 2 * actual.size()) return false;
        for (std::size_t i = 0; i < actual.size(); ++i)
            if (input.digest[i*2] != hex[actual[i] >> 4] ||
                input.digest[i*2+1] != hex[actual[i] & 15]) return false;
        return true;
    }
    return false;
}

// Screen out incompatible Studio models before handing them to the engine
// at map load. Event scripts must also have bytes for a first v4 download.
bool StudioModel(const char* path)
{
    if (!g_engfuncs.pfnLoadFileForMe || !g_engfuncs.pfnFreeFile ||
        !File(path, int(sizeof(studiohdr_t)))) return false;
    int size{};
    auto* bytes = LOAD_FILE_FOR_ME(path, &size);
    if (!bytes) return false;
    studiohdr_t header{};
    if (size >= int(sizeof(header))) std::memcpy(&header, bytes, sizeof(header));
    const bool valid = header.id == 0x54534449 && header.length == size &&
        (header.version == 10 || VerifiedStudioInput(path, header.version, bytes, size));
    FREE_FILE(bytes);
    if (valid) return true;
    ALERT(at_warning, "[CSOL] Machine gun Studio model incompatible: %s\n", path);
    return false;
}
bool HasResources(const mg::Variant& v)
{
    const bool rotary = mg::Rotary(v);
    for (const char* path : {v.viewModel, v.playerModel, v.worldModel, rotary ? mg::M134Shell : mg::Mg3Shell})
        if (!StudioModel(path)) return false;
    for (const char* path : {v.hudFile, v.hudAtlas, v.selectedAtlas, mg::AmmoAtlas})
        if (!File(path)) return false;
    for (const auto& sprite : mg::FlashSprites(rotary))
        if (!File(sprite.path)) return false;
    if (!File(rotary ? mg::M134Event : mg::Mg3Event)) return false;
    if (rotary)
    {
        if (!StudioModel(mg::M134SecondShell) || !File(mg::M134StopEvent) ||
            !SoundFile(mg::SpinUpSound) || !SoundFile(mg::SpinDownSound)) return false;
    }
    else if (!File(mg::CrosshairAtlas)) return false;
    if (!SoundFile(FireSound(v))) return false;
    for (const char* name : Sounds(v))
        if (!SoundFile(name)) return false;
    return true;
}
}

class CMachinegunWeapon : public CBasePlayerWeapon, public goldcraft::inventory::RestorableWeapon
{
public:
    explicit CMachinegunWeapon(const mg::Variant& variant) : m_variant(variant) {}
    const mg::Variant& Variant() const { return m_variant; }
    bool Deployed() const { return m_deployed; }
    int iItemSlot() override { return PRIMARY_WEAPON_SLOT; }
    float GetMaxSpeed() override { return mg::MaxSpeed(m_variant, static_cast<int>(m_sequence)); }
    BOOL UseDecrement() override { return TRUE; }
    BOOL CanDeploy() override { return CSOL_WeaponsReady() && For(m_variant).ready; }
    void Spawn() override;
    void Precache() override;
    int GetItemInfo(ItemInfo* info) override;
    BOOL Deploy() override;
    void Holster(int skiplocal=0) override;
    void ItemPostFrame() override;
    void PrimaryAttack() override;
    void Reload() override;
    void WeaponIdle() override;
    void Pack(weapon_data_s& data) const;
    bool SaveInventorySnapshot(goldcraft::inventory::Snapshot& out) const noexcept override;
    bool RestoreInventoryBinding(CBasePlayer& owner) noexcept override
    { return m_pPlayer == &owner && pev->owner == owner.edict(); }
    bool RestoreInventorySnapshot(const goldcraft::inventory::Snapshot& saved) noexcept override;
private:
    struct State { float deadline; mg::RotarySequence sequence; bool deployed; };
    bool Apply(const CSOLWeaponCall& call, mg::RotaryAction action);
    bool EmitSpin(const CSOLWeaponCall& call, bool windingDown);
    void Kick(const mg::Kick& kick, bool rotary);
    const mg::Variant& m_variant;
    mg::RotarySequence m_sequence{Sequence::Idle};
    float m_deadline{};
    bool m_deployed{};
};

template<std::size_t Index>
class CMachinegun final : public CMachinegunWeapon
{
public:
    CMachinegun() : CMachinegunWeapon(mg::Variants[Index]) {}
};
using CMG3 = CMachinegun<0>;
using CMG3Xmas = CMachinegun<1>;
using CM134 = CMachinegun<2>;
using CM134Xmas = CMachinegun<3>;
LINK_ENTITY_TO_CLASS(weapon_mg3, CMG3, CCSPlayerWeapon)
LINK_ENTITY_TO_CLASS(weapon_mg3xmas, CMG3Xmas, CCSPlayerWeapon)
LINK_ENTITY_TO_CLASS(weapon_m134, CM134, CCSPlayerWeapon)
LINK_ENTITY_TO_CLASS(weapon_m134xmas, CM134Xmas, CCSPlayerWeapon)

const mg::Variant* CSOL_MachinegunIdentity(const CBasePlayerWeapon& weapon) noexcept
{
    const auto* v = mg::Find(weapon.m_iId);
    if (!v) return nullptr;
    const auto* model = dynamic_cast<const CMachinegunWeapon*>(&weapon);
    return model && &model->Variant() == v && FClassnameIs(weapon.pev, v->classname) ? v : nullptr;
}

void CMachinegunWeapon::Precache()
{
    const bool rotary = mg::Rotary(m_variant);
    for (const char* path : {m_variant.viewModel, m_variant.playerModel, m_variant.worldModel,
        m_variant.hudAtlas, m_variant.selectedAtlas, mg::AmmoAtlas, rotary ? mg::M134Shell : mg::Mg3Shell})
        PRECACHE_MODEL(const_cast<char*>(path));
    for (const auto& sprite : mg::FlashSprites(rotary))
        PRECACHE_MODEL(const_cast<char*>(sprite.path));
    if (!rotary) PRECACHE_MODEL(const_cast<char*>(mg::CrosshairAtlas));
    for (const char* sound : Sounds(m_variant)) PRECACHE_SOUND(const_cast<char*>(sound));
    PRECACHE_SOUND(const_cast<char*>(FireSound(m_variant)));
    PRECACHE_GENERIC(m_variant.hudFile);
    auto& record = resources[&m_variant - mg::Variants];
    record.fireEvent = PRECACHE_EVENT(1, rotary ? mg::M134Event : mg::Mg3Event);
    if (rotary)
    {
        PRECACHE_MODEL(const_cast<char*>(mg::M134SecondShell));
        PRECACHE_SOUND(const_cast<char*>(mg::SpinUpSound));
        PRECACHE_SOUND(const_cast<char*>(mg::SpinDownSound));
        record.spinEvent = PRECACHE_EVENT(1, mg::M134StopEvent);
    }
}
void CMachinegunWeapon::Spawn()
{
    if (!CanDeploy()) { UTIL_Remove(this); return; }
    m_iId = m_variant.id;
    SET_MODEL(edict(), m_variant.worldModel);
    m_iDefaultAmmo = mg::Clip;
    m_flAccuracy = mg::InitialAccuracy(m_variant);
    FallInit();
    CBasePlayerWeapon::Spawn();
}
int CMachinegunWeapon::GetItemInfo(ItemInfo* info)
{
    info->pszName = m_variant.classname;
    info->pszAmmo1 = mg::AmmoName;
    info->iMaxAmmo1 = mg::Reserve;
    info->pszAmmo2 = nullptr;
    info->iMaxAmmo2 = -1;
    info->iMaxClip = mg::Clip;
    info->iSlot = 0;
    info->iPosition = 1;
    info->iId = m_iId = m_variant.id;
    info->iFlags = 0;
    info->iWeight = 25;
    return 1;
}
BOOL CMachinegunWeapon::Deploy()
{
    const CSOLWeaponCall call(*this);
    if (!call.Current()) return FALSE;
    m_deployed = false;
    m_sequence = mg::Rotary(m_variant) ? Sequence::Draw : Sequence::Idle;
    m_deadline = 0;
    m_flAccuracy = mg::InitialAccuracy(m_variant);
    m_iShotsFired = 0;
    m_bDelayFire = false;
    if (!DefaultDeploy(const_cast<char*>(m_variant.viewModel), const_cast<char*>(m_variant.playerModel),
        mg::DrawAnimation(m_variant), const_cast<char*>(mg::Rotary(m_variant) ? "m134" : "m249"), UseDecrement()) ||
        !call.Current()) return FALSE;
    m_pPlayer->m_flNextAttack = UTIL_WeaponTimeBase() + mg::DeployTime(m_variant);
    m_flTimeWeaponIdle = UTIL_WeaponTimeBase() + mg::DeployIdle(m_variant);
    m_deployed = true;
    return TRUE;
}
void CMachinegunWeapon::Holster(int skiplocal)
{
    const CSOLWeaponCall call(*this);
    if (!call.Current(false)) return;
    if (mg::Rotary(m_variant) && call.Current() &&
        !Apply(call, mg::Release(m_sequence, gpGlobals->time >= m_deadline))) return;
    m_deployed = false;
    m_sequence = Sequence::Idle;
    m_deadline = 0;
    CBasePlayerWeapon::Holster(skiplocal);
}
bool CMachinegunWeapon::EmitSpin(const CSOLWeaponCall& call, bool windingDown)
{
    // MP 110ED3DA and 10E8DA9E. The viewmodel owns first-person sounds.
    if (!spinSoundMessage) return call.Current();
    const auto origin = m_pPlayer->pev->origin;
    const int ownerIndex = m_pPlayer->entindex();
    constexpr auto radiusSquared = mg::SpinAudibleDistance * mg::SpinAudibleDistance;
    for (int slot = 1; slot <= gpGlobals->maxClients; ++slot)
    {
        if (slot == ownerIndex) continue;
        auto* target = UTIL_PlayerByIndex(slot);
        if (!target || target->pev->flags & (FL_DORMANT | FL_FAKECLIENT)) continue;
        const auto offset = target->pev->origin - origin;
        const float squared = DotProduct(offset, offset);
        if (squared >= radiusSquared) continue;
        MESSAGE_BEGIN(MSG_ONE, spinSoundMessage, nullptr, target->pev);
        WRITE_BYTE(mg::SpinVolume(std::sqrt(squared)));
        WRITE_BYTE(windingDown);
        WRITE_BYTE(ownerIndex);
        MESSAGE_END();
        if (!call.Current()) return false;
    }
    return true;
}
bool CMachinegunWeapon::Apply(const CSOLWeaponCall& call, mg::RotaryAction action)
{
    if (action.sequence == m_sequence) return call.Current();
    const auto previousSpeed = GetMaxSpeed();
    m_sequence = action.sequence;
    m_deadline = gpGlobals->time + action.duration;
    if (mg::IsCoasting(m_sequence) || m_sequence == Sequence::Restarting)
        m_flTimeWeaponIdle = UTIL_WeaponTimeBase() + action.duration;
    SendWeaponAnim(static_cast<int>(m_sequence), UseDecrement());
    if (!call.Current()) return false;
    if (GetMaxSpeed() != previousSpeed)
    {
        m_pPlayer->ResetMaxSpeed();
        if (!call.Current()) return false;
    }
    if ((mg::IsStarting(m_sequence) || mg::IsCoasting(m_sequence)) &&
        !EmitSpin(call, mg::IsCoasting(m_sequence))) return false;
    if (action.stopEvent)
    {
        float zero[3]{};
        PLAYBACK_EVENT_FULL(FEV_NOTHOST, m_pPlayer->edict(), For(m_variant).spinEvent, 0, zero, zero,
            0, 0, 0, 0, FALSE, FALSE);
    }
    return call.Current();
}
void CMachinegunWeapon::ItemPostFrame()
{
    if (!mg::Rotary(m_variant))
    {
        CBasePlayerWeapon::ItemPostFrame();
        return;
    }
    const CSOLWeaponCall call(*this);
    if (!call.Current()) return;
    const bool transferring = m_fInReload != FALSE;
    // An explicit reload must reach the coasting check before idle logic.
    const int buttons = m_pPlayer->pev->button;
    if (!transferring && !(buttons & (IN_ATTACK | IN_RELOAD)) &&
        !Apply(call, mg::Release(m_sequence, gpGlobals->time >= m_deadline))) return;
    CBasePlayerWeapon::ItemPostFrame();
    if (transferring && call.Current() && !m_fInReload && m_sequence == Sequence::Reload)
        Apply(call, mg::Release(m_sequence, gpGlobals->time >= m_deadline));
}
void CMachinegunWeapon::Kick(const mg::Kick& kick, bool rotary)
{
    if (!rotary)
    {
        KickBack(kick.pitch, kick.yaw, kick.pitchGrowth, kick.yawGrowth,
            kick.pitchLimit, kick.yawLimit, kick.turnOdds);
        return;
    }
    // MP 10C0F300. ReGame exports the resulting punchangle.
    auto& angle = m_pPlayer->pev->punchangle;
    float pitch = static_cast<float>(static_cast<float>(std::rand() % 10) * kick.pitch * .1);
    float yaw = static_cast<float>(static_cast<float>(std::rand() % 10) * kick.yaw * .1);
    if (m_iShotsFired > 1)
    {
        const int range = 2 * m_iShotsFired;
        pitch += kick.pitchGrowth * static_cast<float>(std::rand() % range);
        yaw += kick.yawGrowth * static_cast<float>(std::rand() % range);
    }
    angle.x = (std::rand() & 1) ? std::max(angle.x - pitch, -kick.pitchLimit)
                               : std::min(angle.x + pitch, kick.pitchLimit);
    angle.y = (std::rand() & 1) ? std::min(angle.y + yaw, kick.yawLimit)
                               : std::max(angle.y - yaw, -kick.yawLimit);
}
void CMachinegunWeapon::PrimaryAttack()
{
    const CSOLWeaponCall call(*this);
    if (!call.Current()) return;
    const bool rotary = mg::Rotary(m_variant);
    const auto now = UTIL_WeaponTimeBase();
    const auto interval = mg::CycleTime(m_variant);
    const auto motion = m_pPlayer->pev->velocity;
    const float speedSquared = motion.x * motion.x + motion.y * motion.y;
    const bool grounded = (m_pPlayer->pev->flags & FL_ONGROUND) != 0;
    const float accuracy = m_flAccuracy;
    if (rotary)
    {
        const auto action = mg::Trigger(m_sequence, gpGlobals->time >= m_deadline, m_iClip > 0);
        if (!Apply(call, action)) return;
        if (m_iClip > 0 && !action.fire) return;
    }
    if (m_iClip > 0 || !rotary)
    {
        m_flAccuracy = mg::AccuracyAfterTrigger(m_variant, m_iShotsFired);
        m_iShotsFired = std::min(m_iShotsFired + 1, mg::MaximumNetworkShots);
        m_bDelayFire = true;
    }
    if (m_iClip <= 0)
    {
        if (m_fFireOnEmpty)
        {
            m_flNextPrimaryAttack = now + (rotary ? interval : .2f);
            if (!rotary) PlayEmptySound();
        }
        if (call.Current() && TheBots) TheBots->OnEvent(EVENT_WEAPON_FIRED_ON_EMPTY, m_pPlayer);
        return;
    }

    --m_iClip;
    m_flNextPrimaryAttack = m_flNextSecondaryAttack = now + interval;
    if (!rotary) m_flTimeWeaponIdle = now + 1.6f;
    m_pPlayer->pev->effects |= EF_MUZZLEFLASH;
    m_pPlayer->SetAnimation(PLAYER_ATTACK1);
    if (!call.Current()) return;
    m_pPlayer->m_iWeaponVolume = NORMAL_GUN_VOLUME;
    m_pPlayer->m_iWeaponFlash = BRIGHT_GUN_FLASH;
    const auto punch = m_pPlayer->pev->punchangle;
    UTIL_MakeVectors(m_pPlayer->pev->v_angle + punch);
    const auto source = m_pPlayer->GetGunPosition();
    if (!call.Current()) return;
    const auto mode = CSOL_CurrentWeaponDamageMode(CSOL_ZombieMode() ?
        CSOLWeaponDamageMode::Zombie : CSOLWeaponDamageMode::Normal);
    const float spread = mg::Spread(m_variant, accuracy, grounded, speedSquared, mode == CSOLWeaponDamageMode::Scenario);
    const auto direction = CSOL_FireBullet25(*m_pPlayer, source, gpGlobals->v_forward, spread,
        m_variant.damage[mode == CSOLWeaponDamageMode::Scenario ? 2 : mode == CSOLWeaponDamageMode::Zombie ? 1 : 0],
        mg::RangeModifier(m_variant), m_pPlayer->random_seed);
    if (!call.Current()) return;
    float zero[3]{};
    // Original MG3 and M134 fire events carry no Christmas bit.
    PLAYBACK_EVENT_FULL(FEV_NOTHOST, m_pPlayer->edict(), For(m_variant).fireEvent, 0, zero, zero,
        direction.x, direction.y, int(punch.x * 100), int(punch.y * 100), FALSE, FALSE);
    if (!call.Current()) return;
    if (!m_iClip && CSOL_ReloadAvailable(*this, CSOL_AmmoCount(*m_pPlayer, m_iPrimaryAmmoType)) <= 0)
        m_pPlayer->SetSuitUpdate("!HEV_AMO0", SUIT_SENTENCE, SUIT_REPEAT_OK);
    if (call.Current())
        Kick(mg::Recoil(m_variant, grounded, speedSquared > 0, (m_pPlayer->pev->flags & FL_DUCKING) != 0), rotary);
}
void CMachinegunWeapon::Reload()
{
    const CSOLWeaponCall call(*this);
    if (!call.Current() || m_iClip >= mg::Clip || CSOL_ReloadAvailable(*this, CSOL_AmmoCount(*m_pPlayer, m_iPrimaryAmmoType)) <= 0) return;
    const bool rotary = mg::Rotary(m_variant);
    if (rotary && !mg::CanReload(m_sequence, gpGlobals->time >= m_deadline))
    {
        if (mg::IsCoasting(m_sequence)) m_flNextPrimaryAttack = m_flNextSecondaryAttack = UTIL_WeaponTimeBase() + 1.f;
        return;
    }
    if (!DefaultReload(iMaxClip(), mg::ReloadAnimation(m_variant), mg::ReloadTime(m_variant)) || !call.Current()) return;
    if (rotary)
    {
        m_sequence = mg::RotarySequence::Reload;
        m_deadline = gpGlobals->time + m_pPlayer->m_flNextAttack - UTIL_WeaponTimeBase();
        m_flNextPrimaryAttack = m_flNextSecondaryAttack = m_pPlayer->m_flNextAttack;
    }
    m_flAccuracy = mg::InitialAccuracy(m_variant);
    m_iShotsFired = 0;
    m_bDelayFire = false;
    m_pPlayer->SetAnimation(PLAYER_RELOAD);
    if (rotary && call.Current()) m_pPlayer->ResetMaxSpeed();
}
void CMachinegunWeapon::WeaponIdle()
{
    const CSOLWeaponCall call(*this);
    if (!call.Current()) return;
    ResetEmptySound();
    if (mg::Rotary(m_variant))
    {
        if (!m_fInReload && !(m_pPlayer->pev->button & IN_ATTACK))
            Apply(call, mg::Release(m_sequence, gpGlobals->time >= m_deadline));
        return;
    }
    m_pPlayer->GetAutoaimVector(AUTOAIM_10DEGREES);
    if (!call.Current() || m_flTimeWeaponIdle > UTIL_WeaponTimeBase()) return;
    m_flTimeWeaponIdle = UTIL_WeaponTimeBase() + 2.f;
    SendWeaponAnim(0, UseDecrement());
}
void CMachinegunWeapon::Pack(weapon_data_s& data) const
{
    data.fuser1 = m_flAccuracy;
    data.fuser2 = std::max(-.001f, m_flDecreaseShotsFired - gpGlobals->time);
    data.fuser3 = std::max(-.001f, m_deadline - gpGlobals->time);
    data.iuser1 = static_cast<int>(m_sequence);
    data.m_fInZoom = m_iShotsFired;
    data.m_iWeaponState = (m_bDelayFire ? mg::WeaponStateDelay : 0) | (m_iDirection ? mg::WeaponStateDirection : 0);
    // Standard Ver2 forces moving shot on both MG3 variants at spawn.
    if (!mg::Rotary(m_variant) && CSOL_UsesScenarioRules()) data.m_iWeaponState |= mg::WeaponStateMovingShot;
    double end{};
    const bool anchored = mg::Rotary(m_variant) && m_pPlayer && m_pPlayer->m_pActiveItem == this &&
        CSOL_ReadRecipientCommandEnd(m_pPlayer->edict(), end);
    const float reloadLock = m_fInReload && m_pPlayer && m_pPlayer->m_pActiveItem == this
        ? m_pPlayer->m_flNextAttack : 0.f;
    mg::PackTimers(data, m_flNextPrimaryAttack, m_deadline - static_cast<float>(end), anchored, reloadLock);
}
bool CMachinegunWeapon::SaveInventorySnapshot(goldcraft::inventory::Snapshot& out) const noexcept
{
    const State current{m_deadline, m_sequence, m_deployed};
    out.kind = m_variant.id;
    out.bytes = sizeof(current);
    std::memcpy(out.data.data(), &current, sizeof(current));
    return true;
}
bool CMachinegunWeapon::RestoreInventorySnapshot(const goldcraft::inventory::Snapshot& saved) noexcept
{
    State current;
    if (saved.kind != static_cast<unsigned>(m_variant.id) || saved.bytes != sizeof(current)) return false;
    std::memcpy(&current, saved.data.data(), sizeof(current));
    m_deadline = current.deadline;
    m_sequence = current.sequence;
    m_deployed = current.deployed;
    return true;
}

void CSOL_PrecacheMachineguns()
{
    resources = {};
    if (!spinSoundMessage) spinSoundMessage = REG_USER_MSG(mg::SpinSoundMessage, mg::SpinSoundBytes);
    for (const auto& v : mg::Variants)
    {
        if (!HasResources(v)) continue;
        UTIL_PrecacheOtherWeapon(v.classname);
        const auto* info = CSOL_ItemInfo(v.id);
        auto& record = resources[&v - mg::Variants];
        record.ready = info && info->pszName && !Q_strcmp(info->pszName, v.classname) &&
            record.fireEvent && (!mg::Rotary(v) || record.spinEvent);
    }
}
bool CSOL_MachinegunReady(int id) noexcept
{
    const auto* v = mg::Find(id);
    return v && For(*v).ready;
}
void CSOL_PackMachinegunWeapon(const CBasePlayerWeapon* weapon, weapon_data_s* data)
{
    if (weapon && data && CSOL_MachinegunIdentity(*weapon))
        static_cast<const CMachinegunWeapon&>(*weapon).Pack(*data);
}
bool CSOL_DeliverMachinegun(CBasePlayer& player, int id)
{
    const auto* v = mg::Find(id);
    if (!v) return false;
    const CSOLGunPurchaseAdapter adapter{id, PRIMARY_WEAPON_SLOT, v->classname,
        [](CBasePlayer&, int item) noexcept { return CSOL_MachinegunReady(item); },
        [](const CBasePlayerWeapon& weapon, int item) noexcept
        { const auto* match = CSOL_MachinegunIdentity(weapon); return match && match->id == item; },
        [](const CBasePlayerWeapon& weapon, int item) noexcept
        { const auto* match = CSOL_MachinegunIdentity(weapon); return match && match->id == item &&
            static_cast<const CMachinegunWeapon&>(weapon).Deployed(); }};
    return CSOL_DeliverAdaptedGun(player, adapter);
}
