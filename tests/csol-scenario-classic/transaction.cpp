// SPDX-License-Identifier: GPL-3.0-or-later
// Link against the actual server SDK objects. The engine, map geometry,
// filesystem, clock and player account are isolated test fixtures.
#define main RebuyFixtureMain
#include "../csol-rebuy/sdk.cpp"
#undef main
#include "../../native/csol/server/scenario/core/game_rules_gate.h"
#include "../../native/csol/server/scenario/core/scenario_money.h"
#include "../../native/csol/server/scenario/core/scenario_inventory_capacity.h"
#include "../../native/csol/server/scenario/core/scenario_consumables_host.h"
#include "../../native/csol/server/scenario/core/scenario_player_upgrades.h"
#include "../../native/csol/scenario/core/classic_maps.hpp"
#include "goldcraft/csol_scenario_admin_api.hpp"
#include "../../native/csol/server/weapons/wpn_scenario_arms.h"
#include "../../native/csol/server/weapons/ammo_registry.h"
#include "../../native/csol/server/scenario/monsters/scenario_monster_ordinary.h"
#include "../../native/csol/scenario/monsters/monster_sequences.hpp"

namespace
{
using namespace rebuy_test;
namespace fs = std::filesystem;
namespace legacy = csol::scenario::classic;
void Map(Engine& engine,const fs::path& root)
{
    const auto add=[&](const char* name) {
        engine.files["maps/classic/"+std::string(name)]=engine.files.at("maps/"+std::string(name));
    };
    add("zbs_wave_zs_deadend.cso");
    add("ZBS_ZT_zs_deadend.cso");
    add("ZBS_TRG_zs_deadend.cso");
    engine.files["maps/classic/zbs_zs_deadend.cso"]=difficulty_test::Encrypt(
        "metadata,0\r\nunused,0\r\nthreshold,100\r\nmoney,1\r\nexp,0\r\nRewardRound,0\r\n"
        "round,waveTypes,health,armor,speed,damage,range,interval,money,unused,music,playerSpawn\r\n"
        "0,1,0,0,0,0,0,0,0,0,0,1\r\n1,1,0,0,0,0,0,0,0,0,0,1\r\n");
    engine.files[csol::scenario::ClassicDropPath]=Read(root/"drop.cso");
    engine.files[legacy::HudBackground]="controlled classic panel";
    engine.files[legacy::RecoveryTexture]="controlled classic recovery image";
    engine.files[legacy::RecoverySound]="controlled classic recovery sound";
    engine.files["sound/zombi/TD_Heal.wav"]="controlled upgrade cue";
    engine.files.erase("maps/ZBS_Difficulty_Default.cso");
}
EHANDLE testWall;
void SpawnWall(Engine& engine)
{
    auto* ed=Engine::Create(Engine::String("zbsbreak"));
    Require(ed && !ed->free,"allocate a map wall");
    for (const auto& [key,value] : std::array<std::pair<const char*,const char*>,5>{{
        {"hmdmgratio","0.5"},{"zbdmgratio","0"},{"health","1000"},{"material","1"},{"model","*2"}}})
    {
        KeyValueData kv{const_cast<char*>("zbsbreak"),const_cast<char*>(key),const_cast<char*>(value),FALSE};
        engine.api.pfnKeyValue(ed,&kv);
        Require(kv.fHandled,"classic wall field consumed");
    }
    Require(engine.api.pfnSpawn(ed)==0,"dispatch actual wall before rules activation");
    testWall=CBaseEntity::Instance(ed);
}

void Combat(Fixture& f)
{
    // Supply only the engine's model sequence directory and unobstructed
    // geometry. Use the production spawn factory, behavior and damage chain.
    struct Studio
    {
        studiohdr_t header{};
        std::array<mstudioseqdesc_t,csol::scenario::MonsterSequenceCount> rows{};
        Studio()
        {
            header.length=sizeof(*this);
            header.numseq=int(rows.size());
            header.seqindex=int(reinterpret_cast<char*>(rows.data())-reinterpret_cast<char*>(this));
            const auto names=csol::scenario::MonsterSequenceNames();
            for (std::size_t i=0;i<names.size();++i)
            {
                std::snprintf(rows[i].label,sizeof(rows[i].label),"%s",names[i].data());
                rows[i].fps=30; rows[i].numframes=43; rows[i].flags=STUDIO_LOOPING;
            }
        }
    };
    static Studio studio;
    g_engfuncs.pfnGetModelPtr=[](edict_t* ed)->void* {return ed->v.flags&FL_CLIENT ? nullptr : &studio;};
    g_engfuncs.pfnPointContents=[](const float*){return CONTENTS_EMPTY;};
    g_engfuncs.pfnRandomLong=[](int32 low,int32)->int32{return low;};
    g_engfuncs.pfnRandomFloat=[](float low,float high){return low+(high-low)*0.5f;};
    g_engfuncs.pfnTraceTexture=[](edict_t*,const float*,const float*)->const char*{return "CONCRETE";};
    g_engfuncs.pfnTraceHull=[](const float*,const float* end,int,int,edict_t*,TraceResult* result){
        *result={};result->flFraction=1;result->vecEndPos=Vector(end);
    };
    auto& p=*f.player;
    auto& session=*f.runtime->session;
    f.engine.globals.time+=21;
    Require(CSOL_ScenarioThink(*CSGameRules()) && !CSOL_RulesRejected(),"enter combat");
    auto& factory=f.runtime->gameplay->Factory();
    auto spawned=factory.Spawn(TERRORIST,1,1,1);
    if (spawned!=CSOLMonsterSpawnResult::Spawned) std::cerr<<"factory "<<factory.Error().message<<'\n';
    Require(spawned==CSOLMonsterSpawnResult::Spawned,"actual ordinary monster spawn");
    CCSOLScenarioMonster* target=nullptr;
    for (auto& ed:f.engine.edicts)
    {
        if (ed.free) continue;
        auto* monster=dynamic_cast<CCSOLScenarioMonster*>(CBaseEntity::Instance(&ed));
        if (!monster || monster->Pool()!=&session.Monsters() || !session.Monsters().Borrowed(*monster)) continue;
        Require(!target,"one live monster");
        target=monster;
    }
    Require(target && dynamic_cast<CCSOLOrdinaryMonsterBehavior*>(target->Behavior()) &&
        target->pev->takedamage!=DAMAGE_NO && target->pev->deadflag==DEAD_NO,"ordinary target is alive");
    Require(target->Type()->skill<1000 && target->pev->armorvalue==0,"ordinary unarmored target");
    const auto levels=session.Players()->Upgrades(EHANDLE(&p));
    const auto hit=[&](float damage) {
        const auto oldMoney=p.m_iAccount;
        const auto hp=target->pev->health;
        target->TakeDamage(p.pev,p.pev,10,DMG_BULLET|DMG_NEVERGIB);
        std::cout<<"damage "<<hp-target->pev->health<<" cash "<<p.m_iAccount<<" failure "
            <<target->Behavior()->Failure()<<'\n';
        Require(target->Behavior()->Failure().empty() && !CSOL_RulesRejected(),"ordinary damage chain");
        Check(hp-target->pev->health==damage && p.m_iAccount==oldMoney && !levels->State()->experience,
            "attack applies exactly once without ordinary hit money or XP");
    };
    hit(10);
    for (int i=2;i<=41;++i)
    {
        p.m_iAccount=3000;
        const auto id=std::to_string(i+500);
        Require(f.Command({"csol_buy_menu",id}) && f.Command({"dmgup",id}) && !p.m_iAccount,
            "buy the next attack level in combat");
        if (i==2) hit(11);
    }
    hit(50);
    const auto walls=session.WallRewards();
    auto* wall=dynamic_cast<CCSOLScenarioBreakable*>(testWall.Get<CBaseEntity>());
    Require(walls && wall && session.Walls().Count()==1 && wall->pev->health==1000,
        "one actual wall collected and bound on activation");
    Require(wall->TakeDamage(p.pev,p.pev,10,DMG_BULLET) && wall->pev->health==975 &&
        levels->WallState()->accumulatedDamage==25,"apply 500 percent before the wall ratio");
    Require(wall->TakeDamage(p.pev,p.pev,20,DMG_BULLET) && wall->pev->health==925 && !p.m_iAccount &&
        levels->WallState()->accumulatedDamage==75,"before first wall threshold");
    Require(wall->TakeDamage(p.pev,p.pev,60,DMG_BULLET) && wall->pev->health==775 && p.m_iAccount==2 &&
        levels->WallState()->accumulatedDamage==25 && !levels->State()->experience && walls->Error().message.empty(),
        "two crossed wall thresholds only award money and retain the remainder");
    std::cout<<"wall remaining "<<wall->pev->health<<" cash "<<p.m_iAccount<<" carry "
        <<levels->WallState()->accumulatedDamage<<'\n';
    p.m_iAccount=0;
    target->pev->health=1;
    target->TakeDamage(p.pev,p.pev,10,DMG_BULLET|DMG_NEVERGIB);
    Check(p.m_iAccount==1 && !levels->State()->experience && !CSOL_RulesRejected(),
        "fatal hit receives the authored kill money without XP");
}
namespace items = csol::scenario::consumables;
struct ItemBoundary final : items::Gateway
{
    Fixture& f;
    csol::persistence::Owner owner;
    explicit ItemBoundary(Fixture& fixture) : f(fixture), owner{76561198000000001ULL,101,1,f.userId,1} {}
    bool Read(unsigned slot,items::HostSnapshot& out) const override
    {
        if (slot != 1) return false;
        out={};
        out.runtime=f.runtime;
        out.entity=f.player;
        auto& value=out.value;
        value.stamp={owner,17,f.runtime->session->Map().RoundGeneration()};
        value.scenario=value.useItemsEnabled=true;
        value.classic=f.runtime->session->Difficulty().Classic();
        value.health=f.player->pev->health;
        value.maximumHealth=f.player->pev->max_health;
        value.now=gpGlobals->time;
        value.deadflag=f.player->pev->deadflag;
        value.cooldown.difficultyColumn7=1;
        return true;
    }
    std::optional<csol::persistence::Owner> Owner(unsigned slot) const override
    { if (slot==1) return owner; return {}; }
    bool PrepareRevival(const items::Effect&) const override { return false; }
    bool PrepareRetry(const items::Effect&) const override { return false; }
    items::Applied ApplyRevival(const items::Effect&) noexcept override { return items::Applied::Declined; }
    items::Applied ApplyRetry(const items::Effect&) noexcept override { return items::Applied::Declined; }
    void StorageNotice(const items::Stamp&,csol::persistence::Outcome) noexcept override {}
};

void Recovery(Fixture& f)
{
    auto& p=*f.player;
    ItemBoundary gateway(f);
    items::SdkHost host(gateway);
    const auto* const player=p.pev;
    int rejected=0;
    static std::vector<std::uint8_t> bytes;
    const auto apply=[&](const items::Effect& effect) {
        bytes.clear();
        const auto saved=g_engfuncs.pfnWriteByte;
        g_engfuncs.pfnWriteByte=[](int value) {
            auto& source=*Fixture::active;
            Require(source.insideMessage && source.message==source.runtime->session->Messages().MessageId(),
                "classic medicine uses MPToCL");
            bytes.push_back(std::uint8_t(value));
        };
        const auto result=host.Apply(effect);
        g_engfuncs.pfnWriteByte=saved;
        const auto full=std::uint8_t(effect.item==items::Item::Recovery100);
        Check(bytes==std::vector<std::uint8_t>{15,1,27,4,full},"one success cue followed by the original item event");
        return result;
    };
    for (int level=1;level<=legacy::Limit;++level)
    {
        if (level>1)
        {
            p.m_iAccount=3000;
            const auto id=std::to_string(level+500);
            Require(f.Command({"csol_buy_menu",id}) && f.Command({"hup",id}) && !p.m_iAccount,
                "buy the next maximum before checking medicine");
        }
        p.pev->health=47.25f;
        items::Player snapshot;
        Require(host.Read(1,snapshot) && snapshot.classic && snapshot.maximumHealth==legacy::MaxHealth(level),
            "test the actually purchased health limit");
        items::Effect effect;
        effect.stamp=snapshot.stamp;
        effect.item=items::Item::Recovery30;
        effect.amount=static_cast<float>(snapshot.maximumHealth*0.3);
        if (!host.Prepare(effect)) { ++rejected; continue; }
        const auto expected=47.25f+effect.amount;
        auto invalid=effect;
        invalid.amount=std::nextafter(effect.amount,0.f);
        Check(!host.Prepare(invalid),"a different heal amount is rejected even one ULP away");
        ++gateway.owner.life;
        Check(!host.Prepare(effect),"a stale medicine receipt is denied");
        --gateway.owner.life;
        Require(apply(effect)==items::Applied::Yes && player->health==expected,
            "30 percent medicine respects the purchased maximum");
        effect.item=items::Item::Recovery100;
        effect.amount=player->max_health-player->health;
        Require(host.Prepare(effect) && apply(effect)==items::Applied::Yes &&
            player->health==player->max_health && !host.Prepare(effect),"full medicine and no repeated heal");
    }
    std::cout<<"rejected legacy medicine levels="<<rejected<<'\n';
    Check(rejected==0,"classic medicine accepted at every purchased maximum");
}
// Record the real AddAccount result at entry to RoundRespawn. The
// rendering / weapon side of the native spawn needs a full game client.
int roundRespawns{}, cashAtRespawn{};
void BeforeSpawn(IReGameHook_CBasePlayer_RoundRespawn*,CBasePlayer* player)
{
    Require(Fixture::active && player==Fixture::active->player,"current actor reaches respawn");
    ++roundRespawns;
    cashAtRespawn=player->m_iAccount;
}

void WaterGunPurchase(Fixture& f,const fs::path& root)
{
    const auto media=root/"arms";
    for (const auto& file : fs::recursive_directory_iterator(media))
        if (file.is_regular_file())
            f.engine.files[file.path().lexically_relative(media).generic_string()]=Read(file.path());
    g_engfuncs.pfnPrecacheEvent=[](int,const char*) -> unsigned short {
        static unsigned short next{};
        return ++next;
    };
    CSOL_PrecacheScenarioArms();
    constexpr int id=csol::scenario_arms::WaterGun;
    Require(CSOL_ScenarioArmReady(id),"watergun resources available");
    auto& p=*f.player;
    OwnedKnife(f);
    f.Buy(20,id);
    auto* gun=dynamic_cast<CBasePlayerWeapon*>(p.GetItemById(static_cast<WeaponIdType>(id)));
    Require(f.Last().result==Result::Success && gun && gun->m_pPlayer==&p,"classic watergun purchase");
    const int index=gun->m_iPrimaryAmmoType;
    Require(index>0 && index==CBasePlayer::GetAmmoIndex("h2o"),"water ammunition identity");
    Check(p.m_iAccount==5500 && gun->iMaxClip()==40 && gun->m_iClip==40 && gun->iMaxAmmo1()==600,
          "classic purchase deducts 2000 and keeps the original magazine");
    gun->m_iClip=3;
    CSOL_SetAmmoCount(p,index,0);
    f.Buy(21,2001);
    Check(f.Last().result==Result::Success && CSOL_AmmoCount(p,index)==600 && gun->m_iClip==3,
          "classic refill changes reserve only");
    std::cout<<"watergun classic clip "<<gun->m_iClip<<"/"<<gun->iMaxClip()
             <<" reserve "<<CSOL_AmmoCount(p,index)<<'\n';
}

void InventoryPurchases(Fixture& f)
{
    auto& p=*f.player;
    p.m_iAccount=32000;
    int token=120;
    OwnedKnife(f);
    f.packets.clear();
    Require(f.Command({"csol_buy_menu",std::to_string(++token)}),"classic weapon catalog");
    int available=0;
    for (const auto& item : Catalog())
    {
        if (item.source!=WeaponSource::Csol) continue;
        const bool expected=item.itemGrade!=LegendaryGrade && CSOL_CanDeliverScenarioWeapon(&p,item.id);
        const auto quoted=std::count_if(f.packets.begin(),f.packets.end(),[&](const auto& bytes) {
            Packet packet;
            return Decode(bytes,packet) && packet.kind==Kind::Item && packet.id==item.id &&
                packet.result==Result::Available;
        });
        Check(quoted==int(expected),"classic weapon quote honours readiness and excludes only legendary grades");
        available+=expected;
    }
    Check(available>=5,"real classic shop offers registered guns and knives");
    for (int id : {692,725,726})
    {
        const int before=p.m_iAccount;
        f.Buy(++token,id);
        Check(f.Last().result==Result::Unavailable && p.m_iAccount==before,"legendary purchase debits nothing");
    }
    f.Buy(++token,1022);
    Require(f.Last().result==Result::Success && p.m_rgpPlayerItems[KNIFE_SLOT] &&
        p.m_rgpPlayerItems[KNIFE_SLOT]->m_iId==1022,"classic shop delivers the dragon sword");
    for (auto [id,clip] : {std::pair{197,150}, {142,35}, {144,20}})
    {
        p.m_iAccount=32000;
        f.Buy(++token,id);
        auto* gun=dynamic_cast<CBasePlayerWeapon*>(p.GetItemById(static_cast<WeaponIdType>(id)));
        Require(f.Last().result==Result::Success && gun && gun->m_pPlayer==&p,"classic gun purchase");
        Check(gun->iMaxClip()==clip && gun->m_iClip==clip,"initial magazine equals weapon capacity");
        if (id==144)
        {
            Check(CSOL_ClipAmmo(gun) && gun->iMaxAmmo1()==20, "cannon keeps its own charge pool");
            continue;
        }
        Check(gun->iMaxAmmo1()==600,"ordinary classic reserve follows recipient mode");
        gun->m_iClip=3;
        f.Ammo(*gun)=0;
        f.Buy(++token,2001);
        std::cout<<"classic ammo "<<id<<" clip "<<gun->m_iClip<<"/"<<gun->iMaxClip()
                 <<" reserve "<<f.Ammo(*gun)<<" available "<<available<<'\n';
        Check(f.Last().result==Result::Success && f.Ammo(*gun)==600 && gun->m_iClip==3,
            "buying ammunition fills reserve without a free reload");
    }
}

void Run(Fixture& f,bool classic,bool combat,bool recovery,int roundBonus,bool inventory,const fs::path* watergun)
{
    auto& p=*f.player;
    auto command=[&](const char* name,int request){
        Require(f.Command({name,std::to_string(request)}),"upgrade command consumed");
    };
    auto quote=[&](int request,bool open=true){
        f.packets.clear();
        command("csol_buy_menu",request);
        csol::buy::Packet first;
        Require(!f.packets.empty() && Decode(f.packets.front(),first) && first.kind==Kind::Begin,
            "actual catalog begin");
        Check(first.price==(classic && open ? legacy::Price : 0),"catalog is specific to phase and profile");
    };
    Check(CSOL_ClassicScenario()==classic && f.runtime->session->Difficulty().Classic()==classic,
        "bootstrap and live map agree");
    auto& wins=CSGameRules()->m_iNumCTWins;
    Check(wins==0 && CSOL_AccountStartMoney(800)==7500,"fresh room uses configured starting cash");
    const auto savedCash=p.m_iAccount;
    for (int n=0; n<=50; ++n)
    {
        wins=static_cast<short>(n);
        const auto expected=classic ? (std::min)(32000,7500+1000*n) : 7500;
        const auto received=CSOL_AccountStartMoney(800);
        if (n==1 || n==24 || n==25 || n==50)
            std::cout<<"join after "<<n<<" clears "<<received<<'\n';
        Check(received==expected && p.m_iAccount==savedCash,"join value depends only on room and cleared stages");
    }
    wins=0;
    quote(1,false);
    int cash=p.m_iAccount;
    command("hup",1);
    Check(p.m_iAccount==cash && f.debits.empty(),"no payment before play");
    g_engfuncs.pfnPlaybackEvent=[](int flags,const edict_t* owner,unsigned short event,
        float,float*,float*,float,float,int,int,int,int) {
        Require(flags==(FEV_GLOBAL|FEV_RELIABLE) && !owner,"round reset broadcast");
        Fixture::active->engine.Record("playback-event:"+std::to_string(event));
    };
    AddEntityHashValue(p.pev,STRING(p.pev->classname),CLASSNAME);
    p.pev->origin=Vector(1000,1000,128);
    auto menu=p.m_iMenu;
    p.m_iMenu=Menu_ChooseAppearance;
    Require(CSOL_ScenarioRestartRound(*CSGameRules()) && !CSOL_RulesRejected(),"start actual map");
    p.m_iMenu=menu;
    csol::scenario::EquipmentLoadout loadout;
    loadout.classModsComplete=true;
    Require(f.runtime->session->PrepareEquippedPlayer(p,0,0,false,std::move(loadout)),"spawn upgrades");
    const auto levels=f.runtime->session->Players()->Upgrades(EHANDLE(&p));
    Require(levels && levels->Classic()==classic && levels->ApplySpawnHealth(),"spawn health");
    float ammo{};
    Require(levels->StatValue(csol::scenario::UpgradeStat::Ammo, ammo), "prepared ammo capacity");
    Check(CSOL_PlayerAmmoCapacity(&p,"762Nato",90)==int(ammo), "recipient has the armed mode capacity");
    if (classic)
    {
        Check(ammo==600 && CSOL_PlayerAmmoCapacity(&p,"M32grenades",6)==36, "2024 reserve and fixed launcher");
        Check(CSOL_PlayerAmmoCapacity(&p,"buckshot_dfpistol",90)==600, "modern exception not applied");
    }
    p.m_signals.Signal(SIGNAL_BUY);p.m_signals.Update();
    p.m_iAccount=7500;
    f.debits.clear();
    p.m_signals.Update();
    f.packets.clear();
    command("csol_weapon_shop",77);
    const auto denied=f.Last();
    Check(f.packets.size()==1 && denied.kind==Kind::Result && denied.result==Result::Unavailable &&
          denied.request==77 && !denied.id,"outside the zone B can only receive a matching rejection");
    p.m_signals.Signal(SIGNAL_BUY);p.m_signals.Update();
    if (watergun) { WaterGunPurchase(f,*watergun); return; }
    if (inventory) { InventoryPurchases(f); return; }
    quote(2);
    const auto standard=f.packets;
    const auto previousWindows=f.buyWindows.size();
    f.packets.clear();
    command("csol_weapon_shop",2);
    Require(f.buyWindows.size()==previousWindows && f.packets.size()<standard.size(),
            "paired shop accepts B in one reply without a second VGUI request");
    std::size_t compared=0;
    int wallet=0;
    const auto compare=[&](const csol::buy::Packet& offer){
        csol::buy::Packet expected;
        Require(compared<standard.size() && Decode(standard[compared++],expected),"reference catalog decodes");
        Check(offer.kind==expected.kind && offer.id==expected.id && offer.request==expected.request &&
              offer.price==expected.price && offer.result==expected.result && offer.balance==expected.balance &&
              offer.team==expected.team,"paired catalog preserves item identity, order, money and eligibility");
    };
    for(const auto& bytes:f.packets){
        csol::buy::Packet packet;
        if(Decode(bytes,packet)){
            if(packet.kind==Kind::Begin)wallet=packet.balance;
            compare(packet);
        } else {
            csol::buy::OfferGroup items;
            Require(DecodeOfferGroup(bytes,items),"compact server offer frames decode");
            for(auto& item:items){
                item.balance=wallet;
                compare(item);
            }
        }
    }
    Check(compared==standard.size(),"all standard catalog entries included");
    std::cout<<"shop frames "<<standard.size()<<" -> "<<f.packets.size()<<'\n';
    command("hup",9);
    Check(p.m_iAccount==7500 && f.debits.empty(),"stale quote not charged");
    if (!classic)
    {
        command("hup",2);command("dmgup",2);
        Check(p.m_iAccount==7500 && f.debits.empty(),"no classic purchase in modern mode");
        return;
    }
    if (combat) { Combat(f); return; }
    if (recovery) { Recovery(f); return; }
    p.pev->health=47.25f;
    command("hup",2);
    Require(p.m_iAccount==4500 && p.pev->health==67.25f && p.pev->max_health==120,"purchase heals exactly 20");
    command("hup",2);command("dmgup",2);
    Check(f.debits==std::vector<int>{-3000} && p.m_iAccount==4500,"one debit per catalog");
    quote(3);command("dmgup",3);
    Check(p.m_iAccount==1500 && levels->WallState()->attackLevel==2 && p.pev->health==67.25f,
        "attack upgrades independently");
    quote(4);command("hup",4);
    Check(p.m_iAccount==1500 && f.debits.size()==2 && p.pev->max_health==120,"insufficient funds");
    p.m_iAccount=3000;
    command("hup",4);
    Check(p.m_iAccount==3000,"failed purchase consumed");
    quote(5);
    ++p.m_iNumSpawns;command("dmgup",5);
    Check(p.m_iAccount==3000 && levels->WallState()->attackLevel==2,"old life cannot make purchases");
    quote(6);command("dmgup",6);
    Check(!p.m_iAccount && levels->WallState()->attackLevel==3,"exact funds");
    p.m_iAccount=3000;
    quote(7);
    f.intermediate=[&](CBasePlayer&){ command("dmgup",7); };
    command("hup",7);
    f.intermediate={};
    Check(!p.m_iAccount && p.pev->max_health==140 && levels->WallState()->attackLevel==3,
        "reentrant account hook cannot buy twice");
    Require(levels->ApplySpawnHealth() && p.pev->health==140,"respawn uses purchased maximum");
    for(int i=4;i<=legacy::Limit;++i)
    {
        p.m_iAccount=6000;
        quote(i*2);command("hup",i*2);
        quote(i*2+1);command("dmgup",i*2+1);
        Check(!p.m_iAccount && p.pev->health==legacy::MaxHealth(i) &&
            p.pev->max_health==p.pev->health && levels->WallState()->attackLevel==i,"each level applied");
    }
    p.m_iAccount=32000;
    quote(100);command("hup",100);
    quote(101);command("dmgup",101);
    Check(p.m_iAccount==32000 && p.pev->health==900 && levels->WallState()->attackLevel==41 &&
        f.debits.size()==80,"both caps reject further orders");
    Check(levels->State() && !levels->State()->experience && !CSOL_RulesRejected(),"no XP or rules errors");

    // The fixture does not choose a character through VGUI. Keep that player
    // out of native spawn until the real rules have changed the map stage,
    // then use the actual equipment and health paths for the same player.
    auto& session=*f.runtime->session;
    const auto stage=session.Map().RoundGeneration();
    auto* goal=dynamic_cast<csol::scenario::TriggerWaveEvents*>(g_pGameRules);
    Require(goal && session.Map().RoundIndex()==0,"ordinary loaded goal owner");
    quote(102);
    const auto* table=session.Map().Tables();
    Require(table && table->scenarioType==1 && table->triggerRules && !table->rounds.rows[0].waves.empty(),
        "first round uses the loaded ordinary TRG");
    const auto& rules=*table->triggerRules;
    const auto group=csol::scenario::TriggerKey(table->rounds.rows[0].waves.front());
    std::optional<csol::scenario::GoalTrigger> exit;
    for (auto index : rules.groups.at(group))
    {
        const auto& rule=rules.rows.at(index);
        if (rule.command!='g') continue;
        Require(!exit,"unambiguous fixture goal");
        exit=csol::scenario::GoalTrigger{rule.trigger,rule.suffix};
    }
    Require(exit.has_value(),"fixture has a goal");
    goal->GoalReached(*exit);
    Require(!CSOL_RulesRejected() && !CSOL_ClassicPurchasesOpen(),"stage settlement closes sales");
    command("dmgup",102);
    Check(p.m_iAccount==32000 && f.debits.size()==80,"no charge during settlement");
    if (roundBonus)
    {
        // Use the installed class-0 record from the trap fixture. Only
        // catalog selection uses the bot API. Restore the human actor
        // before the real rules iterate, pay, prepare and respawn players.
        CSOL_PrecacheCharacters();
        const auto flags=p.pev->flags;
        p.pev->flags|=FL_FAKECLIENT;
        const bool selected=CSOL_EnsureScenarioBotCharacter(&p,session.Map().EntityAccess());
        p.pev->flags=flags;
        Require(selected,"active player has a verified character before settlement");
        p.m_iAccount=1500;
        if (roundBonus==1000) { p.pev->health=0; p.pev->deadflag=DEAD_DEAD; }
        f.debits.clear();
        g_ReGameHookchains.m_CBasePlayer_RoundRespawn.registerHook(BeforeSpawn,192);
    }
    else p.m_iMenu=Menu_ChooseAppearance;
    f.engine.globals.time+=8;
    const bool advanced=CSOL_ScenarioRestartRound(*CSGameRules());
    if (roundBonus) g_ReGameHookchains.m_CBasePlayer_RoundRespawn.unregisterHook(BeforeSpawn);
    Require(advanced && !CSOL_RulesRejected(),"commit ordinary stage");
    p.m_iMenu=menu;
    Require(session.Map().RoundGeneration()==stage+1 && session.Map().RoundIndex()==1,
        "actual goal advances one stage");
    const auto spawn=[&] {
        csol::scenario::EquipmentLoadout next;
        next.classModsComplete=true;
        Require(session.PrepareEquippedPlayer(p,0,0,false,std::move(next)),"rebind stage loadout");
        auto nextLevels=session.Players()->Upgrades(EHANDLE(&p));
        Require(nextLevels && nextLevels->Classic() && nextLevels->ApplySpawnHealth(),"classic spawn snapshot");
        p.m_signals.Signal(SIGNAL_BUY);p.m_signals.Update();
        return nextLevels;
    };
    Check(wins==1 && CSOL_AccountStartMoney(800)==8500,"one actual goal gives new arrivals the first bonus");
    if (roundBonus)
    {
        std::cout<<"stage bonus "<<p.m_iAccount-1500<<" before respawn "<<cashAtRespawn<<'\n';
        Check(f.debits==std::vector<int>{roundBonus} && p.m_iAccount==1500+roundBonus,
            "stage bonus depends on whether this actor survived");
        Check(roundRespawns==1 && cashAtRespawn==p.m_iAccount,"award precedes respawn exactly once");
        return;
    }
    const int oldBalance=p.m_iAccount;
    auto carried=spawn();
    Check(p.m_iAccount==oldBalance,"ordinary respawn does not get new arrival money");
    Check(carried==levels && p.pev->health==900 && carried->WallState()->attackLevel==41,
        "ordinary stage retains both purchases");
    quote(103);
    auto* replay=static_cast<csol::IScenarioReplayService*>(CreateInterface(csol::ScenarioReplayServiceVersion,nullptr));
    Require(replay && !replay->RequestReplay(99) && replay->RequestReplay(98),
        "replay accepts only the active map");
    Check(!replay->RequestReplay(98) && !CSOL_ClassicPurchasesOpen() && carried->Current(),
        "queued replay freezes orders without erasing the old state");
    p.m_iMenu=Menu_ChooseAppearance;
    f.engine.globals.time+=1;
    Require(CSOL_ScenarioThink(*CSGameRules()) && !CSOL_RulesRejected(),"commit replay on the real rules frame");
    p.m_iMenu=menu;
    Require(session.Map().RoundGeneration()==stage+2 && session.Map().RoundIndex()==0 && !carried->Current(),
        "replay retires the old stage and owner");
    Check(wins==0 && CSOL_AccountStartMoney(800)==7500,"new challenge retires the arrival bonus");
    auto fresh=spawn();
    Check(p.pev->health==100 && p.pev->max_health==100 && fresh->WallState()->attackLevel==1,
        "a new challenge starts with both levels at one");
    p.m_iAccount=3000;
    command("hup",103);
    Check(p.m_iAccount==3000 && p.pev->max_health==100,"pre-replay request cannot buy on a new challenge");
    quote(104);command("hup",104);
    Check(p.m_iAccount==0 && p.pev->health==120 && fresh->WallState()->attackLevel==1,
        "new challenge accepts a fresh quote");

}
}
int main(int argc,char** argv)
{
    try
    {
        Require(argc==3,"transaction classic|modern|combat|recovery|survived|fallen|inventory|watergun <input>");
        const bool combat=std::string_view(argv[1])=="combat";
        const bool recovery=std::string_view(argv[1])=="recovery";
        const int bonus=std::string_view(argv[1])=="survived" ? 2000 :
            std::string_view(argv[1])=="fallen" ? 1000 : 0;
        const bool inventory=std::string_view(argv[1])=="inventory";
        const bool watergun=std::string_view(argv[1])=="watergun";
        const bool classic=watergun || inventory || combat || recovery || bonus || std::string_view(argv[1])=="classic";
        Require(classic || std::string_view(argv[1])=="modern","unknown profile");
        if (classic) Engine::startupArguments["-bs_room_classic"]=std::nullopt;
        const auto root=fs::absolute(argv[2]);
        rebuy_test::PreparePurchaseSettings(fs::absolute(argv[0]).parent_path()/(std::string(argv[1])+"-game"),
            false,false,"transaction");
        Fixture fixture(root,false,false,1,false,false,{},{},Vector(0,0,0),false,classic?Map:nullptr,combat?SpawnWall:nullptr);
        Run(fixture,classic,combat,recovery,bonus,inventory,watergun?&root:nullptr);
        std::cout<<argv[1]<<" SDK checks="<<sdk_test::checks<<" failures="<<sdk_test::failures<<'\n';
        return sdk_test::failures ? 1 : 0;
    }
    catch(const std::exception& ex){std::cerr<<ex.what()<<'\n';return 2;}
}
