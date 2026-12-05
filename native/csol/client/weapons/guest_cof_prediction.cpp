// SPDX-License-Identifier: GPL-3.0-or-later
#include "guest_cof_prediction.hpp"
#include "weapon_inventory.hpp"
#include "guest_cof_audio.hpp"
#include "../../../guest/cof/resource_catalog.hpp"
#include "mastery_prediction.hpp"
#include "../scenario/core/human_kick.hpp"
#include "../../../guest/cof/shot_prediction.hpp"
#include <algorithm>
#include <array>
#include <cstring>
#include <ostream>

namespace csol::client
{
namespace
{
namespace shot = guest::cof::prediction;
struct PresentedShot
{
    unsigned command{};
    int weapon{}, family{}, body{};
    bool predicted{}, playedSound{};
};
// Input sequence numbers increase across commands. Only shots occupy a slot.
// Replayed prediction updates simulation below but never presents effects.
std::array<PresentedShot, 256> history{};
int equipped{}, predictedClip{-1};
std::string_view confirmedSound;
std::string_view ShotSound(int id)
{
    using namespace guest::cof::resources;
    switch (id)
    {
    case 902: return M16LocalWaves[2].original;
    case 903: return G43LocalWaves[0].original;
    case 904: return ShotgunLocalWaves[0].original;
    default: return {};
    }
}
cvar_t* localWeapons{};
std::uint64_t predicted{}, confirmed{}, matched{}, authoritative{}, corrected{};
bool Cof(int id) { return id >= 896 && id <= guest::cof::arsenal::Switchblade; }

bool Same(const PresentedShot& entry, unsigned command, int weapon, int family, int body)
{
    return entry.command == command && entry.weapon == weapon && entry.family == family && entry.body == body;
}

int Confirm(const char*, int size, void* data)
{
    if (!data || size != 8) return 0;
    const auto* bytes = static_cast<const unsigned char*>(data);
    const int weapon = bytes[0] | (int(bytes[1]) << 8);
    const bool ordinal = (bytes[2] & shot::OrdinalBit) != 0;
    const int sequence = bytes[2] & ~shot::OrdinalBit, body = bytes[3];
    if (!Cof(weapon) || !shot::IsShotSequence(weapon, sequence)) return 0;
    unsigned command;
    static_assert(sizeof(command) == 4);
    std::memcpy(&command, bytes + 4, sizeof(command));
    if (ordinal && command >= 1024) return 0;
    ++confirmed;
    confirmedSound = {};
    if (!WeaponPresentationAllowed(weapon) || view.spectator || view.health <= 0) return 1;
    auto* model = engine.GetViewModel ? engine.GetViewModel() : nullptr;
    if (!model || !HumanKickWeaponPresentationAllowed(weapon, model->curstate.modelindex)) return 1;
    CofWeaponChanged(weapon);
    auto& entry = history[command % history.size()];
    const int family = shot::Family(weapon, sequence);
    if ((ordinal || entry.predicted) && Same(entry, command, weapon, family, body))
    {
        ++matched;
        if (ordinal && entry.predicted && entry.playedSound) confirmedSound = ShotSound(weapon);
        entry.predicted = false;
        return 1;
    }
    // A later subshot can originate in the same command. Each reliable
    // server message represents one animation, including server-only bursts.
    if (entry.predicted && entry.weapon == weapon && entry.command == command) ++corrected;
    ReconcileWeaponAnimation(weapon, model->curstate.modelindex, sequence, body, true);
    entry = {command, weapon, family, body, false};
    ++authoritative;
    return 1;
}
}

bool ConsumeConfirmedCofSound(std::string_view sample)
{
    if (confirmedSound.empty() || confirmedSound != sample) return false;
    confirmedSound = {};
    return true;
}

int CofPredictedClip()
{
    return equipped == ActiveWeaponHudId() && localWeapons && localWeapons->value != 0 ? predictedClip : -1;
}

void ResetCofPrediction()
{
    history = {};
    confirmedSound = {};
    predictedClip = -1;
    equipped = 0;
}

void CofWeaponChanged(int id)
{
    if (id != equipped)
    {
        ResetCofPrediction();
        equipped = id;
    }
}

void InitializeCofPrediction()
{
    ResetCofPrediction();
    if (!engine.pfnGetCvarPointer || !engine.pfnRegisterVariable || !engine.Cvar_SetValue ||
        !engine.pfnHookUserMsg || !engine.pfnWeaponAnim) return;
    localWeapons = engine.pfnGetCvarPointer("cl_lw");
    engine.pfnHookUserMsg(shot::Message, Confirm);
    for (const char* key : {shot::Capability, shot::BurstCapability})
    {
        auto* capability = engine.pfnGetCvarPointer(key);
        if (!capability) capability = engine.pfnRegisterVariable(key, "1", FCVAR_USERINFO);
        if (capability && (capability->flags & FCVAR_USERINFO)) engine.Cvar_SetValue(key, 1);
    }
}

bool PredictGuestCof(local_state_t* from, local_state_t* to, usercmd_t* cmd, int run, double time, unsigned seed)
{
    const auto source = from->client;
    const int id = source.m_iId;
    if (!Cof(id))
    {
        if (run && equipped) ResetCofPrediction();
        return false;
    }
    auto weapon = from->weapondata[ActiveWeaponSlot];
    const bool ordinal = weapon.iuser1 == shot::BurstMarker;
    if (weapon.m_iId != id || (!ordinal && weapon.iuser1 != shot::Marker))
    {
        if (run) ResetCofPrediction();
        return false;
    }
    const auto previousButtons = from->playerstate.oldbuttons;
    from->client.m_iId = 0;
    downstream.HUD_PostRunCmd(from, to, cmd, run, time, seed);
    from->client.m_iId = to->client.m_iId = id;
    to->client.viewmodel = source.viewmodel;
    to->client.weaponanim = source.weaponanim;
    to->client.iuser3 = source.iuser3;
    to->client.fov = source.fov;
    std::copy_n(source.vuser4, 3, to->client.vuser4);
    to->playerstate.oldbuttons = cmd->buttons;
    const float elapsed = cmd->msec * .001f;
    const auto tick = [elapsed](float timer) { return std::max(-.001f, timer - elapsed); };
    to->client.m_flNextAttack = tick(source.m_flNextAttack);
    const bool alive = source.health > 0 && !source.deadflag && !source.iuser1;
    if (run) CofWeaponChanged(alive ? id : 0);
    const bool secondary = (cmd->buttons & IN_ATTACK2) != 0;
    const int trigger = secondary ? IN_ATTACK2 : IN_ATTACK;
    const bool pressed = (cmd->buttons & trigger) && (!(previousButtons & trigger) || (!secondary && shot::HeldPrimary(id)));
    // The scenario sends the stock freeze flag during playable CoF frames.
    // CoF uses its own action/reload gates in the authoritative Ready snapshot.
    const bool canShoot = alive && (!localWeapons || localWeapons->value != 0) &&
        source.m_flNextAttack <= 0 && !weapon.m_fInReload && !cmd->weaponselect &&
        !(cmd->buttons & IN_CANCEL) &&
        (source.waterlevel < 3 || id >= guest::cof::arsenal::Axe);
    const float interval = ordinal ? shot::BurstInterval(id, weapon.m_iWeaponState) : 0.f;
    const bool pending = interval > 0 && weapon.m_fInSpecialReload > 0;
    const bool continuation = pending && weapon.m_flNextReload <= 0;
    const bool triggerReady = pressed && !pending && weapon.m_flNextPrimaryAttack <= 0 &&
        (!secondary || weapon.m_flNextSecondaryAttack <= 0);
    if (canShoot && (continuation || triggerReady))
    {
        const auto action = shot::Select(id, weapon.m_iWeaponState, weapon.m_iClip, !continuation && secondary, seed);
        if (action.sequence >= 0)
        {
            if (!(weapon.m_iWeaponState & shot::InfiniteAmmo)) weapon.m_iClip -= action.rounds;
            if (!continuation)
            {
                weapon.m_flNextPrimaryAttack = MasteryShotTime(weapon, action.delay);
                weapon.m_flNextSecondaryAttack = weapon.m_flNextPrimaryAttack;
            }
            if (interval > 0)
            {
                const int remaining = continuation ? weapon.m_fInSpecialReload - 1 : 2;
                weapon.m_fInSpecialReload = (weapon.m_iWeaponState & shot::InfiniteAmmo) ? remaining :
                    std::min(remaining, weapon.m_iClip);
                weapon.m_flNextReload = weapon.m_fInSpecialReload ? interval : 0.f;
            }
            unsigned token = seed;
            if (ordinal)
            {
                token = shot::NextShot(static_cast<unsigned>(weapon.m_fNextAimBonus));
                weapon.m_fNextAimBonus = static_cast<float>(token);
            }
            to->client.weaponanim = action.sequence;
            if (run)
            {
                const int family = shot::Family(id, action.sequence);
                const int body = weapon.m_fInZoom & 255;
                auto& entry = history[token % history.size()];
                if (!Same(entry, token, id, family, body))
                {
                    ReconcileWeaponAnimation(id, source.viewmodel, action.sequence, body, true);
                    const auto sample = ordinal ? ShotSound(id) : std::string_view{};
                    const bool played = !sample.empty() && PlayGuestCofLocalSound({sample, 0, true,
                        {source.origin[0], source.origin[1], source.origin[2]}});
                    entry = {token, id, family, body, true, played};
                    ++predicted;
                }
            }
        }
    }
    if (ordinal && weapon.m_fInSpecialReload > 0) weapon.m_flNextReload = tick(weapon.m_flNextReload);
    if (run) predictedClip = alive && localWeapons && localWeapons->value != 0 ? weapon.m_iClip : -1;
    weapon.m_flNextPrimaryAttack = tick(weapon.m_flNextPrimaryAttack);
    weapon.m_flNextSecondaryAttack = tick(weapon.m_flNextSecondaryAttack);
    weapon.m_flTimeWeaponIdle = tick(weapon.m_flTimeWeaponIdle);
    to->weapondata[ActiveWeaponSlot] = weapon;
    return true;
}

void CofPredictionDiagnostics(std::ostream& out)
{
    out << ",\"cofPrediction\":{\"predicted\":" << predicted << ",\"confirmed\":" << confirmed
        << ",\"matched\":" << matched << ",\"serverOnly\":" << authoritative << ",\"corrected\":" << corrected << '}';
}
}
