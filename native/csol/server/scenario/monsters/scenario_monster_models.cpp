// SPDX-License-Identifier: GPL-3.0-or-later
#include "precompiled.h"
#include "scenario_monster_models.h"
#include "scenario_monster_pool.h"
#include "scenario_monster_resources.h"
#include "../../../scenario/bosses/oberon_hint.hpp"
#include "../bosses/scenario_oberon_resources.h"
#include "../bosses/scenario_dione_resources.h"
#include "../bosses/scenario_angra_resources.h"
#include "../bosses/scenario_revenant.h"
#include "../bosses/scenario_light_zombie.h"
#include "../bosses/scenario_light_zombie_bomb.h"
#include "../bosses/scenario_teddy_tentacle.h"
#include "../bosses/scenario_teddy_resources.h"
#include "../../../scenario/bosses/grasshopper.hpp"

#include <set>

namespace
{
constexpr char ZombieGibFlesh[] = "models/gib_lung.mdl";
constexpr char ZombieGibFleshFallback[] = "models/fleshgibs.mdl";
constexpr char ZombieGibSkull[] = "models/gib_skull.mdl";
constexpr char ZombieGibLegBone[] = "models/gib_legbone.mdl";
constexpr char ZombieGibSound[] = "goldcraft/killzombie.wav";
constexpr char ZombieGibSoundFile[] = "sound/goldcraft/killzombie.wav";

struct Operation
{
    bool& busy;
    explicit Operation(bool& value) : busy(value) { busy = true; }
    ~Operation() { busy = false; }
};

bool Fail(csol::scenario::ConfigError& error, const char* reason)
{
    error = {0, reason};
    return false;
}
}

bool CCSOLMonsterModels::Reset()
{
    if (m_busy) return false;
    m_indices = {};
    m_deathSounds = {};
    m_oberonBlackHoleModel = 0;
    m_zombieGibs = {};
    m_lightZombieBomb = {};
    m_teddyGround = {};
    m_teddyMeteor = {};
    m_ready = false;
    return true;
}

