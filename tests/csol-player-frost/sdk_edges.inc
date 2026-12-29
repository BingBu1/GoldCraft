// SPDX-License-Identifier: GPL-3.0-or-later
// Deliberately controlled admission/session/publication edges. These are NOT
// substitutes for the compiled production Resolve/motion/label/life methods.
bool CCSOLScenarioPlayerRuntime::Active() const
{return m_active&&frost_test::runtimeCurrent;}
bool CCSOLScenarioPlayerRuntime::Activate(){m_active=true;return true;}
bool CCSOLScenarioPlayerRuntime::SetProfile(CBasePlayer& player,CSOLScenarioPlayerProfile profile)
{
    auto state=std::make_shared<CSOLScenarioPlayerRuntimeState>();
    state->player=EHANDLE(&player);state->generation=++frost_test::nextGeneration;
    state->profile=std::move(profile);state->monsterLifeSerial=1;
    m_players[1]=std::move(state);return true;
}
bool CCSOLScenarioPlayerRuntime::PublishLabels(
    const std::shared_ptr<CSOLScenarioPlayerRuntimeState>& state,float)
{
    ++frost_test::published;auto callback=frost_test::publishing;if(callback)callback();
    return Resolve(state->player)==state;
}
bool CCSOLScenarioPlayerRuntime::RemoveProtectionAt(CSOLScenarioPlayerRuntimeState&,CBasePlayer&,std::size_t)
{throw std::runtime_error("unrelated protection expiration is outside the frost SDK boundary");}
