// SPDX-License-Identifier: GPL-3.0-or-later
// Isolated SDK. Keep actual GameRules, command, death, reward, database and
// message consumers. Only engine callbacks and identity attestations are fixtures.
#define main PurchaseTestMain
#include "../csol-rebuy/sdk.cpp"
#undef main
#include "../../native/csol/server/scenario/core/scenario_item_bridge.h"
#include "../../native/csol/server/scenario/core/game_rules_gate.h"
#include "../../native/csol/server/custom/loot_coin_storage.h"
#include "../../native/csol/server/persistence/steam_identity.h"
#include "../../native/include/goldcraft/steam_approval_api.hpp"
#include <chrono>
#include <thread>

namespace items_test
{
namespace approval = goldcraft::steamapproval;
namespace loot = csol::scenario::loot;
namespace items = csol::scenario::consumables;
using rebuy_test::Engine;
using rebuy_test::Fixture;
using sdk_test::Require;
using sdk_test::Check;

std::uint64_t first{};
bool authorized = true;
int Approved(std::uint32_t slot, std::int32_t user, approval::Identity* out, std::uint32_t size)
{
    if (!authorized || !out || size != sizeof(*out) || slot < 1 || slot > 2 || user != 70 + int(slot)) return 0;
    *out = {sizeof(*out), slot, user, 0, first + slot - 1, slot + 100};
    return 1;
}
int Current(const approval::Identity* value, std::uint32_t size)
{
    approval::Identity now{};
    return value && Approved(value->slot, value->userid, &now, size) && now == *value;
}
void* Api(const char* name)
{
    static approval::Api table{approval::ApiVersion, sizeof(approval::Api), Approved, Current};
    return !std::strcmp(name, approval::ApiName) ? &table : nullptr;
}
template<class Predicate> void Poll(Predicate predicate, const char* message)
{
    const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(35);
    do
    {
        loot::Poll();
        if (predicate()) return;
        std::this_thread::sleep_for(std::chrono::milliseconds(8));
    } while (std::chrono::steady_clock::now() < end);
    Require(false, message);
}
auto beginMessage = g_engfuncs.pfnMessageBegin;
auto endMessage = g_engfuncs.pfnMessageEnd;
auto writeByte = g_engfuncs.pfnWriteByte;
auto writeShort = g_engfuncs.pfnWriteShort;
auto writeLong = g_engfuncs.pfnWriteLong;
int mp{}, icons{}, target{}, messageId{}, mask{};
std::vector<int> packet, countdown;
int destination{};
std::vector<int> recoveryEvents;
std::array<int,4> counts{-1,-1,-1,-1};
std::array<float,4> cooldowns{};
unsigned announcements{};
void Observe(Fixture& f)
{
    mp = f.engine.messages.at("MPToCL");
    icons = f.engine.messages.at("HudIcon");
    beginMessage = g_engfuncs.pfnMessageBegin;
    endMessage = g_engfuncs.pfnMessageEnd;
    writeByte = g_engfuncs.pfnWriteByte;
    writeShort = g_engfuncs.pfnWriteShort;
    writeLong = g_engfuncs.pfnWriteLong;
    g_engfuncs.pfnMessageBegin = [](int dest, int id, const float* pos, edict_t* to)
    {
        beginMessage(dest, id, pos, to);
        destination = dest;
        packet.clear(); target = to ? Engine::Index(to) : 0; messageId = id;
    };
    g_engfuncs.pfnWriteByte = [](int v) { packet.push_back(v); writeByte(v); };
    g_engfuncs.pfnWriteShort = [](int v) { packet.push_back(v); writeShort(v); };
    g_engfuncs.pfnWriteLong = [](int v) { packet.push_back(v); writeLong(v); };
    g_engfuncs.pfnMessageEnd = []
    {
        if (messageId == icons && target == 1 && packet.size() == 1) mask = packet.front();
        if (messageId == mp && packet.size() == 2 && packet[0] == 15 && packet[1] == 1)
        {
            Check(destination == MSG_ONE && target == 1, "recovery sound reaches only the user");
            recoveryEvents.push_back(15);
        }
        if (messageId == mp && packet.size() == 3 && packet[0] == 27 && packet[1] == 4)
        {
            Check(destination == MSG_ONE && target == 1, "recovery effect reaches only the user");
            recoveryEvents.push_back(packet[2]);
        }
        if (messageId == mp && packet.size() >= 2 && packet[0] == 27)
        {
            if (target == 1 && packet[1] == 4 && packet.size() == 5)
            {
                const auto index = unsigned(packet[2]);
                counts.at(index) = packet[4];
                const float duration = std::bit_cast<float>(packet[3]);
                if (duration > 0) cooldowns.at(index) = duration;
            }
            if (!target && packet[1] == 15 && packet.size() == 3) countdown.push_back(packet[2]);
            if (!target && packet[1] == 16 && packet.size() == 4)
            {
                ++announcements;
                Check(packet[2] == 1 && packet[3] == 1, "one-based owner and stage in team announcement");
            }
        }
        endMessage();
    };
}
void Frame(Fixture& f, float when)
{
    f.engine.globals.time = when;
    Require(CSOL_ScenarioThink(*CSGameRules()), "current scenario accepts frame");
    Require(!CSOL_RulesRejected(), CSOL_RulesRejectionReason());
}
void Input(Fixture& f, const char* item)
{
    f.args = {"useitem",item};
    Require(CSOL_ScenarioCharacterSkillCommand(*f.player, "useitem"), "server consumes original useitem");
}
void WaitItems()
{
    Poll([] { return loot::Items()->Pending() == 0; }, "inventory queue settles");
}
// A worker busy with another read can decline a snapshot. Only game
// frames schedule the next inventory refresh. Do not freeze the game
// clock while waiting on a partial initial load or bypass the host.
void WaitInventory(Fixture& f, unsigned slot)
{
    for (unsigned frame = 0; frame <= 6; ++frame)
    {
        WaitItems();
        if (loot::ItemsOnline() && loot::Items()->Loaded(slot)) return;
        if (frame != 6) Frame(f, f.engine.globals.time + 2.05f);
    }
    Require(false, "all four snapshots arrive during active play");
}
void Death(CBasePlayer& p)
{
    p.pev->health = 0; p.pev->deadflag = DEAD_DEAD;
    p.pev->iuser1 = OBS_CHASE_FREE; p.m_fDeadTime = gpGlobals->time;
    Require(CSOL_ScenarioPlayerDeathClock(p), "real native death clock");
}
void Press(CBasePlayer& p)
{
    p.pev->button |= IN_RELOAD;
    CSOL_ScenarioPlayerRespawnThink(p);
    p.pev->button &= ~IN_RELOAD;
}
CBasePlayer* PreparePlayer(Fixture& f, int slot)
{
    auto* player = f.player;
    if (slot != 1)
    {
        auto* ed = f.engine.Reserve(slot,"player");
        player = GetClassPtr<CCSPlayer>(reinterpret_cast<CBasePlayer*>(&ed->v));
        player->m_iTeam = CT; player->m_iNumSpawns = 1; player->m_bJustConnected = false;
        player->m_iJoiningState = JOINED; player->has_disconnected = false;
        CSOLScenarioPlayerProfile profile;
        profile.equipment.classModsComplete = true;
        Require(f.runtime->players->SetProfile(*player, std::move(profile)), "peer profile");
    }
    auto* ed = player->edict();
    ed->v.flags = FL_CLIENT | FL_ONGROUND;
    ed->v.health = ed->v.max_health = 100;
    ed->v.deadflag = DEAD_NO; ed->v.takedamage = DAMAGE_YES;
    ed->v.netname = Engine::String(slot == 1 ? "ItemUser" : "ItemPeer");
    ed->v.origin = Vector(256 * slot, 256, 72);
    ed->v.view_ofs = Vector(0,0,17);
    ed->v.mins = Vector(-16,-16,-36); ed->v.maxs = Vector(16,16,36);
    AddEntityHashValue(&ed->v, "player", CLASSNAME);
    f.args = {"csol_character_select","1"};
    Require(CSOL_CharacterCommand(ed, f.args.front().c_str()), "character selected");
    return player;
}
void Start(Fixture& f, bool depleted)
{
    g_engfuncs.pfnGetPlayerUserId = [](edict_t* ed) { return 70 + Engine::Index(ed); };
    g_engfuncs.pfnSetPhysicsKeyValue = [](const edict_t*,const char*,const char*) {};
    g_engfuncs.pfnGetPhysicsKeyValue = [](const edict_t*,const char*) -> const char* { return ""; };
    g_engfuncs.pfnSetView = [](const edict_t*, const edict_t*) {};
    g_engfuncs.pfnPointContents = [](const float*) { return CONTENTS_EMPTY; };
    g_engfuncs.pfnPlaybackEvent = [](int, const edict_t*, unsigned short, float, float*,float*,float,float,int,int,int,int) {};
    g_engfuncs.pfnFindEntityInSphere = [](edict_t* start,const float* origin,float radius)
    {
        for (int i = start ? Engine::Index(start)+1 : 1; i < Engine::self->nextEntity; ++i)
        {
            auto* ed = Engine::At(i);
            if (!ed->free && (ed->v.origin - Vector(origin)).LengthSquared() <= radius*radius) return ed;
        }
        return Engine::At(0);
    };
    g_engfuncs.pfnTraceHull = [](const float*,const float* end,int,int,edict_t*,TraceResult* hit)
    { *hit = {}; hit->flFraction = 1; hit->vecEndPos = Vector(end); };
    CSOL_PrecacheCharacters();
    Require(loot::Persistent() && loot::Items(), "isolated PostgreSQL owner installed");
    Observe(f);
    auto& p = *PreparePlayer(f, 1);
    p.m_iMenu = Menu_ChooseAppearance;
    Require(CSOL_ScenarioRestartRound(*CSGameRules()) && !CSOL_RulesRejected(), "challenge restart");
    p.m_iMenu = Menu_OFF;
    Require(f.runtime->players->Prepare(p), "actual equipment and recovery runtime prepared");
    Frame(f,1001);
    Poll([] { return loot::ItemsOnline(); }, "PostgreSQL worker ready");
    Frame(f,1003.1f);
    CBasePlayer* bound{};
    items::HostSnapshot snapshot{};
    std::cout << "started=" << CSGameRules()->IsGameStarted() << " round="
              << f.runtime->session->Map().RoundGeneration() << " joined=" << int(p.m_iJoiningState)
              << " team=" << int(p.m_iTeam) << " flags=" << p.pev->flags
              << " owner=" << bool(loot::BoundOwner(1,bound))
              << " snapshot=" << items::LiveGateway().Read(1,snapshot)
              << " pending=" << loot::Items()->Pending() << '\n';
    Require(bound==&p && snapshot.entity==&p, "actual player bound to both views");
    WaitInventory(f,1);
    Require(mask == (depleted?14:15) && counts == std::array{depleted?0:10,10,10,10},
            "four authoritative counters and positive-quantity mask");
    std::cout << "loaded mask=" << mask << " subtype=" << f.runtime->session->Map().Tables()->scenarioType << '\n';
    p.pev->health = 10; p.pev->max_health = 200;
    Input(f,"zbs3");
    Check(!loot::Items()->Pending() && p.pev->health==10, "early preparation blocks use");
    Check(recoveryEvents.empty(), "inventory load and rejected use have no feedback");
    Frame(f,1021);
    Require(!CSGameRules()->IsFreezePeriod() && CSGameRules()->IsGameStarted(), "real scenario thaw");
}
void Heal(Fixture& f)
{
    auto& p = *f.player;
    const int money = p.m_iAccount;
    Press(p);
    Check(!loot::Items()->Pending(), "living reload never spends a revival");
    p.pev->health = 10; p.pev->max_health = 200; p.pev->takedamage = DAMAGE_YES;
    Input(f,"zbs3"); Input(f,"zbs3");
    Require(loot::Items()->Pending()==1, "exactly one pending debit when input repeats");
    WaitItems();
    std::cout << "after5 hp=" << p.pev->health << " count=" << counts[0] << " cooldown=" << cooldowns[0] << '\n';
    Check(p.pev->health==70 && counts[0]==9 && cooldowns[0]==60, "partial recovery and HUD");
    Check(recoveryEvents==std::vector<int>({15,0}), "one sound and partial effect after repeated input");
    Check(loot::Items()->Replay(1) && recoveryEvents==std::vector<int>({15,0}),
        "replaying an active cooldown does not repeat feedback");
    Frame(f,1024);
    Input(f,"zbs3");
    Check(!loot::Items()->Pending(), "independent partial cooldown");
    Input(f,"zbs10"); WaitItems();
    Check(p.pev->health==200 && counts[1]==9 && cooldowns[1]==60, "full recovery and HUD");
    Check(recoveryEvents==std::vector<int>({15,0,15,1}), "cooldown rejection stays silent before full use");
    Frame(f,1088);
    Input(f,"zbs10"); Input(f,"zbs3");
    Check(p.pev->health==200 && !loot::Items()->Pending() && p.m_iAccount==money, "full HP spends nothing");
    p.pev->health = 198;
    Input(f,"zbs3"); WaitItems();
    Check(p.pev->health==200 && counts[0]==8, "clamped final HP");
    Check(recoveryEvents==std::vector<int>({15,0,15,1,15,0}),
        "full health rejects both uses and a clamped positive recovery plays once");
}
void SpendLast(Fixture& f, bool depleted)
{
    auto& p = *f.player;
    const auto tryOne = [&](int index)
    {
        Frame(f,1024+index*61.f);
        p.pev->health=10; p.pev->max_health=200; p.pev->takedamage=DAMAGE_YES;
        Input(f,"zbs3");
    };
    if (!depleted)
    {
        for (int i=0;i<10;++i)
        {
            tryOne(i);
            WaitItems();
            Require(counts[0]==9-i && p.pev->health==70 && mask==(i==9?14:15),
                    "each paid use changes exactly one count; only the last hides its row");
        }
    }
    tryOne(depleted?0:10);
    Check(!loot::Items()->Pending() && p.pev->health==10 && mask==14 && counts[0]==0,
          "empty account cannot consume or regain a starter grant");
}
void Cancel(Fixture& f, bool revoke)
{
    auto& p=*f.player;
    p.pev->health=10; p.pev->max_health=200; p.pev->takedamage=DAMAGE_YES;
    Input(f,"zbs10");
    Require(loot::Items()->Pending()==1,"one pending full recovery before lifecycle change");
    if (revoke) authorized=false;
    else p.pev->health=200;
    WaitItems();
    Check(p.pev->health==(revoke?10.f:200.f) && !cooldowns[1],"invalidated receipt does not act or start cooldown");
    authorized=true;
    Frame(f,1024); WaitInventory(f,1);
    Check(loot::Items()->Loaded(1) && counts[1]==10 && mask==15, "unclaimed recovery returned after cancellation");
    Check(recoveryEvents.empty(), "cancelled receipt, refund and refresh have no feedback");
}
void Ammo(Fixture& f)
{
    auto& p=*f.player;
    auto* primary=f.Own("weapon_m4a1",PRIMARY_WEAPON_SLOT,WEAPON_M4A1);
    auto* pistol=f.Own("weapon_usp",PISTOL_SLOT,WEAPON_USP);
    p.m_signals.Update();
    Require(!p.CanPlayerBuy(false), "original buy gate closed outside buy zone");
    p.m_iAccount=37;
    primary->m_iClip=5; pistol->m_iClip=3;
    f.Ammo(*primary)=2; f.Ammo(*pistol)=1;
    const auto access=f.runtime->session->Map().EntityAccess();
    Require(CSOL_RefillRetryAmmo(p,access), "actual retry refill completes");
    const int rifleCap=CSOL_PlayerAmmoCapacity(&p,"556Nato",90);
    const int pistolCap=CSOL_PlayerAmmoCapacity(&p,"45acp",100);
    std::cout<<"retry ammo "<<f.Ammo(*primary)<<"/"<<rifleCap<<" "<<f.Ammo(*pistol)<<"/"<<pistolCap
             <<" cash="<<p.m_iAccount<<" calls="<<f.gunAmmoCalls<<'\n';
    Check(f.gunAmmoCalls>0 && f.Ammo(*primary)==rifleCap && f.Ammo(*pistol)==pistolCap,
          "native BuyAmmo covers primary and secondary reserves");
    Check(primary->m_iClip==5 && pistol->m_iClip==3 && p.m_iAccount==37 &&
          !CSOL_ScenarioSupplyPurchase(&p) && !p.CanPlayerBuy(false),
          "scoped permission preserves magazines, wallet and the out-of-zone purchase gate");
}
void Revive(Fixture& f, bool late)
{
    auto& p = *f.player;
    auto* peer = PreparePlayer(f, 2);
    Require(f.runtime->players->Prepare(*peer), "living teammate prepared");
    Frame(f,1024);
    WaitInventory(f,2);
    Death(p); Frame(f,f.engine.globals.time+.5f);
    Require(!CSGameRules()->m_bRoundTerminating, "one player remains alive");
    Press(p); Press(p);
    Require(loot::Items()->Pending()==1, "R debits one battle revival");
    if (late) f.engine.globals.time += 90;
    WaitItems();
    if (late)
    {
        Check(counts[2]==10 && p.pev->deadflag==DEAD_DEAD, "late answer compensates before free spawn");
        CSOL_ScenarioPlayerRespawnThink(p);
    }
    else
        Check(counts[2]==9 && cooldowns[2]==180, "one paid revival with original cooldown");
    Check(p.pev->deadflag==DEAD_NO && p.pev->iuser1==OBS_NONE && p.pev->health>=100 &&
        p.pev->health==p.pev->max_health, "native spawn exits observer at actual maximum HP");
    std::cout << "afterR hp=" << p.pev->health << " count=" << counts[2] << " cooldown=" << cooldowns[2] << '\n';
}
void Team(Fixture& f, bool accept, bool both = false, bool onGoal = false)
{
    auto& p = *f.player;
    const auto round = f.runtime->session->Map().RoundGeneration();
    CBasePlayer* peer{};
    if (both)
    {
        peer=PreparePlayer(f,2);
        Require(f.runtime->players->Prepare(*peer), "second player has scenario equipment");
        Frame(f,1023.5f); WaitInventory(f,2);
        Require(loot::Items()->Loaded(2), "second player inventory");
        Death(*peer);
    }
    const float loss=both?f.engine.globals.time+.5f:1022.f;
    Death(p); Frame(f,loss);
    Require(CSGameRules()->m_bRoundTerminating, "wipe begins native failure");
    Press(p);
    Check(!loot::Items()->Pending() && countdown.empty(), "no purchase before team offer");
    Frame(f,loss+6.9f);
    Check(countdown.empty(), "loss banner has its own clock");
    Frame(f,loss+7.1f);
    Require(countdown==std::vector<int>{10}, "offer after seven seconds");
    if (!accept)
    {
        for (int n=0; n<10; ++n) Frame(f,loss+8.2f+n*1.1f);
        Check(countdown==std::vector<int>({10,9,8,7,6,5,4,3,2,1,0}) && !announcements &&
            counts[3]==10 && CSGameRules()->m_bRoundTerminating, "expiry has no purchase");
        return;
    }
    // The second account can still have four inventory reads queued
    // following a death. Count only transactions caused by these inputs.
    WaitItems();
    Press(p); Press(p);
    if (peer) Press(*peer);
    Require(loot::Items()->Pending()==1, "only one in-flight team purchase");
    WaitItems();
    Check(countdown.back()==255 && announcements==1 && counts[3]==9 && counts[2]==10,
        "one team item accepted with one announcement");
    Frame(f,loss+7.2f); Frame(f,loss+8.3f); Frame(f,loss+9.4f);
    Check(p.pev->deadflag!=DEAD_NO, "resume not early");
    Frame(f,loss+10.5f);
    const auto restored = [](CBasePlayer& player)
    {
        const auto cap = CSOL_PlayerArmorCapacity(&player);
        std::cout << "resume state dead=" << player.pev->deadflag << " observer=" << player.pev->iuser1
                  << " hp=" << player.pev->health << "/" << player.pev->max_health
                  << " armor=" << player.pev->armorvalue << "/" << cap << " kind=" << int(player.m_iKevlar)
                  << " cash=" << player.m_iAccount << " ending=" << CSGameRules()->m_bRoundTerminating
                  << " status=" << CSGameRules()->m_iRoundWinStatus << " x=" << player.pev->origin.x
                  << " spawns=" << player.m_iNumSpawns << '\n';
        Check(player.pev->deadflag==DEAD_NO && player.pev->iuser1==OBS_NONE,"team retry exits observer");
        Check(player.pev->health==player.pev->max_health && player.pev->health>=100,"full spawn HP from real progression");
        Check(player.m_iKevlar==ARMOR_VESTHELM, "team retry helmet");
        Check(player.pev->armorvalue==float(cap) && cap>1,"team retry armor from real progression");
    };
    restored(p);
    if (peer) restored(*peer);
    Check(p.m_iAccount==32000, "retry recipient retains credited cash");
    if (onGoal)
        Check(CSGameRules()->m_bRoundTerminating && CSGameRules()->m_iRoundWinStatus==WINSTATUS_CTS,
            "control map with start on finish point wins only after retry");
    else
    {
        Check(!CSGameRules()->m_bRoundTerminating, "ordinary retry clears round termination");
        Frame(f,loss+11.6f);
        Check(!CSGameRules()->m_bRoundTerminating && p.IsAlive() && (!peer || peer->IsAlive()),
              "room and players still active after another gameplay frame");
    }
    Check(round==f.runtime->session->Map().RoundGeneration(), "ordinary retry keeps the room");
    std::cout << "retry hp=" << p.pev->health << " armor=" << p.pev->armorvalue
              << " count=" << counts[3] << " announcements=" << announcements << '\n';
}
}
namespace csol::persistence
{
PluginApiLookup ResolveSteamApprovalLookup() { return items_test::Api; }
}

