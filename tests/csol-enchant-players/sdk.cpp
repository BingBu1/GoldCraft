// SPDX-License-Identifier: GPL-3.0-or-later
// sdk_main.cpp comes from tests/csol-player-frost/prepare.py. The original
// tests run first. The new cases use the same SDK actor, motion and status ring.
#define main frost_baseline
#include "sdk_main.cpp"
#undef main
#include "native/csol/server/ammo_enchant.h"
#include "native/csol/server/ammo_enchant_player.h"
#include "native/csol/server/ammo_enchant_effects.h"
#include "native/csol/server/scenario/core/scenario_breakable_guard.h"
#include "native/csol/server/scenario/core/game_rules_gate.h"

namespace
{
namespace fx = csol::scenario::enchant::fx;
using namespace frost_test;
bool feature = true, guarded{}, allied{}, stale{}, consumed{}, respawnDuringPact{};
int cues{}, incoming{};
float lastDamage{}, returned{};
bool swallowed{};
const CSOLAmmoEnchantShot* shot{};
}

// Isolate the surrounding combat, connection and message services. The test
// links the actual player adapter and complete scenario_player_motion.cpp.
struct CSOLScenarioRulesRecord {};
CSOLScenarioSdkScope::CSOLScenarioSdkScope() : m_record(std::make_shared<CSOLScenarioRulesRecord>()) {}
CSOLScenarioSdkScope::~CSOLScenarioSdkScope() = default;
bool CSOLScenarioSdkScope::Current() const { return !stale; }
std::shared_ptr<CCSOLScenarioPlayerRuntime> CSOL_ScenarioPlayerAuthority(const CSOLScenarioEntityAccess*)
{ return Fixture::current->runtime; }
bool CSOLBreakableScope::Current(const CBaseEntity*) { return !stale; }
bool csol::scenario::enchant::Enabled() noexcept { return feature; }
bool CSOLAmmoEnchantDamageGuard::Active() { return guarded; }
const CSOLAmmoEnchantShot* CSOLAmmoEnchantShot::Current() { return shot; }
CSOLAmmoEnchantShot::CSOLAmmoEnchantShot(CBaseEntity*, const Vector&, const CBasePlayerWeapon*, int)
{ shot = this; }
CSOLAmmoEnchantShot::~CSOLAmmoEnchantShot() { shot = nullptr; }
bool CSOLAmmoEnchantShot::Protects(const CBasePlayer&, const entvars_t*) const { return allied; }
void fx::Host::Feedback(CBasePlayer& player, Cue cue)
{
    Check(&player == Fixture::current->player && cue == Cue::Cleanse, "cleanse addresses the current player");
    ++cues;
}
float fx::LethalDamage(CBasePlayer& player, float damage, bool execution)
{
    ++incoming;
    if (respawnDuringPact) ++player.m_iNumSpawns;
    lastDamage = damage;
    swallowed = execution;
    return consumed ? returned : damage;
}