bool CCSOLMonsterModels::Precache(const csol::scenario::MonsterTypeTable& types,
    csol::scenario::ConfigError& error, const csol::scenario::MonsterType* elite,
    const csol::scenario::ChampionTable* champions,
    bool (*sessionCheck)(const void*), const void* sessionContext)
{
    error = {};
    if (m_busy) return Fail(error, "scenario monster model operation is already active");
    Reset();
    Operation operation(m_busy);
    const auto current = [&] { return !sessionCheck || sessionCheck(sessionContext); };
    if (!current()) return false;
    // A model/sound hook may retire the map. Stop at that callback before any
    // later engine operation, and leave this map's cache uncommitted.
    const auto precacheModel = [&](const char* path)
    {
        if (!current() || !g_engfuncs.pfnPrecacheModel) return 0;
        const int index = PRECACHE_MODEL(path);
        return current() ? index : 0;
    };
    std::array<bool, csol::scenario::ServerAppearanceCount> needed{};
    bool needsOberon{};
    bool needsDione{};
    bool needsAngra{};
    bool needsRevenant{};
    bool needsLightZombie{};
    bool needsTeddy{};
    bool needsGrasshopper{};
    // Validate every effective type before the first irreversible engine call.
    for (const auto& [key, row] : types.byId)
    {
        if (row >= types.rows.size() || types.rows[row].Key() != key)
            return Fail(error, "scenario monster type index is invalid");
        const auto* appearance = csol::scenario::FindMonsterAppearance(types.rows[row].appearance);
        if (!appearance) return Fail(error, "scenario monster appearance is not in the original catalog");
        needed[appearance->index] = true;
        needsOberon = needsOberon || types.rows[row].id == CSOLOberonMonsterTypeId;
        needsAngra = needsAngra || types.rows[row].id == csol::scenario::angra::Record;
        needsDione = needsDione || types.rows[row].id == csol::scenario::dione::TypeId;
        needsRevenant = needsRevenant || types.rows[row].id == csol::scenario::revenant::TypeId;
        needsLightZombie = needsLightZombie || types.rows[row].id == csol::scenario::light_zombie::TypeId;
        needsTeddy = needsTeddy || types.rows[row].id == csol::scenario::teddy::TypeId;
        needsGrasshopper = needsGrasshopper || types.rows[row].id == csol::scenario::grasshopper::TypeId;
    }
    if (elite)
    {
        const auto* appearance = csol::scenario::FindMonsterAppearance(elite->appearance);
        if (elite->id != 32800 || !appearance || appearance->name != "zbs_elite_01")
            return Fail(error, "scenario synthetic elite appearance is invalid");
        needed[appearance->index] = true;
    }
    if (champions)
    {
        std::map<std::pair<std::int16_t, std::uint16_t>, const csol::scenario::MonsterType*> effective;
        for (const auto& row : champions->rows)
            effective[{row.difficulty, static_cast<std::uint16_t>(row.type.id)}] = &row.type;
        for (const auto& [key, type] : effective)
        {
            const auto* appearance = csol::scenario::FindMonsterAppearance(type->appearance);
            if (!appearance) return Fail(error, "scenario champion appearance is not in the original catalog");
            needed[appearance->index] = true;
            needsOberon = needsOberon || type->id == CSOLOberonMonsterTypeId;
        }
    }
    const auto catalog = csol::scenario::ServerMonsterAppearances();
    std::array<int, csol::scenario::ServerAppearanceCount> candidate{};
    std::array<bool, csol::scenario::ServerAppearanceCount> deathSounds{};
    std::set<std::string_view> sounds;
    const auto precacheSound = [&](std::string_view sound)
    {
        if (!current()) return false;
        if (sound.empty() || sounds.contains(sound)) return true;
        if (!g_engfuncs.pfnPrecacheSound || PRECACHE_SOUND(const_cast<char*>(sound.data())) <= 0 || !current())
            return false;
        sounds.insert(sound);
        return true;
    };
    for (std::size_t i = 0; i < needed.size(); ++i)
    {
        if (!needed[i]) continue;
        // Duplicate catalog names/models retain their original indexes but
        // share one engine model entry. No per-spawn precache is performed.
        for (std::size_t previous = 0; previous < i; ++previous)
            if (candidate[previous] && catalog[previous].model == catalog[i].model)
            {
                candidate[i] = candidate[previous];
                break;
            }
        if (!candidate[i])
            candidate[i] = precacheModel(const_cast<char*>(catalog[i].model.data()));
        if (candidate[i] <= 0) return Fail(error, "scenario monster model precache failed");
        if (!precacheSound(catalog[i].deathSound))
            return Fail(error, "scenario monster death sound precache failed");
        deathSounds[i] = !catalog[i].deathSound.empty();
        if (!precacheSound(catalog[i].ambientSound))
            return Fail(error, "scenario monster ambient sound precache failed");
        if (catalog[i].name == "zombiedog" && !precacheSound("zombi/zombiedog_howls.wav"))
            return Fail(error, "scenario monster spawn howl precache failed");
    }
    if (needsOberon)
    {
        m_oberonBlackHoleModel = precacheModel(CSOLOberonBlackHoleModel);
        if (m_oberonBlackHoleModel <= 0)
            return Fail(error, "Oberon blackhole model precache failed");
        if (precacheModel(CSOLOberonKnifeEffectModel) <= 0)
            return Fail(error, "Oberon knife effect model precache failed");
        if (precacheModel(const_cast<char*>(csol::oberon_hint::Sprite)) <= 0)
            return Fail(error, "Oberon start hint sprite precache failed");
        for (const auto* model : CSOLOberonAttackModels)
            if (precacheModel(model) <= 0)
                return Fail(error, "Oberon attack model precache failed");
        for (const auto* sound : CSOLOberonAttackSounds)
            if (!precacheSound(sound))
                return Fail(error, "Oberon attack sound precache failed");
    }
    if (needsDione)
    {
        for (const auto* model : CSOLDioneModels)
            if (precacheModel(const_cast<char*>(model)) <= 0)
                return Fail(error, "Dione model precache failed");
        for (const auto* sprite : CSOLDioneSprites)
            if (precacheModel(const_cast<char*>(sprite)) <= 0)
                return Fail(error, "Dione sprite precache failed");
        for (const auto* sound : CSOLDioneSounds)
            if (!precacheSound(sound))
                return Fail(error, "Dione sound precache failed");
    }
    if (needsAngra)
    {
        for (const auto* path : CSOLAngraAssets)
            if (precacheModel(const_cast<char*>(path)) <= 0)
                return Fail(error, "Angra effect precache failed");
        for (const auto* sound : CSOLAngraSounds)
            if (!precacheSound(sound))
                return Fail(error, "Angra sound precache failed");
    }
    if (needsAngra || needsDione || needsTeddy) // Teddy 109984F0 also PrecacheOther("tentacle")
    {
        // CTentacle::Precache 113E7C10 (all variants), then its debris model.
        for (const auto* model : CSOLTentaclePrecacheModels)
        {
            if (precacheModel(const_cast<char*>(model)) <= 0)
                return Fail(error, "Dione tentacle model precache failed");
            if (std::string_view(model) == "models/bear_candy.mdl" && !precacheSound(CSOLTeddyTentacleSound))
                return Fail(error, "Dione tentacle sound precache failed");
        }
        if (!precacheSound(CSOLTentaclePierceSound) || precacheModel(const_cast<char*>(CSOLTeddyTentacleModels[3])) <= 0)
            return Fail(error, "Dione tentacle resource precache failed");
    }
    if (needsRevenant)
    {
        // CRevenantImprov precache 113D8F30 models (its PrecacheOther entities
        // are not implemented) and the global 122BBDB4 dust model.
        for (const auto* model : CSOLRevenantModels)
            if (precacheModel(const_cast<char*>(model)) <= 0)
                return Fail(error, "Revenant model precache failed");
    }
    std::array<int, 3> teddyGround{};
    std::array<int, 3> teddyMeteor{};
    if (needsTeddy)
    {
        for (std::size_t i = 0; i < CSOLTeddyMeteorEntityModels.size(); ++i)
        {
            teddyMeteor[i] = precacheModel(CSOLTeddyMeteorEntityModels[i]);
            if (teddyMeteor[i] <= 0 || teddyMeteor[i] > 32767)
                return Fail(error, "TeddyBear Meteor or gift-box model precache failed");
        }
        for (std::size_t i = 0; i < CSOLTeddyGroundModels.size(); ++i)
        {
            teddyGround[i] = precacheModel(const_cast<char*>(CSOLTeddyGroundModels[i]));
            if (teddyGround[i] <= 0 || teddyGround[i] > 32767)
                return Fail(error, "TeddyBear ground effect model precache failed");
        }
        if (!precacheSound(CSOLTeddyGroundSound))
            return Fail(error, "TeddyBear ground explosion sound precache failed");
        // CSO loads these TempEmit names from its installed resources. Host
        // adaptation: register them once for stock GoldSrc client downloads.
        for (const auto* sprite : {CSOLTeddySpawnSprites[0], CSOLTeddySpawnSprites[1], CSOLTeddySlidingSprite,
            CSOLTeddyBlackholeSmokeSprite})
            if (precacheModel(const_cast<char*>(sprite)) <= 0)
                return Fail(error, "TeddyBear emitter sprite precache failed");
        for (const auto* sprite : CSOLTeddyMeteorSprites)
            if (precacheModel(const_cast<char*>(sprite)) <= 0)
                return Fail(error, "TeddyBear Meteor sprite precache failed");
        if (!precacheSound(CSOLTeddyGiftFireworkSound))
            return Fail(error, "TeddyBear gift firework sound precache failed");
    }
    if (needsGrasshopper)
    {
        // 10982AF0 (models, awp1.wav, PrecacheOther cloud/dasheffect/shield)
        // and the shared globals its skills read (122BBDB0/122BB46C/122BBD48).
        // smoke_ia/ef_bat are TempEmit names registered for stock downloads.
        for (const auto* model : csol::scenario::grasshopper::PrecacheModels)
            if (precacheModel(const_cast<char*>(model)) <= 0)
                return Fail(error, "Grasshopper model precache failed");
        if (!precacheSound(csol::scenario::grasshopper::PrecacheSound))
            return Fail(error, "Grasshopper sound precache failed");
    }
    std::array<int, 3> lightZombieBomb{};
    if (needsLightZombie)
    {
        // 109871C0: PrecacheOther lightzb_bomb (10987180), lightzb_nukebomb
        // (109871F0), lightzb_blackhole (no MP factory: nothing), explode.wav;
        // then the global 122BBDB0 landing-dust model.
        lightZombieBomb[0] = precacheModel(const_cast<char*>(CSOLLightZombieBombModels[0]));
        if (lightZombieBomb[0] <= 0) return Fail(error, "lightzb_bomb model precache failed");
        for (const auto* sound : CSOLLightZombieBombSounds)
            if (!precacheSound(sound)) return Fail(error, "lightzb_bomb sound precache failed");
        lightZombieBomb[1] = precacheModel(const_cast<char*>(CSOLLightZombieNukeModels[0]));
        lightZombieBomb[2] = precacheModel(const_cast<char*>(CSOLLightZombieNukeModels[1]));
        if (lightZombieBomb[1] <= 0 || lightZombieBomb[2] <= 0) return Fail(error, "lightzb_nukebomb model precache failed");
        for (const auto* sound : CSOLLightZombieNukeSounds)
            if (!precacheSound(sound)) return Fail(error, "lightzb_nukebomb sound precache failed");
        for (const auto* sound : CSOLLightZombieSounds)
            if (!precacheSound(sound)) return Fail(error, "LightZombie sound precache failed");
        for (const auto* model : CSOLLightZombieModels)
            if (precacheModel(const_cast<char*>(model)) <= 0)
                return Fail(error, "LightZombie model precache failed");
    }
    // Optional custom resources are prepared once during map loading, including
    // when the feature is disabled so the administrator can enable it in place.
    CSOLZombieGibModels zombieGibs{};
    if (current() && g_engfuncs.pfnGetFileSize && g_engfuncs.pfnPrecacheSound &&
        g_engfuncs.pfnEmitSound && g_engfuncs.pfnGetFileSize(ZombieGibSoundFile) > 0)
    {
        const auto precacheGib = [&](const char* path)
        {
            if (!current() || g_engfuncs.pfnGetFileSize(path) <= 0) return 0;
            const int index = precacheModel(path);
            return index > 0 && index <= 32767 ? index : 0;
        };
        int flesh = precacheGib(ZombieGibFlesh);
        if (!flesh) flesh = precacheGib(ZombieGibFleshFallback);
        if (flesh && precacheSound(ZombieGibSound))
            zombieGibs = {flesh, precacheGib(ZombieGibSkull), precacheGib(ZombieGibLegBone)};
    }
    if (!current()) return false;
    m_zombieGibs = zombieGibs;
    m_indices = candidate;
    m_deathSounds = deathSounds;
    m_lightZombieBomb = lightZombieBomb;
    m_teddyGround = teddyGround;
    m_teddyMeteor = teddyMeteor;
    m_ready = true;
    return true;
}

