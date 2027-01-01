// SPDX-License-Identifier: GPL-3.0-or-later
#include "precompiled.h"
#include "raid.h"
#include "siren_weapon.hpp"
#include "../../weapons/weapon_call_guard.h"
#include "../../weapons/weapon_slots.h"
#include "special_combat.h"
#include "../core/game_rules_gate.h"
#include "../core/scenario_drops.h"
#include "../core/scenario_entity_lookup.h"
#include "../core/scenario_gameplay.h"
#include "../core/scenario_message_scope.h"
#include "../core/scenario_runtime.h"
#include "../../ammo_enchant.h"
#include "../../ammo_enchant_effects.h"
#include "../../ammo_enchant_weapon.h"
#include "../../custom/gameplay_settings.h"
#include "../../custom/challenge_environment.h"
#include "../../custom/scenario_coin_wallet.h"
#include "siren_wave_cast.hpp"
#include "siren_model.h"
#include <algorithm>
#include <array>
#include <cstdio>

class CSOLRaidArtifact final : public CBaseEntity
{
  public:
    void Spawn() override
    {
        pev->movetype = MOVETYPE_NONE;
        pev->solid = SOLID_NOT;
        pev->effects |= EF_NODRAW;
        pev->takedamage = DAMAGE_NO;
    }
    BOOL TakeDamage(entvars_t *inflictor, entvars_t *actor, float amount, int bits) override;
};
LINK_ENTITY_TO_CLASS(gc_raid_artifact, CSOLRaidArtifact, CCSEntity)

