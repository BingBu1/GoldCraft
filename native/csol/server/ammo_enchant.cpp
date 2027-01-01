// SPDX-License-Identifier: GPL-3.0-or-later
#include "precompiled.h"
#include <bit>
#include <cstring>
#include "ammo_enchant.h"
#include "scenario/special/raid.h"
#include "ammo_enchant_state.hpp"
#include "ammo_enchant_effects.h"
#include "ammo_enchant_effects_world.h"
#include "ammo_enchant_weapon.h"
#include "../scenario/custom/challenge_cycle.hpp"
#include "custom/ammo_enchant_config.hpp"
#include "custom/scenario_coin_wallet.h"
#include "scenario/core/game_rules_gate.h"
#include "scenario/core/scenario_runtime.h"
#include "scenario/core/scenario_message_scope.h"
#include "scenario/core/scenario_session.h"
#include "scenario/core/scenario_drops.h"
#include "scenario/core/scenario_enchant_drops.h"
#include "scenario/core/scenario_player_runtime.h"
#include "scenario/monsters/scenario_monster_pool.h"

namespace csol::scenario::enchant
{
namespace
{
using Wallet = loot::ScenarioCoinWallet;
using Result = Wallet::Result;

// A request never owns the player. The wallet independently checks Steam,
// connection, life, userid, edict serial, map access and round.
struct PendingPurchase
{
    std::uint64_t token{}, generation{}, config{};
    MenuOrder order{};
    bool replace{};
};
struct PeerState
{
    int active{}, viewmodel{}, weaponmodel{};
    Slot hands[2]{};
    bool SameAppearance(const PeerState& other) const
    {
        if (active != other.active || viewmodel != other.viewmodel || weaponmodel != other.weaponmodel)
            return false;
        for (int i = 0; i != 2; ++i)
            if (hands[i].id != other.hands[i].id || hands[i].level != other.hands[i].level ||
                hands[i].branch != other.hands[i].branch) return false;
        return true;
    }
};
struct Player
{
    EHANDLE entity;
    std::uint64_t generation{};
    std::uint32_t revision[2]{};
    std::uint64_t mutation{};
    Carry state;
    PendingPurchase pending;
    PeerState last;
    Hud lastHud;
    int slot{}, observing{}, lastTarget{}, weapon{}, viewName{}, heldName{};
    int viewIndex{}, heldIndex{};
    int purifierGun{}, purifierView{};
    float nextProgress{}, nextHud{}, nextFeedback{}, nextPreview{};
    int remoteRays{};
    bool rayCapable{}, dual{};
    ray::Volley firing;
    EHANDLE firingWeapon;
    int trigger{};
    bool capable{}, laser{}, joined{}, ready{}, progressDirty{}, hudDirty{};
    unsigned bloodRewards{};
};
struct Map
{
    CCSOLScenarioRuntime* runtime{};
    std::array<Player, 33> players{};
    std::uint32_t members{};
    bool enabled{}, bound{}, closing{}, purifierTiming{};
};
Map current;
EHANDLE switchOwner;
int messageId{};
bool configStarted{};
std::uint32_t serial{};
std::uint64_t nextToken{}, epoch{};

std::uint32_t Revision()
{
    if (++serial > 0x7fffffffU) serial = 1;
    return serial;
}
bool Human(const CBasePlayer& player)
{
    return player.pev && !player.has_disconnected && (player.pev->flags & FL_CLIENT) &&
        !(player.pev->flags & (FL_FAKECLIENT | FL_PROXY | FL_DORMANT | FL_KILLME));
}
bool Live(const CBasePlayer& player)
{
    return Human(player) && player.m_iTeam == CT && player.m_iJoiningState == JOINED &&
        player.pev->deadflag == DEAD_NO && player.pev->health > 0;
}
CBasePlayer* Get(const Player& record)
{
    if (!record.slot || !current.runtime) return nullptr;
    auto* player = record.entity.Get<CBasePlayer>();
    return player && Human(*player) ? player : nullptr;
}
void StopRay(Player& source);
Player* Registration(CBasePlayer& player, bool create)
{
    auto* runtime = current.runtime;
    if (!runtime || current.closing || !Human(player) || !runtime->players || !g_engfuncs.pfnIndexOfEdict)
        return nullptr;
    const int index = player.entindex();
    if (index < 1 || index > 32 || current.runtime != runtime) return nullptr;
    const EHANDLE handle(&player);
    auto& record = current.players[index];
    const auto* state = runtime->players->Find(handle, index);
    if (!state || !state->generation) return nullptr;
    if (record.generation != state->generation || record.entity.Get() != handle.Get())
    {
        if (!create) return nullptr;
        // ClientPutInServer can precede registration of the scenario player.
        if (record.firing.count)
        {
            const auto original = epoch;
            StopRay(record);
            if (original != epoch || handle.Get<CBasePlayer>() != &player) return nullptr;
        }
        const bool same = record.entity.Get() == handle.Get();
        const bool declared = same && record.capable;
        const bool laser = same && record.laser;
        const bool rayCapable = same && record.rayCapable;
        const bool dual = same && record.dual;
        const bool joined = same && record.joined;
        const bool ready = same && record.ready;
        // A new scenario generation can still use the same network channel.
        const float hudDeadline = same ? record.nextHud : 0.f;
        const float previewDeadline = same ? record.nextPreview : 0.f;
        record = {};
        record.nextHud = hudDeadline;
        record.nextPreview = previewDeadline;
        record.entity = handle;
        record.slot = index;
        record.generation = state->generation;
        record.revision[0] = Revision();
        record.revision[1] = Revision();
        record.capable = declared;
        record.laser = laser;
        record.rayCapable = rayCapable;
        record.dual = dual;
        record.joined = joined;
        record.ready = ready;
        current.members |= std::uint32_t{1} << (index-1);
    }
    return &record;
}

template<class F> void ForEach(F fn)
{
    const auto original = epoch;
    auto members = current.members;
    while (members && epoch == original)
    {
        const int index = std::countr_zero(members) + 1;
        members &= members - 1;
        auto& peer = current.players[index];
        if (auto* player = Get(peer)) fn(peer, *player);
    }
}
bool Send(Player& to, const Packet& packet)
{
    if (g_scenarioMessageOpen || !to.capable || !messageId || !g_engfuncs.pfnMessageBegin) return false;
    auto* player = Get(to);
    if (!player) return false;
    const auto body = Encode(packet);
    const ScenarioMessageScope scope;
    MESSAGE_BEGIN(MSG_ONE, messageId, nullptr, player->pev);
    for (const auto value : body.Data()) WRITE_BYTE(std::to_integer<int>(value));
    MESSAGE_END();
    return true;
}
void SendRay(Player& to, CBasePlayer& player, const ray::Payload& body, int actor, bool refresh)
{
    if (body.size < 3 || (body.size >= 7 && !g_engfuncs.pfnWriteLong) ||
        !to.ready || !to.rayCapable || !messageId ||
        !g_engfuncs.pfnMessageBegin || g_scenarioMessageOpen) return;
    if (refresh && to.slot != actor && to.observing != actor)
    {
        if (to.remoteRays >= Settings().perFrame) return;
        ++to.remoteRays;
    }
    // Only start and stop are reliable. The viewer follows current angles
    // between shots, so a held automatic weapon needs no per-frame traffic.
    const ScenarioMessageScope scope;
    MESSAGE_BEGIN(refresh ? MSG_ONE_UNRELIABLE : MSG_ONE, messageId, nullptr, player.pev);
    // Keep the three discriminator fields visible to ReAPI. Its message
    // manager accepts 32 arguments. Pack the remaining bytes in groups of
    // four so even a 101-byte prism volley uses only 29, with identical wire data.
    static_assert(sizeof(int) == 4 && std::endian::native == std::endian::little);
    static_assert(3 + (2 + ray::Capacity * 6) / 4 + 2 <= 32);
    unsigned at = 0;
    for (; at < 3; ++at) WRITE_BYTE(std::to_integer<int>(body.bytes[at]));
    for (; at + 4 <= body.size; at += 4)
    {
        int word;
        std::memcpy(&word, body.bytes.data() + at, sizeof(word));
        WRITE_LONG(word);
    }
    for (; at < body.size; ++at) WRITE_BYTE(std::to_integer<int>(body.bytes[at]));
    MESSAGE_END();
}
void BroadcastRay(const ray::Volley& volley)
{
    const auto body = ray::Encode(volley);
    ForEach([&](Player& viewer, CBasePlayer& player) {
        SendRay(viewer, player, body, volley.actor, volley.refresh);
    });
}
void StopRay(Player& source)
{
    if (!source.firing.count) return;
    const unsigned actor = source.firing.actor;
    source.firing = {};
    source.firingWeapon.Set(nullptr);
    source.trigger = 0;
    if (current.enabled && !current.closing) BroadcastRay({actor});
}
void Tell(Player& to, int cue)
{
    if (!current.enabled || !to.capable) return;
    Packet p{Kind::Tip};
    p.tip = cue;
    Send(to, p);
}
void Notify(CBasePlayer& player, const char* text)
{
    if (!g_scenarioMessageOpen && Human(player) && g_engfuncs.pfnMessageBegin)
        ClientPrint(player.pev, HUD_PRINTTALK, text);
}
// R16d knew only the pulse as 25. R17 and R17a reused that number
// for the held beam. Never send 26, or a misleading branch, to either.
int DisplayId(const Player& to, int id)
{
    if (id < LaserId || to.dual) return id;
    if (!to.laser) return 0;
    if (to.rayCapable) return id == DeathRayId ? LaserId : 0;
    return id == LaserId ? LaserId : 0;
}
void StateTo(Player& recipient, const Player& source, bool full)
{
    Packet p{full ? Kind::Self : Kind::Peer};
    p.player = source.slot;
    p.active = source.last.active;
    p.viewmodel = source.last.viewmodel;
    p.weaponmodel = source.last.weaponmodel;
    p.slots[0] = source.last.hands[0];
    p.slots[1] = source.last.hands[1];
    if (!recipient.dual)
    {
        for (auto& slot : p.slots)
        {
            const int id = DisplayId(recipient, slot.id);
            if (!id) slot = {};
            else if (slot.id != id) { slot.id = id; slot.branch = 0; }
        }
        if (p.active && !p.slots[p.active - 1].id) p.active = 0;
    }
    Send(recipient, p);
}

void Snapshot(Player& to)
{
    to.ready = false;
    to.lastTarget = 0;
    to.purifierGun = to.purifierView = 0;
    to.hudDirty = true;
    if (!to.capable || !current.runtime || g_scenarioMessageOpen) return;
    const auto original = epoch;
    Packet reset{Kind::Reset};
    reset.enabled = current.enabled;
    reset.glint = current.enabled && Settings().glint;
    reset.dual = current.enabled && to.dual;
    Send(to, reset);
    if (epoch != original || !current.enabled) return;
    if (reset.glint)
    {
        // Most servers need no style messages. Ship only explicit overrides.
        for (int id = 1; id <= Count; ++id)
        {
            const auto& def = Settings().entries[id];
            const int display = DisplayId(to, id);
            if (!def.enabled || !display || def.style == DefaultStyle(id)) continue;
            Packet style{Kind::Style};
            style.id = display;
            style.style = def.style;
            Send(to, style);
            if (epoch != original) return;
        }
    }
    to.ready = true;
    ForEach([&](Player& other, CBasePlayer&) {
        const bool full = other.slot == to.slot || other.slot == to.observing;
        if (full || other.last.hands[0].id || other.last.hands[1].id)
            StateTo(to, other, full);
        if (original == epoch && to.rayCapable && other.firing.count)
            if (auto* viewer = Get(to))
                SendRay(to, *viewer, ray::Encode(other.firing), other.slot, false);
    });
}

CBasePlayerWeapon* Held(CBasePlayer& player)
{
    if (!Live(player) || !player.m_pActiveItem) return nullptr;
    auto* weapon = static_cast<CBasePlayerWeapon*>(player.m_pActiveItem->GetWeaponPtr());
    return weapon && weapon->m_pPlayer == &player ? weapon : nullptr;
}
int Active(const CBasePlayerWeapon* weapon)
{
    return weapon ? ClassifyScenarioEnchantWeapon(*weapon).hand : 0;
}
int Model(int name, int& cached, int& index)
{
    if (cached != name && g_engfuncs.pfnModelIndex)
    {
        cached = name;
        index = name ? MODEL_INDEX(STRING(name)) : 0;
        if (index < 0 || index > 65535) index = 0;
    }
    return index;
}
// With enchants off, only the owner's existing empty-slot prediction
// channel is needed. Never publish saved slots, glints or other players.
void PurifierTiming(Player& record, CBasePlayer& player)
{
    if (!record.capable || !record.joined) return;
    const auto original = epoch;
    auto* gun = Held(player);
    int id = 0, model = 0;
    if (gun && raid::Purifies(player, *gun))
    {
        id = int(gun->m_iId);
        model = Model(player.pev->viewmodel, record.viewName, record.viewIndex);
        if (original != epoch || Get(record) != &player) return;
    }
    if (!model || id <= 0 || id > 65535) id = model = 0;
    if (id == record.purifierGun && model == record.purifierView) return;
    const auto push = [&](const Packet& message)
    {
        return Send(record, message) && original == epoch && Get(record) == &player && !current.enabled;
    };
    if (!id || !record.purifierGun)
    {
        Packet sync{Kind::Reset};
        sync.enabled = id != 0;
        if (!push(sync)) return;
    }
    if (id)
    {
        Packet self{Kind::Self};
        self.player = record.slot;
        self.viewmodel = model;
        if (!push(self)) return;
        Packet timing{Kind::Hud};
        timing.player = record.slot;
        timing.hud.weapon = id;
        timing.hud.shotTime = raid::PurifierInterval;
        if (!push(timing)) return;
    }
    record.purifierGun = id;
    record.purifierView = model;
}

void Publish(Player& record, CBasePlayer& player, bool force = false)
{
    if (!current.enabled || !record.generation) return;
    PeerState state;
    const auto& config = Settings();
    for (int i = 0; i != 2; ++i)
    {
        const auto& item = record.state.hands[i];
        if (Available(config, item.id))
            state.hands[i] = {item.id, item.level, item.branch, item.xp, Required(config, item.level)};
    }
    const auto original = epoch;
    auto* weapon = state.hands[0].id || state.hands[1].id || raid::Modified(player) ? Held(player) : nullptr;
    state.active = Active(weapon);
    const bool boosted = state.active && raid::Interval(player, *weapon) != 1.f;
    const int forged = state.active ? raid::ElementFor(player, *weapon) : 0;
    if (forged && Available(config, forged))
        state.hands[state.active-1] = {forged, 3, 0, 0, Required(config, 3)};
    if (state.active && !state.hands[state.active-1].id) state.active = 0;
    const int weaponId = state.active || boosted ? int(weapon->m_iId) : 0;
    if (record.firing.count && (!state.active || state.hands[state.active-1].id != DeathRayId ||
        record.firingWeapon.Get<CBasePlayerWeapon>() != weapon || weapon->m_iClip == 0 ||
        weapon->m_fInReload || weapon->m_fInSpecialReload || !(player.pev->button & record.trigger)))
    {
        StopRay(record);
        if (original != epoch || Get(record) != &player) return;
    }
    if (state.active || boosted)
    {
        state.viewmodel = Model(player.pev->viewmodel, record.viewName, record.viewIndex);
        if (original != epoch || Get(record) != &player) return;
        state.weaponmodel = Model(player.pev->weaponmodel, record.heldName, record.heldIndex);
        if (original != epoch || Get(record) != &player) return;
    }
    const bool visible = !record.last.SameAppearance(state) || record.weapon != weaponId;
    const float now = gpGlobals->time;
    if (!visible && !force && (!record.progressDirty || now < record.nextProgress)) return;
    record.progressDirty = false;
    record.nextProgress = now + .20f;
    record.last = state;
    record.weapon = weaponId;
    ForEach([&](Player& to, CBasePlayer&) {
        if (!to.ready) return;
        const bool full = to.slot == record.slot || to.observing == record.slot;
        if (visible && full) to.hudDirty = true;
        if (visible || full) StateTo(to, record, full);
    });
}
void Observe(Player& viewer, CBasePlayer& player)
{
    if (!viewer.ready || !current.enabled) return;
    const int target = player.pev->iuser1 == OBS_IN_EYE ? player.pev->iuser2 : 0;
    const int watch = target >= 1 && target <= 32 && target != viewer.slot &&
        Get(current.players[target]) ? target : 0;
    auto& source = watch ? current.players[watch] : viewer;
    if (viewer.observing != watch)
    {
        const auto original = epoch;
        viewer.observing = watch;
        viewer.hudDirty = true;
        StateTo(viewer, source, true);
        if (epoch != original) return;
    }
    const float now = gpGlobals->time;
    if (!source.weapon || now < viewer.nextHud) return;
    auto* actor = Get(source);
    auto* gun = actor ? Held(*actor) : nullptr;
    if (!gun || int(gun->m_iId) != source.weapon) return;
    // Rate-limit even the transient status query, not just its delivery.
    viewer.nextHud = now + .20f;
    const auto value = fx::Status(*actor, *gun);
    Hud hud{value.stacks, value.charge, value.flags, source.weapon, value.shotTime, value.reloadTime};
    if (!viewer.hudDirty && viewer.lastTarget == source.slot && viewer.lastHud == hud) return;
    viewer.hudDirty = false;
    viewer.lastHud = hud;
    viewer.lastTarget = source.slot;
    Packet packet{Kind::Hud};
    packet.player = source.slot;
    packet.hud = hud;
    Send(viewer, packet);
}

void CheckCapability(CBasePlayer& player, bool force)
{
    if (!current.runtime || !Human(player) || !g_engfuncs.pfnGetInfoKeyBuffer ||
        !g_engfuncs.pfnInfoKeyValue || !g_engfuncs.pfnIndexOfEdict) return;
    const auto original = epoch;
    const EHANDLE handle(&player);
    const int index = player.entindex();
    if (index < 1 || index > 32 || original != epoch) return;
    auto* info = GET_INFO_BUFFER(player.edict());
    if (!info || original != epoch || handle.Get<CBasePlayer>() != &player) return;
    const auto* value = GET_KEY_VALUE(info, Capability);
    if (original != epoch || handle.Get<CBasePlayer>() != &player) return;
    auto& record = current.players[index];
    if (!force && !record.joined) return;
    if (record.entity.Get() != handle.Get())
    {
        record = {};
        record.slot = index;
        record.entity = handle;
        current.members |= std::uint32_t{1} << (index-1);
    }
    const bool declared = value && value[0] == '1' && !value[1];
    const auto* feature = declared ? GET_KEY_VALUE(info, LaserCapability) : nullptr;
    if (original != epoch || handle.Get<CBasePlayer>() != &player) return;
    const bool laser = feature && feature[0] == '1' && !feature[1];
    const auto* rayValue = laser ? GET_KEY_VALUE(info, ray::Capability) : nullptr;
    if (original != epoch || handle.Get<CBasePlayer>() != &player) return;
    const bool supportsRay = rayValue && rayValue[0] == '1' && !rayValue[1];
    const auto* dualValue = supportsRay ? GET_KEY_VALUE(info, ray::DualCapability) : nullptr;
    if (original != epoch || handle.Get<CBasePlayer>() != &player) return;
    const bool dual = dualValue && dualValue[0] == '1' && !dualValue[1];
    const bool refresh = declared && (!record.ready || !record.capable ||
        record.laser != laser || record.rayCapable != supportsRay || record.dual != dual);
    record.dual = dual;
    record.rayCapable = supportsRay;
    record.laser = laser;
    record.joined = true;
    record.capable = declared;
    if (!declared)
    {
        record.ready = false;
        record.purifierGun = record.purifierView = 0;
    }
    if (refresh && current.enabled) Snapshot(record);
}

void ClearTemporary()
{
    if (current.bound) fx::Reset();
    current.bound = false;
    const auto original = epoch;
    for (auto& record : current.players)
    {
        StopRay(record);
        if (epoch != original) return;
        // A wave or fast toggle must not refill this recipient's HUD budget.
        record.nextProgress = record.nextFeedback = 0;
        record.hudDirty = true;
        record.lastHud = {};
    }
}
void Bind()
{
    if (!current.enabled || !current.runtime || current.bound) return;
    auto& pool = current.runtime->session->Monsters();
    if (pool.State() != CSOLMonsterPoolState::Ready || !pool.EntityAccessAllowed()) return;
    fx::Bind(pool);
    current.bound = true;
}
void ApplySwitches()
{
    const auto original = epoch;
    const bool enable = ConfigRevision() && Settings().enabled;
    const bool restarting = enable && !current.enabled;
    if (!enable && current.enabled)
    {
        current.enabled = false;
        ClearTemporary();
        if (current.runtime && current.runtime->drops) current.runtime->drops->ClearEnchantItems();
    }
    if (original != epoch || !current.runtime) return;
    current.enabled = enable;
    if (enable) Bind();
    // No recipient may observe a partly refreshed roster. Rebuild state
    // while all recipients are muted, then send a single snapshot to each.
    ForEach([](Player& record, CBasePlayer&) {
        record.revision[0] = Revision();
        record.revision[1] = Revision();
        ++record.mutation;
        record.ready = false;
        record.last = {};
        record.weapon = 0;
    });
    if (enable) ForEach([&](Player& record, CBasePlayer& player) {
        if (restarting && current.bound)
            for (int hand : {1,2})
            {
                if (record.state.hands[hand-1].id) fx::Changed(record.slot, hand);
                if (original != epoch || Get(record) != &player) return;
            }
        Publish(record, player, true);
    });
    if (original == epoch) ForEach([](Player& record, CBasePlayer&) { Snapshot(record); });
}

void ReadPurchases(Player& record, const Progress& slot, MenuState& out)
{
    const auto& rules = Settings();
    out.id = slot.id;
    out.level = slot.level;
    out.xp = slot.xp;
    out.xpNeed = Required(rules, slot.level);
    out.branch = slot.branch;
    out.awakening = slot.awakening;
    out.tickets = record.state.tickets;
    out.upgradePrice = Quote(rules, slot);
    out.rerollCount = slot.roll.rerollCount;
    out.pack = slot.roll.packId;
    for (int i = 0; i < 3; ++i)
    {
        out.price[i] = rules.prices[i];
        out.offered[i] = slot.roll.candidates[i];
        const int size = PoolSize(rules, i+1);
        if (size >= 3) out.enabledPacks |= 1 << i;
        if (slot.roll.valid && slot.roll.packId == i+1 && size > 3) out.rerollPrice = rules.reroll;
    }
}

void Invalidate(Player& record, int hand = 0)
{
    if (hand != 2) record.revision[0] = Revision();
    if (hand != 1) record.revision[1] = Revision();
    ++record.mutation;
}
bool SameOrder(const Player& record, const MenuOrder& request)
{
    return ValidHand(request.hand) && request.revision &&
        request.revision == record.revision[request.hand-1];
}
bool Grant(CBasePlayer& player, const Wallet::Intent& intent)
{
    auto* record = Registration(player, false);
    if (!current.enabled || !record || !Live(player) || ConfigBusy()) return false;
    const auto& map = current.runtime->session->Map();
    const auto purchase = record->pending;
    if (!intent.token || purchase.token != intent.token || purchase.generation != record->generation ||
        intent.price != purchase.order.price || purchase.config != ConfigRevision() ||
        intent.mapGeneration != map.SpawnPoints().Generation() || intent.roundGeneration != map.RoundGeneration() ||
        !SameOrder(*record, purchase.order)) return false;

    // Draw into a private value. The engine RNG can enter a plugin, so
    // publish only after rechecking the owner and both hands for changes.
    const auto original = epoch;
    const auto version = record->mutation;
    Carry next = record->state;
    auto pick = [](int count) { return int(RANDOM_LONG(0, count-1)); };
    if (!Apply(Settings(), next, purchase.order, pick) || original != epoch ||
        record->pending.token != intent.token || record->mutation != version ||
        Get(*record) != &player || !Live(player) || !current.enabled ||
        purchase.config != ConfigRevision() || ConfigBusy()) return false;
    const int hand = purchase.order.hand;
    record->pending.replace = next.hands[hand-1].id != record->state.hands[hand-1].id;
    record->state = next;
    Invalidate(*record, purchase.order.ticket ? 0 : hand);
    return true;
}

void Completed(Player& record, CBasePlayer& player, const PendingPurchase& purchase, Result result, bool popup)
{
    const auto& order = purchase.order;
    if (result != Result::Applied)
    {
        switch (result)
        {
            case Result::Insufficient: Notify(player, "[附魔] 战利品金币不足。"); break;
            case Result::Busy: Notify(player, "[附魔] 上笔订单处理中，请稍候。"); break;
            case Result::StorageFailure: Notify(player, "[附魔] 账本写入失败，请联系服主核对。"); break;
            case Result::DebitNotInstalled: Notify(player, "[附魔] 服务器尚未开通金币扣款，请联系服主升级账本。本次未扣费。"); break;
            case Result::Unavailable: Notify(player, "[附魔] 金币服务暂不可用，请稍后重试。"); break;
            default: Notify(player, "[附魔] 订单已失效，若已扣款将原路退回。"); break;
        }
        return;
    }
    if (!current.enabled) return;
    const auto original = epoch;
    const auto valid = [&]() { return original == epoch && record.generation == purchase.generation &&
        Get(record) == &player && current.enabled && Live(player); };
    if (purchase.replace && current.bound) fx::Changed(record.slot, order.hand);
    if (!valid()) return;
    if (order.action != Action::Roll && order.action != Action::Reroll)
    {
        Publish(record, player, true);
        if (!valid()) return;
        if (order.action == Action::Upgrade) Tell(record, Promotion);
        if (order.action == Action::Awaken) Tell(record, Awakening);
    }
    // Synchronous actions already redisplay from the AMXX menu handler.
    if (popup && valid()) MenuPopup(player, order.hand);
}
void Done(int index, int userid, const Wallet::Intent& intent, Result result)
{
    if (!current.runtime || index < 1 || index > 32 || !intent.token) return;
    auto& record = current.players[index];
    if (record.pending.token != intent.token) return;
    const auto purchase = record.pending;
    record.pending = {};
    auto* player = Get(record);
    if (!player || !g_engfuncs.pfnGetPlayerUserId || userid <= 0 ||
        GETPLAYERUSERID(player->edict()) != userid || record.generation != purchase.generation ||
        Get(record) != player) return;
    Completed(record, *player, purchase, result, true);
}
}

bool MenuRead(CBasePlayer& player, int hand, MenuState& out)
{
    out = {};
    if (!ValidHand(hand)) return false;
    auto* record = Registration(player, true);
    if (!record) return false;
    out.configured = ConfigRevision() != 0;
    out.enabled = current.enabled;
    out.glint = out.configured && Settings().glint;
    out.pending = ConfigBusy() || record->pending.token || (current.enabled && Wallet::Pending(player));
    if (Get(*record) != &player) return false;
    out.revision = record->revision[hand-1];
    if (current.enabled) ReadPurchases(*record, record->state.hands[hand-1], out);
    return true;
}
bool MenuAction(CBasePlayer& player, const MenuOrder& order)
{
    auto* record = Registration(player, false);
    if (!record || record->pending.token || ConfigBusy() || !SameOrder(*record, order)) return false;
    const auto& rules = Settings();
    if (order.action == Action::Enable || order.action == Action::Glint)
    {
        if ((order.value != 0 && order.value != 1) || order.price || order.ticket || !ConfigRevision())
            return false;
        const bool system = order.action == Action::Enable;
        const bool value = order.value != 0;
        if ((system ? rules.enabled : rules.glint) == value) return false;
        if (!SaveSwitches(ConfigRevision(), system ? value : rules.enabled, system ? rules.glint : value))
            return false;
        switchOwner = record->entity;
        return true;
    }
    if (!current.enabled || !Live(player) || Wallet::Pending(player) || Get(*record) != &player ||
        !SameOrder(*record, order)) return false;
    if (order.action == Action::Preview)
    {
        // The catalog can be browsed without owning an enchantment. Never
        // enter the purchase, RNG, proc, or world effect paths here.
        if (!order.ValidPreview() || !record->capable || !record->ready ||
            g_scenarioMessageOpen || !messageId || !g_engfuncs.pfnMessageBegin || !gpGlobals)
            return false;
        Packet preview{Kind::Preview};
        const int requested = order.value % 32;
        preview.id = DisplayId(*record, requested);
        preview.previewMode = order.value / 32;
        if (!preview.id || !Available(rules, requested) || gpGlobals->time < record->nextPreview) return false;
        const auto original = epoch;
        const auto connection = record->generation;
        // Reserve before crossing the host callback. A nested click cannot
        // overwrite the equipment cache or consume the same time window.
        record->nextPreview = gpGlobals->time + .35f;
        const int view = player.pev->viewmodel;
        if ((preview.previewMode & 1) && rules.glint && view && Active(Held(player)))
        {
            int name{}, index{};
            preview.viewmodel = Model(view, name, index);
        }
        if (original != epoch || connection != record->generation || Get(*record) != &player ||
            !record->ready || !record->capable || !current.enabled || !SameOrder(*record, order) ||
            record->pending.token || ConfigBusy() || !Live(player)) return false;
        if (view != static_cast<int>(player.pev->viewmodel)) preview.viewmodel = 0;
        return Send(*record, preview);
    }
    if (!CanApply(rules, record->state, order))
    {
        Notify(player, "[附魔] 报价或候选已变更，请重新确认。");
        return false;
    }
    const auto& map = current.runtime->session->Map();
    if (!++nextToken) ++nextToken;
    const Wallet::Intent intent{map.SpawnPoints().Generation(), map.RoundGeneration(), nextToken, order.price};
    record->pending = {intent.token, record->generation, ConfigRevision(), order};
    // Free choices and tickets use the same revision and validation path.
    const Result result = order.price ? Wallet::Purchase(player, intent, Grant, Done) :
        Grant(player, intent) ? Result::Applied : Result::Stale;
    if (result == Result::Pending) return true;
    if (record->pending.token != intent.token) return false;
    const auto purchase = record->pending;
    record->pending = {};
    if (Get(*record) == &player) Completed(*record, player, purchase, result, false);
    return result == Result::Applied;
}

bool MenuDebug(CBasePlayer& player, int hand, int id, int level, int branch)
{
    if (!current.enabled || !Live(player) || ConfigBusy()) return false;
    auto* record = Registration(player, true);
    if (!record || record->pending.token || Wallet::Pending(player) || Get(*record) != &player) return false;
    if (hand == 0)
    {
        const auto drops = current.runtime->drops;
        return !id && !level && !branch && drops && drops->SpawnTestCore(player);
    }
    if (!ValidHand(hand)) return false;
    auto& item = record->state.hands[hand-1];
    if (id)
    {
        if (!Available(Settings(), id) || level < 1 || level > 4 ||
            (level == 4 ? !ValidBranch(branch) : branch != 0)) return false;
        // Admin probes may replace an effect but never consume a paid roll.
        const auto offers = item.roll;
        item = {id, level, branch};
        item.roll = offers;
    }
    else
    {
        if (level || branch || !Available(Settings(), item.id) || item.awakening || item.level >= 4)
            return false;
        if (item.level == 3) item.awakening = true;
        else { ++item.level; item.xp = 0; }
    }
    Invalidate(*record, hand);
    if (id && current.bound) fx::Changed(record->slot, hand);
    if (Get(*record) != &player) return true;
    Publish(*record, player, true);
    if (item.awakening && Get(*record) == &player) MenuPopup(player, hand);
    return true;
}

bool GrantCore(CBasePlayer& player)
{
    if (!current.enabled || !Live(player)) return false;
    auto* record = Registration(player, true);
    if (!record || record->pending.token) return false;
    const int hand = RedeemCore(Settings(), record->state, Active(Held(player)));
    if (hand < 0) return false;
    Invalidate(*record, hand);
    if (hand) MenuPopup(player, hand);
    else
    {
        Tell(*record, Ticket);
        if (!record->capable) Notify(player, "[附魔] 已获得晶核突破券，可在 M 菜单使用。");
    }
    return true;
}
void CoreDropped(CBasePlayer& player)
{
    if (current.enabled)
        if (auto* record = Registration(player, true)) Tell(*record, Core);
}
int CoreLimit() { return current.enabled ? Settings().coreLimit : 0; }
float CoreSeconds() { return current.enabled ? Settings().coreSeconds : 0; }

Carry Capture(CBasePlayer& player)
{
    const auto* record = Registration(player, false);
    return record ? record->state : Carry{};
}
void Restore(CBasePlayer& player, const Carry& state)
{
    auto* record = Registration(player, true);
    if (!record) return;
    record->pending = {};
    record->state = state;
    Invalidate(*record);
    if (!current.enabled) return;
    for (int hand : {1,2})
    {
        if (current.bound && record->state.hands[hand-1].id) fx::Changed(record->slot, hand);
        if (Get(*record) != &player) return;
    }
    Publish(*record, player, true);
}

namespace fx::Host
{
void StopDeathRay(CBasePlayer& player, const CBasePlayerWeapon& weapon)
{
    auto* source = Registration(player, false);
    if (source && source->firing.count && source->firingWeapon.Get<CBasePlayerWeapon>() == &weapon)
        StopRay(*source);
}
void DeathRay(const ray::Volley& volley)
{
    if (!current.enabled || !volley.actor || volley.actor > 32 || !volley.count ||
        g_scenarioMessageOpen || !messageId || !g_engfuncs.pfnMessageBegin ||
        Settings().perFrame <= 0 || Settings().perSecond <= 0) return;
    auto& source = current.players[volley.actor];
    auto* player = Get(source);
    auto* weapon = player ? Held(*player) : nullptr;
    const int hand = Active(weapon);
    if (!hand || source.state.hands[hand-1].id != DeathRayId) return;
    const bool continuing = source.firing.count && source.firingWeapon.Get<CBasePlayerWeapon>() == weapon;
    source.trigger = player->pev->button & (IN_ATTACK | IN_ATTACK2);
    if (continuing && source.firing == volley) return;
    source.firingWeapon = weapon;
    source.firing = volley;
    auto message = volley;
    message.refresh = continuing;
    BroadcastRay(message);
}
void DeathRayImpact(const ray::ImpactFx& hit)
{
    if (!current.enabled || g_scenarioMessageOpen || !messageId || !g_engfuncs.pfnMessageBegin ||
        !hit.actor || hit.actor > 32 || !world::TrySpend(int(hit.actor))) return;
    const auto body = ray::EncodeImpact(hit);
    if (!body.size) return;
    const ScenarioMessageScope scope;
    ForEach([&](Player& viewer, CBasePlayer& player) {
        if (!viewer.ready || !viewer.dual) return;
        if (viewer.slot != int(hit.actor) && viewer.observing != int(hit.actor))
        {
            if (viewer.remoteRays >= Settings().perFrame) return;
            ++viewer.remoteRays;
        }
        MESSAGE_BEGIN(MSG_ONE_UNRELIABLE, messageId, nullptr, player.pev);
        for (const auto value : body.Data()) WRITE_BYTE(std::to_integer<int>(value));
        MESSAGE_END();
    });
}
void Laser(int actor, const Vector& from, const Vector& to, float width, bool split, bool fallback)
{
    if (!current.enabled || g_scenarioMessageOpen || !messageId || !g_engfuncs.pfnMessageBegin ||
        !(width > 0 && width <= 60) || Settings().perFrame <= 0 || Settings().perSecond <= 0) return;
    Packet ray{Kind::Laser};
    ray.player = actor;
    ray.width = int(width * 4);
    ray.split = split;
    const float coordinates[] = {from.x, from.y, from.z, to.x, to.y, to.z};
    for (std::size_t i = 0; i < ray.beam.size(); ++i)
    {
        if (!std::isfinite(coordinates[i])) return;
        ray.beam[i] = static_cast<std::int16_t>(std::clamp(coordinates[i] * 2, -32768.f, 32767.f));
    }
    const auto body = Encode(ray);
    // Per-shot visuals use the unreliable stream. Bound other players' traffic
    // separately so a crowded frame cannot spend the shooter's own beam.
    const ScenarioMessageScope scope;
    ForEach([&](Player& viewer, CBasePlayer& player) {
        if (!viewer.ready || !viewer.laser || (fallback && viewer.rayCapable)) return;
        if (viewer.slot != actor && viewer.observing != actor)
        {
            if (viewer.remoteRays >= Settings().perFrame) return;
            ++viewer.remoteRays;
        }
        MESSAGE_BEGIN(MSG_ONE_UNRELIABLE, messageId, nullptr, player.pev);
        for (const auto value : body.Data()) WRITE_BYTE(std::to_integer<int>(value));
        MESSAGE_END();
    });
}

bool Night()
{
    if (!current.enabled || !current.runtime || !current.runtime->session) return false;
    custom::ChallengePhaseView phase;
    const auto owner = CSOL_ScenarioRuntimeForAccess(current.runtime->session->Map().EntityAccess().get());
    return owner.get() == current.runtime && CSOL_ReadChallengePhase(owner, phase) &&
        phase.time.phase == custom::Phase::Night;
}
Policy Rules()
{
    if (!current.enabled) return {};
    const auto& s = Settings();
    return {&s.effects, s.vulnerabilityCap, s.jackpotCap, s.perSecond, s.perFrame, s.lights,
        s.gravityLimit, s.poolLimit};
}
Slot SlotFor(CBasePlayer& player, const CBasePlayerWeapon* weapon, int hand)
{
    if (!current.enabled || player.m_iTeam != CT || player.m_iJoiningState != JOINED) return {};
    auto* record = Registration(player, false);
    if (!record) return {};
    const auto& config = Settings();
    WeaponRule rule;
    if (weapon)
    {
        if (weapon->m_pPlayer != &player || !weapon->pev || (weapon->pev->flags & FL_KILLME)) return {};
        const auto type = ClassifyScenarioEnchantWeapon(*weapon);
        if (!type.hand || (hand && hand != type.hand)) return {};
        hand = type.hand;
        rule = config.Rule(int(weapon->m_iId), type.category);
    }
    if (!ValidHand(hand)) return {};
    const auto& item = record->state.hands[hand-1];
    const int forged = weapon ? raid::ElementFor(player, *weapon) : 0;
    const int id = forged ? forged : item.id;
    if (!Available(config, id)) return {};
    return {record->generation, hand, id, forged ? 3 : item.level, forged ? 0 : item.branch,
        rule.procMult * raid::Trigger(player), rule.powerMult * (forged ? 1.4f : 1.f), rule.perShotOnly, rule.pactShots};
}
void GainXP(CBasePlayer& player, Slot owner, int xp)
{
    if (!current.enabled || !owner || xp <= 0 || raid::Temporary(player, owner.slot, owner.id)) return;
    auto* record = Registration(player, false);
    if (!record || record->generation != owner.generation) return;
    auto& item = record->state.hands[owner.slot-1];
    const int level = item.level;
    if (owner.id != item.id || !Award(Settings(), item, xp)) return;
    record->progressDirty = true;
    // Validate the current price on every purchase. An XP-only change must
    // not cancel an unrelated roll already in flight.
    if (level == item.level) { ++record->mutation; return; }
    Invalidate(*record, owner.slot);
    Publish(*record, player, true);
    if (Get(*record) == &player) Tell(*record, Promotion);
}
void Feedback(CBasePlayer& player, Cue cue)
{
    if (!current.enabled) return;
    auto* record = Registration(player, false);
    if (!record || !record->capable) return;
    constexpr Tip tips[]{Tip::Medical, Tip::Blood, Tip::Jackpot, Tip::LastStand, Tip::Charged, Tip::Cleanse};
    const auto index = static_cast<unsigned>(cue);
    if (index >= std::size(tips)) return;
    if (cue == Cue::Medical || cue == Cue::Blood)
    {
        if (gpGlobals->time < record->nextFeedback) return;
        record->nextFeedback = gpGlobals->time + .20f;
    }
    Tell(*record, tips[index]);
}
}

bool Enabled() noexcept { return current.enabled; }
void LinkMessage()
{
    if (g_engfuncs.pfnRegUserMsg) messageId = REG_USER_MSG(Message, -1);
}
void Precache()
{
    if (!configStarted && g_engfuncs.pfnGetGameDir)
    {
        configStarted = true;
        char directory[4096]{};
        GET_GAME_DIR(directory);
        std::error_code error;
        std::string detail;
        const auto root = std::filesystem::absolute(directory, error);
        if (error || !*directory || !OpenConfig(root, detail))
            ALERT(at_warning, "[CSOL] ammo enchant configuration disabled: %s\n", detail.c_str());
    }
    // Enabling in a running game may never precache or open files.
    fx::Precache();
}
void Close(CCSOLScenarioRuntime& runtime)
{
    if (current.runtime != &runtime || current.closing) return;
    current.closing = true;
    ++epoch;
    current.enabled = false;
    switchOwner.Set(nullptr);
    ClearTemporary();
    if (const auto drops = runtime.drops) drops->ClearEnchantItems();
    current = {};
}
void Shutdown()
{
    if (current.runtime) Close(*current.runtime);
    if (configStarted) CloseConfig();
    configStarted = false;
    messageId = 0;
}
void Activate(CCSOLScenarioRuntime& runtime)
{
    if (current.runtime == &runtime || runtime.Closing() || !runtime.session) return;
    if (current.runtime) Close(*current.runtime);
    ++epoch;
    current.runtime = &runtime;
    current.enabled = ConfigRevision() && Settings().enabled;
    Bind();
}
void Wave(CCSOLScenarioRuntime& runtime, bool replay)
{
    if (current.runtime != &runtime || current.closing) return;
    ++epoch;
    ClearTemporary();
    if (current.runtime != &runtime) return;
    if (const auto drops = runtime.drops) drops->ClearEnchantItems();
    if (current.runtime != &runtime) return;
    Bind();
    // Reset everyone before sending the first snapshot. A snapshot reads
    // the entire roster, including players with a higher entity index.
    const auto original = epoch;
    for (auto& record : current.players)
    {
        if (!record.slot) continue;
        record.pending = {};
        Invalidate(record);
        if (replay)
        {
            record.state = {};
            record.bloodRewards = 0;
            record.last = {};
            record.weapon = 0;
        }
    }
    if (!current.enabled) return;
    ForEach([&](Player& record, CBasePlayer& player) {
        if (replay) Snapshot(record);
        else if (Get(record) == &player)
        {
            for (int hand : {1,2})
            {
                if (current.bound && record.state.hands[hand-1].id) fx::Changed(record.slot, hand);
                if (original != epoch || Get(record) != &player) return;
            }
            Publish(record, player, true);
        }
    });
}
static void RedeemBlood(Player& record, CBasePlayer& player)
{
    if (!record.bloodRewards || record.pending.token || !Live(player) || ConfigBusy()) return;
    const int hand = BloodReward(Settings(), record.state, Active(Held(player)));
    if (hand < 0) return;
    --record.bloodRewards;
    Invalidate(record, hand);
    if (!hand) { Tell(record, Ticket); return; }
    if (current.bound) fx::Changed(record.slot, hand);
    if (Get(record) != &player) return;
    Publish(record, player, true);
    if (Get(record) == &player) MenuPopup(player, hand);
}
void Frame(CCSOLScenarioRuntime& runtime)
{
    if (current.runtime != &runtime || current.closing) return;
    const auto original = epoch;
    if (ConfigBusy())
    {
        std::string error;
        const auto result = PollConfig(error);
        if (result != SaveResult::Idle)
        {
            const auto owner = switchOwner;
            switchOwner.Set(nullptr);
            if (result == SaveResult::Saved) ApplySwitches();
            else ALERT(at_warning, "[CSOL] ammo enchant configuration not saved: %s\n", error.c_str());
            if (original != epoch) return;
            if (auto* player = owner.Get<CBasePlayer>())
                Notify(*player, result == SaveResult::Saved ? "[附魔] 设置已保存并生效。" : "[附魔] 保存失败，已保留旧设置。");
        }
    }
    if (original != epoch) return;
    if (!current.enabled)
    {
        if (g_scenarioMessageOpen) return;
        const bool present = raid::HasPurifier();
        if (present || current.purifierTiming)
        {
            current.purifierTiming = present;
            ForEach(PurifierTiming);
        }
        return;
    }
    Bind();
    for (auto& viewer : current.players) viewer.remoteRays = 0;
    if (current.bound) fx::Frame();
    if (original != epoch) return;
    ForEach([](Player& record, CBasePlayer& player) {
        if (!record.generation && !Registration(player, true)) return;
        if (record.capable && !record.ready) Snapshot(record);
        if (record.bloodRewards && Get(record) == &player) RedeemBlood(record, player);
        if (Get(record) == &player) Publish(record, player);
    });
    if (original == epoch) ForEach(Observe);
}
void Join(CBasePlayer& player)
{
    if (!current.runtime || current.closing || !Human(player)) return;
    Registration(player, true);
    CheckCapability(player, true);
}
void RefreshCapability(CBasePlayer& player) { CheckCapability(player, false); }
void Leave(CBasePlayer& player)
{
    if (!current.runtime || current.closing || !g_engfuncs.pfnIndexOfEdict) return;
    const int index = player.entindex();
    if (index < 1 || index > 32 || !current.runtime) return;
    auto& record = current.players[index];
    if (record.entity.Get<CBasePlayer>() != &player) return;
    const bool visible = record.last.hands[0].id || record.last.hands[1].id;
    if (switchOwner.Get<CBasePlayer>() == &player) switchOwner.Set(nullptr);
    current.members &= ~(std::uint32_t{1} << (index-1));
    record = {};
    if (current.bound) fx::Depart(index);
    if (visible) ForEach([&](Player& to, CBasePlayer&) {
        if (!to.ready) return;
        Packet clear{Kind::Peer};
        clear.player = index;
        Send(to, clear);
    });
}
void Death(CBasePlayer& player)
{
    auto* record = Registration(player, false);
    if (!record) return;
    record->pending = {};
    Invalidate(*record);
    const auto original = epoch;
    StopRay(*record);
    if (original != epoch || Get(*record) != &player) return;
    if (current.bound) fx::Died(record->slot);
    // Publish from the next frame, after the host commits deadflag.
    record->hudDirty = true;
}
void PackEntity(const edict_s& ent, entity_state_s& state)
{
    if (!current.runtime || current.closing || !(ent.v.flags & FL_MONSTER) || ent.free || !ent.pvPrivateData) return;
    const bool effects = current.bound && current.enabled;
    if (!effects && !raid::HasShield()) return;
    auto* monster = dynamic_cast<CCSOLScenarioMonster*>(static_cast<CBaseEntity*>(ent.pvPrivateData));
    if (!monster || monster->Pool() != &current.runtime->session->Monsters() ||
        !monster->Pool()->EntityAccessAllowed() || !monster->Pool()->Borrowed(*monster)) return;
    if (effects) fx::Pack(*monster, state);
    raid::Aura(*monster, state);
}
}

namespace csol::raid
{
bool CanForge(int element)
{
    using namespace scenario::enchant;
    return scenario::enchant::Enabled() && Available(Settings(), element);
}
void AwardAwakening(CBasePlayer& player)
{
    using namespace scenario::enchant;
    if (auto* record = Registration(player, true); record && Get(*record) == &player)
        ++record->bloodRewards;
}
}
