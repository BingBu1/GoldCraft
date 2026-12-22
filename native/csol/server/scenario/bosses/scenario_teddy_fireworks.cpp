// SPDX-License-Identifier: GPL-3.0-or-later
#include "precompiled.h"
#include "scenario_teddy_fireworks.h"
#include "scenario_teddy_resources.h"
#include "../core/game_rules_gate.h"
#include "../core/scenario_runtime.h"
#include "../core/scenario_session.h"
#include <cmath>

#pragma clang fp contract(off)

bool CSOL_TeddyGiftFireworks(const std::shared_ptr<CCSOLScenarioRuntime>& runtime,
    const EHANDLE& gift, csol::scenario::ConfigError& error)
{
    const auto owner = runtime;
    if (!owner || owner->Closing() || !owner->session) return false;
    const auto session = owner->session;
    const auto access = session->Map().EntityAccess();
    const auto generation = owner->Generation();
    const EHANDLE handle = gift;
    CSOLScenarioSdkScope sdk(CSOL_ScenarioOwnerRules(session.get()));
    const auto authority = [&]()
    {
        return sdk.Current() && access && access->Allowed() && !owner->Closing() &&
            owner->Generation() == generation && owner->session == session &&
            session->State() == CSOLScenarioSessionState::Active &&
            session->Map().EntityAccess() == access;
    };
    if (!authority()) return false;
    auto* identity = handle.Get<CBaseEntity>();
    if (!identity || (identity->pev->flags & FL_KILLME)) return false;
    const auto current = [&]() -> CBaseEntity*
    {
        if (!authority()) return nullptr;
        auto* entity = handle.Get<CBaseEntity>();
        return entity == identity && entity && !(entity->pev->flags & FL_KILLME) ? entity : nullptr;
    };
    if (!g_engfuncs.pfnRandomLong || !g_engfuncs.pfnRandomFloat || !g_engfuncs.pfnEmitSound ||
        g_sModelIndexFireball2 <= 0 || g_sModelIndexFireball2 > 32767)
    { error.message = "Teddy gift firework services are unavailable"; return false; }
    // GiftTouch10997195 copies both vectors by value before109969B0. Preserve
    // this snapshot through RNG/message callbacks, including the later TE3.
    const Vector origin = identity->pev->origin;
    const Vector emission(origin.x + 0.0f, origin.y + 0.0f, origin.z + 50.0f);
    if (!std::isfinite(origin.x) || !std::isfinite(origin.y) || !std::isfinite(origin.z) ||
        !std::isfinite(emission.z))
    { error.message = "Teddy gift firework origin is invalid"; return false; }
    for (std::size_t sprite = 0; sprite < CSOLTeddySpawnSprites.size(); ++sprite)
    {
        CCSOLScenarioMessages::TempEmit effect;
        effect.sprite = CSOLTeddySpawnSprites[sprite];
        effect.attached = false;
        effect.count = 3;
        effect.life = 1.8f;
        effect.flags = 0x50;
        effect.alpha = 240;
        effect.offset = {emission.x, emission.y, emission.z};
        effect.spread = 30;
        effect.size = 180;
        effect.gravity = .01f;
        effect.fade = .1f;
        effect.growth = 2;
        effect.blue = static_cast<float>(RANDOM_LONG(70, 250));
        if (!current()) return false;
        effect.green = static_cast<float>(RANDOM_LONG(70, 250));
        if (!current()) return false;
        effect.red = static_cast<float>(RANDOM_LONG(70, 250));
        if (!current()) return false;
        effect.byte8 = RANDOM_LONG(1, 5);
        if (!current()) return false;
        effect.interval = RANDOM_FLOAT(.1f, .3f);
        if (!current()) return false;
        effect.byte9 = static_cast<int>(16 + sprite);
        effect.byte10 = 5;
        if (!session->Messages().SendTempEmit(effect))
        { error.message = "Teddy gift firework message failed"; return false; }
        if (!current()) return false;
    }
    if (!session->Messages().SendTeddyMeteorExplosion(origin, origin, g_sModelIndexFireball2, 5))
    { error.message = "Teddy gift firework explosion failed"; return false; }
    auto* entity = current();
    if (!entity) return false;
    EMIT_SOUND_DYN2(entity->edict(), CHAN_VOICE, CSOLTeddyGiftFireworkSound, 1.0f, .8f, 0, 100);
    return current() != nullptr;
}
