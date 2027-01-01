// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "../../../scenario/custom/ammo_enchant.hpp"
#include "../../../scenario/custom/body_stains.hpp"
#include <algorithm>
#include <cmath>
#include <numbers>
#include <string_view>

namespace csol::client::glint
{
namespace wire = scenario::enchant;
constexpr bool EndsWith(std::string_view name, std::string_view lower) noexcept
{
    if (name.size() < lower.size()) return false;
    name.remove_prefix(name.size() - lower.size());
    for (std::size_t i = 0; i < lower.size(); ++i)
    {
        const char c = name[i];
        if ((c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : c) != lower[i]) return false;
    }
    return true;
}

constexpr bool Arm(std::string_view model, std::string_view material) noexcept
{
    // test.bmp is the Browning's ref_armsleeve. Other weapons may use that
    // temporary name for an unrelated mesh. forearm.bmp is a gun handguard.
    return scenario::custom::BodyStainArmMaterial(material) ||
        (material.size() == 8 && EndsWith(material, "test.bmp") &&
            EndsWith(model, "guest/cof/browning/v_browning.mdl"));
}

constexpr bool Effect(std::string_view material) noexcept
{
    if (material.size() > 7 && material.front() == '#') material.remove_prefix(7);
    return EndsWith(material, "_fullbright.bmp") || EndsWith(material, "reticle.bmp") ||
        EndsWith(material, "janus1_spark.bmp") || EndsWith(material, "balrog-11_light.bmp") ||
        (material.size() >= 3 && material.front() == '$' && (material[2] == 'a' || material[2] == 'b'));
}

constexpr unsigned Side = 256;
using Pixels = std::array<std::uint8_t, Side * Side>;
inline void Fibres(Pixels& output) noexcept
{
    // Integer wave numbers make both boundaries periodic, including mipmaps.
    // Precompute the harmonics at texel centres once per context.
    float wave[4][Side];
    constexpr int u[]{1, 1, 3, 5}, v[]{8, 17, 37, 67};
    constexpr float phase[]{0, 1.83f, .66f, 3.72f}, weights[]{.245f, .145f, .095f, .057f};
    for (unsigned k = 0; k < 4; ++k)
        for (unsigned i = 0; i < Side; ++i)
            wave[k][i] = weights[k] * std::sin(2 * std::numbers::pi_v<float> *
                (i + .5f * (u[k] + v[k])) / Side + phase[k]);
    for (unsigned y = 0; y < Side; ++y)
        for (unsigned x = 0; x < Side; ++x)
        {
            float g = .405f;
            for (unsigned k = 0; k < 4; ++k)
                g += wave[k][(x * u[k] + y * v[k]) % Side];
            output[y * Side + x] = std::uint8_t(std::clamp(g, 0.f, 1.f) * 255 + .5f);
        }
}

struct Motion
{
    float x, y, u, v, s, t;
};

// Local UV density and two drift directions. Magnitude, colours and pulse
// come from the server's validated style table. Coarse slow waves suit mist,
// narrow crossing fibres suit metal and beams.
inline constexpr Motion Motions[] = {
    {},
    {1.78f, 1.38f, .18f, .19f, -.12f, -.13f}, // arc
    {1.30f, 1.30f, .13f, .07f, -.07f, -.13f}, // frost
    {1.25f, .71f, -.05f, -.09f, .13f, .07f},  // acid
    {1.60f, 1.08f, .09f, .13f, -.17f, -.10f},
    {1.31f, 1.31f, .10f, .12f, -.10f, .14f},  // gravity
    {1.80f, 1.12f, .14f, .19f, -.12f, -.14f},
    {1.24f, 1.14f, -.13f, .13f, .18f, -.12f},
    {1.25f, 1.31f, .13f, -.15f, -.16f, .11f},
    {.90f, 1.36f, .05f, .16f, -.08f, .11f},   // rising heat
    {1.40f, .80f, -.07f, -.10f, .09f, -.13f}, // spreading mist
    {1.05f, .95f, .21f, .08f, -.10f, -.12f},
    {2.10f, 1.78f, .17f, .13f, -.20f, -.15f},
    {1.12f, 1.02f, -.11f, .10f, .07f, -.08f},
    {2.00f, 1.19f, .13f, .14f, -.16f, -.12f},
    {1.48f, 1.54f, -.10f, .17f, .17f, -.11f},
    {1.85f, 1.29f, .14f, .11f, -.16f, -.18f},
    {2.19f, .55f, .13f, .21f, -.12f, -.13f},  // piercing
    {2.23f, 1.89f, -.13f, .16f, .17f, -.13f},
    {1.95f, .85f, .15f, -.14f, -.12f, .16f},
    {1.52f, 1.12f, .19f, .11f, -.14f, -.08f},
    {1.66f, 1.37f, .13f, .13f, -.21f, -.11f},
    {1.45f, 1.24f, -.09f, .15f, .11f, -.19f},
    {1.62f, 1.87f, .15f, -.13f, -.16f, .17f},
    {1.82f, 1.22f, -.13f, .13f, .14f, -.10f},
    {2.58f, .43f, .21f, .03f, -.17f, -.05f},  // laser
    {2.58f, .43f, .21f, .03f, -.17f, -.05f},  // death ray
};
static_assert(std::size(Motions) == wire::Count + 1);

inline float Speed(const wire::Slot& slot, const wire::Hud& hud, const wire::Style& style) noexcept
{
    const float rate = slot.level >= 3 ? 1.32f : 1.f;
    return style.speed * rate * (slot.id == 21 ? 1.f + .06f * std::min(hud.stacks, 15) : 1.f);
}

// Phase is integrated between packets. Scaling absolute map time by a new
// overclock tier would snap all the stripes to a different part of the gun.
inline void Prepare(float (&rows)[5][4], const wire::Slot& slot, const wire::Hud& hud,
    const wire::Style& style, float phase, float seconds, float chargedFor) noexcept
{
    constexpr float power[]{0, .38f, .55f, .72f, .92f}, rim[]{0, .22f, .35f, .50f, .68f};
    const int level = slot.level;
    const auto& motion = Motions[slot.id];
    auto& params = rows[0];
    params[0] = motion.x;
    params[1] = motion.y;
    params[2] = phase;
    params[3] = power[level];
    auto& a = rows[1];
    auto& b = rows[2];
    for (int i = 0; i < 3; ++i)
    {
        const int shift = 16 - 8 * i;
        a[i] = ((style.primary >> shift) & 255) / 255.f;
        b[i] = level == 4 ? ((style.secondary >> shift) & 255) / 255.f :
            level == 3 ? a[i] * .75f + .25f : a[i];
    }
    a[3] = rim[level];
    const float pulse = level < 3 ? 0.f : style.pulse * (slot.branch == 2 ? 1.12f : 1.f);
    b[3] = pulse;
    auto& scroll = rows[3];
    scroll[0] = motion.u;
    scroll[1] = motion.v;
    scroll[2] = level >= 2 ? motion.s : 0;
    scroll[3] = level >= 2 ? motion.t : 0;
    auto& profile = rows[4];
    profile[0] = profile[1] = profile[2] = 0;
    profile[3] = seconds;
    switch (slot.id)
    {
        case 1: profile[0] = .008f; profile[2] = .16f; break;
        case 2: profile[2] = .09f; break;
        case 3: profile[0] = .024f; break;
        case 5: profile[1] = 1; break;
        case 6: profile[2] = .14f; break;
        case 7:
            if (pulse > 0) params[3] *= 1 + .11f * std::sin(seconds * pulse * 2 + .5f);
            break;
        case 8:
            // Pact's transient gauge carries missing HP as a percentage
            // of server maximum, including upgrades above 100 HP.
            params[3] *= 1 + .0042f * hud.charge;
            if (pulse > 0) params[3] *= 1 + .10f * std::sin(seconds * pulse * .61f);
            break;
        case 9: profile[0] = .015f; break;
        case 10: profile[1] = .9f; profile[0] = .012f; break;
        case 11: profile[2] = -.12f; break;
        case 12: profile[2] = .17f; break;
        case 13: profile[1] = .6f; profile[2] = -.1f; break;
        case 14: profile[2] = .16f; break;
        case 15: profile[1] = .85f; break;
        case 16: profile[0] = .018f; profile[2] = .13f; break;
        case 17: profile[2] = .13f; break;
        case 18: profile[0] = .01f; profile[2] = .14f; break;
        case 19: profile[2] = .17f; break;
        case 20:
            if (hud.flags & wire::FinalClip) params[3] *= 1.52f;
            break;
        case 21:
            params[3] *= 1 + .027f * std::min(hud.stacks, 15);
            break;
        case 22:
            if (chargedFor > 0) params[3] *= 1 + .85f * chargedFor;
            break;
        case 23:
            if (level == 4 && pulse > 0)
            {
                const float mix = .5f + .5f * std::sin(seconds * pulse * .31f);
                for (int i = 0; i < 3; ++i)
                {
                    const float offset = mix * (b[i] - a[i]);
                    a[i] += offset;
                    b[i] -= offset;
                }
            }
            break;
        case 24:
            if (pulse > 0)
            {
                // Three accelerating warning beats followed by a reset.
                const float beats = seconds * pulse * .08f;
                const float x = beats - std::floor(beats);
                params[3] *= .89f + .11f * std::cos(2 * std::numbers::pi_v<float> * x * (1 + 2 * x));
            }
            break;
    }
}
}