namespace csol::raid
{
namespace
{
namespace enchant = scenario::enchant;
using Wallet = scenario::loot::ScenarioCoinWallet;
using special::Survivor;
using Phase = scenario::custom::Phase;
enum Prop
{
    Obelisk,
    Core,
    Altar,
    Emitter,
    Spare,
    Count
};
constexpr auto DeviceView = "models/goldcraft/raid/v_emitter.mdl";
constexpr auto DevicePlayer = "models/goldcraft/raid/p_emitter.mdl";
constexpr std::array models{"models/goldcraft/raid/obelisk.mdl", "models/goldcraft/raid/purifier.mdl",
                            "models/goldcraft/raid/altar.mdl", "models/goldcraft/raid/emitter.mdl",
                            DeviceView, DevicePlayer};
constexpr float CoreFloorOffset = 21.f;
constexpr std::array colors{0xcf6aff, 0x50feff, 0xffaf31, 0xff6137, 0xff6137};
struct Media
{
    std::weak_ptr<const CSOLScenarioEntityAccess> owner;
    int beam{}, wave{};
    string_t rifle{};
    std::uint64_t retiredRound{};
} media;

struct Participant
{
    EHANDLE player;
    int life{-1};
    void Bind(CBasePlayer &p)
    {
        player = &p;
        life = p.m_iNumSpawns;
    }
    CBasePlayer *Get() const
    {
        auto *p = player.Get<CBasePlayer>();
        return Survivor(p) && life == p->m_iNumSpawns ? p : nullptr;
    }
};
struct Prototype
{
    EHANDLE gun;
    int element{}, trait{}, cost{}, hand{};
    unsigned hits{};
    bool Matches(const CBasePlayerWeapon &weapon) const
    {
        return element && gun.Get<CBasePlayerWeapon>() == &weapon && !(weapon.pev->flags & FL_KILLME);
    }
};
struct Agent
{
    Participant owner;
    Offer offer;
    Prototype prototype;
    EHANDLE rifle;
    bool pressed{}, consume{};
    float nextTip{}, tuning{}, lastTune{}, nextCheck{};
    prompt::Sender sender;
    prompt::Reason reason{};
    bool panel{};
};
struct Contract
{
    Participant owner;
    EHANDLE paidGun;
    int slot{}, userid{};
    std::uint64_t token{};
    bool success{};
};
struct Round
{
    CCSOLScenarioSession *session{};
    std::weak_ptr<CCSOLScenarioRuntime> runtime;
    std::uint64_t generation{};
    std::array<EHANDLE, Count> props;
    std::array<Agent, 33> agents;
    std::array<EHANDLE, 33> lit;
    bool refresh{};
    RiftClock clock;
    float tick{}, aura{}, nextSite{}, nextAltar{}, nextCore{}, nextArc{}, overload{};
    float exposed{}, bloodUntil{}, linkUntil{}, riftEnd{}, lastField{};
    Participant carrier, link[2];
    Vector grounded{}, landing{};
    float landAt{}, dropHeight{};
    CoreCharge energy;
    Reaction shield;
    Contract order;
    bool defense{}, night{}, spent{}, triple{}, contractBusy{}, extinguished{}, clearing{};
    bool boost{}, devices{};
} room;
std::uint64_t epoch{}, nextToken{};
bool active{};
bool Current(std::uint64_t stamp)
{
    if (!active || epoch != stamp) return false;
    const auto runtime = room.runtime.lock();
    return runtime && !runtime->Closing() && runtime->session.get() == room.session &&
           room.session->Map().EntityAccessAllowed() && room.generation == room.session->Map().RoundGeneration() &&
           room.session->Map().State() == CSOLScenarioMapState::RoundActive;
}
CSOLRaidArtifact *Item(Prop id)
{
    auto *p = room.props[id].Get<CSOLRaidArtifact>();
    return p && !(p->pev->flags & FL_KILLME) ? p : nullptr;
}
void Retire(Prop id)
{
    auto *p = Item(id);
    room.props[id] = static_cast<CBaseEntity *>(nullptr);
    if (p) UTIL_Remove(p);
}
void ShowWeakPoint(entvars_t &v, bool exposed)
{
    // Only the vulnerable mast needs a shell. The field lights and rings mark the equipment.
    v.renderfx = exposed ? kRenderFxGlowShell : kRenderFxNone;
    v.rendercolor = exposed ? Vector(118, 255, 138) : Vector(0, 0, 0);
    v.renderamt = exposed ? 5 : 0;
}
bool Create(Prop id, const Vector &point)
{
    const auto stamp = epoch;
    if (!Current(stamp) || Item(id)) return false;
    auto *ed = CREATE_NAMED_ENTITY(MAKE_STRING("gc_raid_artifact"));
    if (!Current(stamp) || !ed || ed->free) return false;
    const EHANDLE handle(ed);
    ed->v.origin = point;
    const int result = DispatchSpawn(ed);
    const auto valid = [&] { return Current(stamp) && handle.Get() == ed && !(ed->v.flags & FL_KILLME); };
    if (!valid()) return false;
    if (result < 0)
    {
        REMOVE_ENTITY(ed);
        return false;
    }
    auto *obj = handle.Get<CSOLRaidArtifact>();
    if (!obj) return false;
    SET_MODEL(ed, models[std::min(id, Emitter)]);
    if (!valid()) return false;
    const bool solid = id == Obelisk;
    // The obelisk receives its collision hull only after the landing check.
    ed->v.solid = SOLID_NOT;
    ed->v.takedamage = DAMAGE_NO;
    if (solid)
    {
        int people = 0;
        for (const auto &agent : room.agents)
            people += agent.owner.Get() != nullptr;
        ed->v.health = ed->v.max_health = 650.f + 220.f * std::clamp(people, 1, 16);
    }
    if (id == Core)
        UTIL_SetSize(&ed->v, Vector(-13, -10, -CoreFloorOffset), Vector(13, 10, 17));
    else if (id == Altar)
        UTIL_SetSize(&ed->v, Vector(-25, -17, 0), Vector(25, 20, 54));
    else
        UTIL_SetSize(&ed->v, Vector(-15, -15, 0), Vector(15, 15, solid ? 81 : 32));
    if (!valid()) return false;
    UTIL_SetOrigin(&ed->v, point);
    if (!valid()) return false;
    ed->v.effects &= ~EF_NODRAW;
    room.props[id] = obj;
    return true;
}
CBasePlayer *Human(int slot)
{
    const auto stamp = epoch;
    auto *p = dynamic_cast<CBasePlayer *>(CSOL_ScenarioPlayerEntity(slot, room.session->Map().EntityAccess()));
    return Current(stamp) && Survivor(p) ? p : nullptr;
}
void Tell(CBasePlayer &p, const char *text, int where = HUD_PRINTTALK)
{
    if (!scenario::g_scenarioMessageOpen && Survivor(&p)) ClientPrint(p.pev, where, text);
}
void Refused(CBasePlayer &p, prompt::Reason reason, const char *text)
{
    const int slot = p.entindex();
    if (slot >= 1 && slot <= 32)
    {
        auto &a = room.agents[slot];
        if (a.owner.Get() == &p && gpGlobals->time < a.offer.expiry)
        {
            a.reason = reason;
            // For a synchronous refusal the signer is still in range.
            // Keep the chat fallback for late wallet replies and older clients.
            if (a.panel && prompt::Contract(a.sender.last.page) &&
                reason != prompt::Reason::Cancelled && reason != prompt::Reason::NoCoins)
                return;
        }
    }
    // A debit can finish after the customer has left the terminal.
    Tell(p, text);
}
bool SendPrompt(CBasePlayer &p, int id, prompt::Frame frame);
bool Sight(const Vector &a, const Vector &b, edict_t *ignore, edict_t *target = nullptr)
{
    TraceResult tr{};
    UTIL_TraceLine(a, b, ignore_monsters, dont_ignore_glass, ignore, &tr);
    return !tr.fAllSolid && !tr.fStartSolid && (tr.flFraction == 1 || (target && tr.pHit == target));
}
void Position(Vector p)
{
    for (int i = 0; i < 3; ++i)
        WRITE_COORD(std::clamp(p[i], -4095.f, 4095.f));
}
void Color(int rgb)
{
    WRITE_BYTE(rgb >> 16);
    WRITE_BYTE((rgb >> 8) & 255);
    WRITE_BYTE(rgb & 255);
}
void Beam(const Vector &a, const Vector &b, int color, int kind, int first = 0, int second = 0)
{
    if (!media.beam || scenario::g_scenarioMessageOpen) return;
    scenario::ScenarioMessageScope scope;
    MESSAGE_BEGIN(MSG_PVS, SVC_TEMPENTITY, a);
    WRITE_BYTE(kind);
    if (kind == TE_BEAMENTS)
    {
        WRITE_SHORT(first);
        WRITE_SHORT(second);
    }
    else
    {
        Position(a);
        Position(b);
    }
    WRITE_SHORT(media.beam);
    WRITE_BYTE(0);
    WRITE_BYTE(0);
    WRITE_BYTE(3);
    WRITE_BYTE(kind == TE_BEAMCYLINDER ? 12 : 24);
    WRITE_BYTE(kind == TE_BEAMENTS ? 10 : 0);
    Color(color);
    WRITE_BYTE(235);
    WRITE_BYTE(24);
    MESSAGE_END();
}
bool Ordinary(CCSOLScenarioMonster &monster)
{
    const auto *type = monster.Type();
    return type && type->priority == 0 && CSOL_AppliesOrdinaryMonsterPhaseRules(*type) &&
           monster.pev->team == TERRORIST && monster.pev->deadflag == DEAD_NO && monster.pev->health > 0 &&
           monster.pev->takedamage != DAMAGE_NO && !(monster.pev->flags & FL_KILLME);
}
bool Shielded(CCSOLScenarioMonster &m)
{
    const auto *p = Item(Obelisk);
    return p && !room.landAt && p->pev->health > 0 &&
           (p->pev->origin - m.pev->origin).LengthSquared() <= 520 * 520;
}

enum class Sweep
{
    Purge,
    Sonic,
    Wire
};
void Strike(CBasePlayer &player, Sweep kind, const Vector &from, const Vector &to)
{
    const auto stamp = epoch;
    const auto runtime = room.runtime.lock();
    if (!runtime || !Current(stamp)) return;
    const auto session = runtime->session;
    const auto gameplay = runtime->gameplay;
    auto &pool = session->Monsters();
    Participant caster;
    caster.Bind(player);
    const Vector line = to - from;
    const float length = line.LengthSquared();
    if (!gameplay || pool.Busy() || (kind == Sweep::Wire && length < 1)) return;
    // Snapshot only the leases. A death callback can respawn into a later slot.
    std::array<std::uint64_t, CCSOLMonsterPool::Capacity> victims{};
    for (std::size_t i = 0; i < victims.size(); ++i)
    {
        auto *m = pool.At(i);
        if (m && pool.Borrowed(*m) && Ordinary(*m)) victims[i] = pool.Lease(*m);
    }
    for (std::size_t i = 0; i < victims.size() && Current(stamp) && caster.Get(); ++i)
    {
        if (!victims[i]) continue;
        auto *m = pool.ResolveLease(i, victims[i], true);
        if (!m || !Ordinary(*m)) continue;
        const auto *state = gameplay->Factory().State(*m);
        if (!state || state->goldenType) continue;
        const Vector center = m->pev->origin + (m->pev->mins + m->pev->maxs) * .5f;
        const Vector delta = center - from;
        if (kind == Sweep::Wire)
        {
            const float t = std::clamp(DotProduct(delta, line) / length, 0.f, 1.f);
            const auto gap = delta - line * t;
            if (gap.x * gap.x + gap.y * gap.y > 26 * 26 || std::abs(gap.z) > 42) continue;
        }
        if (kind == Sweep::Sonic)
        {
            if (delta.LengthSquared() > siren_wave::WeaponRange * siren_wave::WeaponRange ||
                DotProduct(delta, line) < delta.Length() * siren_wave::WeaponFanCos ||
                !Sight(from, center, player.edict()))
                continue;
            if (!Current(stamp) || !caster.Get() || pool.ResolveLease(i, victims[i], true) != m) return;
        }
        // Use the ordinary death owner. No forced kill on named, elite, quest,
        // champion or boss leases. A raid pulse must not retrigger a weapon.
        CSOLAmmoEnchantDamageGuard guard;
        room.clearing = kind != Sweep::Sonic;
        m->TakeDamage(player.pev, player.pev, kind == Sweep::Sonic ? SirenWeapon::BaseDamage : m->pev->health,
                      kind == Sweep::Sonic ? DMG_SONIC : (DMG_SHOCK | DMG_ALWAYSGIB | 0x40000000));
        if (epoch == stamp) room.clearing = false;
    }
}
bool Powered(CBasePlayer &p)
{
    const auto *core = Item(Core);
    return core && (core->pev->origin - p.pev->origin).LengthSquared() <= FieldRadius * FieldRadius;
}
Prototype *Forged(CBasePlayer &player, const CBasePlayerWeapon &gun)
{
    if (!active) return nullptr;
    const int slot = player.entindex();
    if (slot < 1 || slot > 32) return nullptr;
    auto &a = room.agents[slot];
    return a.prototype.Matches(gun) && a.owner.Get() == &player ? &a.prototype : nullptr;
}
CBasePlayerWeapon *Gun(CBasePlayer &p)
{
    auto *gun = dynamic_cast<CBasePlayerWeapon *>(p.m_pActiveItem);
    return gun && gun->m_pPlayer == &p && !(gun->pev->flags & FL_KILLME) &&
                   enchant::ClassifyScenarioEnchantWeapon(*gun).hand
               ? gun
               : nullptr;
}
}

void Glow(const Vector &position, int color, int size)
{
    if (!media.beam || scenario::g_scenarioMessageOpen) return;
    scenario::ScenarioMessageScope scope;
    MESSAGE_BEGIN(MSG_PVS, SVC_TEMPENTITY, position);
    WRITE_BYTE(TE_DLIGHT);
    Position(position);
    WRITE_BYTE(size);
    Color(color);
    WRITE_BYTE(3);
    WRITE_BYTE(0);
    MESSAGE_END();
}
void Ring(const Vector &position, int color, float radius)
{
    const float delta = radius / .3f;
    Beam(position, position + Vector(0, 0, position.z + delta < 4095 ? delta : -delta), color, TE_BEAMCYLINDER);
}
void Announce(const char *text)
{
    if (!scenario::g_scenarioMessageOpen) UTIL_ClientPrintAll(HUD_PRINTTALK, text);
}
void Precache(const std::shared_ptr<const CSOLScenarioEntityAccess> &access)
{
    media = {};
    siren_wave::LocalOutline<true>();
    if (!access || !access->Allowed() || !g_engfuncs.pfnGetFileSize || !g_engfuncs.pfnPrecacheModel) return;
    if (GET_FILE_SIZE(siren_wave::Sprite) <= 0 || !access->Allowed()) return;
    media.beam = PRECACHE_MODEL(siren_wave::Sprite);
    if (media.beam <= 0 || !access->Allowed()) return;
    for (const auto *model : models)
    {
        if (GET_FILE_SIZE(model) < 244 || !access->Allowed())
        {
            ALERT(at_console, "[Raid] Missing model %s; map events disabled.\n", model);
            return;
        }
    }
    for (const auto *model : models)
        if (PRECACHE_MODEL(model) <= 0 || !access->Allowed()) return;
    if (const auto *model = siren::CurrentModel(access)) media.wave = model->waveMessage;
    media.owner = access;
}
void RefreshLights(CBasePlayer *player)
{
    if (!active) return;
    if (!player)
        room.refresh = true;
    else
    {
        const int slot = player->entindex();
        if (slot > 0 && slot <= 32) room.lit[slot].Set(nullptr);
    }
}
bool OpenSite(const Vector &point)
{
    for (Prop id : {Obelisk, Core, Altar})
        if (const auto *obj = Item(id); obj && (obj->pev->origin - point).LengthSquared() < 175 * 175)
            return false;
    return true;
}
namespace
{
class SirenRifle final : public CBasePlayerWeapon
{
  public:
    static ItemInfo Definition()
    {
        ItemInfo info{};
        info.pszName = "weapon_siren";
        info.iId = SirenWeapon::Id;
        info.iSlot = PRIMARY_WEAPON_SLOT - 1;
        info.iPosition = 0;
        info.iMaxAmmo1 = info.iMaxAmmo2 = -1;
        info.iMaxClip = WEAPON_NOCLIP;
        return info;
    }
    int iItemSlot() override { return PRIMARY_WEAPON_SLOT; }
    int GetItemInfo(ItemInfo *info) override
    {
        if (!info) return 0;
        *info = Definition();
        return 1;
    }
    void Spawn() override
    {
        pev->classname = media.rifle;
        pev->spawnflags |= SF_NORESPAWN;
        pev->solid = SOLID_NOT;
        pev->effects |= EF_NODRAW;
        m_iId = SirenWeapon::Id;
        m_iClip = WEAPON_NOCLIP;
        m_iPrimaryAmmoType = 0; // reserved empty ammo index, no shared reserve
        m_iSecondaryAmmoType = -1;
        CBasePlayerWeapon::Spawn();
    }
    int AddToPlayer(CBasePlayer *player) override { return CBasePlayerItem::AddToPlayer(player); }
    int AddDuplicate(CBasePlayerItem *) override { return FALSE; }
    BOOL CanDrop() override { return FALSE; }
    BOOL UseDecrement() override { return TRUE; }
    BOOL IsUseable() override { return TRUE; }
    BOOL CanHolster() override { return !state.Committed(); }
    BOOL CanDeploy() override
    {
        return !state.Committed() && Owner() && room.carrier.Get() != m_pPlayer;
    }
    BOOL Deploy() override
    {
        CSOLWeaponCall call(*this);
        if (!call.Current() || !DefaultDeploy(const_cast<char *>(DeviceView), const_cast<char *>(DevicePlayer),
                                              1, const_cast<char *>("rifle"), 0) || !call.Current())
            return FALSE;
        state.Draw(gpGlobals->time, (m_pPlayer->pev->button & IN_ATTACK) != 0);
        m_pPlayer->m_flNextAttack = m_flNextPrimaryAttack = m_flNextSecondaryAttack = SirenWeapon::DrawTime;
        return TRUE;
    }
    void Holster(int skip = 0) override
    {
        state.Holster();
        CBasePlayerItem::Holster(skip);
    }
    int Charge() const { return state.energy; }
    void ItemPostFrame() override;
    void RetireRifle()
    {
        if (!m_pPlayer || (pev->flags & FL_KILLME)) return;
        CSOLWeaponCall call(*this);
        if (!call.Current(false)) return;
        state.Holster();
        if (m_pPlayer->m_pActiveItem == this && m_pPlayer->IsAlive()) m_pPlayer->SelectLastItem();
        if (!call.Current(false)) return;
        DestroyItem();
    }

