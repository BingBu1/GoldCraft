// SPDX-License-Identifier: GPL-3.0-or-later
// Exercise the shipping weapon factories and supply entities with the shared
// scenario SDK engine. The fixture supplies only resources, clock and geometry.
#define main RebuyFixtureMain
#include "../csol-rebuy/sdk.cpp"
#undef main
#include "../../native/csol/server/weapons/wpn_scenario_arms.h"
#include "../../native/csol/server/ammo_enchant_weapon.h"
#include "../../native/csol/server/scenario/core/game_rules_gate.h"
#include "../../native/csol/server/scenario/core/scenario_navigation.h"
#include "../../native/csol/server/scenario/core/scenario_drops.h"
#include "../../native/csol/server/scenario/core/scenario_chapter_carry.h"
#include "../../native/csol/scenario/custom/road_supply.hpp"
#include "../../native/csol/weapons/weapon_slots.hpp"
#include <algorithm>
#include <array>

namespace supply_test
{
using rebuy_test::Fixture;
using rebuy_test::Engine;
using rebuy_test::Check;
using rebuy_test::Require;
namespace arm = csol::scenario_arms;
namespace road = csol::scenario::supply;
namespace fs = std::filesystem;

std::vector<std::string> eventNames, fired;
std::vector<std::vector<std::uint8_t>> snapshots, gunPackets;
int startRoll{}, startDraws{}, delay = road::MinInterval, rewardRoll{}, weaponRoll{}, hullCalls{};
bool wall{}, hole{}, blockedMuzzle{}, unsafeFloor{}, movingFloor{}, occupied{}, occluded{};
bool seam{}, cornerSeam{}, hiddenSeam{}, thinRidge{};
edict_t* alternateSupport{};
int spawnCues{}, pickupCues{}, precachedCues{}, soundChannel{}, messageDest{};
auto originalEmit = g_engfuncs.pfnEmitSound;
std::vector<int> soundBytes;
auto originalEnd = g_engfuncs.pfnMessageEnd;
int trailCount{}, blastCount{}, launchCount{};
int currentMessage{}, roadMessage{};
auto originalBegin = g_engfuncs.pfnMessageBegin;
auto originalByte = g_engfuncs.pfnWriteByte;
auto originalLong = g_engfuncs.pfnWriteLong;
auto originalString = g_engfuncs.pfnWriteString;
std::vector<std::string> notices;
std::vector<int> noticeBytes;
int textMessage{};
bool privateMessage{};
bool firstByte{};

void ObserveMessages(Fixture& f)
{
    originalEnd = g_engfuncs.pfnMessageEnd;
    soundChannel = f.engine.messages.at("MPToCL");
    originalBegin = g_engfuncs.pfnMessageBegin;
    originalByte = g_engfuncs.pfnWriteByte;
    originalLong = g_engfuncs.pfnWriteLong;
    originalString = g_engfuncs.pfnWriteString;
    textMessage = f.engine.messages.at("TextMsg");
    roadMessage = f.engine.messages.at(road::Message);
    currentMessage = f.engine.messages.at(csol::WeaponCurrentMessage);
    g_engfuncs.pfnMessageBegin = [](int dest, int id, const float* origin, edict_t* to) {
        originalBegin(dest,id,origin,to);
        if (id == textMessage || id == SVC_TEMPENTITY)
        {
            privateMessage = dest == MSG_ONE && to == Fixture::active->player->edict();
            noticeBytes.clear();
        }
        firstByte = true;
        if (id == soundChannel) { soundBytes.clear(); messageDest = dest; }
        if (id == roadMessage)
        {
            Check(dest == MSG_ALL && !to, "reliable public snapshot, independent of entity visibility");
            snapshots.emplace_back();
        }
        if (id == currentMessage) gunPackets.emplace_back();
    };
    g_engfuncs.pfnWriteByte = [](int value) {
        const auto id = Fixture::active->message;
        if (id == textMessage || id == SVC_TEMPENTITY) noticeBytes.push_back(value);
        if (id == soundChannel) soundBytes.push_back(value);
        if (id == roadMessage) snapshots.back().push_back(byte(value));
        if (id == currentMessage) gunPackets.back().push_back(byte(value));
        if (id == SVC_TEMPENTITY && firstByte)
        {
            trailCount += value == TE_BEAMFOLLOW;
            blastCount += value == TE_EXPLOSION;
        }
        firstByte = false;
        originalByte(value);
    };
    g_engfuncs.pfnWriteString = [](const char* value) {
        const std::string_view text(value);
        if (text.starts_with("【补给箱】") || text.starts_with("【稀有补给】") || text.starts_with("战利品到账"))
        {
            Check(privateMessage, "only the collector gets a reliable award notice");
            if (text.starts_with("【稀有补给】"))
                Check(Fixture::active->message == SVC_TEMPENTITY && noticeBytes.size() == 11 &&
                      noticeBytes[0] == TE_TEXTMESSAGE && noticeBytes[3] == 255 &&
                      noticeBytes[4] == 215 && noticeBytes[5] == 0, "hero HUD is gold");
            else
                Check(Fixture::active->message == textMessage && noticeBytes == std::vector<int>{HUD_PRINTTALK},
                      "ordinary supply uses the collector's chat");
            notices.emplace_back(text);
        }
        originalString(value);
    };
    g_engfuncs.pfnMessageEnd = [] {
        if (Fixture::active->message == soundChannel && !soundBytes.empty() && soundBytes[0] == 15)
        {
            Check(messageDest == MSG_BROADCAST && soundBytes == std::vector<int>({15,0}),
                  "original two-byte all-player supply cue");
            ++spawnCues;
        }
        originalEnd();
    };
    g_engfuncs.pfnWriteLong = [](int value) {
        if (Fixture::active->message == roadMessage)
            for (int shift=0; shift<32; shift+=8) snapshots.back().push_back(byte(unsigned(value)>>shift));
        originalLong(value);
    };
}
void Trace(const float* start,const float* end,int,edict_t* skip,TraceResult* hit)
{
    *hit = {};
    hit->flFraction = 1;
    hit->vecEndPos = Vector(end);
    if (blockedMuzzle && skip == Fixture::active->player->edict()) {hit->fStartSolid = 1; return;}
    if (occluded && start[2] > 50 && end[2] > 0) { hit->flFraction = .5f; return; }
    if (thinRidge && start[2] > 0 && start[2] < .2f && start[2] == end[2])
    {
        hit->flFraction = .4f;
        return;
    }
    if (start[2] < 0 && end[2] < 0)
    {
        hit->pHit = Engine::At(0);
        hit->fStartSolid = 1;
        const auto span = (Vector(start)-Vector(end)).Length2D();
        hit->fAllSolid = !hole && !(seam && span > 80) && !(cornerSeam && span < 32);
        return;
    }
    if (hole || start[2] <= 0 || end[2] >= 0) return;
    hit->flFraction = start[2] / (start[2]-end[2]);
    hit->vecPlaneNormal = Vector(0,0,1);
    hit->vecEndPos = Vector(start) + (Vector(end)-Vector(start)) * hit->flFraction;
    hit->pHit = Engine::At(0);
    if (movingFloor) hit->pHit->v.classname = Engine::String("func_train");
    if (alternateSupport && (std::abs(start[0]-320) > 40 || std::abs(start[1]-320) > 40))
        hit->pHit = alternateSupport;
}
void World(Fixture& f)
{
    auto* world = Engine::At(0);
    world->v.classname = Engine::String("worldspawn");
    world->v.solid = SOLID_BSP;
    auto* player = f.player;
    player->pev->origin = Vector(320,320,36);
    player->pev->view_ofs = Vector(0,0,28);
    player->pev->mins = Vector(-16,-16,-36);
    player->pev->maxs = Vector(16,16,36);
    player->pev->max_health = 220;
    player->pev->health = 130;
    player->pev->flags |= FL_ONGROUND;
    player->m_bCanShoot = true;
    player->m_iFOV = 90;
    auto* rules = CSGameRules();
    rules->m_bFreezePeriod = FALSE;
    rules->m_bRoundTerminating = false;
    g_engfuncs.pfnAngleVectors = [](const float* v,float* a,float* b,float* c) {
        Vector x,y,z;
        AngleVectors(Vector(v),x,y,z);
        if (a) { VectorCopy(x,a); }
        if (b) { VectorCopy(y,b); }
        if (c) { VectorCopy(z,c); }
    };
    g_engfuncs.pfnTraceLine = Trace;
    g_engfuncs.pfnTraceHull = [](const float* start,const float* end,int ignore,int hull,edict_t* skip,TraceResult* hit) {
        ++hullCalls;
        if (skip == Fixture::active->player->edict() && hull == human_hull)
            Check(ignore == dont_ignore_monsters,"walking sweep includes physical blockers");
        *hit = {};
        if (occupied && start[0] == end[0] && start[1] == end[1] &&
            (std::abs(end[0]-320) > 80 || std::abs(end[1]-320) > 80)) hit->fStartSolid = 1;
        hit->flFraction = wall && (start[0] != end[0] || start[1] != end[1]) ? .25f : 1.f;
        hit->vecEndPos = Vector(start) + (Vector(end)-Vector(start)) * hit->flFraction;
    };
    g_engfuncs.pfnPointContents = [](const float* p) {
        if (p[2] < 0)
        {
            const float dx = p[0]-320, dy = p[1]-320;
            const float distance = dx*dx + dy*dy;
            return hiddenSeam && distance >= 51*51 && distance <= 53*53 ? CONTENTS_EMPTY : CONTENTS_SOLID;
        }
        return unsafeFloor && p[2] < 2 && (std::abs(p[0]-320) > 40 || std::abs(p[1]-320) > 40)
            ? CONTENTS_LAVA : CONTENTS_EMPTY;
    };
    g_engfuncs.pfnPrecacheSound = [](const char* path) {
        if (!std::strcmp(path,"zombi/zombi_box.wav")) ++precachedCues;
        return 1;
    };
    g_engfuncs.pfnFindEntityInSphere = [](edict_t* previous,const float* at,float radius) {
        for (int i=previous?Engine::Index(previous)+1:1; i<Engine::self->nextEntity; ++i)
        {
            auto* ed = Engine::At(i);
            if (!ed->free && (ed->v.origin-Vector(at)).LengthSquared() <= radius*radius) return ed;
        }
        return Engine::At(0);
    };
    g_engfuncs.pfnRandomLong = [](int32 low,int32 high) -> int32 {
        if (low == 1 && high == 100 && startRoll) { ++startDraws; return startRoll; }
        if (low == 45 && high == 80) return delay;
        if (low == 1 && high <= 4 && rewardRoll) return std::min(int(high),rewardRoll);
        if (low == 0 && high > 0 && weaponRoll) return std::min(int(high),weaponRoll);
        return low;
    };
    g_engfuncs.pfnPrecacheEvent = [](int,const char* path) -> unsigned short {
        eventNames.emplace_back(path);
        return static_cast<unsigned short>(eventNames.size());
    };
    g_engfuncs.pfnPlaybackEvent = [](int flags, const edict_t* source,unsigned short event,float,
                                    float*,float*,float,float,int,int,int,int) {
        Require(event && event <= eventNames.size(),"registered fire event");
        Check(source == Fixture::active->player->edict() && flags == FEV_NOTHOST,"predicted local event isolated");
        fired.push_back(eventNames.at(event-1));
    };
    originalEmit = g_engfuncs.pfnEmitSound;
    g_engfuncs.pfnEmitSound = [](edict_t* ed, int channel, const char* name, float volume,
                               float attenuation, int flags, int pitch) {
        if (!std::strcmp(name,"zombi/Get_Box.wav"))
        {
            Check(ed == Fixture::active->player->edict() && channel == CHAN_ITEM &&
                  volume == 1 && attenuation == .8f && !flags && pitch == 100,
                  "confirmed pickup uses original recipient, channel and sound parameters");
            ++pickupCues;
        }
        originalEmit(ed, channel, name, volume, attenuation, flags, pitch);
    };
    f.engine.onSound = [](edict_t*,const char* name) {
        if (!std::strcmp(name,arm::LauncherSound)) ++launchCount;
    };
}

void Load(Fixture& f,const fs::path& root)
{
    const auto media = root/"arms";
    for (const auto& file : fs::recursive_directory_iterator(media))
        if (file.is_regular_file())
            f.engine.files[file.path().lexically_relative(media).generic_string()] = rebuy_test::Read(file.path());
    // Exercise the extended registry even when a short fixture otherwise fits
    // entirely below the native array bound.
    for (int i=0; i<MAX_AMMO_SLOTS; ++i)
    {
        const auto name = Engine::String(("supply_test_ammo_"+std::to_string(i)).c_str());
        AddAmmoNameToAmmoRegistry(STRING(name));
    }
    const auto texture = "models/texture/#128125MP7A1_PW.bmp";
    const auto missing = f.engine.files.extract(texture);
    Require(!missing.empty(),"real material dependency");
    CSOL_PrecacheScenarioArms();
    Check(!CSOL_ScenarioArmsReady() && eventNames.empty(),"incomplete material group fails before registration");
    f.engine.files.emplace(texture,missing.mapped());
    const auto flash = f.engine.files.extract(arm::SvdMuzzleSprite);
    Require(!flash.empty(),"real SVD EX muzzle sprite");
    CSOL_PrecacheScenarioArms();
    Check(!CSOL_ScenarioArmsReady() && eventNames.empty(),"missing launcher muzzle fails before registration");
    f.engine.files.emplace(arm::SvdMuzzleSprite,flash.mapped());
    auto& model = f.engine.files.at(arm::Find(arm::Svd)->viewModel);
    model.back() ^= 1;
    CSOL_PrecacheScenarioArms();
    Check(!CSOL_ScenarioArmsReady() && eventNames.empty(),"changed studio binary fails before registration");
    model.back() ^= 1;
    const auto waterTexture = f.engine.files.extract("models/texture/#252242watergun_p.bmp");
    Require(!waterTexture.empty(),"real WaterGun texture");
    CSOL_PrecacheScenarioArms();
    Check(CSOL_ScenarioArmsReady() && !CSOL_ScenarioArmReady(arm::WaterGun) && eventNames.size()==5,
          "missing WaterGun texture must leave opening weapons intact");
    f.engine.files.emplace(waterTexture.key(),waterTexture.mapped());
    eventNames.clear();
    auto& waterModel = f.engine.files.at(arm::Find(arm::WaterGun)->viewModel);
    waterModel.back() ^= 1;
    CSOL_PrecacheScenarioArms();
    Check(CSOL_ScenarioArmsReady() && !CSOL_ScenarioArmReady(arm::WaterGun) && eventNames.size()==5,
          "invalid WaterGun model rejected independently");
    waterModel.back() ^= 1;
    eventNames.clear();
    CSOL_PrecacheScenarioArms();
    if (!CSOL_ScenarioArmsReady())
        for (const auto& e : f.engine.events) if (e.starts_with("alert:")) std::cerr << e << '\n';
    Require(CSOL_ScenarioArmsReady() && CSOL_ScenarioArmReady(arm::WaterGun) && eventNames.size() == 6,
            "four factories and six fire events precached");
    for (const auto& g : arm::Weapons)
    {
        const auto* info = CSOL_ItemInfo(g.id);
        Require(info && info->iMaxClip == g.clip && info->iMaxAmmo1 == g.reserve &&
            !std::strcmp(info->pszName,g.classname),"complete weapon definition");
    }
    Check(CBasePlayer::GetAmmoIndex("h2o") >= MAX_AMMO_SLOTS,"WaterGun uses distinct extended ammo");
    Check(CBasePlayer::GetAmmoIndex("46mm") >= MAX_AMMO_SLOTS,"46mm actually in extended ammo storage");
    auto& cue = f.engine.files.at("sound/zombi/zombi_box.wav");
    Require(cue.size() == 74034,"original supply sound loaded from the staged resources");
    cue.back() ^= 1;
    CCSOLScenarioDrops::Precache();
    Check(!f.engine.messages.contains(road::Message) && !precachedCues,"changed sound blocks incomplete supply registration");
    cue.back() ^= 1;
    const auto missingSound = f.engine.files.extract(road::SoundFile);
    CCSOLScenarioDrops::Precache();
    Check(!f.engine.messages.contains(road::Message) && !precachedCues,"missing sound cannot silently enable supplies");
    f.engine.files.emplace(road::SoundFile,missingSound.mapped());
    CCSOLScenarioDrops::Precache();
    Require(f.engine.messages.contains(road::Message) && precachedCues == 1,"sound precached before public road message");
    ObserveMessages(f);
}

CBasePlayerWeapon& Primary(Fixture& f,int id)
{
    auto* w = dynamic_cast<CBasePlayerWeapon*>(f.player->m_rgpPlayerItems[PRIMARY_WEAPON_SLOT]);
    Require(w && w->m_iId == id && CSOL_ScenarioArm(*w) && w->m_pPlayer == f.player &&
        w->pev->owner == f.player->edict() && !w->m_pNext,"single owned scenario primary");
    return *w;
}
void Open(Fixture& f,int id)
{
    int pick = id == arm::AK ? 45 : id == arm::DualMP7 ? 90 : 91;
    auto& p = *f.player;
    p.pev->netname = Engine::String("supply fixture");
    CSOL_PrecacheCharacters();
    // Select a catalog entry through the same public path as trap_fixture.
    // Exercise all grants, input and touches as a human CT.
    p.pev->flags |= FL_FAKECLIENT;
    Require(CSOL_EnsureScenarioBotCharacter(&p,f.runtime->session->Map().EntityAccess()),"select a valid character class");
    p.pev->flags &= ~FL_FAKECLIENT;
    Require(!CSOL_ScenarioPrepareSpawn(*CSGameRules(),p),"real scenario player spawn preparation");
    startRoll = pick;
    Require(CSOL_ScenarioGiveDefaultPrimary(p) == CSOLScenarioDefaultPrimary::Granted,"deferred opening admitted");
    Check(!p.m_rgpPlayerItems[PRIMARY_WEAPON_SLOT],"no transient K3 before random draw");
    CSOL_ScenarioFinishDefaultEquipment(p);
    auto& w = Primary(f,id);
    Check(w.m_iClip == arm::Find(id)->clip && w.iMaxClip() == w.m_iClip && p.m_pActiveItem == &w,
          "draw granted full active weapon");
    Check(CSOL_SvdGrenades(w) == (id == arm::Svd ? 60 : -1),"private launcher count belongs to SVD only");
    Check(p.m_iAccount == 16000 && f.debits.empty(),"opening is free");
    CSOL_ScenarioFinishDefaultEquipment(p);
    Check(startDraws == 1 && &Primary(f,id) == &w,"duplicate tail cannot reroll a start");
    startRoll = 0;
    // End the controlled preparation period without running a full map.
    struct Match : CHalfLifeMultiplay
    {
        static void Begin(CHalfLifeMultiplay& rules) { rules.*(&Match::m_bGameStarted) = true; }
    };
    Match::Begin(*CSGameRules());
    Require(CSGameRules()->IsGameStarted(),"controlled match in progress");
}
void VerifyPacket(Fixture& f,CBasePlayerWeapon& w,int secondary)
{
    auto& p = *f.player;
    const int reserve = CSOL_AmmoCount(p,w.m_iPrimaryAmmoType);
    p.m_fWeapon = FALSE;
    CSOL_UpdateWeaponInventory(&p);
    csol::WeaponCurrent current;
    Require(!gunPackets.empty() && csol::DecodeWeaponCurrent(std::as_bytes(std::span(gunPackets.back())),current),
            "current weapon message delivered");
    Check(current.id == w.m_iId && current.clip == w.m_iClip && current.secondary == secondary &&
          current.reserve == reserve,"reliable ammo state");
    clientdata_t cd{};
    g_engfuncs.pfnGetPhysicsInfoString = [](const edict_t*) { return ""; };
    f.engine.api.pfnUpdateClientData(p.edict(),1,&cd);
    Check(cd.m_iId == w.m_iId && cd.vuser4.y == reserve &&
        (w.m_iPrimaryAmmoType < MAX_AMMO_SLOTS || cd.vuser4.x == -1),"stock-safe prediction reserve");
    std::array<weapon_data_t,MAX_WEAPONS> data{};
    Require(f.engine.api.pfnGetWeaponData(p.edict(),data.data()) == 1,"server prediction snapshot");
    Check(data[0].m_iId == w.m_iId && data[0].m_iClip == w.m_iClip && data[0].iuser1 == secondary,
          "real active weapon snapshot retains launch rounds");
}

// The reliable inventory and the active prediction snapshot must agree even
// when the real ammo name was registered beyond the stock player array.
void BalrogAmmo(Fixture& f)
{
    struct Spec { const char* name; int id, price, rounds, reserve; };
    constexpr Spec guns[]{
        {"weapon_balrog1",191,90,10,50}, {"weapon_balrog1b",244,90,10,50},
        {"weapon_balrog3",195,20,30,120}, {"weapon_balrog3b",245,20,30,120},
        {"weapon_balrog5",177,200,30,240}, {"weapon_balrog5b",243,200,30,240},
        {"weapon_balrog7",172,200,30,240}, {"weapon_balrog7b",242,200,30,240},
        {"weapon_balrog11",203,130,8,32}
    };
    auto& p = *f.player;
    g_engfuncs.pfnGetPhysicsInfoString = [](const edict_t*) { return ""; };
    const auto infoKey = g_engfuncs.pfnInfoKeyValue;
    const auto packet = [&] {
        clientdata_t cd{};
        f.engine.api.pfnUpdateClientData(p.edict(),1,&cd);
        return cd;
    };
    for (const auto& spec : guns)
    {
        auto* ed = Engine::Create(Engine::String(spec.name));
        auto* w = dynamic_cast<CBasePlayerWeapon*>(CBaseEntity::Instance(ed));
        Require(w != nullptr, "actual Balrog factory");
        w->CBasePlayerWeapon::Spawn();
        ItemInfo info{};
        Require(w->CSPlayerItem()->GetItemInfo(&info) && info.iId == spec.id && info.pszAmmo1 &&
                info.iMaxAmmo1 == spec.reserve && CSOL_RegisterItemInfo(info), "registered Balrog identity and ammo");
        AddAmmoNameToAmmoRegistry(info.pszAmmo1);
        const int index = CBasePlayer::GetAmmoIndex(info.pszAmmo1);
        Require(index > 0 && index < CSOL_AmmoSlotCount(), "registered ammo slot");
        w->m_iPrimaryAmmoType = index;
        w->m_pPlayer = &p;
        w->pev->owner = p.edict();
        w->m_iClip = info.iMaxClip;
        const int slot = w->iItemSlot();
        auto* previous = p.m_rgpPlayerItems[slot];
        auto* active = p.m_pActiveItem;
        p.m_rgpPlayerItems[slot] = p.m_pActiveItem = w;
        int price{}, count{};
        Check(CSOL_AmmoPurchase(spec.id,price,count) && price == spec.price && count == spec.rounds,
              "base and blue editions use the original ammo purchase record");
        CSOL_SetAmmoCount(p,index,0);
        const int before = p.m_iAccount;
        Check(BuyGunAmmo(&p,w,false) && CSOL_AmmoCount(p,index) == spec.rounds &&
              p.m_iAccount == before-spec.price, "real buy grants one pack and charges exactly once");
        for (int amount : {0,1,spec.rounds,spec.reserve,317})
        {
            CSOL_SetAmmoCount(p,index,amount);
            p.m_fWeapon = FALSE;
            CSOL_UpdateWeaponInventory(&p);
            csol::WeaponCurrent reliable;
            Require(!gunPackets.empty() && csol::DecodeWeaponCurrent(std::as_bytes(std::span(gunPackets.back())),reliable),
                    "decoded inventory reserve");
            const auto cd = packet();
            Check(reliable.id == spec.id && reliable.reserve == amount && cd.m_iId == spec.id &&
                  cd.vuser4.y == amount && cd.vuser4.x == (index < MAX_AMMO_SLOTS ? index : -1),
                  "wire reserve including upgraded values agrees with prediction, native array remains bounded");
        }
        // Some map load orders register the real ammo name before the
        // stock array fills. Also exercise the same active weapon with
        // a late-registered slot without corrupting the live name table.
        const auto late = Engine::String(("late_ammo_" + std::to_string(spec.id)).c_str());
        const int extra = AddAmmoNameToAmmoRegistry(STRING(late));
        Require(extra >= MAX_AMMO_SLOTS && extra < CSOL_AmmoSlotCount(), "late ammo is extended");
        w->m_iPrimaryAmmoType = extra;
        for (int amount : {0,1,spec.rounds,spec.reserve,317})
        {
            CSOL_SetAmmoCount(p,extra,amount);
            const auto cd = packet();
            Check(cd.m_iId == spec.id && cd.vuser4.x == -1 && cd.vuser4.y == amount,
                  "extended reserve works for each active Balrog, independent of precache order");
        }
        {
            g_engfuncs.pfnInfoKeyValue = [](char*,const char*) -> char* { return const_cast<char*>(""); };
            const auto blocked = packet();
            Check(!blocked.m_iId && blocked.vuser4.x == -1 && !blocked.vuser4.y, "stock recipient receives no extension");
            g_engfuncs.pfnInfoKeyValue = infoKey;
            w->m_iPrimaryAmmoType = CSOL_AmmoSlotCount();
            Check(!packet().vuser4.y, "past-the-end ammo index has no reserve");
            w->m_iPrimaryAmmoType = -1;
            Check(!packet().vuser4.y, "negative ammo index has no reserve");
        }
        p.m_rgpPlayerItems[slot] = previous;
        p.m_pActiveItem = active;
    }
}

void AmmoAndSwitch(Fixture& f,int id)
{
    auto& p = *f.player;
    auto& w = Primary(f,id);
    const auto& spec = *arm::Find(id);
    const int secondary = id == arm::Svd ? 60 : 0;
    CSOL_SetAmmoCount(p,w.m_iPrimaryAmmoType,spec.reserve);
    VerifyPacket(f,w,secondary);
    for (int i=0; i<spec.clip; ++i)
    {
        if (id == arm::WaterGun && !i)
        {
            p.pev->button = IN_ATTACK | IN_ATTACK2;
            w.m_flNextPrimaryAttack = w.m_flNextSecondaryAttack = p.m_flNextAttack = -.001f;
            w.ItemPostFrame();
            p.pev->button = 0;
        }
        else w.PrimaryAttack();
        Check(w.m_iClip == spec.clip-1-i && w.m_flNextPrimaryAttack == UTIL_WeaponTimeBase()+spec.cycle,
              "one round and exact cycle");
        Check(fired.size() == std::size_t(i+1) &&
              fired.back() == (id == arm::DualMP7 && (i&1) ? spec.secondEvent : spec.event),
              "matching primary and alternating event");
    }
    Check(CSOL_SvdGrenades(w) == (secondary ? 60 : -1),"primary fire cannot spend grenades");
    VerifyPacket(f,w,secondary);
    w.m_flNextPrimaryAttack = w.m_flNextSecondaryAttack = -.001f;
    p.pev->button = 0;
    w.Reload();
    Check(w.m_fInReload && p.m_flNextAttack == UTIL_WeaponTimeBase()+spec.reload,"native reload started");
    if (id == arm::WaterGun) Check(w.m_iShotsFired==0 && w.m_flAccuracy==0,"WaterGun reload resets accuracy");
    p.m_flNextAttack = -.001f;
    w.ItemPostFrame();
    Check(!w.m_fInReload && w.m_iClip == spec.clip && CSOL_AmmoCount(p,w.m_iPrimaryAmmoType) == spec.reserve-spec.clip,
          "native reload applies full clip including extended reserve");
    VerifyPacket(f,w,secondary);
    if (id == arm::AK)
    {
        w.SecondaryAttack(); Check(p.m_iFOV == 55,"zoom enters");
        w.SecondaryAttack(); Check(p.m_iFOV == 90,"zoom exits");
    }
    if (id == arm::Svd)
    {
        Require(CSOL_RestoreSvdGrenades(w,17),"partial launcher state");
        Check(!CSOL_RestoreSvdGrenades(w,-1) && !CSOL_RestoreSvdGrenades(w,61),"invalid launcher state rejected");
        w.m_iClip = 12;
        p.m_flNextAttack = w.m_flNextPrimaryAttack = w.m_flNextSecondaryAttack = -.001f;
        w.Reload();
        Require(w.m_fInReload,"partial reload admitted");
        p.m_flNextAttack = -.001f;
        w.ItemPostFrame();
        Check(!w.m_fInReload && w.m_iClip == 45 && CSOL_AmmoCount(p,w.m_iPrimaryAmmoType) == 12 &&
              CSOL_SvdGrenades(w) == 17,"reload moves only 33 primary rounds and grants no grenades");
        VerifyPacket(f,w,17);
        w.Holster(); Require(w.Deploy() && CSOL_SvdGrenades(w) == 17,"no free grenades on deploy");
    }
    const int left = CSOL_SvdGrenades(w);
    const int ammo = CSOL_AmmoCount(p,w.m_iPrimaryAmmoType);
    const auto saved = p.m_rebuyStruct;
    const int removed = f.removes;
    const int next = id == arm::AK ? arm::DualMP7 : arm::AK;
    f.rejectDeployId = next;
    Check(!CSOL_DeliverScenarioWeapon(&p,next) && f.removes > removed,"force real rollback after displacement");
    Check(&Primary(f,id) == &w && p.m_pActiveItem == &w && w.pev->aiment == p.edict() &&
          w.pev->movetype == MOVETYPE_FOLLOW,"old entity reattached and active");
    Check(CSOL_AmmoCount(p,w.m_iPrimaryAmmoType) == ammo && w.m_iClip == spec.clip && CSOL_SvdGrenades(w) == left,
          "rollback restores both ammunition stores");
    Check(rebuy_test::Equal(saved,p.m_rebuyStruct) && f.debits.empty(),"no rebuy or money effects on failure");
    f.rejectDeployId = 0;
    Require(CSOL_DeliverScenarioWeapon(&p,next),"success after rejected deploy");
    Check(&Primary(f,next) == p.m_pActiveItem && !CSOL_HasWeapon(&p,id),"success replaces just the original weapon");
}

class WaterTarget final : public CBaseEntity
{
public:
    int count{};
    float damage{};
    void TraceAttack(entvars_t* owner,float amount,Vector,TraceResult*,int type) override
    {
        Check(owner == Fixture::active->player->pev && (type & DMG_BULLET),"player-owned bullet");
        ++count;
        damage=amount;
    }
};
edict_t* waterTarget{};
float distanceToTarget{};
void WaterGun(Fixture& f)
{
    auto& p=*f.player;
    p.m_signals.Signal(SIGNAL_BUY);p.m_signals.Update();
    int price{},rounds{};
    Require(CSOL_AmmoPurchase(arm::WaterGun,price,rounds) && price==20 && rounds==30,"h2o ammo quote");
    const auto pool=CSOL_SupplyGuns(p);
    Check(std::count(pool.ids.begin(),pool.ids.begin()+pool.count,arm::WaterGun)==1,"one eligible supply entry");
    p.m_iAccount=1999;
    f.Buy(1,arm::WaterGun);
    Check(f.Last().result==csol::buy::Result::Insufficient && p.m_iAccount==1999 && !CSOL_HasWeapon(&p,arm::WaterGun),
          "no delivery or loss of money without sufficient cash");
    p.m_iAccount=16000;
    f.Buy(2,arm::WaterGun);
    Require(f.Last().result==csol::buy::Result::Success && p.m_iAccount==14000,"purchase WaterGun at HW price");
    auto& w=Primary(f,arm::WaterGun);
    Check(w.m_iClip==40 && w.iMaxClip()==40 && w.GetMaxSpeed()==250 && w.m_iPrimaryAmmoType==CBasePlayer::GetAmmoIndex("h2o"),
          "WaterGun factory has its own ammo, speed and clip");
    const auto type=csol::scenario::enchant::ClassifyScenarioEnchantWeapon(w);
    Check(type.hand==1 && type.category==3,"WaterGun primary SMG enchantment");
    Check(f.debits==std::vector<int>{-2000},"one purchase debit");
    f.debits.clear();
    waterTarget=f.engine.Reserve(f.engine.nextEntity,"water_target");
    auto* target=GetClassPtr<CCSEntity>(reinterpret_cast<WaterTarget*>(&waterTarget->v));
    target->pev->takedamage=DAMAGE_YES;
    g_engfuncs.pfnTraceTexture=[](edict_t*,const float*,const float*) -> const char* { return "CONCRETE"; };
    g_engfuncs.pfnTraceLine=[](const float* start,const float* end,int flags,edict_t* skip,TraceResult* hit){
        if (skip!=Fixture::active->player->edict() || (Vector(end)-Vector(start)).Length()<8190.f)
            return Trace(start,end,flags,skip,hit);
        *hit={};
        hit->pHit=waterTarget;
        hit->flFraction=distanceToTarget/8192.f;
        hit->vecEndPos=Vector(start)+(Vector(end)-Vector(start))*hit->flFraction;
    };
    for (const auto& [distance, expected] : {std::pair{1,69},std::pair{500,56},std::pair{1000,44}})
    {
        const int hits=target->count;
        distanceToTarget=float(distance);
        w.PrimaryAttack();
        Check(target->count==hits+1 && target->damage==expected,"one authoritative hit at original falloff");
        std::cout<<"watergun distance "<<distance<<" damage "<<target->damage<<" hits "<<target->count-hits<<std::endl;
    }
    g_engfuncs.pfnTraceLine=Trace;
    Engine::Remove(waterTarget);waterTarget=nullptr;
    CSOL_SetAmmoCount(p,w.m_iPrimaryAmmoType,37);
    CSOL_ChapterCarryCapture(*f.runtime);
    Require(CSOL_ChapterCarryPending(p),"capture WaterGun");
    CSOL_ChapterCarryRestore(*f.runtime,p,true);
    auto& restored=Primary(f,arm::WaterGun);
    Check(restored.m_iClip==40 && CSOL_AmmoCount(p,restored.m_iPrimaryAmmoType)==37 &&
          !CSOL_ChapterCarryPending(p),"WaterGun survives chapter with correct reserve");
    Check(p.m_iAccount==14000 && f.debits==std::vector<int>{0},"chapter restoration only refreshes the money HUD");
    f.debits.clear();
    fired.clear();
    AmmoAndSwitch(f,arm::WaterGun);
}

class BlastTarget final : public CBaseEntity
{
public:
    int hits{};
    float damage{};
    entvars_t* lastAttacker{};
    entvars_t* lastInflictor{};
    Vector BodyTarget(const Vector&) override { return pev->origin; }
    BOOL TakeDamage(entvars_t* inflictor,entvars_t* attacker,float amount,int type) override
    {
        ++hits;
        damage = amount;
        lastAttacker = attacker;
        lastInflictor = inflictor;
        Check(type == 0x01000000,"rocket damage type");
        return TRUE;
    }
};

void Launcher(Fixture& f)
{
    auto& w = Primary(f,arm::Svd);
    auto& p = *f.player;
    const auto* gun = arm::Find(arm::Svd);
    blockedMuzzle = true; w.SecondaryAttack(); blockedMuzzle = false;
    Check(CSOL_SvdGrenades(w) == 60 && fired.empty(),"failed launch does not spend a round");
    p.m_bCanShoot = false; w.SecondaryAttack(); p.m_bCanShoot = true;
    Check(CSOL_SvdGrenades(w) == 60 && fired.empty(),"no round before attack permission");
    w.m_iClip = 0;
    CSOL_SetAmmoCount(p,w.m_iPrimaryAmmoType,0);
    p.m_flNextAttack = -.001f;
    p.pev->button = IN_ATTACK2;
    auto* targetEdict = f.engine.Reserve(f.engine.nextEntity,"supply_blast_target");
    auto* target = GetClassPtr<CCSEntity>(reinterpret_cast<BlastTarget*>(&targetEdict->v));
    target->pev->takedamage = DAMAGE_YES;
    for (int i=0; i<60; ++i)
    {
        const int next = f.engine.nextEntity;
        w.m_flNextPrimaryAttack = w.m_flNextSecondaryAttack = -.001f;
        w.ItemPostFrame();
        Require(f.engine.nextEntity == next+1 && fired.size() == std::size_t(i+1) && fired.back() == gun->secondEvent,
                "one native item frame produces one rocket and one fire event");
        auto* ed = Engine::At(next);
        Require(FClassnameIs(&ed->v,arm::SvdGrenadeClassname) && ed->v.owner == p.edict() &&
                ed->v.dmg == 5800 && ed->v.movetype == MOVETYPE_BOUNCE && ed->v.gravity == .5f,
                "live rocket identity, damage, launch and gravity");
        Check(CSOL_SvdGrenades(w) == 59-i && w.m_iClip == 0 && !w.m_fInReload &&
              w.m_flNextSecondaryAttack == UTIL_WeaponTimeBase()+.3f && w.m_flNextPrimaryAttack == w.m_flNextSecondaryAttack,
              "single independent launcher debit and paired deadlines");
        VerifyPacket(f,w,59-i);
        p.pev->button = IN_ATTACK2;
        w.ItemPostFrame();
        Check(CSOL_SvdGrenades(w) == 59-i && f.engine.nextEntity == next+1,"cooldown suppresses additional shots");
        p.pev->button = IN_ATTACK2;
        auto* entity = CBaseEntity::Instance(ed);
        entity->Touch(&p);
        Check(!(ed->v.flags & FL_KILLME),"launcher ignores its owner");
        gpGlobals->time += .1f;
        entity->Think();
        ed->v.origin = Vector(1000,1000,32);
        // Alternating point-blank, half-radius and boundary impacts exercise
        // real target discovery, attribution, falloff and one-shot retirement.
        const int range = (i%3)*(arm::BlastRadius/2);
        target->pev->origin = ed->v.origin + Vector(float(range),0,1);
        const int priorHits = target->hits;
        entity->Touch(nullptr);
        if (range == arm::BlastRadius)
            Check(target->hits == priorHits,"no damage at the outer radius");
        else
            Check(target->hits == priorHits+1 && target->lastAttacker == p.pev && target->lastInflictor == &ed->v &&
                  std::abs(target->damage-(range ? 2900.f : 5800.f)) < .01f,
                  "one attributed blast, 5800 at center and 2900 at half radius");
        Check((ed->v.flags & FL_KILLME) && blastCount == 2*(i+1) && trailCount == i+1,
              "trail and two impact layers retire the rocket");
        Engine::Remove(ed);
        gpGlobals->time += .2f;
    }
    w.m_flNextPrimaryAttack = w.m_flNextSecondaryAttack = -.001f;
    w.ItemPostFrame();
    Check(!CSOL_SvdGrenades(w) && fired.size() == 60 && launchCount == 60 && !w.m_fInReload,"no 61st launch");
    Check(target->hits == 40,"twenty hits in each damaging band, none at boundary");
    Engine::Remove(targetEdict);
}
void Carry(Fixture& f)
{
    auto& p = *f.player;
    for (const int count : {17,0})
    {
        auto& gun = Primary(f,arm::Svd);
        Require(CSOL_RestoreSvdGrenades(gun,count),"carry source launcher");
        CSOL_SetAmmoCount(p,gun.m_iPrimaryAmmoType,37);
        CSOL_ChapterCarryCapture(*f.runtime);
        Require(CSOL_ChapterCarryPending(p),"actual player snapshot captured");
        CSOL_ChapterCarryRestore(*f.runtime,p,true);
        auto& restored = Primary(f,arm::Svd);
        Check(CSOL_SvdGrenades(restored) == count && restored.m_iClip == 45 &&
              CSOL_AmmoCount(p,restored.m_iPrimaryAmmoType) == 37 && !CSOL_ChapterCarryPending(p),
              "chapter retains partial or empty launcher and reserve with full 45-round primary");
    }
}

std::vector<edict_t*> Boxes()
{
    std::vector<edict_t*> list;
    for (int i=5; i<Engine::self->nextEntity; ++i)
    {
        auto* ed = Engine::At(i);
        if (!ed->free && !(ed->v.flags & FL_KILLME) && FClassnameIs(&ed->v,"csol_road_supply"))
            list.push_back(ed);
    }
    return list;
}
void Counts(Fixture& f,std::size_t count)
{
    const auto items = Boxes();
    Require(items.size() == count && !snapshots.empty(),"world count and public marker snapshot exist");
    const auto& bytes = snapshots.back();
    road::Snapshot packet;
    Require(packet.Read(bytes.data(),int(bytes.size())) && packet.count == count,"actual reliable packet decodes");
    for (auto* ed : items)
    {
        const auto match = [&](const road::Point& pos) {
            return (Vector(pos.data())-ed->v.origin).Length() < .25f;
        };
        Check(ed->v.solid == SOLID_TRIGGER && !ed->v.owner && std::any_of(packet.boxes.begin(),
            packet.boxes.begin()+count,match),"public trigger has a matching marker");
    }
}
std::string DirectedNavigation()
{
    csol::scenario::NavigationFile nav;
    nav.areas = {nav_loader_test::Area(1,320,320,0,72),
                 nav_loader_test::Area(2,464,320,0,72),
                 nav_loader_test::Area(3,176,320,0,72),
                 nav_loader_test::Area(4,0,0,0,100)};
    nav.areas[1].connections[WEST].push_back(1);
    return nav_loader_test::Encode(nav);
}

void Routes(Fixture& f)
{
    auto& drops = *f.runtime->drops;
    auto& p = *f.player;
    const auto& world = f.runtime->session->ScenarioNavigation()->World();
    const Vector a(320,320,1), b(464,320,1), c(176,320,1);
    auto* here = world.AreaAt(a,18);
    auto* east = world.AreaAt(b,18);
    auto* west = world.AreaAt(c,18);
    Require(here && east && west && here != east && here != west &&
            !world.CanWalkTo(here,east,b) && world.CanWalkTo(east,here,a) &&
            !world.CanWalkTo(here,west,c),"real directed and disconnected NAV fixture");
    p.pev->v_angle.y = 0;
    drops.UpdateSupplies(true);
    Check(Boxes().empty() && !spawnCues,"one-way backwards, clear geometry alone cannot place");
    p.pev->v_angle.y = 180;
    gpGlobals->time += 1;
    drops.UpdateSupplies(true);
    Check(Boxes().empty() && !spawnCues,"unlinked area visible on same floor cannot place");
    p.pev->origin.x = 464;
    gpGlobals->time += 1;
    drops.UpdateSupplies(true);
    Counts(f,1);
    Check(spawnCues == 1 && std::abs(Boxes()[0]->v.origin.x-320) < .1f,
          "the same route in the allowed direction reaches the box and sounds once");
    drops.UpdateSupplies(false);
}

void Clock(Fixture& f)
{
    auto& drops = *f.runtime->drops;
    auto& p = *f.player;
    Require(drops.Active() && f.runtime->session->ScenarioNavigation()->World().AreaAt(Vector(464,320,1),36),
            "actual navigation covers the test lane");
    drops.UpdateSupplies(false);
    Check(Boxes().empty(),"no supply during preparation");
    wall = true; drops.UpdateSupplies(true);
    const auto queries = hullCalls;
    Check(queries && Boxes().empty(),"wall prevents the first placement");
    for (int i=0; i<64; ++i) drops.UpdateSupplies(true);
    Check(queries == hullCalls,"no per-frame search after a blocked path");
    wall = false; hole = true; gpGlobals->time += 1;
    drops.UpdateSupplies(true); Check(Boxes().empty(),"no unsupported box");
    hole = false;
    const auto refuse = [&](bool& flag, const char* reason) {
        flag = true;
        gpGlobals->time += 1;
        drops.UpdateSupplies(true);
        Check(Boxes().empty() && spawnCues == 0,reason);
        flag = false;
    };
    refuse(seam,"a gap between otherwise valid sample points interrupts the ground trace");
    refuse(cornerSeam,"a narrow floor cut under the crate interrupts a diagonal");
    refuse(hiddenSeam,"all-solid trace can stop at a BSP split before the actual cut");
    refuse(thinRidge,"a narrow raised brush interrupts a flat run");
    alternateSupport = f.engine.Reserve(f.engine.nextEntity++,"func_wall");
    alternateSupport->v.solid = SOLID_BSP;
    gpGlobals->time += 1;
    drops.UpdateSupplies(true);
    Check(Boxes().empty() && !spawnCues,"separate floor brush cannot mask a seam");
    Engine::Remove(alternateSupport);
    alternateSupport = nullptr;
    refuse(unsafeFloor,"hazard between player and box");
    refuse(movingFloor,"moving platform never supports a static crate");
    Engine::At(0)->v.classname = Engine::String("worldspawn");
    refuse(occupied,"destination must fit the standing player hull");
    refuse(occluded,"blocked eye trace cannot announce a box");
    p.pev->origin.z += 128;
    gpGlobals->time += 1; drops.UpdateSupplies(true);
    Check(Boxes().empty() && spawnCues == 0,"wrong floor cannot bind a lower area");
    p.pev->origin.z -= 128;
    p.pev->flags &= ~FL_ONGROUND;
    gpGlobals->time += 1; drops.UpdateSupplies(true);
    Check(Boxes().empty() && spawnCues == 0,"airborne player cannot lead a spawn");
    p.pev->flags |= FL_ONGROUND;
    const auto create = g_engfuncs.pfnCreateNamedEntity;
    g_engfuncs.pfnCreateNamedEntity = [](int) -> edict_t* { return nullptr; };
    gpGlobals->time += 1; drops.UpdateSupplies(true);
    Check(Boxes().empty() && !spawnCues,"engine refused creation, no spawn sound");
    g_engfuncs.pfnCreateNamedEntity = create;
    gpGlobals->time += 1; delay = road::MinInterval;
    drops.UpdateSupplies(true); Counts(f,1);
    Check(spawnCues == 1,"first successful spawn makes exactly one sound");
    Check(Boxes()[0]->v.origin.x > p.pev->origin.x && Boxes()[0]->v.origin.z == 0,"in front and on floor");
    p.pev->v_angle.y = 90;
    gpGlobals->time += road::MinInterval - .5f; drops.UpdateSupplies(true); Counts(f,1);
    delay = road::MaxInterval; gpGlobals->time += .5f; drops.UpdateSupplies(true); Counts(f,2);
    p.pev->v_angle.y = 180;
    gpGlobals->time += road::MaxInterval - .5f; drops.UpdateSupplies(true); Counts(f,2);
    gpGlobals->time += .5f; drops.UpdateSupplies(true); Counts(f,3);
    for (float yaw : {270.f, 45.f, 135.f, 225.f})
    {
        p.pev->v_angle.y = yaw;
        const auto expected = Boxes().size() + 1;
        gpGlobals->time += 80;
        drops.UpdateSupplies(true);
        Counts(f,expected);
    }
    Check(snapshots.back().size() == 85 && spawnCues == 7,"seven crates and seven cues");
    const int before = hullCalls;
    gpGlobals->time += 180; drops.UpdateSupplies(true); Counts(f,7);
    Check(before == hullCalls && spawnCues == 7,"full scene has no search, queued spawns or extra sound");
    const auto updates = snapshots.size();
    drops.RefreshSupplyMarkers(); drops.UpdateSupplies(true); Counts(f,7);
    Check(snapshots.size() == updates+1 && spawnCues == 7,"marker resync never replays the cue");
    const auto boxes = Boxes();
    auto claim = [&](edict_t* box, int left) {
        Primary(f,arm::Svd).m_iClip = 1;
        rewardRoll = 1;
        CBaseEntity::Instance(box)->Touch(&p);
        Require(box->v.flags & FL_KILLME, "every supply slot accepts a pickup");
        drops.UpdateSupplies(true);
        Counts(f,left);
        Engine::Remove(box);
    };
    claim(boxes[3],6);
    p.pev->v_angle.y = 315;
    gpGlobals->time += 79.5f; drops.UpdateSupplies(true); Counts(f,6);
    gpGlobals->time += .5f; drops.UpdateSupplies(true); Counts(f,7);
    Check(notices.size() == 1, "refill and marker resync never replay an award");
    Check(spawnCues == 8 && pickupCues == 1,"only the newly freed slot refills at the next opportunity");
    int left = 7;
    for (auto* box : Boxes()) claim(box,--left);
    Check(pickupCues == 8 && spawnCues == 8,"all seven slots and the replacement pay once");
    drops.UpdateSupplies(false); Counts(f,0);
    drops.UpdateSupplies(true); Counts(f,1);
    drops.UpdateSupplies(false); Counts(f,0);
    Check(notices.size() == 8, "one notice per collected crate, none on cleanup");
    Check(spawnCues == 9 && pickupCues == 8,"new combat sounds once, cleanup is silent");
}
void Hazards(Fixture& f)
{
    auto& drops = *f.runtime->drops;
    for (const auto* name : {"trigger_hurt", "trigger_push", "trigger_teleport",
                             "trigger_changelevel", "trigger_nextmap"})
    {
        auto* brush = Engine::Create(Engine::String(name));
        Require(brush && CBaseEntity::Instance(brush), "SDK trigger identity");
        brush->v.solid = SOLID_TRIGGER;
        brush->v.absmin = Vector(353,-500,-80);
        brush->v.absmax = Vector(354,900,140);
        const int before = spawnCues;
        drops.UpdateSupplies(true);
        Check(Boxes().empty() && spawnCues == before,"cannot send players through an unsafe volume");
        brush->v.solid = SOLID_NOT;
        gpGlobals->time += 1;
        drops.UpdateSupplies(true);
        Check(Boxes().empty() && spawnCues == before,"script-controlled trigger can reactivate");
        brush->v.absmin.z += 260;
        brush->v.absmax.z += 260;
        gpGlobals->time += 1;
        drops.UpdateSupplies(true);
        Counts(f,1);
        Check(spawnCues == before+1,"another floor is independent of the hazard");
        auto* box = Boxes().front();
        drops.UpdateSupplies(false);
        Engine::Remove(box);
        Engine::Remove(brush);
        gpGlobals->time += 1;
    }
}
void Pickup(Fixture& f,int roll)
{
    auto& drops = *f.runtime->drops;
    auto& p = *f.player;
    auto& w = Primary(f,arm::Svd);
    auto* sidearm = f.Own("weapon_usp",PISTOL_SLOT,WEAPON_USP);
    sidearm->m_iClip = 1;
    CSOL_SetAmmoCount(p,sidearm->m_iPrimaryAmmoType,3);
    w.m_iClip = 2;
    CSOL_SetAmmoCount(p,w.m_iPrimaryAmmoType,5);
    Require(CSOL_RestoreSvdGrenades(w,3),"depleted independent magazine");
    const auto saved = p.m_rebuyStruct;
    const auto balance = drops.CoinBalance(p);
    Require(balance.has_value(),"real local coin ledger");
    p.pev->max_health = 220; p.pev->health = 130; p.pev->armorvalue = 0;
    const auto armor = CSOL_PlayerArmorCapacity(&p);
    const auto guns = CSOL_SupplyGuns(p);
    Require(guns.count >= 2 && guns.ids[0] == arm::AK &&
        std::find(guns.ids.begin(),guns.ids.begin()+guns.count,arm::Svd) == guns.ids.begin()+guns.count,
        "pool contains real alternatives and excludes current gun");
    drops.UpdateSupplies(true); Counts(f,1);
    auto* box = Boxes().front();
    auto* supply = CBaseEntity::Instance(box);
    p.pev->flags |= FL_FAKECLIENT; supply->Touch(&p); p.pev->flags &= ~FL_FAKECLIENT;
    Check(!(box->v.flags & FL_KILLME) && pickupCues == 0,"bot cannot claim or play pickup sound");
    Check(notices.empty(), "no reward notice for a bot or an unclaimed crate");
    rewardRoll = roll;
    if (roll == 3)
    {
        f.rejectDeployId = arm::AK;
        supply->Touch(&p);
        Require(!(box->v.flags & FL_KILLME) && &Primary(f,arm::Svd) == &w &&
            CSOL_SvdGrenades(w) == 3 && w.m_iClip == 2 && pickupCues == 0,"failed swap keeps public supply, old SVD and remains silent");
        Check(notices.empty(), "failed swap does not falsely announce a weapon");
        f.rejectDeployId = 0;
        gpGlobals->time += .5f;
    }
    supply->Touch(&p);
    Require(box->v.flags & FL_KILLME,"real pickup consumed one crate");
    drops.UpdateSupplies(true); Counts(f,0);
    supply->Touch(&p);
    Check(spawnCues == 1 && pickupCues == 1,"successful pickup sounds exactly once; duplicate Touch is silent");
    Check(rebuy_test::Equal(saved,p.m_rebuyStruct) && f.debits.empty() && p.m_iAccount == 16000,
          "public award neither bills nor alters F2");
    Check((roll == 2 ? p.pev->health == 220 && p.pev->armorvalue == armor :
           p.pev->health == 130 && p.pev->armorvalue == 0),"heal and armor only for matching reward");
    if (roll == 1)
    {
        Check(w.m_iClip == 45 && CSOL_SvdGrenades(w) == 60 && CSOL_AmmoCount(p,w.m_iPrimaryAmmoType) == w.iMaxAmmo1(),
              "ammo fills 45-round primary, reserve and all 60 grenades");
        Check(sidearm->m_iClip == sidearm->iMaxClip() && CSOL_AmmoCount(p,sidearm->m_iPrimaryAmmoType) == sidearm->iMaxAmmo1(),
              "same pickup fills secondary weapon");
        VerifyPacket(f,w,60);
    }
    if (roll == 3) Check(p.m_pActiveItem == &Primary(f,arm::AK),"free weapon deployed once");
    const auto range = CSOL_ReadLootCoinRange(f.runtime->session->Difficulty().SelectedRow());
    Check(drops.CoinBalance(p) == *balance+(roll == 4 ? range[0] : 0),"coin credit follows difficulty exactly once");
    const std::string expected[] = {
        "【补给箱】主副武器弹药已补满\n", "【补给箱】生命值与护甲已补满\n",
        "【补给箱】获得武器：旋风AK\n", "【补给箱】获得 " + std::to_string(range[0]) + " 金币\n"};
    Check(notices.size() == 1 && notices.front() == expected[roll-1],
          "one private notice matches the delivered reward even after a duplicate touch");
    Engine::Remove(box);
    Check(!drops.RegisteredCount(),"private entity retirement leaves no live supply");
}
void Hero(Fixture& f)
{
    auto& p = *f.player;
    const auto pool = CSOL_SupplyGuns(p);
    const road::WeaponDraw draw(pool.ids.data(), pool.count, arm::Svd);
    Require(draw.hero >= 0 && pool.count > 2, "unowned SVD EX is eligible");
    std::array<int, 32> hits{};
    for (int ticket = 0; ticket < draw.Tickets(); ++ticket)
    {
        const int index = draw.Index(ticket);
        Require(index >= 0 && index < pool.count, "award stays within the real eligible pool");
        Check(pool.ids[index] != arm::AK, "never select the already carried primary");
        ++hits[index];
    }
    for (int i = 0; i < pool.count; ++i)
        Check(pool.ids[i] == arm::Svd ? hits[i] * 100 == 5 * draw.Tickets() : hits[i] == 19,
              "five percent hero, all ordinary guns equally likely");
    // Keep both ammo and health eligible so the third choice is a weapon.
    Primary(f, arm::AK).m_iClip = 1;
    p.pev->health = 100;
    p.pev->max_health = 220;
    rewardRoll = 3;
    f.runtime->drops->UpdateSupplies(true);
    Counts(f, 1);
    auto* box = Boxes().front();
    auto* supply = CBaseEntity::Instance(box);
    supply->Touch(&p);
    Require(box->v.flags & FL_KILLME, "rare award consumed its public box");
    auto& gun = Primary(f, arm::Svd);
    Check(gun.m_iClip == 45 && CSOL_SvdGrenades(gun) == 60 && pickupCues == 1,
          "rare supply grants the strengthened hero SVD with one pickup cue");
    supply->Touch(&p);
    Check(pickupCues == 1, "repeated Touch cannot replay hero pickup sound");
    Check(notices.size() == 1 && notices.front() == "【稀有补给】获得英雄武器：强化 SVD EX",
          "one rare notice names the exact hero weapon without a second chat line");
    const auto next = CSOL_SupplyGuns(p);
    Check(std::find(next.ids.begin(), next.ids.begin()+next.count, arm::Svd) == next.ids.begin()+next.count,
          "carried hero is removed from the pool");
}
}
#ifndef GOLDCRAFT_SUPPLY_FIXTURE_ONLY
int main(int argc,char** argv)
{
    using namespace supply_test;
    try
    {
        Require(argc == 3,"explicit supply group and resource directory");
        const std::string group = argv[1];
        const auto root = fs::absolute(argv[2]);
        rebuy_test::PreparePurchaseSettings(fs::absolute(argv[0]).parent_path()/(group+"-game"),false,false,group);
        Fixture f(root,false,false,2,false,false,group == "routes" ? DirectedNavigation() : std::string{});
        World(f); Load(f,root);
        const int id = (group == "ak" || group == "hero") ? arm::AK : group == "mp7" ? arm::DualMP7 : arm::Svd;
        Open(f,id);
        if (group == "ak" || group == "mp7" || group == "svd") AmmoAndSwitch(f,id);
        else if (group == "watergun") WaterGun(f);
        else if (group == "balrog") BalrogAmmo(f);
        else if (group == "launcher") Launcher(f);
        else if (group == "carry") Carry(f);
        else if (group == "clock") Clock(f);
        else if (group == "routes") Routes(f);
        else if (group == "hazards") Hazards(f);
        else if (group == "ammo") Pickup(f,1);
        else if (group == "health") Pickup(f,2);
        else if (group == "weapon") Pickup(f,3);
        else if (group == "coins") Pickup(f,4);
        else if (group == "hero") Hero(f);
        else Require(false,"unknown supply group");
    }
    catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 2; }
    std::cout << "behaviorChecks=" << rebuy_test::behaviorChecks << " checks=" << sdk_test::checks
              << " failures=" << sdk_test::failures << '\n';
    return sdk_test::failures ? 1 : 0;
}
#endif
