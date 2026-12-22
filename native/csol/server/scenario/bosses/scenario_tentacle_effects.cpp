// SPDX-License-Identifier: GPL-3.0-or-later
#include "precompiled.h"
#include "scenario_tentacle_effects.h"
#include "scenario_boss_hit_effect.h"
#include "../core/scenario_session.h"

CCSOLSessionTentacleEffects::CCSOLSessionTentacleEffects(const std::shared_ptr<CCSOLScenarioSession>& session)
    : m_session(session), m_access(session ? session->Map().EntityAccess() : nullptr) {}

bool CCSOLSessionTentacleEffects::Current() const
{
    const auto session = m_session.lock();
    return session && m_access && m_access->Allowed() &&
        session->State() == CSOLScenarioSessionState::Active && session->Map().EntityAccess() == m_access;
}

bool CCSOLSessionTentacleEffects::RedBloodEnabled() const { return CSOL_BossRedBloodEnabled(); }

bool CCSOLSessionTentacleEffects::BloodScreen(edict_t* recipient)
{
    const auto session = m_session.lock();
    return Current() && session->Messages().SendBloodScreen(recipient);
}

bool CCSOLSessionTentacleEffects::Debris(const Vector& origin, int model, int count)
{
    const auto session = m_session.lock();
    const float position[3]{origin.x, origin.y, origin.z};
    return Current() && session->Messages().SendTeddyTentacleDebris(position, model, count);
}

bool CCSOLSessionTentacleEffects::Shake(edict_t* recipient)
{
    const auto session = m_session.lock();
    return Current() && session->Messages().SendTeddyTentacleShake(recipient);
}
