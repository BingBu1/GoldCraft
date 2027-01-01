// SPDX-License-Identifier: GPL-3.0-or-later
// Link against the current complete server. The fixture provides a flat
// floor, engine callbacks and player input, not substitute gameplay classes.
#include "../csol-scenario-rules-session/drops.cpp"
#include "native/csol/server/ammo_enchant.h"
#include "native/csol/server/scenario/core/scenario_breakable.h"
#include <tuple>
#include "native/csol/server/ammo_enchant_effects.h"
#include "native/csol/server/ammo_enchant_weapon.h"
#include "native/csol/server/weapons/balrog_ballistics.h"
#include "native/csol/server/weapons/skull_ballistics.h"
#include "native/csol/server/weapons/skull3_ballistics.h"
#include "native/guest/cof/server/ballistics.hpp"
#include "native/csol/server/weapons/weapon_slots.h"
#include "native/csol/server/ammo_enchant_state.hpp"
#include "native/csol/server/scenario/core/scenario_enchant_drops.h"
#include "native/csol/server/scenario/core/scenario_playerclip.h"
#include "native/csol/server/scenario/core/scenario_death_services.h"
#include "native/csol/server/scenario/special/special_combat.h"
#include "native/csol/server/custom/loot_coin_storage.h"
#include "native/csol/scenario/core/loot_marker.hpp"
#include "entity_state.h"