int CCSOLMonsterModels::ModelIndex(const csol::scenario::MonsterAppearance& appearance) const
{
    if (!m_ready || appearance.index >= m_indices.size() ||
        &csol::scenario::ServerMonsterAppearances()[appearance.index] != &appearance) return 0;
    return m_indices[appearance.index];
}

void CCSOLMonsterModels::EmitZombieGibSound(CCSOLScenarioMonster& monster) const
{
    if (m_ready && m_zombieGibs.flesh && g_engfuncs.pfnEmitSound)
        EMIT_SOUND_DYN(monster.edict(), CHAN_BODY, ZombieGibSound, 1.0f, ATTN_NORM, 0, PITCH_NORM);
}

bool CCSOLMonsterModels::EmitDeathSound(CCSOLScenarioMonster& monster,
    const csol::scenario::MonsterAppearance& appearance) const
{
    if (!ModelIndex(appearance)) return false;
    if (appearance.deathSound.empty()) return true;
    if (!m_deathSounds[appearance.index] || !g_engfuncs.pfnEmitSound) return false;
    EMIT_SOUND_DYN(monster.edict(), CHAN_BODY, appearance.deathSound.data(),
        1.0f, ATTN_NORM, 0, PITCH_NORM);
    return true;
}

bool CCSOLMonsterModels::Apply(CCSOLScenarioMonster& monster,
    const csol::scenario::RoundMonsterDeltas& delta, csol::scenario::MonsterAttributes& output,
    csol::scenario::ConfigError& error, bool (*sessionCheck)(const void*), const void* sessionContext,
    bool (*attributesApplied)(void*, csol::scenario::ConfigError&), void* attributesContext)
{
    error = {};
    if (sessionCheck && !sessionCheck(sessionContext))
        return Fail(error, "scenario changed before monster model setup");
    if (!g_engfuncs.pfnSetModel || !g_engfuncs.pfnSetSize)
        return Fail(error, "scenario monster model or bounds service is unavailable");
    auto* pool = monster.Pool();
    if (m_busy || !m_ready || !pool || pool->Busy() || !pool->Borrowed(monster) ||
        monster.m_behaviorReady || monster.pev->takedamage != DAMAGE_NO ||
        monster.pev->deadflag != DEAD_NO || !monster.Type())
        return Fail(error, "scenario monster model requires a newly acquired inactive slot");
    const auto* appearance = csol::scenario::FindMonsterAppearance(monster.Type()->appearance);
    if (!appearance || !ModelIndex(*appearance))
        return Fail(error, "scenario monster appearance was not precached for this map");
    csol::scenario::MonsterAttributes attributes;
    if (!csol::scenario::ResolveMonsterAttributes(*monster.Type(), delta, attributes, error)) return false;

    Operation modelsOperation(m_busy);
    const auto slot = monster.Slot();
    const auto lease = pool->Lease(monster);
    monster.pev->health = monster.pev->max_health = attributes.health;
    monster.pev->armorvalue = attributes.armor;
    monster.pev->maxspeed = attributes.speed;
    monster.SpeedState().baseSpeed = attributes.speed;
    // mode15's round-attribute stage tests the case-sensitive model path,
    // not the monster type or a guessed animation availability flag.
    monster.HostState().flinchEnabled = appearance->model.find("deimos") == std::string_view::npos &&
        appearance->model.find("zbs_bossS_jun01") == std::string_view::npos;
    // MP113844F3 initializes the health summary before MP11383727 SET_MODEL.
    // Its messages may retire/reuse this borrow. Do not enter the engine
    // model stage until the original lease and session have been revalidated.
    const bool initialized = !attributesApplied || attributesApplied(attributesContext, error);
    if (sessionCheck && !sessionCheck(sessionContext))
        return Fail(error, "scenario changed during monster attribute notification");
    auto* current = pool->At(slot);
    if (!current || current != &monster || pool->Busy() || !pool->Borrowed(*current) ||
        pool->Lease(*current) != lease)
        return Fail(error, "scenario monster lease changed during attribute notification");
    if (!initialized)
    {
        if (error.message.empty()) error.message = "scenario monster attribute notification failed";
        return false;
    }
    // Holding the pool operation excludes Free/Acquire during engine hooks.
    // OnDestroy can still invalidate the handle; re-resolve after each call.
    Operation poolOperation(pool->m_busy);
    SET_MODEL(monster.edict(), appearance->model.data());
    if (sessionCheck && !sessionCheck(sessionContext))
        return Fail(error, "scenario changed during monster model setup");
    current = pool->At(slot);
    if (current != &monster || !current || !pool->Borrowed(*current))
        return Fail(error, "scenario monster was invalidated during model setup");
    // A pooled slot can change from an ordinary zombie to a Boss and back.
    // Re-evaluate the actual model; never retain the previous shield policy.
    const bool traceHullReady = current->RefreshTraceHull();
    if (sessionCheck && !sessionCheck(sessionContext))
        return Fail(error, "scenario changed during monster trace hull setup");
    current = pool->At(slot);
    if (current != &monster || !current || !pool->Borrowed(*current) || pool->Lease(*current) != lease)
        return Fail(error, "scenario monster was invalidated during trace hull setup");
    if (!traceHullReady)
        return Fail(error, "scenario monster model changed during trace hull setup");
    const Vector mins(appearance->mins.data());
    const Vector maxs(appearance->maxs.data());
    SET_SIZE(current->edict(), mins, maxs);
    if (sessionCheck && !sessionCheck(sessionContext))
        return Fail(error, "scenario changed during monster bounds setup");
    current = pool->At(slot);
    if (current != &monster || !current || !pool->Borrowed(*current))
        return Fail(error, "scenario monster was invalidated during bounds setup");
    output = attributes;
    return true;
}