int main(int argc,char** argv)
{
    using namespace items_test;
    std::cout << std::unitbuf;
    try
    {
        Require(argc==5 && std::filesystem::is_regular_file("isolated-coin-test.marker") &&
            !std::filesystem::exists("cs"), "new isolated test root only");
        const std::string_view mode(argv[1]);
        const auto media = std::filesystem::absolute(argv[2]);
        first = std::stoull(argv[3]);
        rebuy_test::PreparePurchaseSettings(std::filesystem::absolute("cs"),false,false,mode);
        const auto progression = rebuy_test::Read(argv[4]);
        Require(!progression.empty(), "explicit scenario progression table");
        // The borrowed shop fixture puts its single spawn inside every
        // objective brush. Keep that arrangement as a positive control only.
        const auto spawn = mode=="goal" ? Vector(0,0,0) : Vector(512,512,72);
        Fixture f(media,false,false,2,false,false,{},progression,spawn);
        try
        {
            Start(f,mode=="empty");
            if (mode=="heal") Heal(f);
            else if (mode=="last" || mode=="empty") SpendLast(f,mode=="empty");
            else if (mode=="revoke" || mode=="cancel") Cancel(f,mode=="revoke");
            else if (mode=="ammo") Ammo(f);
            else if (mode=="revive") Revive(f,false);
            else if (mode=="late") Revive(f,true);
            else if (mode=="team") Team(f,true);
            else if (mode=="duo") Team(f,true,true);
            else if (mode=="goal") Team(f,true,false,true);
            else if (mode=="expire") Team(f,false);
            else Require(false, "known scenario case");
        }
        catch (...)
        {
            std::cerr << "state hp=" << f.player->pev->health << " mask=" << mask << " rules="
                      << CSOL_RulesRejectionReason() << " pending=" << (loot::Items()?loot::Items()->Pending():0) << '\n';
            for (const auto& line : f.engine.events)
                if (line.starts_with("alert:") || line.starts_with("print:[coins]")) std::cerr << line.substr(0,180) << '\n';
            throw;
        }
    }
    catch (const std::exception& e) { ++sdk_test::failures; std::cerr << "FAIL " << e.what() << '\n'; }
    loot::Shutdown();
    std::cout << "item-sdk checks=" << sdk_test::checks << " failures=" << sdk_test::failures << '\n';
    return sdk_test::failures ? 1 : 0;
}
