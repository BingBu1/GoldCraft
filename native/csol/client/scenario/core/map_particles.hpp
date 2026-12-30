// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "../../../scenario/core/particle_visibility.hpp"
#include <iosfwd>
namespace csol::client
{
// BSP particle_emitter. See scenario/core/map_particles.hpp.
void InitializeMapParticles();
void UpdateMapParticleEmitters();
// Called from the particle render stage with its frustum, the original
// camera-getter angles and sv_gravity.
void DrawMapParticles(const particles::Frustum& view, const particles::Vec3& camera, float gravity);
void ResetMapParticles();
void MapParticlesDiagnostics(std::ostream& out);
}
