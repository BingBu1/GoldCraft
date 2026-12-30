// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

namespace csol::scenario_arms
{
// IDs and stock resources are taken from the matched CSOL MP/client/HW
// evidence recorded in analysis/scenario-supply-20261223/preedit.md.
// Modified firing cadence and SVD EX magazine behavior are explicit host rules.
struct Weapon
{
    int id;
    const char* classname;
    const char* viewModel;
    const char* playerModel;
    const char* worldModel;
    const char* event;
    const char* secondEvent;
    const char* hud;
    const char* ammo;
    int clip;
    int reserve;
    float speed;
    int normalDamage, zombieDamage, scenarioDamage;
    float rangeModifier;
    int penetration, drawAnim, reloadAnim;
    int position;
    float cycle;
    float reload;
};

inline constexpr int AK = 50, DualMP7 = 48, Svd = 72, WaterGun = 68;
inline constexpr float AkCycle = .0955f;
inline constexpr int SvdClip = 45;
inline constexpr Weapon Weapons[]{
    {AK, "weapon_ak47l", "models/v_ak47_long.mdl", "models/p_ak47_long.mdl",
        "models/w_ak47_long.mdl", "events/ak47l.sc", nullptr,
        "sprites/csol/weapon_ak47l_v1.txt", "762Nato", 60, 90, 235, 25, 190, 150, .98f, 2, 2, 1, 1, AkCycle, 2.45f},
    {DualMP7, "weapon_mp7a1d", "models/v_dmp7a1.mdl", "models/p_dmp7a1.mdl",
        "models/w_dmp7a1.mdl", "events/mp7a1d_left.sc", "events/mp7a1d_right.sc",
        "sprites/csol/weapon_mp7a1d_v1.txt", "46mm", 80, 80, 250, 22, 185, 200, .9f, 3, 15, 14, 2, .07f, 3.6f},
    {Svd, "weapon_svdex", "models/v_svdex.mdl", "models/p_svdex.mdl",
        "models/w_svdex.mdl", "events/svdex.sc", "events/svdex2.sc",
        "sprites/csol/weapon_svdex_v1.txt", "762Nato", SvdClip, 90, 270, 70, 1100, 480, .99f, 2, 3, 2, 1, AkCycle, 3.8f},
    {WaterGun, "weapon_watergun", "models/v_watergun.mdl", "models/p_watergun.mdl",
        "models/w_watergun.mdl", "events/watergun.sc", nullptr,
        "sprites/csol/weapon_watergun_v1.txt", "h2o", 40, 120, 250, 23, 60, 70, .8f, 1, 2, 1, 1, .067f, 2.7f}
};

inline constexpr char WaterMuzzleSprite[] = "sprites/csol/muzzleflash11.spr";
inline constexpr const char* SvdGrenadeModel = "models/shell_svdex.mdl";
inline constexpr const char* SvdMuzzleSprite = "sprites/muzzleflash12.spr";
inline constexpr const char* SvdSmokeSprite = "sprites/smoke.spr";
inline constexpr const char* SvdGrenadeClassname = "svd_rocket";
inline constexpr int SvdGrenadeCapacity = 60;
inline constexpr int SvdGrenadeDamage = 5800;
inline constexpr float SvdGrenadeCycle = .3f;

inline constexpr char SecondaryAmmo[] = "SVDEXgrenades";
inline constexpr char AmmoAtlas[] = "sprites/csol/640hud7_v2.spr";
inline constexpr char Shell[] = "models/rshell.mdl";
inline constexpr char HeavyShell[] = "models/rshell_big.mdl";
inline constexpr char LauncherSound[] = "weapons/svdex-launcher.wav";
inline constexpr const char* FireSounds[]{"weapons/ak_long-1.wav", "weapons/Dmp7-1.wav", "weapons/svdex-1.wav", "weapons/water-1.wav"};
static_assert(sizeof(FireSounds) / sizeof(*FireSounds) == sizeof(Weapons) / sizeof(*Weapons));

// The WaterGun event traces two visual segments. MP fires one damage trace.
struct Bullet { int power; float distance; int effects; };
constexpr Bullet Ballistics(const Weapon& gun) noexcept
{
    if (gun.id == WaterGun) return {21, 800.f, 2};
    if (gun.id == DualMP7) return {25, 500.f, gun.penetration};
    return {39, 5000.f, gun.penetration};
}
constexpr bool HasSecondary(int id) noexcept { return id == AK || id == Svd; }
constexpr bool RandomFireSequence(int id) noexcept { return id == AK || id == WaterGun; }
inline constexpr int Left = 1;
inline constexpr int Delayed = 2;
inline constexpr int Direction = 16;
inline constexpr int Paired = 64;

constexpr float InitialAccuracy(int id) noexcept { return id == AK ? .2f : 0.f; }
constexpr float FireIdle(int id) noexcept { return id == AK ? 1.9f : id == Svd ? 6.f : 2.f; }
constexpr float Idle(int id) noexcept { return id == DualMP7 ? 60.f : id == Svd ? 6.f : 20.f; }
constexpr float Empty(int id) noexcept { return id == Svd ? .4f : .2f; }
constexpr float DrawTime(int id) noexcept { return id == Svd ? 1.f : .75f; }
constexpr int IdleAnimation(int id, int clip) noexcept { return id == DualMP7 && clip == 1 ? 1 : 0; }
constexpr int FireAnimation(int id, bool left, int remaining, int randomSequence) noexcept
{
    if (RandomFireSequence(id)) return randomSequence;
    if (id == Svd) return 1;
    return (left ? 2 : 8) + (remaining <= 1 ? 5 : 0);
}
// The stock positive-reserve sequence 5 reloads a single grenade, even
// playing loading sounds after the button is released. Use the launch-only
// sequence on every shot of the independent 60-round configuration.
inline constexpr int GrenadeAnimation = 6;

struct Motion
{
    bool grounded, crouched;
    float speed;
};
constexpr float Spread(int id, float accuracy, Motion m, bool movingShot) noexcept
{
    // MP 111F4D83 checks the scenario moving-shot flag before airborne/velocity.
    if (id == Svd && movingShot) return .007f;
    if (id == Svd)
        return !m.grounded ? .8f : m.speed > 140 ? .015f : m.speed > 10 ? .01f : m.crouched ? .003f : .007f;
    // MP 1128E69A checks the scenario walking-fire flag before FL_ONGROUND.
    if (id == WaterGun) return (movingShot || m.grounded ? .03f : .2f) * accuracy;
    if (id == DualMP7) return (m.grounded ? .035f : .375f) * accuracy;
    return !m.grounded ? .04f + .4f * accuracy : m.speed > 140 ? .03f + .02f * accuracy : .02f * accuracy;
}
constexpr float Accuracy(int id, int shots) noexcept
{
    if (id == Svd) return 0;
    if (shots <= 0) return InitialAccuracy(id);
    if (id == WaterGun) return shots >= 9 ? .8f : float(shots * shots) / 230.f + .45f;
    if (id == DualMP7)
        return shots >= 14 ? 1.5f : float(shots * shots) / 190.f + .6f;
    return shots >= 6 ? 1.f : float(shots * shots * shots) / 200.f + .35f;
}

struct Kick
{
    float pitch, yaw, pitchGrowth, yawGrowth, pitchLimit, yawLimit;
    int change;
};
constexpr Kick Recoil(int id, Motion m) noexcept
{
    if (id == WaterGun)
    {
        if (!m.grounded) return {.9f,.475f,.35f,.0425f,5,3,6};
        if (m.speed > 0) return {.5f,.275f,.2f,.03f,3,2,10};
        if (m.crouched) return {.2f,.125f,.085f,.01f,2,1,10};
        return {.225f,.17f,.1f,.01f,2,1,10};
    }
    if (id == AK)
    {
        if (!m.grounded) return {1,.5f,.25f,.175f,4.5f,3,2};
        if (m.speed > 0) return {.412f,.15f,.075f,.015f,2.5f,.5f,4};
        if (m.crouched) return {.3f,.15f,.05f,.005f,2.5f,.5f,5};
        return {.4f,.15f,.063f,.015f,2.5f,.5f,4};
    }
    if (!m.grounded) return {1,.55f,.4f,.05f,5,3.25f,9};
    if (m.speed > 0) return {.6f,.3f,.25f,.035f,3.5f,2.75f,7};
    if (m.crouched) return {.25f,.175f,.125f,.02f,2.25f,1.2f,10};
    return {.275f,.2f,.15f,.02f,3,1.75f,9};
}

constexpr bool ValidGrenades(int count) noexcept { return count >= 0 && count <= SvdGrenadeCapacity; }
constexpr bool ConsumeGrenade(int& count, bool launched) noexcept
{
    if (!launched || !ValidGrenades(count) || count == 0) return false;
    --count;
    return true;
}
inline constexpr int BlastRadius = static_cast<int>(5.f * 39.37f);
constexpr float BlastDamage(float damage, float distance, bool self) noexcept
{
    if (!(distance >= 0 && distance < BlastRadius)) return 0;
    return (damage - distance * (damage / BlastRadius)) * (self ? .02f : 1.f);
}

// A single unbiased roll, including both endpoints. Reject bad engine results.
constexpr int Starter(int roll) noexcept
{
    if (roll < 1 || roll > 100) return 0;
    return roll <= 45 ? AK : roll <= 90 ? DualMP7 : Svd;
}

constexpr const Weapon* Find(int id) noexcept
{
    for (const auto& weapon : Weapons) if (weapon.id == id) return &weapon;
    return nullptr;
}
}