  private:
    SirenWeapon state;
    Agent *Owner() const
    {
        if (!m_pPlayer || !Current(epoch)) return nullptr;
        const int slot = m_pPlayer->entindex();
        if (slot < 1 || slot > 32) return nullptr;
        auto &agent = room.agents[slot];
        return agent.rifle.Get<SirenRifle>() == this && agent.owner.Get() == m_pPlayer ? &agent : nullptr;
    }
};

bool EquipRifle(CBasePlayer &p, Agent &a)
{
    const auto stamp = epoch;
    const auto valid = [&] { return Current(stamp) && a.owner.Get() == &p; };
    if (!media.rifle || p.HasShield() || !p.m_bCanShoot || p.m_bIsDefusing || p.m_pTank ||
        !CSOL_CanUseExtendedWeapons(&p) || !valid() || a.rifle.Get() ||
        (p.m_pActiveItem && !p.m_pActiveItem->CanHolster()) || !valid())
        return false;

    // Allocate only for a claimed raid drop. There is no map-spawn or buy command.
    auto *ed = CREATE_ENTITY();
    if (!valid() || !ed || ed->free) return false;
    const EHANDLE handle(ed);
    auto *rifle = GetClassPtr<CCSPlayerWeapon>(reinterpret_cast<SirenRifle *>(&ed->v));
    rifle->Spawn();
    if (!valid() || handle.Get<SirenRifle>() != rifle) return false;
    a.rifle = rifle;
    const bool added = p.AddPlayerItem(rifle);
    if (!valid() || handle.Get<SirenRifle>() != rifle) return false;
    if (!added)
    {
        a.rifle.Set(nullptr);
        UTIL_Remove(rifle);
        return false;
    }
    rifle->AttachToPlayer(&p);
    if (p.m_pActiveItem != rifle) p.SwitchWeapon(rifle);
    if (!valid() || handle.Get<SirenRifle>() != rifle) return false;
    if (p.m_pActiveItem != rifle || !p.pev->viewmodel || rifle->m_pPlayer != &p)
    {
        a.rifle.Set(nullptr);
        rifle->RetireRifle();
        return false;
    }
    return true;
}
}

void RegisterSirenWeapon()
{
    // World rules precache the assets before WeaponsPrecache clears the registry.
    const auto access = media.owner.lock();
    if (!media.wave || !access || !access->Allowed()) return;
    const auto info = SirenRifle::Definition();
    if (!CSOL_RegisterItemInfo(info)) return;
    media.rifle = ALLOC_STRING(info.pszName);
    // The custom HUD reads the catalogue. Stock slot selection uses its sprite list.
    constexpr auto list = "sprites/weapon_siren.txt";
    constexpr auto icon = "sprites/csol/siren.spr";
    if (access->Allowed() && GET_FILE_SIZE(list) > 0 && access->Allowed() && GET_FILE_SIZE(icon) > 0 &&
        access->Allowed())
    {
        PRECACHE_GENERIC(list);
        if (access->Allowed()) PRECACHE_GENERIC(icon);
    }
}

const char *SirenWorldModel(const CBasePlayerItem *item)
{
    return dynamic_cast<const SirenRifle *>(item) ? models[Emitter] : nullptr;
}

int SirenCharge(const CBasePlayerItem &item)
{
    const auto *rifle = dynamic_cast<const SirenRifle *>(&item);
    return rifle ? rifle->Charge() : WEAPON_NOCLIP;
}

void Reset(CCSOLScenarioSession &session)
{
    if (room.session != &session) return;
    const bool allowed = session.Map().EntityAccessAllowed();
    if (media.owner.lock() == session.Map().EntityAccess()) media.retiredRound = room.generation;
    const auto old = room.props;
    const auto lights = room.lit;
    const auto runtime = room.runtime.lock();
    const auto carrier = room.carrier;
    std::array<EHANDLE, 33> rifles;
    std::array<Participant, 33> recipients{};
    for (std::size_t i = 1; i < rifles.size(); ++i)
    {
        const auto &agent = room.agents[i];
        rifles[i] = agent.rifle;
        if (agent.panel && agent.sender.last.page != prompt::Page::Hidden) recipients[i] = agent.owner;
    }
    active = false;
    ++epoch;
    room = {};
    if (!allowed) return;
    for (const auto &handle : rifles)
    {
        if (!session.Map().EntityAccessAllowed()) return;
        if (auto *rifle = handle.Get<SirenRifle>()) rifle->RetireRifle();
    }
    if (auto *p = carrier.Get()) p->ResetMaxSpeed();
    if (runtime && runtime->environment)
    {
        const auto environment = runtime->environment;
        for (const auto &handle : lights)
        {
            if (!session.Map().EntityAccessAllowed()) return;
            if (auto *p = handle.Get<CBasePlayer>(); special::JoinedHuman(p))
                environment->Purifier(runtime, *p, false);
        }
    }
    for (const auto &handle : old)
    {
        if (!session.Map().EntityAccessAllowed()) return;
        auto *p = handle.Get<CSOLRaidArtifact>();
        if (p && !(p->pev->flags & FL_KILLME)) UTIL_Remove(p);
    }
    // Hide after retiring the old objects. A message callback may start a
    // new round, in which case no further old prompts may be sent.
    for (const auto &recipient : recipients)
    {
        if (recipient.life < 0) continue;
        if (active || !session.Map().EntityAccessAllowed()) return;
        if (auto *p = recipient.Get()) SendPrompt(*p, session.Messages().MessageId(), {});
    }
}
bool SpecialBoost()
{
    return active && room.boost;
}
bool HasShield()
{
    return active && room.devices && !room.landAt && Item(Obelisk);
}
bool HasPurifier()
{
    return active && room.devices && Item(Core);
}
bool Purifies(CBasePlayer &p, const CBasePlayerWeapon &gun)
{
    return active && room.devices && Powered(p) && enchant::ClassifyScenarioEnchantWeapon(gun).hand;
}
bool Modified(CBasePlayer &p)
{
    if (!active) return false;
    const int slot = p.entindex();
    return Powered(p) || (slot >= 1 && slot <= 32 && room.agents[slot].prototype.element);
}
bool Temporary(CBasePlayer &p, int hand, int id)
{
    if (!active) return false;
    const int slot = p.entindex();
    if (slot < 1 || slot > 32) return false;
    auto &a = room.agents[slot];
    return a.prototype.element == id && a.prototype.hand == hand && a.owner.Get() == &p && a.prototype.gun.Get();
}
bool Horde()
{
    return active && gpGlobals->time < room.bloodUntil;
}
bool Triple()
{
    return active && room.triple;
}
float Speed(CBasePlayer &p)
{
    return active && room.carrier.Get() == &p ? .83f : 1.f;
}
float Interval(CBasePlayer &p, const CBasePlayerWeapon &weapon)
{
    if (!active || !enchant::ClassifyScenarioEnchantWeapon(weapon).hand) return 1;
    const auto *proto = Forged(p, weapon);
    const float scale = proto ? (proto->cost == 1 ? 1.2f : .85f) : 1.f;
    return Powered(p) ? scale * PurifierInterval : scale;
}
int ElementFor(CBasePlayer &p, const CBasePlayerWeapon &gun)
{
    const auto *proto = Forged(p, gun);
    return proto ? proto->element : 0;
}
float Trigger(CBasePlayer &p)
{
    return active && Powered(p) ? 1.6f : 1.f;
}

float Damage(CCSOLScenarioMonster &m, CBasePlayer *p, float amount, bool gun)
{
    if (!active || !(amount > 0)) return amount;
    if (p && gun)
    {
        auto *weapon = dynamic_cast<CBasePlayerWeapon *>(p->m_pActiveItem);
        auto *mod = weapon ? Forged(*p, *weapon) : nullptr;
        if (mod)
        {
            if (mod->trait == 0 && m.pev->health < m.pev->max_health * .35f) amount *= 2.4f;
            if (mod->trait == 1 && m.pev->health >= m.pev->max_health * .65f) amount *= 1.9f;
            if (mod->trait == 2 && ++mod->hits % 4 == 0) amount *= 3.5f;
            if (mod->cost == 2 && (m.pev->origin - p->pev->origin).LengthSquared() > 550 * 550) amount *= .65f;
        }
    }
    if (Ordinary(m) && Shielded(m)) amount *= .55f;
    return amount;
}
bool Discharge(int bits)
{
    constexpr int arc = DMG_SHOCK | DMG_ALWAYSGIB | 0x40000000;
    return active && room.clearing && (bits & arc) == arc;
}
void Aura(CCSOLScenarioMonster &m, entity_state_s &state)
{
    if (!active || (state.effects & EF_NODRAW)) return;
    if (m.Slot() == CCSOLMonsterPool::SpecialSlot(CSOLSpecialKind::Scp682) &&
        m.pev->renderfx == kRenderFxGlowShell && m.pev->renderamt == 12)
    {
        // Preserve the current adaptation colour under temporary enchant glows.
        state.renderfx = kRenderFxGlowShell;
        state.rendercolor.r = byte(m.pev->rendercolor.x);
        state.rendercolor.g = byte(m.pev->rendercolor.y);
        state.rendercolor.b = byte(m.pev->rendercolor.z);
        state.renderamt = 12;
    }
    else if (state.renderfx != kRenderFxGlowShell && Item(Obelisk) && Ordinary(m) && Shielded(m))
    {
        state.renderfx = kRenderFxGlowShell;
        state.rendercolor.r = 185;
        state.rendercolor.g = 70;
        state.rendercolor.b = 255;
        state.renderamt = 4;
    }
}
float Haste(CCSOLScenarioMonster &m)
{
    if (!active || !Ordinary(m)) return 1;
    if (Horde()) return 1.35f;
    return Shielded(m) ? 1.24f : 1.f;
}

namespace
{
bool Near(CBasePlayer &p, Prop id, float range)
{
    auto *obj = Item(id);
    if (!obj || (obj->pev->origin - p.pev->origin).LengthSquared() > range * range) return false;
    const auto stamp = epoch;
    const Vector point = obj->pev->origin + Vector(0, 0, id == Core ? 0 : id >= Emitter ? 12 : 32);
    return Sight(p.pev->origin + p.pev->view_ofs, point, p.edict(), obj->edict()) && Current(stamp) &&
           Item(id) == obj;
}

void FinishForge(int slot, int userid, const Wallet::Intent &intent, Wallet::Result result)
{
    if (!active || room.order.slot != slot || room.order.userid != userid || !intent.token ||
        room.order.token != intent.token)
        return;
    auto *p = room.order.owner.Get();
    const bool granted = room.order.success && result == Wallet::Result::Applied;
    room.order = {};
    if (!granted)
    {
        if (p)
            Refused(*p, result == Wallet::Result::Insufficient ? prompt::Reason::NoCoins : prompt::Reason::Cancelled,
                    result == Wallet::Result::Insufficient ? "[黑市] 需要 50 战利品金币。"
                                                            : "[黑市] 交易取消，请确认武器与站位后再试。");
        return;
    }
    const auto stamp = epoch;
    Retire(Altar);
    constexpr std::array elements{"", "电弧", "冰霜", "腐蚀", "", "", "", "", "", "燃烧"};
    constexpr std::array traits{"残血处决", "先手暴击", "四击共鸣"};
    constexpr std::array costs{"超频", "慢速重机匣", "远距衰减"};
    for (auto &agent : room.agents)
    {
        if (!Current(stamp)) return;
        auto *wearer = agent.owner.Get();
        const auto &mod = agent.prototype;
        if (!wearer || !mod.element) continue;
        char text[180];
        std::snprintf(text, sizeof text, "[黑市] 原型枪 · %s + %s / %s。仅本回合这把枪有效。",
                      elements[mod.element], traits[mod.trait], costs[mod.cost]);
        Tell(*wearer, text);
    }
}

bool GrantForge(CBasePlayer &p, const Wallet::Intent &intent)
{
    const auto stamp = epoch;
    const auto valid = [&]
    {
        return Current(stamp) && room.devices && intent.token && room.order.token == intent.token && !room.order.success &&
               !room.spent && intent.price == Price && intent.roundGeneration == room.generation &&
               intent.mapGeneration == room.session->Map().SpawnPoints().Generation() &&
               room.order.owner.Get() == &p && room.order.paidGun.Get<CBasePlayerWeapon>() == p.m_pActiveItem &&
               enchant::Enabled() && Item(Altar);
    };
    if (!valid() || !Near(p, Altar, 120) || !valid()) return false;
    // The debit is provisional. Resolve all players and guns into a fixed
    // quote before publishing any enchantment. The wallet refunds a stale quote.
    std::array<Prototype, 33> plan{};
    std::array<Participant, 33> owners{};
    std::array<int, 4> pool{};
    int count = 0;
    for (int id : {1, 2, 3, 9})
        if (CanForge(id)) pool[count++] = id;
    if (!count) return false;
    for (int slot = 1; slot <= std::min(32, gpGlobals->maxClients); ++slot)
    {
        auto *player = Human(slot);
        if (!valid()) return false;
        if (!player) continue;
        auto *gun = Gun(*player);
        if (!gun) continue;
        auto &candidate = plan[slot];
        owners[slot].Bind(*player);
        candidate.gun = gun;
        candidate.hand = enchant::ClassifyScenarioEnchantWeapon(*gun).hand;
        const int first = RANDOM_LONG(0, count - 1);
        const int trait = RANDOM_LONG(0, 2);
        const int cost = RANDOM_LONG(0, 4);
        if (!valid() || first < 0 || first >= count || trait < 0 || trait > 2 || cost < 0 || cost > 4)
            return false;
        candidate.element = pool[first];
        candidate.trait = trait;
        candidate.cost = cost < 3 ? 0 : cost - 2;
        if (!CanForge(candidate.element)) return false;
    }
    if (!valid() || !plan[room.order.slot].element) return false;
    for (std::size_t i = 1; i < plan.size(); ++i)
    {
        if (!plan[i].element) continue;
        auto *holder = owners[i].Get();
        if (!holder || !plan[i].gun.Get() || holder->m_pActiveItem != plan[i].gun.Get<CBasePlayerWeapon>())
            return false;
    }
    for (std::size_t i = 1; i < plan.size(); ++i)
    {
        if (!plan[i].element) continue;
        auto &a = room.agents[i];
        a.owner = owners[i];
        a.prototype = plan[i];
    }
    room.order.success = true;
    room.spent = true;
    return true;
}
void Buy(CBasePlayer &p)
{
    if (!Gun(p) || !enchant::Enabled())
    {
        Refused(p, prompt::Reason::NoGun, "[黑市] 需开启附魔并手持主枪或副枪。");
        return;
    }
    const auto stamp = epoch;
    const int userid = GETPLAYERUSERID(p.edict());
    const int slot = p.entindex();
    if (userid <= 0 || slot < 1 || slot > 32 || !Current(stamp)) return;
    auto &order = room.order;
    if (!++nextToken) ++nextToken;
    order.token = nextToken;
    order.owner.Bind(p);
    order.paidGun = p.m_pActiveItem;
    order.userid = userid;
    order.slot = slot;
    const Wallet::Intent request{room.session->Map().SpawnPoints().Generation(), room.generation, order.token,
                                 Price};
    const auto result = Wallet::Purchase(p, request, GrantForge, FinishForge);
    if (!Current(stamp)) return;
    if (result == Wallet::Result::Pending)
        Tell(p, "[黑市] 结算中，请持原枪留在祭坛旁。");
    else
        FinishForge(slot, userid, request, result);
}
bool Pair(CBasePlayer &p)
{
    const auto stamp = epoch;
    float best = LinkLimit * LinkLimit + 1;
    Participant selected;
    for (int i = 1; i <= std::min(32, gpGlobals->maxClients); ++i)
    {
        auto *ally = Human(i);
        if (!Current(stamp)) return false;
        if (!ally || ally == &p) continue;
        const auto gap = (p.pev->origin - ally->pev->origin).LengthSquared();
        if (gap < best && Linked(gap) && Sight(p.pev->origin, ally->pev->origin, p.edict()) && Current(stamp))
        {
            best = gap;
            selected.Bind(*ally);
        }
    }
    if (!Current(stamp) || !selected.Get()) return false;
    room.link[0].Bind(p);
    room.link[1] = selected;
    room.linkUntil = gpGlobals->time + 90;
    return true;
}
void ShowOffer(CBasePlayer &p, Deal deal)
{
    constexpr std::array offers{"贪婪血契 · 双特感与 60 秒尸潮，三倍金币 + 觉醒",
                                "共生雷链 · 与最近队友连接 90 秒，超过 450 自伤",
                                "黑市赌枪 · 你支付 50 金币，重铸全队当前枪械"};
    const auto stamp = epoch;
    Tell(p, offers[std::size_t(deal)]);
    if (Current(stamp)) Tell(p, "轻按 E 切换，长按 1.2 秒签下当前契约", HUD_PRINTCENTER);
}
void ContractAt(CBasePlayer &p, Deal deal)
{
    if (!room.devices || room.spent || room.contractBusy || room.order.token) return;
    const auto stamp = epoch;
    room.contractBusy = true;
    if (deal == Deal::Blood)
    {
        if (room.defense && CSGameRules()->GetRoundRemainingTime() <= 60.f)
            Refused(p, prompt::Reason::TooLate, "[血契] 本波不足 60 秒，请选择另一项。");
        else if (SpawnPair(*room.session) && Current(stamp))
        {
            room.bloodUntil = gpGlobals->time + 60;
            room.spent = true;
            Announce("[贪婪血契] 双特感来袭！坚持 60 秒，解锁三倍战利品和免费觉醒。");
        }
        else if (Current(stamp))
            Refused(p, prompt::Reason::NoSpawn, "[血契] 双特感暂时无法入场，可稍后再试。");
    }
    else if (deal == Deal::Link)
    {
        if (Pair(p))
        {
            room.spent = true;
            Announce("[共生雷链] 持续 90 秒。保持视线，拉开扫荡，超过 450 会过载自伤。");
        }
        else if (Current(stamp))
            Refused(p, prompt::Reason::NoPartner, "[雷链] 请让一名队友进入 450 范围并保持视线。");
    }
    else
        Buy(p);
    if (!Current(stamp)) return;
    room.contractBusy = false;
    if (room.spent && !room.order.token) Retire(Altar);
}

void Lightning(float now)
{
    if (!room.linkUntil) return;
    auto *a = room.link[0].Get();
    auto *b = room.link[1].Get();
    if (now >= room.linkUntil || !a || !b)
    {
        room.linkUntil = 0;
        Announce("[共生雷链] 链接已解除。");
        return;
    }
    const auto stamp = epoch;
    const Vector start = a->pev->origin, end = b->pev->origin;
    const bool overload = !Linked((start - end).LengthSquared());
    const bool clear = Sight(start, end, a->edict());
    if (!Current(stamp) || room.link[0].Get() != a || room.link[1].Get() != b) return;
    if (now >= room.nextArc)
    {
        room.nextArc = now + .2f;
        if (clear) Beam(start, end, overload ? 0xff4029 : 0x5eefff, TE_BEAMENTS, a->entindex(), b->entindex());
        if (!Current(stamp) || room.link[0].Get() != a || room.link[1].Get() != b) return;
    }
    if (overload)
    {
        if (now < room.overload) return;
        room.overload = now + 1;
        for (const auto &endpoint : room.link)
        {
            if (!Current(stamp)) return;
            auto *player = endpoint.Get();
            if (!player) continue;
            Tell(*player, "雷链过载！靠近队友", HUD_PRINTCENTER);
            if (!Current(stamp) || endpoint.Get() != player) return;
            player->TakeDamage(player->pev, player->pev, std::max(8.f, player->pev->max_health * .06f), DMG_SHOCK);
        }
    }
    else if (clear)
        Strike(*a, Sweep::Wire, start, end);
}

Vector Feet(CBasePlayer &p)
{
    return p.pev->origin + Vector(0, 0, p.pev->mins.z);
}

bool DropGround(const Vector &origin, Vector &result)
{
    const auto stamp = epoch;
    TraceResult tr{};
    UTIL_TraceLine(origin + Vector(0, 0, 20), origin - Vector(0, 0, 92), ignore_monsters, nullptr, &tr);
    if (!Current(stamp) || tr.flFraction >= 1 || tr.fStartSolid || tr.fAllSolid || tr.vecPlaneNormal.z < .7f ||
        (tr.pHit && tr.pHit != ENT(0)))
        return false;
    const Vector point = tr.vecEndPos + Vector(0, 0, CoreFloorOffset);
    UTIL_TraceHull(point, point, ignore_monsters, head_hull, nullptr, &tr);
    if (!Current(stamp) || tr.fStartSolid || tr.fAllSolid) return false;
    result = point;
    return true;
}
void Release()
{
    const auto stamp = epoch;
    const auto holder = room.carrier;
    room.carrier = {};
    auto *core = Item(Core);
    if (core)
    {
        if (auto *p = holder.Get()) DropGround(Feet(*p), room.grounded);
        if (!Current(stamp) || Item(Core) != core) return;
        UTIL_SetOrigin(core->pev, room.grounded);
    }
    if (Current(stamp))
        if (auto *p = holder.Get()) p->ResetMaxSpeed();
}
bool Pistol(CBasePlayer &p)
{
    auto *sidearm = p.m_rgpPlayerItems[PISTOL_SLOT];
    if (!sidearm || (sidearm->pev->flags & FL_KILLME)) return false;
    if (p.m_pActiveItem == sidearm) return true;
    const auto stamp = epoch;
    const EHANDLE owner(&p);
    return p.SwitchWeapon(sidearm) && Current(stamp) && owner.Get<CBasePlayer>() == &p &&
           p.m_pActiveItem == sidearm;
}
void Carry(CBasePlayer &p, bool panel)
{
    const auto stamp = epoch;
    Participant owner;
    owner.Bind(p);
    if (!Pistol(p))
    {
        if (Current(stamp) && owner.Get() == &p && (!panel || p.m_rgpPlayerItems[PISTOL_SLOT]))
            Tell(p, "[净化核心] 请先准备可用的副武器。");
        return;
    }
    if (!Item(Core) || room.carrier.Get()) return;
    room.carrier.Bind(p);
    p.ResetMaxSpeed();
    if (!panel && Current(stamp) && owner.Get() == &p)
        Tell(p, "[净化核心] 移速降低 17%，仅限副武器。再按 E 放下。");
}
void Night(float now, float elapsed, bool night)
{
    const auto stamp = epoch;
    if (room.night != night)
    {
        room.night = night;
        room.extinguished = false;
        room.nextCore = 0;
        room.energy = {};
        if (!night)
        {
            Release();
            if (Current(stamp)) Retire(Core);
            return;
        }
    }
    if (!night || !room.devices || room.extinguished) return;
    auto *core = Item(Core);
    if (!core)
    {
        if (room.carrier.life >= 0) Release();
        if (!Current(stamp) || now < room.nextCore) return;
        room.nextCore = now + 2;
        Vector at;
        if (!Site(*room.session, at, 48, room.defense) || !Current(stamp)) return;
        // Site already returns one unit above the ground. Match the dropped lantern's pivot.
        room.grounded = at + Vector(0, 0, CoreFloorOffset - 1.f);
        if (Create(Core, room.grounded))
            Announce("[净化核心] E 搬运 / 放下。400 范围强光、射速 +33%、附魔触发率 ×1.6。");
        return;
    }
    if (room.carrier.life >= 0 && !room.carrier.Get()) Release();
    if (!Current(stamp) || Item(Core) != core) return;
    if (auto *p = room.carrier.Get())
    {
        const float yaw = p->pev->v_angle.y * .01745329252f;
        const Vector anchor = p->pev->origin + Vector(-std::cos(yaw) * 20, -std::sin(yaw) * 20, 24);
        UTIL_SetOrigin(core->pev, anchor);
        if (!Current(stamp) || Item(Core) != core) return;
        if (now >= room.lastField)
        {
            room.lastField = now + .5f;
            DropGround(Feet(*p), room.grounded);
            if (!Current(stamp) || Item(Core) != core) return;
        }
    }
    if (room.defense)
    {
        bool guarded = room.carrier.Get() != nullptr, threatened = false;
        const auto center = core->pev->origin;
        for (const auto &a : room.agents)
            if (const auto *user = a.owner.Get();
                user && (user->pev->origin - center).LengthSquared() <= 145 * 145)
                guarded = true;
        auto &pool = room.session->Monsters();
        if (!guarded)
            for (std::size_t slot = 0; slot < pool.Capacity; ++slot)
            {
                auto *m = pool.At(slot);
                if (m && pool.Borrowed(*m) && Ordinary(*m) &&
                    (m->pev->origin - center).LengthSquared() < 120 * 120)
                {
                    threatened = true;
                    break;
                }
            }
        if (!room.energy.Update(elapsed, guarded, threatened))
        {
            room.extinguished = true;
            Retire(Core);
            Announce("[净化核心] 防守失利，核心已熄灭。");
        }
    }
}

void Lighting()
{
    const auto runtime = room.runtime.lock();
    const auto environment = runtime ? runtime->environment : nullptr;
    if (!environment || scenario::g_scenarioMessageOpen) return;
    const auto stamp = epoch;
    const bool refresh = room.refresh;
    room.refresh = false;
    for (std::size_t slot = 1; slot < room.agents.size(); ++slot)
    {
        auto *p = room.agents[slot].owner.Get();
        auto &lit = room.lit[slot];
        auto *previous = lit.Get<CBasePlayer>();
        const bool inside = p && Powered(*p);
        if (!inside && !previous) continue;
        if (inside && previous == p && !refresh) continue;
        auto *target = inside ? p : previous;
        const EHANDLE recipient(target);
        const bool delivered = special::JoinedHuman(target) && environment->Purifier(runtime, *target, inside);
        if (!Current(stamp)) return;
        if (delivered)
            lit.Set(inside ? recipient.Get() : nullptr);
        else if (inside || !special::JoinedHuman(recipient.Get<CBasePlayer>()))
            lit.Set(nullptr);
    }
}

void FireDevice(CBasePlayer &p, Agent &a, int message)
{
    const auto stamp = epoch;
    const auto current = [&] {
        return Current(stamp) && a.owner.Get() == &p && a.rifle.Get<SirenRifle>() == p.m_pActiveItem;
    };
    const Vector angles = p.pev->v_angle;
    Vector aim, right, up;
    UTIL_MakeVectorsPrivate(angles, aim, right, up);
    if (!current()) return;
    const auto eye = p.pev->origin + p.pev->view_ofs;
    // siren_left and siren_right in the view model's frame-9 forward/right/up basis.
    const std::array<Vector, siren_wave::Horns> horns{
        eye + aim * 23.224f + right * 5.041f + up * .467f,
        eye + aim * 16.811f + right * 6.637f - up * 1.230f};
    siren_wave::Cast(message, p.edict(), eye, angles.y, horns, {}, current, &angles.x);
    if (current()) Strike(p, Sweep::Sonic, eye, eye + aim);
}

void SirenRifle::ItemPostFrame()
{
    auto &p = *m_pPlayer;
    const int buttons = p.pev->button;
    const bool cancel = (buttons & IN_ATTACK2) || p.m_pTank || p.m_bIsDefusing;
    const float now = gpGlobals->time;
    // Revalidate the release before the state machine debits any charge.
    if (state.ImpactDue(now) && (!Owner() || !special::Playable(room.runtime.lock())))
    {
        state.phase = SirenWeapon::Phase::Ready;
        return;
    }
    const auto action = state.Tick(now, (buttons & IN_ATTACK) != 0, cancel, p.m_bCanShoot);
    if (action == SirenWeapon::Action::None) return;
    auto *a = Owner();
    if (!a) return;
    CSOLWeaponCall call(*this);
    if (!call.Current()) return;
    switch (action)
    {
    case SirenWeapon::Action::Return:
        p.SelectLastItem();
        break;
    case SirenWeapon::Action::Idle:
        SendWeaponAnim(0, 0);
        break;
    case SirenWeapon::Action::Slap:
        SendWeaponAnim(2, 0);
        break;
    case SirenWeapon::Action::Pulse:
    {
        const int message = media.wave;
        p.SetAnimation(PLAYER_ATTACK1);
        if (!call.Current()) return;
        EMIT_SOUND(p.edict(), CHAN_WEAPON, "siren_head/shockwave.wav", 1, ATTN_NORM);
        if (call.Current() && Owner() == a) FireDevice(p, *a, message);
        break;
    }
    case SirenWeapon::Action::None:
        break;
    }
}

Prop NearbyWeapon(CBasePlayer &p, float range)
{
    const auto stamp = epoch;
    for (Prop id : {Emitter, Spare})
    {
        auto *item = Item(id);
        if (!item) continue;
        const EHANDLE handle(item);
        const bool inReach = Near(p, id, range);
        if (!Current(stamp)) return Count;
        if (inReach && handle.Get<CSOLRaidArtifact>() == item && Item(id) == item) return id;
    }
    return Count;
}

void LegacyTips(CBasePlayer &p, Agent &a, float now)
{
    if (now < a.nextTip || a.offer.holding) return;
    a.nextTip = now + .8f;
    const auto stamp = epoch;
    if (!room.landAt && Item(Obelisk) && Near(p, Obelisk, 108))
    {
        Tell(p, now < room.exposed ? "弱点已开启 · 射击方尖碑" : "光圈内按住 E 1.5 秒解除护盾", HUD_PRINTCENTER);
        return;
    }
    if (!Current(stamp)) return;
    if (!room.spent && Item(Altar) && Near(p, Altar, 100))
    {
        if (a.offer.expiry <= now) Tell(p, "赌局祭坛 · 轻按 E 切换契约，长按 1.2 秒签约", HUD_PRINTCENTER);
        return;
    }
    if (!Current(stamp)) return;
    if (Item(Core) && !room.carrier.Get() && Near(p, Core, 85))
    {
        if (room.defense)
        {
            char status[120];
            std::snprintf(status, sizeof status, "净化核心 · 电量 %d%% · 靠近守护，按 E 搬运",
                          int(room.energy.reserve));
            Tell(p, status, HUD_PRINTCENTER);
        }
        else
            Tell(p, "净化核心 · 按 E 搬运，需副武器", HUD_PRINTCENTER);
    }
    else if (!a.rifle.Get() && Current(stamp) && NearbyWeapon(p, 92) != Count)
        Tell(p, "特殊主武器 · 残损警笛发生器 · E 拾取", HUD_PRINTCENTER);
}

// One candidate per recipient, in Input's precedence order. The existing
// Near() is the authority on both distance and line of sight. Do not call
// Pistol() here; that would actually switch weapons while drawing a hint.
prompt::Frame Focus(CBasePlayer &p, const Agent &a, float now, bool &emitter)
{
    using prompt::Page;
    const auto stamp = epoch;
    const auto *carrier = room.carrier.Get();
    const auto battery = room.defense ? std::uint8_t(room.energy.reserve) : prompt::NoBattery;
    if (carrier == &p && Item(Core)) return {Page::Carry, battery};

    const bool signing = a.offer.holding && !room.spent && !room.order.token;
    const bool tuning = a.lastTune > 0 && now - a.lastTune <= .25f && room.exposed <= now;
    if (!tuning && !signing)
    {
        if (!a.rifle.Get() && NearbyWeapon(p, 88) != Count)
        {
            emitter = true;
            return {};
        }
        if (!Current(stamp)) return {};
        if (!carrier && Near(p, Core, 85))
        {
            const auto *pistol = p.m_rgpPlayerItems[PISTOL_SLOT];
            return {pistol && !(pistol->pev->flags & FL_KILLME) ? Page::Lift : Page::Sidearm, battery};
        }
    }
    if (!Current(stamp)) return {};
    const bool shield = !signing && !room.landAt && Near(p, Obelisk, 108);
    if (!Current(stamp)) return {};
    if (shield && now >= room.exposed)
        return {Page::Shield, 0, {}, tuning ? prompt::Held(Page::Shield, now - a.tuning) : prompt::Idle};

    const bool mine = room.order.token && room.order.owner.Get() == &p;
    if ((!room.spent || room.order.token) && Near(p, Altar, mine ? 120 : 100))
    {
        if (room.order.token) return {mine ? Page::Paying : Page::Busy};
        if (now >= a.offer.expiry) return {Page::Altar};
        const auto page = a.offer.selection == Deal::Blood ? Page::Blood :
                          a.offer.selection == Deal::Link ? Page::Link : Page::Forge;
        return {page, 0, a.reason, signing ? prompt::Held(page, now - a.offer.heldSince) : prompt::Idle};
    }
    if (!Current(stamp)) return {};
    if (shield)
        return {Page::Weak, std::uint8_t(std::clamp(std::ceil((room.exposed - now) * 10.f), 1.f, 100.f))};
    if (carrier && Near(p, Core, 85)) return {Page::Occupied, battery};
    return {};
}

bool SendPrompt(CBasePlayer &p, int id, prompt::Frame frame)
{
    if (id < 64 || id > 255 || !prompt::Valid(frame) || scenario::g_scenarioMessageOpen ||
        !g_engfuncs.pfnMessageBegin || !g_engfuncs.pfnWriteByte || !g_engfuncs.pfnMessageEnd)
        return false;
    const scenario::ScenarioMessageScope scope;
    MESSAGE_BEGIN(MSG_ONE, id, nullptr, p.pev);
    for (const auto byte : prompt::Encode(frame)) WRITE_BYTE(byte);
    MESSAGE_END();
    return true;
}

void Tips(CBasePlayer &p, Agent &a, float now)
{
    using prompt::Page;
    const auto stamp = epoch;
    if (now >= a.nextCheck)
    {
        bool enabled = false;
        if (g_engfuncs.pfnGetInfoKeyBuffer && g_engfuncs.pfnInfoKeyValue)
        {
            auto *info = GET_INFO_BUFFER(p.edict());
            if (!Current(stamp) || a.owner.Get() != &p) return;
            const auto *key = info ? GET_KEY_VALUE(info, prompt::Capability) : nullptr;
            if (!Current(stamp) || a.owner.Get() != &p) return;
            enabled = key && key[0] == '1' && key[1] == 0;
        }
        a.nextCheck = now + prompt::Refresh;
        if (enabled != a.panel)
        {
            a.panel = enabled;
            a.sender = {};
            a.nextTip = 0;
        }
    }
    if (a.panel)
    {
        if (a.sender.last.page == Page::Hidden && !Item(Core) && !Item(Obelisk) &&
            !Item(Altar) && !Item(Emitter) && !Item(Spare)) return;
        bool emitter = false;
        const auto frame = Focus(p, a, now, emitter);
        if (!Current(stamp) || a.owner.Get() != &p) return;
        if (a.sender.Due(frame, now))
        {
            if (!SendPrompt(p, room.session->Messages().MessageId(), frame) ||
                !Current(stamp) || a.owner.Get() != &p) return;
            a.sender.Sent(frame, now);
        }
        if (emitter && now >= a.nextTip)
        {
            a.nextTip = now + prompt::Refresh;
            Tell(p, "特殊主武器 · 残损警笛发生器 · E 拾取", HUD_PRINTCENTER);
        }
        return;
    }
    LegacyTips(p, a, now);
}

bool Descend(Vector ground, float now)
{
    const auto stamp = epoch;
    const auto from = ground + Vector(0, 0, 47);
    TraceResult hit{};
    UTIL_TraceHull(from, from + Vector(0, 0, 90), ignore_monsters, human_hull, nullptr, &hit);
    if (!Current(stamp) || hit.fAllSolid || hit.fStartSolid) return false;
    const float height = std::max(0.f, 90 * hit.flFraction - 2.f);
    if (!Create(Obelisk, ground + Vector(0, 0, height))) return false;
    room.landing = ground;
    room.dropHeight = height;
    room.landAt = now + .6f;
    Ring(ground + Vector(0, 0, 4), colors[Obelisk], 110);
    return Current(stamp);
}
void Land(float now)
{
    const auto stamp = epoch;
    auto *obj = Item(Obelisk);
    if (!obj)
    {
        room.landAt = 0;
        return;
    }
    const float progress = 1 - (room.landAt - now) / .6f;
    const Vector pos = room.landing + Vector(0, 0, DropHeight(progress, room.dropHeight));
    UTIL_SetOrigin(obj->pev, pos);
    if (!Current(stamp) || Item(Obelisk) != obj || now < room.landAt) return;
    TraceResult hit{};
    const auto center = pos + Vector(0, 0, 36);
    UTIL_TraceHull(center, center + Vector(0, 0, 10), dont_ignore_monsters, human_hull, obj->edict(), &hit);
    if (!Current(stamp) || Item(Obelisk) != obj) return;
    room.landAt = 0;
    if (hit.fStartSolid || hit.fAllSolid || hit.flFraction < 1)
    {
        Retire(Obelisk);
        return;
    }
    obj->pev->solid = SOLID_BBOX;
    obj->pev->takedamage = DAMAGE_AIM;
    room.clock.Spawned();
    room.shield = {};
    room.exposed = 0;
    room.riftEnd = now + room.clock.duration;
    UTIL_SetOrigin(obj->pev, pos);
    if (!Current(stamp) || Item(Obelisk) != obj) return;
    Ring(pos + Vector(0, 0, 6), colors[Obelisk], 520);
    if (Current(stamp))
        Announce("[战场裂隙] 方尖碑为附近僵尸减伤加速！圈内按住 E 1.5 秒，或 3 秒内交替元素破盾。");
}
void Events(float now)
{
    const auto stamp = epoch;
    if (room.landAt)
        Land(now);
    else if (Item(Obelisk) && now >= room.riftEnd)
        Retire(Obelisk);
    if (!Current(stamp)) return;
    if (!Item(Obelisk) && room.clock.Due(now) && now >= room.nextSite)
    {
        room.nextSite = now + 2;
        Vector at;
        if (Site(*room.session, at, 84, room.defense) && Current(stamp)) Descend(at, now);
    }
    if (!Current(stamp)) return;
    if (!room.spent && !Item(Altar) && now >= room.clock.altar && now >= room.nextAltar)
    {
        room.nextAltar = now + 2;
        Vector at;
        if (Site(*room.session, at, 58, room.defense) && Current(stamp) && Create(Altar, at))
            Announce("[赌局祭坛] 轻按 E 轮选，长按 1.2 秒代表全队签约。每局仅一次。");
    }
}

void Pulse(float now)
{
    const auto stamp = epoch;
    room.aura = now + .25f;
    for (Prop id : {Obelisk, Core, Altar, Emitter, Spare})
    {
        auto *obj = Item(id);
        if (!obj) continue;
        const auto at = obj->pev->origin;
        const int tint = id == Obelisk && now < room.exposed ? 0x76ff8a : colors[id];
        if (id == Core || id == Obelisk || id == Altar)
        {
            Glow(at + Vector(0, 0, id == Core ? 0 : 40), tint, id == Core ? 62 : 15);
            if (!Current(stamp)) return;
        }
        Ring(at + Vector(0, 0, id == Core ? -14 : 4), tint, id == Core ? FieldRadius : id == Obelisk ? 100 : 36);
        if (!Current(stamp)) return;
    }
}

void PayBlood()
{
    const auto stamp = epoch;
    room.bloodUntil = 0;
    room.triple = true;
    Announce("[贪婪血契] 契约达成！本回合战利品金币三倍，免费觉醒一槽。");
    for (int slot = 1; slot <= std::min(32, gpGlobals->maxClients) && Current(stamp); ++slot)
    {
        auto *p = dynamic_cast<CBasePlayer *>(CSOL_ScenarioPlayerEntity(slot, room.session->Map().EntityAccess()));
        if (Current(stamp) && special::JoinedHuman(p)) AwardAwakening(*p);
    }
}

void OpenShield(float now)
{
    auto *obj = Item(Obelisk);
    if (!obj) return;
    room.exposed = now + 10.f;
    room.shield = {};
    ShowWeakPoint(*obj->pev, true);
    Announce("[方尖碑] 共鸣中断，弱点开放 10 秒！");
}
}

void Input(CBasePlayer &p)
{
    if (!active || !Survivor(&p)) return;
    const int slot = p.entindex();
    if (slot < 1 || slot > 32 || !Current(epoch)) return;
    const auto stamp = epoch;
    auto &a = room.agents[slot];
    if (a.owner.Get() != &p)
    {
        a = {};
        a.owner.Bind(p);
    }
    if (room.carrier.Get() == &p && !Pistol(p))
    {
        if (!Current(stamp) || a.owner.Get() != &p) return;
        p.pev->button &= ~(IN_ATTACK | IN_ATTACK2);
        Release();
    }
    if (!Current(stamp) || a.owner.Get() != &p) return;
    const bool down = (p.pev->button & IN_USE) != 0;
    const bool press = down && !a.pressed;
    a.pressed = down;
    if (!down)
    {
        a.consume = false;
        a.lastTune = a.tuning = 0;
        if (a.offer.holding && a.offer.Release(gpGlobals->time) && !a.panel && Near(p, Altar, 100))
            ShowOffer(p, a.offer.selection);
        return;
    }
    if (!press && !a.consume) return;
    const float now = gpGlobals->time;
    if (press && room.carrier.Get() == &p)
    {
        a.consume = true;
        Release();
    }
    else if (const auto drop = press && !a.rifle.Get() ? NearbyWeapon(p, 88) : Count; drop != Count)
    {
        if (!Current(stamp) || a.owner.Get() != &p) return;
        a.consume = true;
        const auto item = room.props[drop];
        if (!EquipRifle(p, a) || !Current(stamp) || a.owner.Get() != &p) return;
        if (item.Get() && item.Get() == room.props[drop].Get()) Retire(drop);
        if (Current(stamp) && a.owner.Get() == &p)
            Tell(p, "[残损警笛] 主武器 1 · 左键拍击消耗 20% 能量，持枪每秒恢复 5%，右键收起。");
    }
    else if (press && !room.carrier.Get() && Near(p, Core, 85))
    {
        a.consume = true;
        Carry(p, a.panel);
    }
    else if ((press || a.lastTune > 0) && !room.landAt && room.exposed <= now && Near(p, Obelisk, 108))
    {
        if (press || a.lastTune == 0 || now - a.lastTune > .25f) a.tuning = now;
        a.lastTune = now;
        a.consume = true;
        if (now - a.tuning >= prompt::TuneSeconds) OpenShield(now);
    }
    else if ((press || a.offer.holding) && !room.spent && !room.order.token && Near(p, Altar, 100))
    {
        a.consume = true;
        if (press)
        {
            a.offer.Press(now);
            a.reason = {};
            if (!a.panel) ShowOffer(p, a.offer.selection);
        }
        else if (a.offer.Confirm(now))
            ContractAt(p, a.offer.selection);
    }
    else
    {
        a.offer.holding = false;
        a.lastTune = 0;
    }
    if (Current(stamp) && a.owner.Get() == &p && a.consume) p.pev->button &= ~IN_USE;
}

void Salvage(CCSOLScenarioMonster &victim)
{
    if (!media.rifle || !SpecialBoost() || !Current(epoch) || victim.Pool() != &room.session->Monsters()) return;
    const auto stamp = epoch;
    const bool full = Item(Emitter) && Item(Spare);
    Vector ground;
    const Vector source = victim.pev->origin;
    for (const Vector &offset :
         {Vector(98, 0, 0), Vector(-98, 0, 0), Vector(0, 98, 0), Vector(0, -98, 0), Vector(0, 0, 0)})
    {
        if (!Current(stamp)) return;
        if (!DropGround(source + offset, ground) || !Current(stamp)) continue;
        // Keep the two latest unclaimed weapons. Retire the oldest only once a site is available.
        if (full)
        {
            Retire(Emitter);
            if (!Current(stamp)) return;
        }
        if (!Item(Emitter) && Item(Spare)) std::swap(room.props[Emitter], room.props[Spare]);
        const Prop slot = Item(Emitter) ? Spare : Emitter;
        if (Create(slot, ground - Vector(0, 0, CoreFloorOffset)) && Current(stamp))
            Announce("[警笛头] 已掉落残损警笛发生器，靠近按 E 拾取。");
        return;
    }
}

namespace
{
// Switches are process-local live CVARs. Keep the same round generation,
// event budget, completed contracts and already equipped salvage across edits.
bool ApplyControls(bool boost, bool devices, float now)
{
    const auto stamp = epoch;
    room.tick = now;
    if (room.boost && !boost)
    {
        room.boost = false;
        Retire(Emitter);
        if (!Current(stamp)) return false;
        Retire(Spare);
        if (!Current(stamp)) return false;
    }
    room.boost = boost;
    if (room.devices == devices) return true;
    if (devices)
    {
        if (!room.clock.duration)
        {
            const float seconds = room.defense ? CSGameRules()->GetRoundRemainingTime() : 150.f;
            const int count = RANDOM_LONG(1, 2);
            if (!Current(stamp)) return false;
            const float jitter = RANDOM_FLOAT(0, 1);
            if (!Current(stamp)) return false;
            room.clock.Start(now, seconds, count, jitter);
        }
        room.devices = true;
        return true;
    }

    room.devices = false;
    room.landAt = room.exposed = room.riftEnd = 0;
    room.shield = {};
    for (auto &a : room.agents)
    {
        a.offer = {};
        a.reason = {};
        a.tuning = a.lastTune = 0;
    }
    // Invalidate interactions and pending forge delivery before calling out.
    // An unpaid order cannot be granted against a newly placed altar.
    if (!room.order.success) room.order = {};
    for (Prop id : {Obelisk, Core, Altar})
    {
        Retire(id);
        if (!Current(stamp)) return false;
    }
    if (room.carrier.life >= 0) Release();
    if (!Current(stamp)) return false;
    Lighting();
    return Current(stamp);
}
}

void Frame(CCSOLScenarioSession &session, Phase phase, int alive)
{
    if (active && room.session != &session)
    {
        active = false;
        ++epoch;
        room = {};
    }
    if (active && !Current(epoch)) Reset(session);
    if (session.Map().State() != CSOLScenarioMapState::RoundActive) return;
    const float now = gpGlobals->time;
    using scenario::custom::Feature;
    const bool boost = CSOL_CustomFeatureEnabled(Feature::SpecialBoost);
    const bool devices = CSOL_CustomFeatureEnabled(Feature::RaidDevices);
    if (alive <= 0)
    {
        if (active)
        {
            // Always retire disabled items, even while the team waits to respawn.
            // Starting a new event clock still requires a living player.
            if (((room.boost && !boost) || (room.devices && !devices)) &&
                !ApplyControls(room.boost && boost, room.devices && devices, now)) return;
            room.bloodUntil = room.linkUntil = 0;
            if (room.carrier.life >= 0) Release();
            if (active) Lighting();
        }
        return;
    }
    if (!active)
    {
        if ((!boost && !devices) || !session.Map().Tables() ||
            media.retiredRound == session.Map().RoundGeneration() ||
            media.owner.lock() != session.Map().EntityAccess())
            return;
        auto runtime = CSOL_ScenarioRuntimeForAccess(session.Map().EntityAccess().get());
        if (!special::Playable(runtime)) return;
        room.session = &session;
        room.runtime = runtime;
        room.generation = session.Map().RoundGeneration();
        room.defense = session.Map().Tables()->scenarioType == 0;
        room.tick = now;
        active = true;
        ++epoch;
    }
    if ((room.boost != boost || room.devices != devices) && !ApplyControls(boost, devices, now)) return;
    const auto stamp = epoch;
    if (now < room.tick && room.night == (phase == Phase::Night)) return;
    const float elapsed = std::clamp(now - room.tick + .1f, 0.f, .5f);
    room.tick = now + .1f;
    Night(now, elapsed, phase == Phase::Night);
    if (!Current(stamp)) return;
    Lighting();
    if (!Current(stamp)) return;
    if (room.devices) Events(now);
    if (!Current(stamp)) return;
    if (room.bloodUntil && now >= room.bloodUntil) PayBlood();
    if (!Current(stamp)) return;
    Lightning(now);
    if (!Current(stamp)) return;
    if (room.exposed && now >= room.exposed)
    {
        room.exposed = 0;
        if (auto *obj = Item(Obelisk)) ShowWeakPoint(*obj->pev, false);
    }
    if (now >= room.aura) Pulse(now);
    if (!Current(stamp)) return;
    for (auto &a : room.agents)
    {
        if (auto *player = a.owner.Get()) Tips(*player, a, now);
        if (!Current(stamp)) return;
    }
}

BOOL DamageObelisk(CSOLRaidArtifact &obj, entvars_t *actor, float amount)
{
    if (!active || room.landAt || !actor || !std::isfinite(amount) || amount <= 0 || obj.pev->health <= 0 ||
        obj.pev->takedamage == DAMAGE_NO || Item(Obelisk) != &obj || !Current(epoch))
        return FALSE;
    const auto stamp = epoch;
    auto *player = dynamic_cast<CBasePlayer *>(CBaseEntity::Instance(actor));
    if (!Current(stamp) || !Survivor(player) || CSOLAmmoEnchantDamageGuard::Active()) return FALSE;
    const float now = gpGlobals->time;
    const auto *shot = CSOLAmmoEnchantShot::Current();
    if (room.exposed <= now && shot && enchant::fx::DirectShot(actor) &&
        room.shield.Apply(Element(shot->Capture().slot.id), now))
        OpenShield(now);
    if (!Current(stamp) || Item(Obelisk) != &obj || obj.pev->health <= 0) return FALSE;
    if (room.exposed <= now) return FALSE;
    obj.pev->health = std::max(0.f, obj.pev->health - amount);
    if (obj.pev->health > 0) return TRUE;
    const auto runtime = room.runtime.lock();
    const auto drops = runtime ? runtime->drops : nullptr;
    const Vector at = obj.pev->origin;
    obj.pev->takedamage = DAMAGE_NO;
    obj.pev->solid = SOLID_NOT;
    Participant caster;
    caster.Bind(*player);
    Retire(Obelisk);
    if (!Current(stamp) || !caster.Get()) return TRUE;
    Ring(at + Vector(0, 0, 8), 0xf69aff, 640);
    if (drops && Current(stamp) && caster.Get()) drops->RiftLoot(*player, at);
    if (Current(stamp) && caster.Get()) Strike(*player, Sweep::Purge, at, at);
    return TRUE;
}
}

BOOL CSOLRaidArtifact::TakeDamage(entvars_t *, entvars_t *actor, float amount, int)
{
    return csol::raid::DamageObelisk(*this, actor, amount);
}
