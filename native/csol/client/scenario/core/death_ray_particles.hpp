// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "../../../scenario/custom/death_ray.hpp"
#include "../../../scenario/bosses/teddy_spark_particle.hpp"

namespace csol::client::ray_particles
{
using teddy_sparks::Vec3;
using teddy_sparks::Particle;

struct Impact
{
    Vec3 origin;
    float growth;
    int rotation;
};
struct Sprite
{
    Particle value;
    unsigned shooter{}; // 1..32 for a persistent muzzle. Impact puffs are unowned.
};

// Original sfpistol (0xEB), client 025ADBD5 -> 02AD2C30 -> 01DE3CF0.
// The sprite itself supplies the muzzle color, with a white multiplier.
inline Sprite Muzzle(unsigned actor, const Vec3& position, float now) noexcept
{
    Particle p;
    p.origin = position;
    p.color = {255, 255, 255};
    p.born = now;
    p.die = now + scenario::enchant::ray::Life;
    p.alpha = 225.f;
    p.size = 10.f;
    p.gravity = p.growth = 0;
    return {p, actor};
}

// 02A3E459 -> 02AA49B0 -> 02AA6650, owner 0, flags 0x30.
// Random count, growth and rotation belong to the emitter, not each puff.
template<class Random>
Sprite Spawn(const Impact& event, float emitted, float born, Random& random)
{
    Particle p;
    p.origin = event.origin;
    for (auto& speed : p.velocity) speed = random(-1.f, 1.f) * 10.f;
    p.velocity[2] += 20.f;
    random(1.f, 1.5f); // shared factory mass
    p.color = {185, 250, 30};
    p.born = born;
    p.die = emitted + .3f;
    p.size = 3.f;
    p.alpha = 230.f;
    p.growth = event.growth;
    p.rotationVelocity = event.rotation * .1f;
    p.gravity = 0;
    return {p};
}

inline void Tick(Sprite& sprite, float now, float previous) noexcept
{
    auto& p = sprite.value;
    const float age = now - p.born;
    if (!(age >= 0 && now < p.die) || !std::isfinite(previous))
    {
        p.die = now;
        return;
    }
    if (sprite.shooter)
    {
        p.frame = static_cast<int>(age * 5.f) % 2;
        return;
    }
    p.frame = static_cast<int>(age * 2.f) % 12;
    p.size = 3.f + age * (p.growth * 30.f);
    // client 01DE3490. Zero fade uses the actual remaining lifetime at birth.
    p.alpha = (1.f - age / (p.die - p.born)) * 230.f;
    if (p.alpha < 1.f) p.die = now;
    p.roll = 1.f + age * (p.rotationVelocity * 30.f) * p.rotationVelocity;
    for (unsigned axis = 0; axis != 3; ++axis)
        p.origin[axis] += p.velocity[axis] * (now - previous);
}
}
