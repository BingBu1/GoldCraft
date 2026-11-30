// SPDX-License-Identifier: GPL-3.0-or-later
#define main ExistingKickFixtureMain
#include "../csol-human-kick-server/sdk.cpp"
#undef main
#include "../../native/csol/server/custom/weapon_mastery.h"
#include "../../native/csol/scenario/custom/settings.hpp"
#include "weaponinfo.h"
#include "goldcraft/csol_mastery_admin_api.hpp"
#include "../../native/csol/weapons/skull3.hpp"
#include "../../native/guest/cof/arsenal.hpp"
#include "../../native/guest/cof/catalog.hpp"
#include "../../native/guest/cof/light_equipment.hpp"

#include "../../native/csol/server/weapons/weapons.h"
#include "../../native/csol/server/weapons/weapon_slots.h"
#include "../../native/csol/server/weapons/wpn_melee.h"
#include "../../native/csol/server/scenario/special/special_combat.h"
#include <filesystem>
#include <fstream>

namespace
{
using namespace kick_test;
namespace custom = csol::scenario::custom;
namespace fs = std::filesystem;

void Configure(const fs::path& runRoot, std::string_view group)
{
    const auto game = runRoot / group;
    Require(fs::create_directory(game), "fresh mastery SDK game directory");
    const auto config = game / "cstrike/addons/goldcraft/config";
    fs::create_directories(config);
    custom::Draft draft;
    custom::Error error;
    custom::SnapshotPtr snapshot;
    using Setting = custom::Setting;
    Require(draft.Set(custom::Feature::Mastery, group != "disabled", error),
        "set mastery mode in the real settings schema");
    if (group == "sources")
        Require(draft.Set(Setting::MasteryThreshold1, 2, error), "lower one threshold for delayed-source checks");
    Require(draft.Finish(snapshot, error), "publish mastery settings");
    std::ofstream file(config / "gameplay.json", std::ios::binary);
    file << custom::Serialize(*snapshot);
    file.close();
    Require(bool(file), "write mastery thresholds before native GameDLL initialization");
    fs::current_path(game);
}

void MasteryResources(std::map<std::string, std::string>& files)
{
    kick_test::Resources(files);
    // The kick fixture only needs default knife and HE identities. Real rifle
    // damage must resolve the stock AK47 through the scenario item catalog.
    files.at("resource/item.csv") += "21,CV-47,AK47,Equipment,4,28\r\n";
}

bool Near(float actual, float expected, float tolerance = .0001f)
{ return std::fabs(actual - expected) < tolerance; }

unsigned RifleTier(Case& c)
{
    std::array<weapon_data_t, MAX_WEAPONS> data{};
    Require(c.f.engine.api.pfnGetWeaponData(c.player.edict(), data.data()) == 1 &&
        data[WEAPON_AK47].m_iId == WEAPON_AK47, "native GetWeaponData packs real inventory AK47");
    return custom::DecodeMasteryTier(data[WEAPON_AK47].m_fReloadTime);
}

void TraceHit(Case& c, CCSOLScenarioMonster& target, float damage)
{
    const CSOLMasteryWeaponAction shot(*c.weapon);
    ClearMultiDamage();
    AddMultiDamage(c.player.pev, &target, damage, DMG_BULLET);
    ApplyMultiDamage(c.player.pev, c.player.pev);
    ClearMultiDamage();
    Require(!CSOL_RulesRejected(), CSOL_RulesRejectionReason());
    if (!target.Behavior()->Failure().empty())
        std::cerr << target.Behavior()->Failure() << '\n';
    Require(target.Behavior()->Failure().empty(), "ordinary monster retains a healthy damage owner");
}

float Reload(Case& c)
{
    auto& rifle = *c.weapon;
    c.player.m_flNextAttack = 0;
    c.player.m_rgAmmo[rifle.PrimaryAmmoIndex()] = 90;
    c.player.pev->button = IN_RELOAD;
    rifle.m_iClip = 1;
    rifle.m_flNextPrimaryAttack = -.01f;
    rifle.m_fInReload = false;
    c.player.ItemPostFrame();
    Require(rifle.m_fInReload != FALSE, "real player frame starts AK47 reload");
    const float duration = c.player.m_flNextAttack;
    Expect(Near(rifle.m_flTimeWeaponIdle, duration + .5f), "reload preserves the native idle tail");
    rifle.m_fInReload = false;
    c.player.m_flNextAttack = 0;
    return duration;
}

float Shoot(Case& c, int loaded)
{
    auto& rifle = *c.weapon;
    auto& rules = *static_cast<CHalfLifeMultiplay*>(g_pGameRules);
    rules.m_bFreezePeriod = FALSE;
    c.player.m_bCanShoot = true;
    c.player.m_flNextAttack = 0;
    c.player.pev->button = IN_ATTACK;
    rifle.m_flNextPrimaryAttack = rifle.m_flNextSecondaryAttack = -.01f;
    rifle.m_iClip = loaded;
    c.player.ItemPostFrame();
    Require(!CSOL_RulesRejected() && rifle.m_iClip == std::max(0, loaded - 1),
        "native AK47 consumes exactly one round when loaded");
    if (loaded)
        Expect(Near(rifle.m_flNextPrimaryAttack, rifle.m_flNextSecondaryAttack),
            "real shot keeps the two authored synchronous clocks equal");
    return rifle.m_flNextPrimaryAttack;
}

void Equipped(Case& c)
{
    g_engfuncs.pfnPlaybackEvent = [](int, const edict_t*, unsigned short, float, float*, float*,
        float, float, int, int, int, int) {};
    g_engfuncs.pfnTraceLine = [](const float*, const float* end, int, edict_t*, TraceResult* trace)
    { *trace = {}; trace->flFraction = 1; trace->vecEndPos = Vector(end); };

    auto* rifle = c.player.m_pActiveItem;
    c.player.m_pActiveItem = nullptr;
    c.player.ItemPostFrame();
    Expect(c.player.m_pActiveItem == nullptr, "real empty-handed player frame returns safely");
    c.player.m_pActiveItem = rifle;
}

void Progression()
{
    Case c(MasteryResources);
    Equipped(c);
    auto* mastery = c.f.session->Mastery();
    Require(mastery, "current combat map owns enabled mastery");
    const auto credit = CSOL_MasteryPlayerCredit(*c.f.runtime, c.player, WEAPON_AK47);
    Require(bool(credit), "real CT registration owns mastery row");
    const auto knife = CSOL_MasteryPlayerCredit(*c.f.runtime, c.player, WEAPON_KNIFE);
    const int policyMessage = c.f.engine.messages.at(custom::MasteryPolicyMessage);
    const auto packetCount = c.packets.size();
    CSOL_SendMasteryPolicy(c.player, *mastery);
    Expect(c.packets.size() == packetCount, "old clients do not receive the new timing message");
    g_engfuncs.pfnInfoKeyValue = [](char*, const char* key) -> char*
    {
        return const_cast<char*>(!std::strcmp(key, "csol_protocol") ||
            !std::strcmp(key, custom::MasteryPolicyKey) ? "1" : "");
    };
    CSOL_SendMasteryPolicy(c.player, *mastery);
    Require(c.packets.size() == packetCount + 1, "negotiated client receives one authoritative timing packet");
    const auto& packet = c.packets.back();
    custom::MasteryTiming timing;
    Expect(packet.id == policyMessage && packet.destination == MSG_ONE && packet.receiver == c.player.entindex() &&
        custom::DecodeMasteryTiming(packet.bytes, timing) && Near(timing.Reload(1), .85f) &&
        Near(timing.Reload(2), .70f) && Near(timing.Shot(3), 1.0f / 1.10f),
        "wire payload carries the real map timing only to its negotiated player");
    Expect(RifleTier(c) == 0, "initial AK47 snapshot is unmodified");
    const float reload = Reload(c), shot = Shoot(c, 3), dry = Shoot(c, 0);
    auto* target = &c.Target(Vector(64, 0, 0));
    TraceHit(c, *target, 10);
    const auto baseDamage = 1000 - target->pev->health;
    if (baseDamage <= 0)
        std::cerr << "native damage state: type=" << target->TypeId() << " team=" << target->pev->team
                  << " actor=" << c.player.m_iTeam << " terminating="
                  << static_cast<CHalfLifeMultiplay*>(g_pGameRules)->m_bRoundTerminating << '\n';
    Require(baseDamage > 0, "native ordinary damage actually subtracts health");
    constexpr std::array thresholds{100u, 500u, 1000u};
    constexpr std::array tierNames{"一档", "二档", "三档"};
    const int hintId = c.f.engine.messages.at("HudTextPro");
    const auto hintsSince = [&](std::size_t start)
    {
        return std::count_if(c.packets.begin() + start, c.packets.end(),
            [&](const Packet& message) { return message.id == hintId; });
    };
    unsigned kills{};
    for (unsigned tier = 1; tier <= thresholds.size(); ++tier)
    {
        while (kills + 2 < thresholds[tier - 1])
        {
            Require(!mastery->RecordKill(kills % 2 ? credit : knife), "mixed weapons stay below the next tier");
            ++kills;
        }
        auto before = c.packets.size();
        TraceHit(c, *target, 2000);
        ++kills;
        Expect(RifleTier(c) == tier - 1 && hintsSince(before) == 0,
            "death immediately below each default threshold leaves the tier and Tips unchanged");
        target = &c.Target(Vector(64, 0, 0));
        before = c.packets.size();
        TraceHit(c, *target, 2000);
        ++kills;
        Expect(mastery->Tier(credit.Owner()) == tier && RifleTier(c) == tier,
            "the default threshold death advances the owned rifle and its delta field");
        Require(hintsSince(before) == 1, "one promotion sends exactly one native Tips message");
        const auto hint = std::find_if(c.packets.begin() + before, c.packets.end(),
            [&](const Packet& message) { return message.id == hintId; });
        const auto& bytes = hint->bytes;
        Expect(hint->destination == MSG_ONE && hint->receiver == c.player.entindex(),
            "the promotion is delivered to the killer only");
        Require(bytes.size() >= 2 && bytes[bytes.size() - 2] == std::byte{0} &&
            bytes.back() == std::byte{1}, "the message carries the native hint display flag");
        const std::string_view text(reinterpret_cast<const char*>(bytes.data()), bytes.size() - 2);
        Expect(text.find(tierNames[tier - 1]) != text.npos, "UTF-8 Tips identifies the new tier");
        Expect(Near(Reload(c), reload * (tier == 1 ? .85f : .70f)),
            "real reload duration follows the two reload tiers");
        Expect(Near(Shoot(c, 3), shot / (tier == 3 ? 1.10f : 1.0f)),
            "real weapon shot consumes the third-tier rate only");
        Expect(Near(Shoot(c, 0), dry), "empty attack retains the original retry delay");
        target = &c.Target(Vector(64, 0, 0));
        TraceHit(c, *target, 10);
        const float multiplier = tier == 1 ? 1.0f : tier == 2 ? 1.10f : 1.20f;
        Expect(Near(1000 - target->pev->health, baseDamage * multiplier),
            "real monster health uses the shot's authoritative damage tier");
    }
    const auto before = c.packets.size();
    TraceHit(c, *target, 2000);
    Expect(RifleTier(c) == 3 && hintsSince(before) == 0,
        "kills after the maximum tier do not send another promotion Tips");
    const auto firstWaveKills = mastery->Kills(credit.Owner());
    const auto firstWaveReload = Reload(c);
    const auto firstWaveInterval = Shoot(c, 3);
    Require(c.f.runtime->gameplay->BeginRound(1, c.f.engine.globals.time + 1, 0,
        *c.f.runtime->waveEvents), "advance the same map to its second authored round");
    csol::scenario::ConfigError roundError;
    Require(c.f.runtime->eliteManager->ResetRound(c.f.engine.globals.time + 1,
        CCSOLScenarioEliteManager::OriginalSpawnInterval, roundError) &&
        c.f.runtime->eliteServices->BeginRound(c.f.engine.globals.time + 1, roundError),
        "initialize the second round's real monster services");
    const auto nextCredit = CSOL_MasteryPlayerCredit(*c.f.runtime, c.player, WEAPON_AK47);
    Require(mastery == c.f.session->Mastery() && nextCredit.registration == credit.registration &&
        mastery->Kills(nextCredit.Owner()) == firstWaveKills && RifleTier(c) == 3,
        "same player and rifle retain their earned progress and predicted tier across waves");
    const auto secondWaveReload = Reload(c);
    const auto secondWaveInterval = Shoot(c, 3);
    Expect(Near(secondWaveReload, firstWaveReload) && Near(secondWaveReload, reload * .70f) &&
        Near(secondWaveInterval, firstWaveInterval) && Near(secondWaveInterval, shot / 1.10f),
        "the second wave applies the actual third-tier reload and fire interval");
    auto& secondWaveTarget = c.Target(Vector(64, 0, 0));
    TraceHit(c, secondWaveTarget, 10);
    const auto secondWaveDamage = 1000 - secondWaveTarget.pev->health;
    Expect(Near(secondWaveDamage, baseDamage * 1.20f), "second-wave health loss includes the damage bonus");
    std::cout << "AK47 baseline / first wave tier 3 / second wave tier 3: reload "
        << reload << " / " << firstWaveReload << " / " << secondWaveReload
        << ", fire interval " << shot << " / " << firstWaveInterval << " / " << secondWaveInterval
        << ", base / second-wave damage " << baseDamage << " / " << secondWaveDamage << '\n';
    auto* pistolEdict = Engine::Create(Engine::String("weapon_deagle"));
    pistolEdict->v.spawnflags |= SF_NORESPAWN;
    Require(c.f.engine.api.pfnSpawn(pistolEdict) == 0, "spawn a Deagle for the first time after promoting");
    auto* pistol = dynamic_cast<CBasePlayerWeapon*>(CBaseEntity::Instance(pistolEdict));
    Require(pistol && c.player.AddPlayerItem(pistol), "pick up the new pistol");
    pistol->AttachToPlayer(&c.player);
    c.player.SelectItem("weapon_deagle");
    std::array<weapon_data_t, MAX_WEAPONS> data{};
    Require(c.player.m_pActiveItem == pistol && c.f.engine.api.pfnGetWeaponData(c.player.edict(), data.data()) &&
        data[WEAPON_DEAGLE].m_iId == WEAPON_DEAGLE && custom::DecodeMasteryTier(data[WEAPON_DEAGLE].m_fReloadTime) == 3,
        "the first real inventory snapshot for the new sidearm carries the same tier three");
    c.player.m_flNextAttack = 0;
    c.player.m_rgAmmo[pistol->PrimaryAmmoIndex()] = 7;
    c.player.pev->button = IN_RELOAD;
    pistol->m_flNextPrimaryAttack = -.01f;
    pistol->m_iClip = 1;
    c.player.ItemPostFrame();
    Expect(pistol->m_fInReload && Near(c.player.m_flNextAttack, DEAGLE_RELOAD_TIME * .70f),
        "first-ever Deagle reload inherits tier three from kills earned with other weapons");
    std::cout << "First Deagle after promoting with other weapons: tier=3 reload=" << c.player.m_flNextAttack
              << " base=" << DEAGLE_RELOAD_TIME << '\n';
    const auto prior = c.f.session;
    c.f.engine.api.pfnServerDeactivate();
    Expect(!prior->Mastery() && !CSOL_ScenarioMasteryRuntime(), "actual map deactivation retires mastery and snapshot owner");
}

void Sources()
{
    Case c(MasteryResources);
    auto* mastery = c.f.session->Mastery();
    Require(mastery, "real scenario mastery is enabled");
    const auto he = CSOL_MasteryPlayerCredit(*c.f.runtime, c.player, WEAPON_HEGRENADE);
    const auto rifle = CSOL_MasteryPlayerCredit(*c.f.runtime, c.player, WEAPON_AK47);
    Require(he && rifle, "both sources belong to the same authenticated player");
    auto& rifleTarget = c.Target(Vector(64, 0, 0));
    TraceHit(c, rifleTarget, 2000);
    Expect(mastery->Kills(rifle.Owner()) == 1 && mastery->Tier(he.Owner()) == 0,
        "one rifle kill counts toward the same threshold as a later grenade");
    auto* grenade = CGrenade::ShootTimed2(c.player.pev, Vector(8, 0, 28), Vector(10, 0, 0), 2, CT, 0);
    Require(grenade, "native HE creation captures source before detonation");
    auto& first = c.Target(Vector(64, 0, 0));
    first.TakeDamage(grenade->pev, c.player.pev, 2000, DMG_BLAST);
    Require(!CSOL_RulesRejected(), CSOL_RulesRejectionReason());
    if (!first.Behavior()->Failure().empty())
        std::cerr << first.Behavior()->Failure() << '\n';
    Require(first.Behavior()->Failure().empty(), "delayed HE leaves the ordinary monster owner healthy");
    Expect(!CSOL_RulesRejected() && mastery->Kills(he.Owner()) == 2 && mastery->Tier(rifle.Owner()) == 1 && RifleTier(c) == 1,
        "the delayed grenade crosses the shared threshold while the player holds an AK47");

    auto& unowned = c.Target(Vector(64, 0, 0));
    {
        const CSOLMasteryWeaponAction shot(*c.weapon);
        unowned.TakeDamage(c.player.pev, c.player.pev, 2000, DMG_BULLET);
    }
    Expect(!CSOL_RulesRejected() && mastery->Kills(rifle.Owner()) == 2,
        "an independent damage call cannot inherit the active rifle's trace credit");

    c.f.players->Remove(EHANDLE(&c.player));
    CSOLScenarioPlayerProfile profile;
    profile.equipment.classModsComplete = true;
    Require(c.f.players->SetProfile(c.player, std::move(profile)) && c.f.players->Prepare(c.player),
        "real scenario registry replaces the player registration in the same slot");
    const auto replacement = CSOL_MasteryPlayerCredit(*c.f.runtime, c.player, WEAPON_HEGRENADE);
    Require(replacement && replacement.registration != he.registration, "replacement uses an independent generation");
    auto& stale = c.Target(Vector(64, 0, 0));
    stale.TakeDamage(grenade->pev, c.player.pev, 2000, DMG_BLAST);
    Expect(!CSOL_RulesRejected() && mastery->Tier(replacement.Owner()) == 0 && mastery->Tier(he.Owner()) == 1,
        "previous registration's delayed grenade cannot advance the replacement player");
}

void WeaponActions()
{
    Case c(MasteryResources);
    Equipped(c);
    auto* mastery = c.f.session->Mastery();
    Require(mastery, "gameplay map enables weapon mastery");
    const auto credit = [&](int id) { return CSOL_MasteryPlayerCredit(*c.f.runtime, c.player, id); };
    const auto rifle = credit(WEAPON_AK47);
    const auto flare = credit(guest::cof::light::Flare.id);
    const auto push = credit(guest::cof::FindFirearm(guest::cof::Firearm::M16)->hostId);
    auto& target = c.Target(Vector(64, 0, 0));
    auto* groundFlare = CBaseEntity::Instance(c.f.engine.Reserve(c.f.engine.nextEntity++, "info_target"));
    if (!groundFlare)
    {
        groundFlare = CBaseEntity::Create("info_target", Vector(32, 0, 0), g_vecZero);
        Require(groundFlare != nullptr, "create independent flare source edict");
    }
    const auto current = +[](const void*) { return true; };
    Require(mastery->AdvanceTier(flare.Owner()) == 1 && mastery->AdvanceTier(flare.Owner()) == 2, "reach tier two using the shared player ledger");
    const auto flareKills = mastery->Kills(flare.Owner());
    CSOL_GuestCofFlareMonsterDamage(target, *groundFlare, &c.player, c.f.runtime, current, nullptr);
    Expect(Near(target.pev->health, 994.5f), "ground flare deals tier two damage after the owner switches");
    target.pev->health = 1;
    CSOL_GuestCofFlareMonsterDamage(target, *groundFlare, &c.player, c.f.runtime, current, nullptr);
    Expect(mastery->Kills(rifle.Owner()) == flareKills + 1,
        "a lethal flare adds exactly one shared kill after switching weapons");
    auto& unowned = c.Target(Vector(60, 0, 0));
    CSOL_GuestCofFlareMonsterDamage(unowned, *groundFlare, nullptr, c.f.runtime, current, nullptr);
    Expect(Near(unowned.pev->health, 995) && mastery->Kills(flare.Owner()) == flareKills + 1,
        "burn without its thrower retains base damage and grants no mastery");
    auto& shoved = c.Target(Vector(48, 0, 0));
    Require(CSOL_GuestCofPushbackMonsterDamage(shoved, c.player, c.f.runtime, 10, c.error,
        current, nullptr, nullptr, push.weapon) == CSOLMonsterActionDamageResult::Applied, "real CoF shove applied");
    Expect(Near(shoved.pev->health, 989) && mastery->Kills(push.Owner()) == flareKills + 1,
        "butt strike uses the shared damage tier and a nonlethal hit grants no kill");
    const auto other = credit(guest::cof::arsenal::Rifle);
    shoved.pev->health = 1;
    Require(CSOL_GuestCofPushbackMonsterDamage(shoved, c.player, c.f.runtime, 10, c.error,
        current, nullptr, nullptr, other.weapon) == CSOLMonsterActionDamageResult::Killed, "shove committed death");
    Expect(mastery->Kills(rifle.Owner()) == flareKills + 2, "a scheduled butt strike adds one shared kill");
    auto& kicked = c.Target(Vector(48, 0, 0));
    kicked.pev->health = 1;
    {
        const CSOLMasteryWeaponAction action(*c.weapon);
        CSOL_HumanKickMonsterDamage(kicked, c.player, c.f.runtime, 10, Vector(1,0,0), g_vecZero,
            c.error, current, nullptr);
    }
    Expect(kicked.pev->health <= 0 && mastery->Kills(rifle.Owner()) == flareKills + 2,
        "a lethal foot kick inside a weapon frame does not grant weapon credit");
}

void Catalog()
{
    Case c(MasteryResources);
    auto& mastery = *c.f.session->Mastery();
    const int slotId = c.player.entindex();
    constexpr int userId = 476;
    g_engfuncs.pfnGetPlayerUserId = [](edict_t*) { return userId; };
    auto* admin = static_cast<csol::IMasteryAdmin*>(CreateInterface(csol::MasteryAdminVersion, nullptr));
    csol::HeldMastery info{};
    Require(admin && admin->HeldWeapon(slotId, userId + 1, true, info) < 0, "reject stale admin target");
    auto* held = c.player.m_pActiveItem;
    c.player.m_pActiveItem = nullptr;
    for (int tier = 1; tier <= 3; ++tier)
        Require(admin->HeldWeapon(slotId, userId, true, info) == 1 && info.tier == tier,
            "admin advances the player once even between weapon selections");
    c.player.m_pActiveItem = held;
    Require(admin->HeldWeapon(slotId, userId, false, info) == 0 && info.tier == 3 &&
        info.kills == 1000 && info.nextThreshold == 0 && Near(info.damage, 1.2f),
        "the M menu reads the shared tier after switching back to the AK47");
    Require(RifleTier(c) == 3, "the inventory AK47 immediately inherits the administered promotion");
    const auto verify = [&](const char* name, int catalogId = 0) {
        auto* entity = Engine::Create(Engine::String(name));
        auto* weapon = dynamic_cast<CBasePlayerWeapon*>(CBaseEntity::Instance(entity));
        ItemInfo info{};
        // Guest factories require their resource backend before constructing private data.
        // The shop and factory use the same host ID even when the guest resources are absent here.
        if (catalogId) info.iId = catalogId;
        else Require(weapon && weapon->GetItemInfo(&info), name);
        Require(csol::ValidWeaponId(info.iId), name);
        const auto credit = CSOL_MasteryPlayerCredit(*c.f.runtime, c.player, info.iId);
        Require(bool(credit), name);
        Expect(mastery.Tier(credit.Owner()) == 3 && mastery.Kills(credit.Owner()) == 1000, name);
        const int slot = csol::PredictionSlot(info.iId, true);
        std::array<weapon_data_t, MAX_WEAPONS> data{};
        data.at(slot).m_iId = info.iId;
        CSOL_PackMasterySnapshot(c.player, data.data());
        Expect(custom::DecodeMasteryTier(data[slot].m_fReloadTime) == 3,
            "the server publishes the correct held-weapon tier in its actual wire slot");
        std::cout << "catalog " << name << " id=" << info.iId << " sharedTier=" << mastery.Tier(credit.Owner()) << '\n';
        Engine::Remove(entity);
    };
    for (int id = WEAPON_P228; id <= WEAPON_P90; ++id)
    {
        if (id == WEAPON_GLOCK || id == WEAPON_C4 || id == WEAPON_FLASHBANG || id == WEAPON_SMOKEGRENADE) continue;
        if (auto* info = GetDefaultWeaponInfo(id); info && info->entityName) verify(info->entityName);
    }
    for (const char* name : {"weapon_tknifeex2","weapon_beamgun","weapon_beamgunle","weapon_m249ex",
        "weapon_k3","weapon_mountgun","weapon_cannon","weapon_skull1","weapon_skull2","weapon_skull3",
        "weapon_skull3d","weapon_skull5","weapon_balrog11","weapon_dragonsword","weapon_skullaxe"}) verify(name);
    for (const auto& gun : guest::cof::Firearms) verify(gun.classname.data(), gun.hostId);
    for (const auto& weapon : guest::cof::arsenal::Items) verify(weapon.classname);
    verify(guest::cof::light::Flare.classname);
}

fs::path weaponAssets;

void AssetInputs(std::map<std::string, std::string>& files)
{
    MasteryResources(files);
    files.at("resource/item.csv") += "483,DragonSword,dragonsword,Equipment,11,4016\r\n363,SkullAxe,skullaxe,Equipment,11,4010\r\n";
    for (const auto* path : {guest::cof::arsenal::DamageFile, "csol/weapons/dragonsword_damage.json",
        "csol/weapons/skullaxe_damage.json"})
    {
        std::ifstream file(weaponAssets / path, std::ios::binary);
        Require(bool(file), path);
        files[path].assign(std::istreambuf_iterator<char>(file), {});
    }
}

void AttackCases()
{
    const char* resources = std::getenv("GOLDCRAFT_TEST_CSTRIKE");
    Require(resources && *resources, "set GOLDCRAFT_TEST_CSTRIKE to the test server's cstrike resource root");
    weaponAssets = resources;
    Case c(AssetInputs);
    Equipped(c);
    CSOL_InitWeapons();
    c.f.engine.Set("csol_weapons", "1");
    // Cold existence and damage data come from the installed resource set.
    g_engfuncs.pfnGetFileSize = [](const char* path) {
        std::error_code error;
        const auto size = fs::file_size(weaponAssets / path, error);
        return error || size > INT_MAX ? -1 : int(size);
    };
    g_engfuncs.pfnPointContents = [](const float*) { return CONTENTS_EMPTY; };
    CSOL_ResetWeaponRegistry();
    CSOL_PrecacheWeapons();
    Require(CSOL_WeaponsReady() && CSOL_MeleeReady(1022) && CSOL_MeleeReady(1023), "configured CSOL melee exports");
    auto& mastery = *c.f.session->Mastery();
    auto& rules = *static_cast<CHalfLifeMultiplay*>(g_pGameRules);
    rules.m_bFreezePeriod = FALSE;
    auto& target = c.Target(Vector(32, 0, 28));
    static edict_t* victim;
    victim = target.edict();
    g_engfuncs.pfnFindEntityInSphere = [](edict_t* start, const float*, float) -> edict_t*
    { return start ? Engine::At(0) : victim; };
    g_engfuncs.pfnTraceLine = [](const float*, const float* end, int, edict_t* skip, TraceResult* hit) {
        *hit = {};
        hit->vecEndPos = Vector(end);
        hit->flFraction = 1;
        if (skip == Case::active->player.edict() && victim)
        {
            hit->pHit = victim;
            hit->flFraction = .25f;
            hit->vecEndPos = victim->v.origin;
            hit->iHitgroup = HITGROUP_CHEST;
        }
    };
    std::map<std::string, std::pair<float, float>> baselines;
    const auto check = [&](const char* name, bool delayed, bool think, bool promoted) {
        auto* entity = Engine::Create(Engine::String(name));
        entity->v.spawnflags |= SF_NORESPAWN;
        Require(c.f.engine.api.pfnSpawn(entity) == 0 && !(entity->v.flags & FL_KILLME), (std::string(name) + " spawn").c_str());
        auto* w = dynamic_cast<CBasePlayerWeapon*>(CBaseEntity::Instance(entity));
        if (think) Require(w && CSOL_ScenarioSetMeleeIdentity(*w), "bind the authored knife item before inventory pickup");
        Require(w && c.player.AddPlayerItem(w), (std::string(name) + " inventory").c_str());
        w->AttachToPlayer(&c.player);
        c.player.SelectItem(name);
        Require(c.player.m_pActiveItem == w, (std::string(name) + " select").c_str());
        const auto credit = CSOL_MasteryPlayerCredit(*c.f.runtime, c.player, w->m_iId);
        const auto attack = [&]() {
            target.pev->max_health = target.pev->health = 100000.f;
            c.player.m_bCanShoot = true;
            c.player.m_flNextAttack = 0;
            w->m_flNextPrimaryAttack = w->m_flNextSecondaryAttack = -.001f;
            if (!delayed) w->m_iClip = 3;
            c.player.pev->button = c.player.m_afButtonPressed = IN_ATTACK;
            c.player.ItemPostFrame();
            const float primary = w->m_flNextPrimaryAttack;
            c.player.pev->button = c.player.m_afButtonPressed = 0;
            if (delayed)
            {
                Expect(target.pev->health == 100000.f, "telegraph precedes the actual melee contact");
                c.f.engine.globals.time += think ? (w->pev->nextthink - c.f.engine.globals.time + .001f) : 1.01f;
                if (think) w->Think(); else c.player.ItemPostFrame();
            }
            else Expect(w->m_iClip == 2, "one round consumed by the actual firearm");
            return std::pair{target.pev->max_health - target.pev->health, primary};
        };
        Require(mastery.Tier(credit.Owner()) == (promoted ? 3u : 0u), "newly equipped weapon has its owner's tier");
        const auto sample = attack();
        Require(sample.first > 0 && sample.second > 0, name);
        if (promoted)
        {
            const auto base = baselines.at(name);
            std::cout << name << " damage=" << base.first << "/" << sample.first
                      << " primary=" << base.second << "/" << sample.second << '\n';
            Expect(Near(sample.first, base.first * 1.2f, .1f), name);
            Expect(Near(sample.second, base.second / 1.1f, .001f), name);
        }
        else baselines.emplace(name, sample);
        c.player.SelectItem("weapon_ak47");
        Require(c.player.RemovePlayerItem(w), name);
        Engine::Remove(entity);
    };
    const auto pass = [&](bool promoted) {
        for (const auto& w : guest::cof::arsenal::Items) check(w.classname, w.Melee(), false, promoted);
        check("weapon_dragonsword", true, true, promoted);
        check("weapon_skullaxe", true, true, promoted);
    };
    pass(false);
    const auto rifle = CSOL_MasteryPlayerCredit(*c.f.runtime, c.player, WEAPON_AK47);
    for (unsigned tier = 1; tier <= 3; ++tier) Require(mastery.AdvanceTier(rifle.Owner()) == tier, "promote only once per tier");
    pass(true);
}

// Exercise the production damage and reward owner without requiring the rendering/AI models.
class MasterySpecialCombat final : public csol::special::Combat
{
public:
    using Combat::Combat;
    void Think(CCSOLScenarioMonster&) override {}
    void Injured(CCSOLScenarioMonster&, CBasePlayer*, float, float) override {}
    void Die(CCSOLScenarioMonster& target, const std::shared_ptr<CCSOLScenarioRuntime>& runtime,
             const CSOLMonsterDeathArguments& arguments) override
    {
        CSOLMonsterDeathCall call(runtime->session->Map(), runtime->gameplay->Deaths().Requests(), target, arguments);
        target.pev->deadflag = DEAD_DEAD;
        csol::special::AwardKill(*runtime, call);
    }
};

void SpecialKills()
{
    Case c(MasteryResources);
    Equipped(c);
    auto& rules = *static_cast<CHalfLifeMultiplay*>(g_pGameRules);
    c.player.m_iMenu = Menu_ChooseAppearance;
    rules.RestartRound();
    Require(rules.IsGameStarted() && !CSOL_RulesRejected(), "native scenario round started");
    rules.m_bFreezePeriod = FALSE;
    auto& pool = c.f.session->Monsters();
    auto& mastery = *c.f.session->Mastery();
    const auto rifle = CSOL_MasteryPlayerCredit(*c.f.runtime, c.player, WEAPON_AK47);
    Require(mastery.AdvanceTier(rifle.Owner()) == 1 && mastery.AdvanceTier(rifle.Owner()) == 2, "second-tier rifle against specials");
    const auto kills = mastery.Kills(rifle.Owner());
    unsigned deaths{};
    for (const auto kind : {CSOLSpecialKind::SirenHead, CSOLSpecialKind::Scp682})
    {
        const char* name = CSOLSpecialClassnames[static_cast<std::size_t>(kind)];
        const csol::scenario::MonsterType type{.id = -1, .appearance = name, .health = 100, .priority = 3, .propensity = 1};
        auto* entity = Engine::Create(Engine::String(name));
        auto* monster = dynamic_cast<CCSOLScenarioMonster*>(CBaseEntity::Instance(entity));
        Require(monster && pool.AttachSpecial(kind, *monster, type) &&
            monster->InstallBehavior(std::make_unique<MasterySpecialCombat>(c.f.runtime)), name);
        monster->pev->takedamage = DAMAGE_AIM;
        monster->pev->deadflag = DEAD_NO;
        monster->pev->max_health = monster->pev->health = 100;
        TraceHit(c, *monster, 10);
        Require(Near(monster->pev->health, 89) && mastery.Kills(rifle.Owner()) == kills + deaths, name);
        TraceHit(c, *monster, 1000);
        ++deaths;
        Require(monster->pev->deadflag == DEAD_DEAD && mastery.Kills(rifle.Owner()) == kills + deaths, name);
        monster->Killed(c.player.pev, GIB_NEVER);
        TraceHit(c, *monster, 1000);
        Expect(mastery.Kills(rifle.Owner()) == kills + deaths, "repeated special death and hit grant no second kill");
        std::cout << name << " damage=11 weaponKills=" << mastery.Kills(rifle.Owner()) << '\n';
        pool.Free(*monster);
    }
    const auto kind = CSOLSpecialKind::Scp682;
    const csol::scenario::MonsterType type{.id = -1, .appearance = "scp682", .health = 100, .priority = 3, .propensity = 1};
    auto* ed = Engine::Create(Engine::String(CSOLSpecialClassnames[static_cast<std::size_t>(kind)]));
    auto* target = dynamic_cast<CCSOLScenarioMonster*>(CBaseEntity::Instance(ed));
    Require(target && pool.AttachSpecial(kind, *target, type) &&
        target->InstallBehavior(std::make_unique<MasterySpecialCombat>(c.f.runtime)), "environmental special target");
    target->pev->deadflag = DEAD_NO;
    target->pev->takedamage = DAMAGE_AIM;
    target->pev->health = 1;
    target->TakeDamage(nullptr, nullptr, 10, DMG_GENERIC);
    Expect(target->pev->deadflag == DEAD_DEAD && mastery.Kills(rifle.Owner()) == kills + deaths,
        "environmental special death grants no weapon progress");
    CSOLMonsterDeathArguments old{};
    old.attacker = &c.player;
    old.mastery = rifle;
    CSOLMonsterDeathCall delayed(c.f.session->Map(), c.f.runtime->gameplay->Deaths().Requests(), *target, old);
    c.f.players->Remove(EHANDLE(&c.player));
    CSOLScenarioPlayerProfile profile;
    profile.equipment.classModsComplete = true;
    Require(c.f.players->SetProfile(c.player, std::move(profile)) && c.f.players->Prepare(c.player),
        "replace killer registration in the same slot");
    const auto replacement = CSOL_MasteryPlayerCredit(*c.f.runtime, c.player, WEAPON_AK47);
    csol::special::AwardKill(*c.f.runtime, delayed);
    Expect(replacement.registration != rifle.registration && mastery.Kills(replacement.Owner()) == 0 &&
        mastery.Kills(rifle.Owner()) == kills + deaths, "stale special reward cannot write to either registration");
    pool.Free(*target);
}

void Disabled()
{
    Case c(MasteryResources);
    Equipped(c);
    Expect(!c.f.session->Mastery() && !CSOL_ScenarioMasteryRuntime(), "disabled combat map has no mastery owner");
    auto& target = c.Target(Vector(64, 0, 0));
    TraceHit(c, target, 2000);
    Expect(RifleTier(c) == 0 && Reload(c) > 0 && Shoot(c, 3) > 0,
        "disabled setting leaves native damage, reload and firing paths usable");
}

void Ledger()
{
    const std::array<custom::MasteryModifiers, 4> modifiers{};
    custom::WeaponMastery map({100, 500, 1000}, modifiers);
    const custom::MasteryCredit rifle{1, 1, WEAPON_AK47}, knife{1, 1, WEAPON_KNIFE},
        single{1, 1, csol::skull3::Id}, dual{1, 1, csol::skull3::DualId};
    const std::array sources{rifle, knife, single, dual};
    for (unsigned kill = 1; kill <= 1001; ++kill)
    {
        const auto earned = map.RecordKill(sources[kill % sources.size()]);
        const unsigned tier = (kill >= 100) + (kill >= 500) + (kill >= 1000);
        const bool promoted = kill == 100 || kill == 500 || kill == 1000;
        Expect(map.Tier(rifle.Owner()) == tier && earned == (promoted ? tier : 0) &&
            map.Kills(rifle.Owner()) == std::min(kill, 1000u),
            "alternating AK47, knife and both SKULL-3 forms earns each shared promotion once");
    }
    const custom::MasteryCredit second{1, 2, WEAPON_KNIFE}, replacement{2, 1, WEAPON_HEGRENADE};
    Expect(map.Kills(second.Owner()) == 0 && !map.RecordKill(second) && map.Kills(second.Owner()) == 1 &&
        map.Tier(rifle.Owner()) == 3, "players in the same map have separate totals");
    Expect(map.Tier(replacement.Owner()) == 0 && !map.RecordKill(replacement) && !map.RecordKill(single) &&
        !map.AdvanceTier(rifle.Owner()) && map.Kills(replacement.Owner()) == 1,
        "slot reuse starts fresh and stale kills and admin requests cannot change the replacement");
    custom::WeaponMastery testMap({4, 8, 20}, modifiers);
    Expect(!testMap.RecordKill({1, 1, 0}) && !testMap.RecordKill({1, 1, 99}) &&
        !testMap.RecordKill({1, 1, csol::WeaponIdLimit}) && !testMap.Kills(rifle.Owner()),
        "invalid damage sources do not count toward the shared tier");
    Expect(!testMap.RecordKill(knife) && testMap.AdvanceTier(rifle.Owner()) == 1 &&
        testMap.Kills(single.Owner()) == 4 && testMap.NextThreshold(testMap.Tier(dual.Owner())) == 8,
        "admin rounds partial progress up to the next configured player threshold");
    Expect(testMap.AdvanceTier(single.Owner()) == 2 && !testMap.RecordKill(rifle) && testMap.Kills(knife.Owner()) == 9,
        "earned progress continues from an administered tier on a different weapon");
    Expect(testMap.AdvanceTier(dual.Owner()) == 3 && !testMap.AdvanceTier(knife.Owner()) &&
        testMap.Kills(rifle.Owner()) == 20 && !testMap.NextThreshold(testMap.Tier(single.Owner())),
        "maximum tier has no next threshold or repeated promotion");
    const custom::WeaponMastery nextMap({100, 500, 1000}, modifiers);
    Expect(nextMap.Tier(single.Owner()) == 0, "next map starts with a fresh player ledger");
}
}

int main(int argc, char** argv)
{
    try
    {
        Require(argc > 1, "explicit mastery group");
        const std::string_view group = argv[1];
        if (group == "ledger") Ledger();
        else
        {
            const auto runRoot = argc > 2 ? fs::absolute(argv[2]) : fs::absolute(argv[0]).parent_path();
            Configure(runRoot, group);
            if (group == "progression") Progression();
            else if (group == "sources") Sources();
            else if (group == "weapons") WeaponActions();
            else if (group == "catalog") Catalog();
            else if (group == "special") SpecialKills();
            else if (group == "attacks") AttackCases();
            else if (group == "disabled") Disabled();
            else throw std::runtime_error("unknown mastery SDK group");
        }
    }
    catch (const std::exception& error)
    { ++sdk_test::failures; std::cerr << "ERROR " << error.what() << '\n'; }
    std::cout << "behaviorChecks=" << kick_test::behaviorChecks << " checks=" << sdk_test::checks
        << " failures=" << sdk_test::failures << '\n';
    return sdk_test::failures ? 1 : 0;
}
