// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "balrog_state.hpp"

namespace csol::balrog
{
// MP 1141E812's bullet switch. These are independent of the weapon ID.
enum class Bullet : unsigned char { Smg = 1, MachineGun = 26, Rifle = 36, Pistol = 40 };
struct Penetration
{
    int power;
    float distance;
};
constexpr Penetration BulletPenetration(Bullet bullet) noexcept
{
    switch (bullet)
    {
    case Bullet::Smg: return {21, 800.f};
    case Bullet::MachineGun: return {35, 4000.f};
    case Bullet::Rifle: return {45, 8000.f};
    case Bullet::Pistol: return {30, 2000.f};
    }
    return {};
}

namespace gun3
{
inline constexpr int Id = 195, Clip = 30, Reserve = 120, Weight = 25;
inline constexpr int BId = 245;
inline constexpr char Classname[] = "weapon_balrog3";
inline constexpr char BClassname[] = "weapon_balrog3b";
inline constexpr char ViewModel[] = "models/v_balrog3.mdl";
inline constexpr char PlayerModel[] = "models/p_balrog3.mdl";
inline constexpr char WorldModel[] = "models/w_balrog3.mdl";
inline constexpr char Event[] = "events/balrog3.sc"; // Host event-path adaptation.
inline constexpr int BcsFlag = 0x100;

struct Identity
{
    int id;
    std::string_view classname, viewModel, playerModel, worldModel;
};
inline constexpr Identity Identities[]{
    {Id, Classname, "models/v_balrog3.mdl", "models/p_balrog3.mdl", "models/w_balrog3.mdl"},
    {BId, BClassname, "models/v_balrog3b.mdl", "models/p_balrog3b.mdl", "models/w_balrog3b.mdl"}
};
constexpr const Identity* Find(int id) noexcept
{
    for (const auto& identity : Identities) if (identity.id == id) return &identity;
    return nullptr;
}
constexpr const Identity* Find(std::string_view name) noexcept
{
    for (const auto& identity : Identities) if (identity.classname == name) return &identity;
    return nullptr;
}

// MP 10FF4160 reads accuracy and mode before Fire increments the shot count.
inline float Spread(bool bcs, float accuracy, bool grounded, bool forcedAirborne = false,
    bool forcedStanding = false) noexcept
{
    const auto& spread = bcs ? Balrog3Base.bcsSpread : Balrog3Base.spread;
    return accuracy * spread[forcedAirborne || (!grounded && !forcedStanding) ? 0 : 3];
}

inline const std::array<float, 7>& Recoil(bool grounded, bool moving, bool ducking) noexcept
{
    return Balrog3Base.kickBackByPosture[!grounded ? 0 : moving ? 1 : ducking ? 2 : 3];
}
}
}