namespace
{
using namespace sdk_test;
namespace ench = csol::scenario::enchant;
namespace pickup = ench::pickup;
namespace markers = csol::scenario::loot_marker;
namespace loot = csol::scenario::loot;
namespace paths = std::filesystem;
bool hole{}, solid{}, water{}, occluded{}, steep{}, wetFloor{}, ledge{};
edict_t* nestedTouch{};
int nestedCount{};

void PreparePlayer(CBasePlayer& player, int x)
{
    player.m_iJoiningState = JOINED;
    player.pev->origin = Vector(x, 320, 36);
    player.pev->mins = Vector(-16,-16,-36);
    player.pev->maxs = Vector(16,16,36);
    player.pev->view_ofs = Vector(0,0,28);
    player.pev->v_angle = Vector(40,180,0);
    player.pev->flags |= FL_ONGROUND;
    player.pev->health = 100;
    player.pev->deadflag = DEAD_NO;
}

void InstallWorld(Engine& engine)
{
    auto* world = Engine::At(0);
    world->v.classname = Engine::String("worldspawn");
    world->v.solid = SOLID_BSP;
    engine.onOrigin = [](edict_t* ed) {
        ed->v.absmin = ed->v.origin + ed->v.mins;
        ed->v.absmax = ed->v.origin + ed->v.maxs;
    };
    g_engfuncs.pfnTraceLine = [](const float* start, const float* end, int, edict_t* skip, TraceResult* hit) {
        *hit = {};
        hit->flFraction = 1;
        hit->vecEndPos = Vector(end);
        if (end[2] >= 0)
        {
            if (nestedTouch)
            {
                auto* box = nestedTouch;
                nestedTouch = nullptr;
                ++nestedCount;
                Engine::self->api.pfnTouch(box, skip);
            }
            if (occluded) hit->flFraction = .25f;
            return;
        }
        if (!hole && start[2] > 0 && (!ledge || start[0] < 400))
        {
            hit->flFraction = start[2] / (start[2] - end[2]);
            hit->vecPlaneNormal = steep ? Vector(.8f,0,.6f) : Vector(0,0,1);
            hit->vecEndPos = Vector(start) + (Vector(end)-Vector(start))*hit->flFraction;
            hit->pHit = Engine::At(0);
        }
    };
    g_engfuncs.pfnTraceHull = [](const float* start,const float* end,int ignore,int hull,edict_t*,TraceResult* hit) {
        Check(hull == head_hull && ignore == ignore_monsters &&
              Vector(start) == Vector(end), "pickup checks a crouching player's stationary volume");
        *hit = {};
        hit->flFraction = 1;
        hit->fStartSolid = solid;
        hit->vecEndPos = Vector(end);
    };
    g_engfuncs.pfnPointContents = [](const float* point) {
        return water || (wetFloor && point[2] < 2) ? CONTENTS_WATER : CONTENTS_EMPTY;
    };
    g_engfuncs.pfnFindEntityInSphere = [](edict_t* prev, const float* pos, float radius) {
        for (int i = prev ? Engine::Index(prev)+1 : 1; i < Engine::self->nextEntity; ++i)
        {
            auto* ed = Engine::At(i);
            if (!ed->free && !(ed->v.flags & FL_KILLME) &&
                (ed->v.origin-Vector(pos)).LengthSquared() <= radius*radius) return ed;
        }
        return Engine::At(0);
    };
    g_engfuncs.pfnAngleVectors = [](const float* angles,float* forward,float* right,float* up) {
        AngleVectors(Vector(angles),forward,right,up);
    };
    g_engfuncs.pfnMakeVectors = [](const float* angles) {
        AngleVectors(Vector(angles), gpGlobals->v_forward, gpGlobals->v_right, gpGlobals->v_up);
    };
}

std::vector<edict_t*> ActiveItems(const char* name)
{
    std::vector<edict_t*> result;
    for (auto& ed : Engine::self->edicts)
        if (!ed.free && ed.pvPrivateData && !(ed.v.flags & FL_KILLME) && !std::strcmp(STRING(ed.v.classname), name))
            result.push_back(&ed);
    return result;
}

edict_t* OneItem(const char* name)
{
    auto items = ActiveItems(name);
    Require(items.size()==1, "one active cooperative pickup");
    return items.front();
}

bool Shown(edict_t& item, CBasePlayer& viewer)
{
    entity_state_t state{};
    state.modelindex = item.v.modelindex;
    state.effects = item.v.effects;
    state.iuser4 = 0x1220;
    CSOL_PackScenarioDropMarker(item, *viewer.edict(), state);
    Check(state.iuser4 == 0x1220, "no borrowed private delta fields");
    const bool hidden = (state.effects & EF_NODRAW) != 0;
    Check(hidden ? state.modelindex == 0 : state.modelindex == item.v.modelindex,
          "hidden model is cleared per viewer");
    return !hidden;
}

void Use(CBasePlayer& player)
{
    player.pev->button = IN_USE;
    player.m_afButtonPressed = IN_USE;
    player.PlayerUse();
    player.m_afButtonPressed = 0;
    player.pev->button = 0;
}

void CoreClaims(Fixture& f, CBasePlayer& second)
{
    auto& e = f.engine;
    auto& first = *f.player;
    auto& drops = *f.drops;
    auto* bot = f.CreatePlayer(3);
    PreparePlayer(*bot,320);
    bot->pev->flags |= FL_FAKECLIENT;
    Require(!drops.SpawnTestCore(*bot), "cannot spawn a test core for a bot");
    Require(drops.SpawnTestCore(first), "admin test creates a core");
    auto* item = OneItem(pickup::CoreClass);
    Check(item->v.solid == SOLID_TRIGGER && item->v.movetype == MOVETYPE_NONE &&
        item->v.origin == Vector(320,320,20) && item->v.mins == Vector(-15,-15,-18) &&
        item->v.maxs == Vector(15,15,18), "trigger is linked at floor + 20");
    Check(!std::strcmp(STRING(item->v.model), markers::Sprite) && item->v.rendermode == kRenderTransAdd,
        "preloaded halo sprite");
    Check(Shown(*item,first) && Shown(*item,second) && !Shown(*item,*bot),
        "initial marker filter");
    e.api.pfnTouch(item,bot->edict());
    Check(ench::Capture(*bot).tickets==0, "bots never take an allocation");
    first.pev->origin.x += 80;
    e.api.pfnTouch(item,first.edict());
    Check(ench::Capture(first).tickets==0, "out-of-range touch rejected");
    first.pev->origin.x -= 80;
    occluded = true;
    e.api.pfnTouch(item,first.edict());
    Use(second);
    Check(ench::Capture(first).tickets==0 && ench::Capture(second).tickets==0,
          "thin solid walls block both touch and E");
    occluded = false;
    second.pev->deadflag = DEAD_DEAD;
    second.pev->health = 0;
    second.pev->flags |= FL_SPECTATOR;
    nestedTouch = item;
    e.api.pfnTouch(item,first.edict());
    e.api.pfnTouch(item,first.edict());
    Check(nestedCount==1 && ench::Capture(first).tickets==1, "nested and repeated touches award once");
    Check(!Shown(*item,first) && !Shown(*item,second) && !(item->v.flags & FL_KILLME),
          "claimant hidden, unclaimed dead teammate retains eligibility");
    ++first.m_iNumSpawns;
    e.api.pfnTouch(item,first.edict());
    Check(ench::Capture(first).tickets==1, "same registration cannot claim after respawn");
    second.pev->flags &= ~FL_SPECTATOR;
    ++second.m_iNumSpawns;
    PreparePlayer(second,372);
    Check(Shown(*item,second), "unclaimed player sees core again after respawn");
    Use(second);
    Check(ench::Capture(second).tickets==1 && (item->v.flags & FL_KILLME),
          "actual PlayerUse awards the second player and retires an exhausted core");
    Check(drops.PendingRewardCount()==0 && drops.Rewards().empty(), "core never submits an event22 ticket");
}

void Reconnect(Fixture& f, CBasePlayer& second)
{
    auto& e = f.engine;
    auto& drops = *f.drops;
    CSOLMonsterDeathArguments args;
    args.attacker = f.player;
    CSOLMonsterDeathCall cleanup(f.session->Map(), f.requests, *f.monster, args);
    Check(!drops.DropEnchantCore(cleanup) && ActiveItems(pickup::CoreClass).empty(),
          "non-combat cleanup cannot mint a crystal");
    args.combatDeath = true;
    f.monster->pev->origin = Vector(320,320,36);
    CSOLMonsterDeathCall call(f.session->Map(), f.requests, *f.monster, args);
    Require(call.Current() == f.monster && drops.DropEnchantCore(call), "death call creates exactly one core");
    auto* item = OneItem(pickup::CoreClass);
    e.api.pfnTouch(item,f.player->edict());
    Check(ench::Capture(*f.player).tickets==2 && !Shown(*item,*f.player), "remaining core claim registered");
    const auto prior = f.players->Find(EHANDLE(f.player))->generation;
    ench::Leave(*f.player);
    f.players->Remove(EHANDLE(f.player));
    Engine::Remove(f.player->edict());
    f.player = f.CreatePlayer(1);
    PreparePlayer(*f.player,320);
    ench::Join(*f.player);
    Check(f.players->Find(EHANDLE(f.player))->generation != prior && !ench::Capture(*f.player).tickets &&
        Shown(*item,*f.player), "reused slot is a new connection, old claim is not inherited");
    e.api.pfnTouch(item,f.player->edict());
    Check(ench::Capture(*f.player).tickets==1 && !Shown(*item,*f.player), "new generation claims once");
    auto carried = ench::Capture(second);
    carried.hands[0] = {1,3};
    ench::Restore(second,carried);
    Use(second);
    const auto state = ench::Capture(second);
    Check(state.tickets==1 && state.hands[0].awakening && (item->v.flags & FL_KILLME),
        "eligible Lv3 player gets a pending free branch instead of a ticket");
}

void Bounty(Fixture& f, CBasePlayer& second)
{
    auto& first = *f.player;
    auto& e = f.engine;
    auto& drops = *f.drops;
    const int cash = first.m_iAccount;
    Check(!drops.SpawnBounty(first,0) && !drops.SpawnBounty(first,1001), "invalid coin amounts rejected");
    Require(drops.SpawnBounty(first,15), "bounty successfully spawned");
    auto* bag = OneItem(pickup::BountyClass);
    const auto coins1 = drops.CoinBalance(first);
    const auto coins2 = drops.CoinBalance(second);
    Require(coins1.has_value() && coins2.has_value(), "usable local wallet");
    e.api.pfnTouch(bag,first.edict());
    e.api.pfnTouch(bag,first.edict());
    Check(drops.CoinBalance(first)==*coins1+15 && drops.CoinBalance(second)==coins2 &&
        !Shown(*bag,first) && Shown(*bag,second), "first personal grant and visibility");
    Use(second);
    Check(drops.CoinBalance(second)==*coins2+15 && (bag->v.flags & FL_KILLME) && first.m_iAccount==cash,
          "second grant is independent, no CS money");
}

void Lifetime(Fixture& f)
{
    auto& e = f.engine;
    auto& drops = *f.drops;
    auto& first = *f.player;
    hole=true;
    Check(!drops.SpawnTestCore(first), "no void pickup");
    hole=false; solid=true;
    Check(!drops.SpawnTestCore(first), "no solid pickup");
    solid=false; water=true;
    Check(!drops.SpawnTestCore(first), "no water pickup");
    water=false; wetFloor=true;
    Check(!drops.SpawnTestCore(first), "a dry center does not excuse a submerged floor");
    wetFloor=false; steep=true;
    Check(!drops.SpawnTestCore(first), "too steep to stand on");
    steep=false;
    Check(ActiveItems(pickup::CoreClass).empty(), "rejected placement has no orphan");
    // Kill above a hole wider than the local search ring. The first
    // survivor has safe ground. A marker at the original height is invalid.
    f.monster->pev->origin = Vector(600,320,128);
    CSOLMonsterDeathArguments args;
    args.combatDeath = true;
    CSOLMonsterDeathCall call(f.session->Map(),f.requests,*f.monster,args);
    ledge = true;
    Require(drops.DropEnchantCore(call), "unattributed combat death over void still yields a core");
    Check(OneItem(pickup::CoreClass)->v.origin == Vector(320,320,20), "safe teammate fallback");
    ledge = false;
    drops.ClearEnchantItems();
    const auto start = e.globals.time;
    Require(drops.SpawnTestCore(first), "core timeout fixture");
    auto* item = OneItem(pickup::CoreClass);
    e.globals.time = start + 44.99f;
    e.api.pfnThink(item);
    Check(Shown(*item,first) && item->v.nextthink == start+45, "default life follows the configured deadline");
    e.globals.time = start + 45;
    const auto before = ench::Capture(first).tickets;
    e.api.pfnTouch(item,first.edict());
    e.api.pfnThink(item);
    Check(ench::Capture(first).tickets == before && (item->v.flags&FL_KILLME),
          "cannot collect the expired entity before its retirement tick");
    Require(drops.SpawnTestCore(first), "first bounded core");
    auto* oldest = OneItem(pickup::CoreClass);
    for (int i=0;i<pickup::MaxCores;++i) Require(drops.SpawnTestCore(first),"core pool insert");
    Require(drops.SpawnBounty(first,10), "independent bounded bag");
    Check((oldest->v.flags&FL_KILLME) && ActiveItems(pickup::CoreClass).size()==pickup::MaxCores &&
        ActiveItems(pickup::BountyClass).size()==1, "oldest evicted independently of bags");
    drops.RemoveItems();
    Check(ActiveItems(pickup::CoreClass).empty() && ActiveItems(pickup::BountyClass).empty(),
        "same-map replay physically retires both pools");
    e.onSize = [&](edict_t*) { drops.ClearEnchantItems(); };
    Check(!drops.SpawnTestCore(first) && ActiveItems(pickup::CoreClass).empty() && !drops.Busy(),
        "reentrant clear during engine size callback invalidates the candidate");
    e.onSize = {};
    for (auto& ed : e.edicts)
        if (!ed.free && ed.pvPrivateData && (ed.v.flags & FL_KILLME) &&
            (FClassnameIs(&ed.v,pickup::CoreClass) || FClassnameIs(&ed.v,pickup::BountyClass)))
            Engine::Remove(&ed);
    Check(!drops.RegisteredCount() && !drops.PendingRewardCount() && drops.Rewards().empty(),
          "engine raw-free releases every cooperative record with no ticket leakage");
}

// Capture the actual user messages at the SDK boundary so a transient
// stale snapshot cannot pass by checking only the final server state.
struct MessageLog
{
    struct Entry { int to; ench::Packet packet; };
    static inline std::vector<Entry> traffic;
    struct Ray { int to; ench::ray::Volley volley; bool reliable; };
    static inline std::vector<Ray> rays;
    static inline std::vector<std::pair<int, ench::ray::ImpactFx>> impacts;
    static inline bool pulses{};
    static inline ench::ray::Payload bytes;
    static inline int recipient{}, mode{}, legacy{}, starts{}, stops{}, updates{};
    static inline bool reliable{};
    static inline unsigned parameters{};
    decltype(g_engfuncs.pfnMessageBegin) begin = g_engfuncs.pfnMessageBegin;
    decltype(g_engfuncs.pfnMessageEnd) end = g_engfuncs.pfnMessageEnd;
    decltype(g_engfuncs.pfnWriteByte) write = g_engfuncs.pfnWriteByte;
    decltype(g_engfuncs.pfnWriteLong) writeLong = g_engfuncs.pfnWriteLong;
    decltype(g_engfuncs.pfnInfoKeyValue) info = g_engfuncs.pfnInfoKeyValue;
    MessageLog()
    {
        traffic.clear();
        rays.clear();
        impacts.clear();
        pulses = false;
        mode = legacy = starts = stops = updates = 0;
        g_engfuncs.pfnInfoKeyValue = [](char*,const char* key) -> char* {
            return const_cast<char*>(!std::strcmp(key,ench::Capability) ||
                (mode && !std::strcmp(key,ench::LaserCapability)) ||
                (mode >= 2 && !std::strcmp(key,ench::ray::Capability)) ||
                (mode == 3 && !std::strcmp(key,ench::ray::DualCapability)) ? "1" : "");
        };
        g_engfuncs.pfnMessageBegin = [](int dest,int id,const float*,edict_t* target) {
            Require(!recipient, "no nested enchant message");
            if (id != Engine::self->messages.at(ench::Message)) return;
            reliable = dest == MSG_ONE;
            Require((reliable || dest==MSG_ONE_UNRELIABLE) && target && (Engine::Index(target)==1 || Engine::Index(target)==2),
                "only two negotiated players receive packets");
            recipient = Engine::Index(target);
            bytes = {};
            parameters = 0;
        };
        g_engfuncs.pfnWriteByte = [](int b) {
            if (!recipient) return;
            Require(b>=0 && b<=255 && bytes.size<bytes.bytes.size(), "bounded user message");
            ++parameters;
            bytes.bytes[bytes.size++] = std::byte(b);
        };
        g_engfuncs.pfnWriteLong = [](int value) {
            if (!recipient) return;
            Require(bytes.size >= 3 && bytes.bytes[0] == ench::ray::Message &&
                bytes.size + 4 <= bytes.bytes.size(), "long writes only in ray payload");
            ++parameters;
            for (unsigned shift = 0; shift < 32; shift += 8)
                bytes.bytes[bytes.size++] = std::byte((static_cast<unsigned>(value) >> shift) & 255);
        };
        g_engfuncs.pfnMessageEnd = [] {
            if (!recipient) return;
            if (bytes.size && bytes.bytes[0] == ench::ray::ImpactMessage)
            {
                ench::ray::ImpactFx hit;
                Require(!reliable && parameters == bytes.size && parameters <= 20 &&
                    ench::ray::DecodeImpact(bytes.Data(),hit), "clipped impact packet");
                impacts.emplace_back(recipient,hit);
            }
            else if (bytes.size && bytes.bytes[0] == ench::ray::Message)
            {
                ench::ray::Volley volley;
                Require(ench::ray::Decode(bytes.Data(),volley), "real death ray message");
                const auto payload = ench::ray::Encode(volley);
                Require(bytes.size == payload.size && bytes.bytes == payload.bytes, "identical packed ray bytes");
                Require(parameters <= 29 && parameters == 3 + (bytes.size - 3) / 4 +
                    (bytes.size - 3) % 4, "bounded ReAPI arguments");
                rays.push_back({recipient, volley, reliable});
                if (!volley.count) ++stops;
                else if (volley.refresh) ++updates;
                else ++starts;
            }
            else
            {
                ench::Packet packet;
                Require(ench::Decode(bytes.Data(),packet), "decoder accepts real wire payload");
                if (packet.kind == ench::Kind::Laser)
                {
                    Require(!reliable && (pulses || recipient == 2), "legacy beam recipient");
                    ++legacy;
                }
                else Require(reliable, "equipment delivered reliably");
                traffic.push_back({recipient,packet});
            }
            recipient = 0;
        };
    }
    ~MessageLog()
    {
        g_engfuncs.pfnMessageBegin = begin;
        g_engfuncs.pfnMessageEnd = end;
        g_engfuncs.pfnWriteByte = write;
        g_engfuncs.pfnWriteLong = writeLong;
        g_engfuncs.pfnInfoKeyValue = info;
    }
};

void Replay(Fixture& f, CCSOLScenarioRuntime& runtime, CBasePlayer& second)
{
    auto& first = *f.player;
    using Kind = ench::Kind;
    {
        MessageLog log;
        ench::RefreshCapability(first);
        ench::RefreshCapability(second);
        log.traffic.clear();
        ench::Carry a, b;
        a.hands[0] = {1,2,0,13};
        a.hands[1] = {14,4,1};
        a.tickets = 1;
        b.hands[0] = {20,4,2};
        b.hands[1] = {5,3,0,11};
        b.tickets = 2;
        ench::Restore(first,a);
        ench::Restore(second,b);
        bool livePeer[3]{};
        for (const auto& [to,p] : log.traffic)
        {
            if (p.kind != Kind::Peer) continue;
            const auto& expected = to==1 ? b : a;
            if (p.player==3-to && p.slots[0].id==expected.hands[0].id &&
                p.slots[1].id==expected.hands[1].id) livePeer[to] = true;
        }
        Require(livePeer[1] && livePeer[2], "both peers see each other's distinct enchants before replay");
        ench::Wave(runtime,false);
        Check(ench::Capture(first).hands[0].xp==13 && ench::Capture(second).hands[1].xp==11,
            "ordinary wave preserves both players' upgrades");
        log.traffic.clear();
        ench::Wave(runtime,true);
        unsigned reset[3]{}, self[3]{};
        for (const auto& [to,p] : log.traffic)
        {
            if (p.kind==Kind::Reset)
            {
                Check(p.enabled && !self[to], "reset precedes new round state");
                ++reset[to];
            }
            if (p.kind==Kind::Peer || p.kind==Kind::Self)
            {
                Check(reset[to]==1 && p.active==0 && !p.viewmodel && !p.weaponmodel &&
                    p.slots[0]==ench::Slot{} && p.slots[1]==ench::Slot{},
                    "no pre-replay self or peer was sent, even transiently");
                if (p.kind==Kind::Self && p.player==to) ++self[to];
            }
        }
        for (int i : {1,2})
        {
            const auto state = ench::Capture(i==1 ? first : second);
            Check(reset[i]==1 && self[i]==1 && !state.tickets, "both players get a fresh snapshot with no tickets");
            for (const auto& h : state.hands)
                Check(!h.id && !h.level && !h.xp && !h.branch && !h.awakening && !h.roll.valid,
                    "replay clears both slots and pending queues");
        }
        std::cout << "replay peers=2 packets=" << log.traffic.size() << '\n';
    }
    ench::RefreshCapability(first);
    ench::RefreshCapability(second);
}

// Use real DLL exports and the actual special death award function. No
// attacker means there is no caller-owned money or mastery reward here.
void SpecialCores(Fixture& f, CCSOLScenarioRuntime& runtime, CBasePlayer& second)
{
    auto& pool = f.session->Monsters();
    auto& first = *f.player;
    for (const auto kind : {CSOLSpecialKind::SirenHead, CSOLSpecialKind::Scp682})
    {
        const bool siren = kind == CSOLSpecialKind::SirenHead;
        const csol::scenario::MonsterType type{
            .id = siren ? -683 : -682, .appearance = siren ? "siren_head" : "scp682",
            .health = siren ? 12000 : 10000, .priority = 3, .propensity = 1};
        const auto* name = CSOLSpecialClassnames[static_cast<std::size_t>(kind)];
        auto* entity = Engine::Create(Engine::String(name));
        auto* monster = dynamic_cast<CCSOLScenarioMonster*>(CBaseEntity::Instance(entity));
        Require(monster && pool.AttachSpecial(kind,*monster,type), name);
        monster->pev->origin = Vector(320,320,36);
        monster->pev->health = 0;
        // Both real special handlers capture their transaction before
        // marking the actor dead. An already dead actor cannot start another.
        monster->pev->deadflag = DEAD_NO;
        CSOLMonsterDeathArguments args;
        args.combatDeath = true;
        CSOLMonsterDeathCall call(f.session->Map(),f.requests,*monster,args);
        Require(call.Current()==monster, "special death transaction captured before retirement");
        monster->pev->deadflag = DEAD_DEAD;
        csol::special::AwardKill(runtime,call);
        std::cout << "special=" << name << " cores=" << ActiveItems(pickup::CoreClass).size() << '\n';
        auto* item = OneItem(pickup::CoreClass);
        Check(Shown(*item,first) && Shown(*item,second), "special reward visible to both");
        Use(second);
        Check(Shown(*item,first) && !Shown(*item,second), "E consumed only second share");
        f.engine.api.pfnTouch(item,first.edict());
        const int expected = siren ? 1 : 2;
        Check(ench::Capture(first).tickets==expected && ench::Capture(second).tickets==expected &&
            (item->v.flags & FL_KILLME), "both players received exactly one allocation");
        Engine::Remove(item);
        Require(pool.Free(*monster), "special pool lease retired");
        Engine::Remove(entity);
    }
    Require(f.drops->SpawnTestCore(first), "capacity test");
    auto* item = OneItem(pickup::CoreClass);
    f.engine.api.pfnTouch(item,first.edict());
    Use(second);
    Check(Shown(*item,first) && Shown(*item,second) &&
        ench::Capture(first).tickets==2 && ench::Capture(second).tickets==2,
        "ticket cap does not consume either share");
    ench::Wave(runtime,true);
    Check(!ench::Capture(first).tickets && !ench::Capture(second).tickets && (item->v.flags & FL_KILLME),
        "actual replay clears unclaimed pickups and both ticket balances");
    Engine::Remove(item);
}

void ChapterCores(Fixture& f, CCSOLScenarioRuntime& runtime,
    std::array<csol::scenario::MonsterType,2>& types)
{
    auto& pool = f.session->Monsters();
    auto& points = f.session->Map().SpawnPoints().Points();
    Require(runtime.deathServices && runtime.deathServices->CachedMapId()==1,
        "authoritative Combat map death provider");
    for (int i=0; i<2; ++i)
    {
        // The synthetic elite shares the chapter skill range. It must not
        // produce an awakening core. The second case is Oberon's type/skill.
        auto& type = types[i];
        type = *f.monster->Type();
        type.id = i ? 30200 : 32800;
        type.priority = 2;
        type.skill = i ? 1002 : 1000;
        type.propensity = i ? 2 : 0;
        auto* mob = pool.Acquire(type,1,points);
        Require(mob && pool.Borrowed(*mob), "fresh chapter or elite lease");
        mob->pev->origin = Vector(320,320,36);
        mob->pev->deadflag = DEAD_NO;
        CSOLMonsterDeathArguments args;
        ConfigError error;
        CSOLMonsterDeathCall cleanup(f.session->Map(),f.requests,*mob,args);
        Require(runtime.deathServices->RulesDeath(cleanup,error) && error.message.empty(),
            "cleanup routed through real death rules");
        Check(ActiveItems(pickup::CoreClass).empty(), "cleanup does not create a core");
        args.combatDeath = true;
        CSOLMonsterDeathCall battle(f.session->Map(),f.requests,*mob,args);
        Require(battle.Current()==mob, "boss death transaction captured before retirement");
        mob->pev->deadflag = DEAD_DEAD;
        Require(runtime.deathServices->RulesDeath(battle,error) && error.message.empty(),
            "combat routed through real death rules");
        Require(ActiveItems(pickup::CoreClass).size()==std::size_t(i),
            "only the chapter boss produces a single core");
        if (i)
        {
            auto* item = OneItem(pickup::CoreClass);
            Check(Shown(*item,*f.player), "chapter core visible to a living player");
            f.drops->ClearEnchantItems();
            Require((item->v.flags & FL_KILLME)!=0, "chapter pickup cleared");
            Engine::Remove(item);
        }
        Require(pool.Free(*mob), "chapter lease returned");
    }
}

// Verify the real SDK shot scope against health seeded by map difficulty.
// A simulated earlier hit is just a fixture input; only WallDamage is sampled.
void SiegeAndDirect(Fixture& f, CBasePlayer& second, CAK47& gun)
{
    auto& player = *f.player;
    const auto old = ench::Capture(player);
    auto config = old;
    config.hands[0] = {4,4,2};
    ench::Restore(player,config);
    auto* ed = Engine::Create(Engine::String("zbsbreak"));
    auto* wall = dynamic_cast<CCSOLScenarioBreakable*>(CBaseEntity::Instance(ed));
    Require(wall!=nullptr,"scenario breakable factory");
    ed->v.model = Engine::String("*1");
    ed->v.health = 1000;
    ed->v.max_health = 1111;
    KeyValueData kv{const_cast<char*>("zbsbreak"),const_cast<char*>("hmdmgratio"),
        const_cast<char*>("1"),FALSE};
    wall->KeyValue(&kv);
    Require(kv.fHandled && f.engine.api.pfnSpawn(ed)==0 && wall->ValidConfiguration(),"player-only brush");
    CCSOLScenarioWalls walls;
    walls.BindEntityAccess(f.session->Map().EntityAccess());
    ConfigError error;
    Require(walls.Collect(error) && walls.Count()==1,"collect the red wall");
    const float originalMax = ed->v.max_health;
    Require(wall->EnchantHealth()==1000 && wall->m_flHealth==1000,"initial map health");
    for (int round : {1,2,3})
    {
        if (round>1) wall->Restart();
        Require(wall->EnchantHealth()==1000 && ed->v.health==1000,"clear the previous siege basis");
        const float scale = round==2 ? 5.f : 2.f;
        const float total = 1000*scale;
        Require(walls.ApplyRoundDifficulty(scale,round,error) && ed->v.health==total,"apply round scale");
        ed->v.health -= 125;
        Require(walls.ApplyRoundDifficulty(scale,round,error) && ed->v.health==total-125 &&
            ed->v.max_health==originalMax && wall->m_flHealth==1000 && wall->EnchantHealth()==total,
            "a repeat never heals the wall or mutates the stored health");
        for (float raw : {1.f,31.f,850.f})
        {
            Check(ench::fx::WallDamage(*wall,player.pev,raw)==raw,"no ambient enchant damage");
            CSOLAmmoEnchantShot shot(&player,player.pev->origin,&gun);
            Require(shot.Capture().slot.id==4 && shot.Capture().slot.branch==2,"live siege B");
            const float actual = ench::fx::WallDamage(*wall,player.pev,raw);
            Check(std::fabs(actual-raw-total*.045f)<.001f,"same 4.5% bonus for each raw input");
            Check(ench::fx::WallDamage(*wall,second.pev,raw)==raw &&
                ench::fx::WallDamage(*wall,player.pev,0)==0,"owner and positive hit required");
        }
    }
    walls.Reset();
    Engine::Remove(ed);

    config.hands[0] = {1,4,1};
    ench::Restore(player,config);
    auto& m = *f.monster;
    Require(f.session->Monsters().Borrowed(m),"leased ordinary monster");
    const auto saved = std::tuple{m.pev->health,m.pev->max_health,m.pev->takedamage,m.pev->deadflag};
    m.pev->takedamage = DAMAGE_YES;
    m.pev->deadflag = DEAD_NO;
    m.pev->max_health = 2020;
    for (float hp : {2020.f,100.f})
    {
        m.pev->health = hp;
        for (float raw : {1.f,31.f,850.f})
        {
            CSOLAmmoEnchantShot shot(&player,player.pev->origin,&gun);
            Require(shot.Capture().slot.id==1 && shot.Capture().slot.powerMult==1,"AK arc MAX A");
            TraceResult trace{};
            trace.flFraction = .5f;
            trace.vecEndPos = m.pev->origin;
            trace.pHit = m.edict();
            shot.Trace(&m,raw,Vector(1,0,0),&trace);
            float amount = raw;
            ench::fx::Hit hit(m,player.pev,amount);
            Check(std::fabs(amount-raw-303.f)<.001f,"arc damage independent of raw and remaining HP");
        }
    }
    std::tie(m.pev->health,m.pev->max_health,m.pev->takedamage,m.pev->deadflag) = saved;
    ench::Restore(player,old);
    std::cout<<"siege rounds=3 wall-shots=9 arc-shots=6\n";
}

// Real ReGameDLL spread loops and the server Frame/Snapshot path. Only the
// simulated clients' capabilities and engine callbacks are controlled.
void RayTraffic(Fixture& fixture, CBasePlayer& second, CBasePlayerWeapon& gun)
{
    using namespace ench;
    auto& first = *fixture.player;
    auto runtime = CSOL_ScenarioRuntimeForAccess(fixture.session->Map().EntityAccess().get());
    Require(runtime && runtime->session == fixture.session, "ray session");
    const auto old = Capture(first);
    const auto priorButtons = first.pev->button;
    const auto priorRandom = g_engfuncs.pfnRandomFloat;
    const auto priorTexture = g_engfuncs.pfnTraceTexture;
    g_engfuncs.pfnTraceTexture = [](edict_t*, const float*, const float*) -> const char* { return nullptr; };
    const auto oldRight = gpGlobals->v_right;
    const auto oldUp = gpGlobals->v_up;
    const auto priorClip = gun.m_iClip;
    auto loadout = old;
    loadout.hands[0] = {DeathRayId, 1, 0};
    Restore(first, loadout);
    MessageLog log;
    log.mode = 3;
    RefreshCapability(first); // dual catalogue
    log.mode = 1;
    RefreshCapability(second); // R16d
    static int draw;
    g_engfuncs.pfnRandomFloat = [](float low, float high) {
        if (low == -.5f && high == .5f) return float((draw++ % 12) - 5) * .025f;
        return low;
    };
    gpGlobals->v_right = Vector(0,1,0);
    gpGlobals->v_up = Vector(0,0,1);
    const auto frame = [&] { ench::Frame(*runtime); };
    const auto fire = [&](unsigned pellets, bool bullets = false) {
        Vector origin = first.pev->origin + Vector(0,0,28);
        Vector direction(-1,0,0), spread(.10f,0,0);
        if (bullets)
            first.FireBullets(pellets, origin, direction, spread, 1024, BULLET_PLAYER_BUCKSHOT, 0, 20, first.pev);
        else
            first.FireBuckshots(pellets, origin, direction, spread, 1024, 0, 20, first.pev);
    };
    auto& rays = log.rays;
    auto check = [&](int to, unsigned count, bool update = false) {
        Require(!rays.empty(), "expected negotiated ray message");
        auto& packet = rays.front();
        Check(packet.to == to && packet.volley.actor == 1 && packet.volley.count == count &&
            packet.volley.refresh == update && packet.reliable == !update, "ray recipient, kind and reliability");
        if (count > 1)
            Check(packet.volley.pellets[0].horizontal != packet.volley.pellets[1].horizontal,
                "spread survives native fire and encoding");
        rays.erase(rays.begin());
    };
    first.pev->button = IN_ATTACK;
    frame();
    Check(rays.empty(), "no ray from attack button alone");
    bool dualReset = false, dualSlot = false, legacyHidden = false;
    for (const auto& [to, packet] : log.traffic)
    {
        if (packet.kind == Kind::Reset && to == 1 && packet.dual) dualReset = true;
        if (packet.kind == Kind::Self && to == 1 && packet.slots[0].id == DeathRayId) dualSlot = true;
        if (packet.kind == Kind::Peer && to == 2 && packet.player == 1 && !packet.slots[0].id) legacyHidden = true;
    }
    Check(dualReset && dualSlot && legacyHidden, "dual handshake and R16d slot filtering");
    fire(1);
    check(1,1);
    Check(rays.empty() && log.legacy == 1, "old client sees legacy only");
    for (int i = 0; i < 8; ++i) { frame(); fire(1); }
    Check(rays.empty() && log.legacy == 9, "held ray has no repeated starts");
    for (unsigned count : {6u, 8u, 9u, 16u})
    {
        fire(count, count == 9);
        check(1,count,true);
        Check(rays.empty(), "one message per volley");
    }
    log.mode = 2;
    RefreshCapability(second);
    check(2,16);
    Check(rays.empty(), "capability upgrade replays current spread exactly once");
    bool mapped = false;
    for (const auto& [to, packet] : log.traffic)
        if (to == 2 && packet.kind == Kind::Peer && packet.player == 1 && packet.slots[0].id == LaserId)
            mapped = true;
    Check(mapped, "R17 holds a type 8 ray on 25");
    const auto legacy = log.legacy;
    auto paired = [&](unsigned count) { check(1,count); check(2,count); Check(rays.empty(), "paired ray transition"); };
    first.pev->button = 0;
    frame();
    paired(0);
    // Hold the same registered gun to isolate real ballistic entry points
    // from each weapon's selection, animations and private owner state.
    const auto shot = [&](unsigned count, auto emit) {
        first.pev->button = IN_ATTACK;
        emit();
        paired(count);
        first.pev->button = 0;
        frame();
        paired(0);
    };
    const Vector eye = first.pev->origin + Vector(0,0,28), aim(-1,0,0);
    shot(1, [&] {
        auto source = eye;
        auto forward = aim;
        first.FireBullets3(source,forward,0,8192,3,BULLET_PLAYER_762MM,50,.98f,first.pev,false,12);
    });
    shot(1, [&] { CSOL_Fire45ACPAZ(first,eye,aim,0,4096,3,50,.98f,12); });
    shot(1, [&] { CSOL_Fire556AZ(first,eye,aim,0,8192,8,50,.98f,12); });
    shot(1, [&] { CSOL_FireRailBeam(first,eye,aim,0,8192,3,50,.98f,12); });
    shot(1, [&] { CSOL_FireBullet25(first,eye,aim,0,50,.98f,12); });
    shot(1, [&] { CSOL_FireBullet32(first,eye,aim,0,8192,3,50,.98f,12); });
    shot(1, [&] { CSOL_FireSoulBullet(first,eye,aim,50); });
    for (const auto& arm : csol::scenario_arms::Weapons)
        shot(1, [&] { CSOL_FireScenarioBullet(first,eye,aim,0,50,12,arm); });
    using Bullet = csol::balrog::Bullet;
    for (const auto bullet : {Bullet::Pistol, Bullet::Smg, Bullet::Rifle, Bullet::MachineGun})
        shot(1, [&] { CSOL_FireBalrogBullet(first,eye,aim,0,8192,3,50,.98f,12,bullet); });
    for (unsigned shells : {1u,2u})
    {
        shot(8*shells, [&] {
            using namespace guest::cof;
            PistolBallistics round{eye,aim,Vector(.1f,.01f,0),gpGlobals->v_right,gpGlobals->v_up,
                12,20,false,PistolPlayerHits::OriginalCooperativeSkipPlayers,PistolSource::NormalMuzzle};
            const CSOLAmmoEnchantShot volley(&first,eye,&gun,int(shells));
            const BallisticsCall call{[](void* p) noexcept {
                auto* gun = static_cast<CBasePlayerWeapon*>(p);
                return gun->m_pPlayer && gun->m_pPlayer->m_pActiveItem == gun;
            }, &gun, &volley};
            for (unsigned n = 0; n < shells; ++n)
            {
                const auto result = FireShotgunBallistics(first,round,{100,1},call);
                Require(result.status == BallisticsStatus::Fired, "real CoF shell fired");
                round.seed += 8;
            }
        });
    }
    for (int reason = 0; reason < 8; ++reason)
    {
        first.pev->button = reason == 0 ? IN_ATTACK2 : IN_ATTACK;
        fire(1);
        paired(1);
        frame();
        Check(rays.empty(), "held trigger spans multiple frames");
        switch (reason)
        {
        case 0: first.pev->button = IN_ATTACK; break;
        case 1: gun.m_iClip = 0; break;
        case 2: gun.m_fInReload = 1; break;
        case 3: gun.m_fInSpecialReload = 1; break;
        case 4: first.m_pActiveItem = nullptr; break;
        case 5: ench::Death(first); break;
        case 6: ench::Wave(*runtime, false); break;
        case 7:
            // Successful 870-style shell insertion begins with a nonempty gun.
            // The owner can still be holding fire. Neither SDK flag is set.
            gun.m_iClip = 2;
            Require(!gun.m_fInReload && !gun.m_fInSpecialReload && first.pev->button == IN_ATTACK,
                "nonempty custom reload preconditions");
            CSOL_EnchantReloadStart(gun);
            Check(rays.size() == 2, "reload event stops before the next regular frame");
            CSOL_EnchantReloadStart(gun);
            break;
        }
        frame();
        paired(0);
        first.m_pActiveItem = &gun;
        gun.m_iClip = priorClip;
        gun.m_fInReload = gun.m_fInSpecialReload = 0;
        frame();
        Check(rays.empty(), "release, empty, reload, holster, death and wave require a fresh shot");
    }
    Check(log.legacy == legacy, "legacy beam suppressed for both upgraded clients");
    const auto oldTime = gpGlobals->time;
    gpGlobals->time += 2;
    frame();
    ray::ImpactFx hit{1, false, {20, -10, 40}, {896, 80, 0, 123, 16, 36}};
    fx::Host::DeathRayImpact(hit);
    Require(log.impacts.size() == 1 && log.impacts[0].first == 1 &&
        log.impacts[0].second == hit, "only dual client sees clipped fan");
    log.mode = 3;
    RefreshCapability(second);
    hit.blast = true;
    hit.lengths = {};
    fx::Host::DeathRayImpact(hit);
    Require(log.impacts.size() == 3 && log.impacts[1].first == 1 && log.impacts[2].first == 2 &&
        log.impacts[1].second == hit && log.impacts[2].second == hit, "dual pair sees one blast each");
    loadout.hands[0] = {DeathRayId, 4, 2};
    loadout.hands[1] = {LaserId, 4, 1};
    Restore(first, loadout);
    first.pev->button = IN_ATTACK;
    frame();
    fire(1);
    paired(1);
    std::swap(loadout.hands[0], loadout.hands[1]);
    Restore(first, loadout);
    paired(0);
    log.pulses = true;
    log.traffic.clear();
    fire(16);
    Check(log.legacy == legacy + 2 && rays.empty() && log.traffic.size() >= 2,
        "shotgun pulse is one type 7 per viewer, no held beam");
    first.pev->button = 0;
    frame();
    Check(rays.empty(), "pulse has no held-beam stop");
    gpGlobals->time = oldTime;
    std::printf("dual slot replay, fan and blast: %zu impacts, %d pulses\n",
        log.impacts.size(), log.legacy - legacy);
    std::printf("death-ray SDK legacy=%d starts=%d stops=%d updates=%d\n",
        log.legacy, log.starts, log.stops, log.updates);
    first.pev->button = priorButtons;
    Restore(first, old);
    gpGlobals->v_right = oldRight;
    gpGlobals->v_up = oldUp;
    g_engfuncs.pfnTraceTexture = priorTexture;
    g_engfuncs.pfnRandomFloat = priorRandom;
}

// Controlled lethal hit on real AK-47 and real pool leases. The fixture
// directly submits a Hit::Commit, without simulating ballistics or AI.
void Midas(Fixture& f, CBasePlayer& second)
{
    auto& e = f.engine;
    auto& first = *f.player;
    auto& drops = *f.drops;
    auto& pool = f.session->Monsters();
    auto& points = f.session->Map().SpawnPoints().Points();
    auto* gunEd = CREATE_NAMED_ENTITY(Engine::String("weapon_ak47"));
    auto* gun = dynamic_cast<CAK47*>(CBaseEntity::Instance(gunEd));
    ItemInfo info{};
    Require(gun && gun->GetItemInfo(&info) && CSOL_RegisterItemInfo(info),
        "primary AK registered from its own weapon export");
    gun->m_iClip = info.iMaxClip;
    gun->m_pPlayer = &first;
    gun->pev->owner = first.edict();
    first.m_pActiveItem = gun;
    first.m_rgpPlayerItems[PRIMARY_WEAPON_SLOT] = gun;
    SiegeAndDirect(f,second,*gun);
    RayTraffic(f,second,*gun);
    e.Set("csol_custom_loot_coins_max_1","1000");
    e.Set("csol_custom_loot_coins_min_1","1000");
    const auto prior = ench::Capture(first);
    auto gold = prior;
    gold.hands[0] = {12,4,2};
    ench::Restore(first,gold);
    const auto* type = f.monster->Type();
    const auto one = drops.CoinBalance(first);
    const auto two = drops.CoinBalance(second);
    Require(type && one && two, "current monster type and both wallets");
    const auto money = first.m_iAccount;
    for (int i = 1; i <= 45; ++i)
    {
        auto* mob = i==1 ? f.monster : pool.Acquire(*type,1,points);
        Require(mob && pool.Borrowed(*mob), "freshly leased victim");
        mob->pev->deadflag = DEAD_NO;
        mob->pev->health = mob->pev->max_health = 100;
        mob->pev->takedamage = DAMAGE_YES;
        mob->pev->origin = Vector(580,320,36);
        {
            CSOLAmmoEnchantShot shot(&first,first.pev->origin,gun);
            Require(shot.Capture().slot.id==12 && shot.Capture().slot.branch==2, "Midas B on the live AK slot");
            TraceResult trace{};
            trace.flFraction = .5f;
            trace.vecEndPos = mob->pev->origin;
            trace.pHit = mob->edict();
            shot.Trace(mob,110,Vector(1,0,0),&trace);
            float damage = 110;
            ench::fx::Hit hit(*mob,first.pev,damage);
            hit.Commit(hit.FinalDamage(damage),true);
        }
        const auto reward = ench::fx::Loot(*mob,&first);
        Check(reward.chance==1.35f && reward.coins==1.15f &&
            ench::fx::Loot(*mob,&second).coins==1, "deferred drop has one attributed Midas bonus");
        CSOLMonsterDeathArguments args;
        args.combatDeath = true;
        args.attacker = &first;
        CSOLMonsterDeathCall call(f.session->Map(),f.requests,*mob,args);
        Require(call.Current()==mob, "Midas victim has a valid death transaction");
        if (i==1)
        {
            ConfigError error;
            Require(drops.MonsterKilled(call,2,2,error) && error.message.empty(), "real table-driven Midas boxes");
            Require(ActiveItems("zbsitem").size()==3, "count from controlled drop row");
        }
        if (i==2)
        {
            Require(drops.DropSpecialCoins(call) && ActiveItems("zbsitem").size()==4,
                "special box emitter creates one additional box");
        }
        ench::fx::Killed(*mob,&first);
        ench::fx::Killed(*mob,&first);
        Check(ActiveItems(pickup::BountyClass).size()==(i==45 ? 1u : 0u), "only the 45th unique kill pays");
        ench::fx::Retire(*mob);
        Check(ench::fx::Loot(*mob,&first).coins==1, "retired lease forgets its award");
        Require(pool.Free(*mob), "return real lease to pool");
    }
    first.m_pActiveItem = nullptr;
    first.m_rgpPlayerItems[PRIMARY_WEAPON_SLOT] = nullptr;
    gun->m_pPlayer = nullptr;
    gun->pev->owner = nullptr;
    ench::Restore(first,prior);
    for (auto* box : ActiveItems("zbsitem"))
    {
        e.api.pfnTouch(box,second.edict());
        e.api.pfnTouch(box,first.edict());
        e.api.pfnTouch(box,first.edict());
        Check((box->v.flags & FL_KILLME) != 0, "personal box paid once after unequipping");
        Engine::Remove(box);
    }
    Check(drops.CoinBalance(first)==*one+4*1150 && drops.CoinBalance(second)==two,
        "table and special box amount is frozen at death, before the weapon change");
    auto* bag = OneItem(pickup::BountyClass);
    e.api.pfnTouch(bag,first.edict());
    Use(second);
    Check(drops.CoinBalance(first)==*one+4*1150+12 && drops.CoinBalance(second)==*two+12 &&
        first.m_iAccount==money && (bag->v.flags & FL_KILLME), "the generated bag pays 12 each in loot currency only");
    Engine::Remove(bag);
    Engine::Remove(gunEd);
    Check(!drops.RegisteredCount() && !drops.PendingRewardCount() && drops.Rewards().empty(),
        "all Midas receipts and entities retired");
}

void Run(Engine& e)
{
    // Prepare the production death service after Session::Precache and
    // before Session::Activate, when the first authored marker is allocated.
    std::array<csol::scenario::MonsterType,2> chapterTypes;
    bool prepared{};
    e.onAllocate = [&] {
        if (prepared || !g_pGameRules || !FClassnameIs(&Engine::At(e.nextEntity-1)->v,"playerspawn")) return;
        CSOLScenarioSdkScope scope;
        auto owner = CSOL_ScenarioRuntimeForAccess(scope.EntityAccess().get());
        Require(scope.Current() && owner && owner->session &&
            owner->session->State()==CSOLScenarioSessionState::Precached, "scenario precache boundary");
        owner->deathServices = std::make_shared<CCSOLScenarioDeathServices>(owner);
        csol::scenario::ResourceError error;
        Require(owner->deathServices->Precache({Engine::Load,Engine::Free},error), "death provider precache");
        prepared = true;
    };
    Fixture f(e);
    e.onAllocate = {};
    Require(prepared, "real death service was prepared");
    auto runtime = CSOL_ScenarioRuntimeForAccess(f.session->Map().EntityAccess().get());
    Require(runtime && runtime->session==f.session, "active scenario owner");
    runtime->players = f.players;
    runtime->drops = f.drops;
    runtime->playerClips = std::make_shared<CCSOLScenarioPlayerClips>(f.session->Map().EntityAccess());
    Require(runtime->playerClips->Collect(f.session->Messages()), "actual clip service collects map brushes");
    PreparePlayer(*f.player,320);
    auto* second = f.CreatePlayer(2);
    PreparePlayer(*second,372);
    InstallWorld(e);
    e.Set("csol_custom_loot_coins","1");
    Require(!loot::Persistent(), "isolated map wallet");
    g_engfuncs.pfnGetGameDir = [](char* out) {
        const auto directory = paths::absolute("cstrike").string();
        Require(directory.size() < 256, "controlled settings root must fit the SDK buffer");
        std::strcpy(out, directory.c_str());
    };
    ench::LinkMessage();
    ench::Precache();
    ench::Activate(*runtime);
    ench::Join(*f.player);
    ench::Join(*second);
    Require(ench::Enabled() && ench::CoreLimit()==6 && ench::CoreSeconds()==45, "fresh enabled defaults");
    CoreClaims(f,*second);
    Reconnect(f,*second);
    Bounty(f,*second);
    Lifetime(f);
    Replay(f,*runtime,*second);
    SpecialCores(f,*runtime,*second);
    ChapterCores(f,*runtime,chapterTypes);
    Midas(f,*second);
    ench::Close(*runtime);
}
}

int main(int argc, char** argv)
{
    std::unique_ptr<Engine> engine;
    try
    {
        Require(argc==2 && paths::current_path().filename()=="isolated-pickup-sdk" &&
            paths::is_directory("cstrike") && !paths::equivalent("cstrike",argv[1]),
            "run only with an isolated cstrike tree and a separate read-only resource directory");
        engine = std::make_unique<Engine>();
        ServiceResources resources(argv[1]);
        Run(*engine);
    }
    catch (const std::exception& error)
    {
        ++failures;
        std::cerr << "FAIL " << error.what() << '\n';
    }
    if (engine && failures)
        for (const auto& line : engine->events)
            if (line.starts_with("alert:")) std::cerr << line.substr(0,240) << '\n';
    ench::Shutdown();
    loot::Shutdown();
    engine.reset();
    std::cout << "cooperative-pickups checks=" << checks << " failures=" << failures << '\n';
    return failures ? 1 : 0;
}
