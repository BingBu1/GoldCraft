// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "../scenario/bosses/teddy_spark_particle.hpp"

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

namespace csol::balrog3_particles
{
using teddy_sparks::Vec3;
struct Particle : teddy_sparks::Particle { float initialSize{10.f}; };
inline constexpr std::array<std::string_view, 2> Sprites{
    "sprites/balrog5stack.spr", "sprites/balrog5stack_blue.spr"};
inline constexpr int Frames = 4, Fps = 10, RenderMode = 5;
struct Emitter
{
    Vec3 origin{}, velocity{};
    std::uint8_t sprite{};
    float size{10.f};
};

inline std::optional<std::uint8_t> Identify(std::span<const std::uint8_t> bytes)
{
    for (std::uint8_t i = 0; i != Sprites.size(); ++i)
        if (bytes.size() > Sprites[i].size() && bytes[Sprites[i].size()] == 0 &&
            std::string_view(reinterpret_cast<const char*>(bytes.data()), Sprites[i].size()) == Sprites[i])
            return i;
    return {};
}

// Original MP10FF7EFB ->11493800 and client02AA54A0. Only the proved
// owner0/flags30 BCS contracts; host coordinates are signed-short eighths.
inline std::optional<Emitter> Read(std::span<const std::uint8_t> bytes)
{
    const auto sprite = Identify(bytes);
    if (!sprite || bytes.size() != Sprites[*sprite].size() + 64) return {};
    std::size_t at = Sprites[*sprite].size() + 1;
    const auto byte = [&] { return bytes[at++]; };
    const auto word = [&] { const unsigned low = byte(); return low | unsigned(byte()) << 8; };
    const auto integer = [&] { const std::uint32_t low = word(); return low | std::uint32_t(word()) << 16; };
    Emitter event;
    event.sprite = *sprite;
    if (word() != 0) return {};
    for (auto* vector : {&event.origin, &event.velocity})
        for (float& coordinate : *vector)
            coordinate = static_cast<float>(std::bit_cast<std::int16_t>(
                static_cast<std::uint16_t>(word()))) * .125f;
    if (word() != 1 || integer() != 0x3c23d70au || integer() != 0x3ecccccdu ||
        integer() != 0x30u) return {};
    for (unsigned expected : {0u, 10u, 5u, 230u, 255u, 210u, 210u})
        if (byte() != expected) return {};
    if (integer() != 0u) return {};
    const auto size = integer();
    if (size != 0x41200000u && size != 0x41e00000u) return {};
    event.size = std::bit_cast<float>(size);
    for (std::uint32_t expected : {0u, 0x40b00000u, 0x40400000u, 0u, 0u})
        if (integer() != expected) return {};
    return at == bytes.size() ? std::optional{event} : std::nullopt;
}

// Original factory samples birth independently from the emitter's life clock.
// Zero variance still consumes three RNG calls; mass consumes the fourth.
template<class Random>
Particle Spawn(const Emitter& event, float emitterTime, float born, Random& random)
{
    Particle particle;
    particle.origin = event.origin;
    for (unsigned axis = 0; axis != 3; ++axis)
        particle.velocity[axis] = random(-1.f, 1.f) * 0.f + event.velocity[axis];
    random(1.f, 1.5f);
    particle.born = born;
    particle.die = emitterTime + .4f;
    particle.initialSize = particle.size = event.size;
    particle.growth = 3.f;
    particle.alpha = 230.f;
    particle.rotationVelocity = 0.f;
    particle.gravity = 0.f;
    particle.color = {255, 210, 210};
    particle.sprite = event.sprite;
    return particle;
}

// Original02AD3F10 ->01DE5260: looping frame, shrink0, grow3, fade5.5,
// rotation0 and gravity0. No owner attachment, collision or light-color sample.
inline bool Tick(Particle& particle, float now, float previousTime, float gravity, int frames)
{
    if (frames != Frames || !std::isfinite(now) || !std::isfinite(previousTime) ||
        !std::isfinite(gravity) || now < particle.born) return false;
    const float age = now - particle.born;
    if (particle.alpha > 0.f) particle.alpha -= age * .1f;
    if (particle.alpha < 0.f) { particle.alpha = 0.f; particle.die = now; }
    const float animation = age * static_cast<float>(Fps) + 0.f;
    if (!std::isfinite(animation) || animation >= 2147483648.f) return false;
    particle.frame = static_cast<int>(animation) % frames;
    particle.size = particle.initialSize + age * (particle.growth * 30.f);
    if (particle.size < .0001f) particle.die = now;
    particle.alpha = 230.f - (5.5f * 30.f) * age;
    if (particle.alpha < 1.f) particle.die = now;
    const float delta = now - previousTime;
    const float acceleration = ((-delta) * gravity) * 0.f;
    for (unsigned axis = 0; axis != 3; ++axis)
        particle.origin[axis] += particle.velocity[axis] * delta;
    particle.velocity[2] += acceleration;
    if (particle.alpha < 0.f) particle.alpha = 0.f;
    return particle.die == 0.f || now < particle.die;
}
}
