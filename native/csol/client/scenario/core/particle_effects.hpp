// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <array>
#include <iosfwd>
struct model_s;
struct client_data_s;

namespace csol::client
{
void InitializeParticleEffects();
void ResetParticleEffects();
void ShutdownParticleEffects();
void CacheParticleHudTime(float time);
void CacheParticleClientData(const client_data_s& data);
void UpdateParticleEmitters();
void UpdateDeathRayParticles(unsigned actor, float now, const model_s* muzzle, const model_s* impact,
    const std::array<float, 3>& start, const std::array<float, 3>& end) noexcept;
void StopDeathRayMuzzle(unsigned actor, float now) noexcept;
void DrawParticleEffects();
void ParticleEffectsDiagnostics(std::ostream&);
}