namespace
{
void Holy()
{
    Fixture f;
    const auto state = f.State();
    const auto life = state->monsterLifeSerial;
    const auto unrelated = f.runtime->InstallSkillLabel(f.Handle(), 7, 0, 100);
    f.Trap(5);
    f.Frost(6, .5f);
    Require(f.runtime->ApplySirenShock(*f.player, 10, 3), "sonic slow installed");
    feature = false;
    fx::Host::Cleanse(*f.player);
    Check(!cues && state->sirenShockUntil == 13 && state->monsterMotion.Contains(17) &&
        state->monsterMotion.Contains(53), "disabled enchant leaves speed status alone");
    feature = true;
    fx::Host::Cleanse(*f.player);
    Check(cues == 1 && state->monsterLifeSerial == life && state->monsterMotion.Empty() &&
        !state->sirenShockUntil && !state->sirenReferenceSpeed, "remove both statuses and shock in one life");
    Check(f.player->pev->maxspeed == 250 && f.player->pev->gravity == 1 &&
        state->labels.size() == 1 && state->labels.front().id == unrelated,
        "restore ordinary movement without disturbing unrelated labels");
    fx::Host::Cleanse(*f.player);
    Check(cues == 1, "no redundant reliable cue if no sonic impact was active");
    Require(f.runtime->ApplySirenShock(*f.player, 10, 3), "sonic slow reapplied");
    f.afterReset = [&] {
        f.afterReset = {};
        Require(f.runtime->ApplySirenShock(*f.player, 11, 4), "nested shock admitted");
    };
    fx::Host::Cleanse(*f.player);
    Check(cues == 1 && state->sirenShockUntil == 15, "same-life nested shock survives a cleanse callback");
    f.Frost(6, 80);
    f.afterReset = [&]{ f.afterReset = {}; f.NewLife(); f.Frost(5, 40); };
    fx::Host::Cleanse(*f.player);
    Check(cues == 1 && state->monsterLifeSerial != life && state->monsterMotion.Contains(53) &&
        f.player->pev->maxspeed == 40, "a nested respawn cancels stale feedback and preserves fresh frost");
    f.NewLife();
    bool caught{}, nested = true;
    ConfigError error;
    Require(f.Trap(5, caught, error, [&] {
        fx::Host::Cleanse(*f.player);
        return f.Trap(5, nested, error);
    }), "trap admission remains valid across a nested cleanse");
    Check(caught && !nested && !state->monsterTrapPending, "cleanse preserves the pending trap owner");
}

void Incoming()
{
    using Hit = CSOLAmmoEnchantIncoming;
    Fixture f;
    auto& player = *f.player;
    player.pev->takedamage = DAMAGE_YES;
    entvars_t source{};
    source.flags = FL_CLIENT;
    const auto block = [&](int type) {
        Hit active;
        return active.Block(player, &source, &source, type);
    };
    Check(!block(DMG_BULLET), "ordinary player shot follows native policy");
    {
        CSOLAmmoEnchantShot weapon(nullptr, g_vecZero);
        allied = true;
        Check(block(DMG_BULLET), "direct allied enchanted shot blocked");
        allied = false;
        Check(!block(DMG_BULLET), "unrelated shot unchanged");
    }
    guarded = true;
    Check(block(DMG_BLAST), "guarded splash blocked for team");
    source.flags = FL_MONSTER;
    Check(!block(DMG_CRUSH), "unrelated monster hit can enter a nested callback");
    guarded = false;
    float amount = 99.75f;
    Check(Hit::Commit(player, &source, &source, DMG_CLUB, amount) && incoming == 0 &&
        amount == 99.75f, "nonlethal hits require no pact lookup");
    amount = 100.75f;
    Check(Hit::Commit(player, &source, &source, DMG_CLUB, amount) && lastDamage == 100 &&
        amount == 100.75f && !swallowed, "final integer debit preserves ordinary fractional telemetry");
    amount = .9f;
    Check(Hit::Commit(player, &source, &source, DMG_CLUB, amount) && incoming == 1,
        "sub-integer hit cannot consume a pact");
    amount = 120.f;
    player.pev->flags |= FL_GODMODE;
    Check(Hit::Commit(player, &source, &source, DMG_CLUB, amount) && incoming == 1,
        "god mode does not spend a pact");
    player.pev->flags &= ~FL_GODMODE;
    consumed = true;
    returned = 0;
    Check(!Hit::Commit(player, &source, &source, DMG_CLUB, amount), "absorbed lethal damage stops the tail");
    returned = 40;
    stale = true;
    Check(!Hit::Commit(player, &source, &source, DMG_CLUB, amount) && amount == 120,
        "retired owner cannot commit modified damage");
    stale = false;
    Check(Hit::Commit(player, &source, &source, DMG_CLUB, amount) && amount == 40,
        "valid modified damage follows the original commit path");
    consumed = false;
    respawnDuringPact = true;
    amount = 120;
    Check(!Hit::Commit(player, &source, &source, DMG_CLUB, amount),
        "a respawn cancels even an unchanged lethal amount");
    respawnDuringPact = false;
    constexpr int execution = DMG_CRUSH | DMG_NEVERGIB;
    CSOLAmmoEnchantSwallow operation(&source, player.pev);
    Hit first;
    Require(!first.Block(player, &source, &source, execution), "swallow is never allied damage");
    {
        Hit nested;
        Require(!nested.Block(player, &source, &source, execution), "nested hit admitted");
        Check(Hit::Commit(player, &source, &source, execution, amount) && !swallowed,
            "nested equivalent damage retains ordinary protection");
    }
    Check(Hit::Commit(player, &source, &source, execution, amount) && swallowed,
        "only the matching top-level execution bypasses the pact");
}
}

int main()
{
    if (frost_baseline()) return 1;
    const int before = checks;
    try { Holy(); Incoming(); }
    catch (const std::exception& e) { ++failures; std::cerr << e.what() << '\n'; }
    std::cout << "enchant_player_sdk checks=" << checks - before << " failures=" << failures << '\n';
    return failures ? 1 : 0;
}
