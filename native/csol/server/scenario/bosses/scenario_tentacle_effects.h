// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "scenario_teddy_tentacle.h"
#include <memory>

class CCSOLScenarioSession;

// Production CTentacle effect writers for one scenario session (MP 113E9760
// tail): red-blood gate (csol_red_blood, the documented replacement of the CSO
// lobby flag), MPToCL {50}, 113E7810 concretegibs debris and the 11532450
// radius-300 ScreenShake 0x4000/0x1000/0x0300. Identity queries do not call
// engine or plugin callbacks.
class CCSOLSessionTentacleEffects final : public CSOLTeddyTentacleEffects
{
public:
    explicit CCSOLSessionTentacleEffects(const std::shared_ptr<CCSOLScenarioSession>& session);
    const CSOLScenarioEntityAccess* Access() const override { return m_access.get(); }
    bool Current() const override;
    bool RedBloodEnabled() const override;
    bool BloodScreen(edict_t* recipient) override;
    bool Debris(const Vector& origin, int model, int count) override;
    bool Shake(edict_t* recipient) override;
private:
    std::weak_ptr<CCSOLScenarioSession> m_session;
    std::shared_ptr<const CSOLScenarioEntityAccess> m_access;
};
