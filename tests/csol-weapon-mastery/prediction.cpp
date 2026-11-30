// SPDX-License-Identifier: GPL-3.0-or-later
#include "../../native/csol/client/weapons/mastery_prediction.hpp"
#include "../../native/csol/client/weapons/mastery_reload_playback.hpp"

#include <cmath>
#include <iostream>
#include <limits>

namespace
{
namespace client = csol::client;
namespace custom = csol::scenario::custom;
constexpr int Rifle = 28;
unsigned checks{}, failures{};

void Check(bool passed, const char* description)
{
    ++checks;
    if (!passed) { ++failures; std::cerr << description << '\n'; }
}

bool Near(float actual, float expected) { return std::fabs(actual - expected) < .0001f; }

struct Snapshot
{
    struct Player
    {
        int m_iId{Rifle}, deadflag{}, health{100}, weaponanim{};
        float m_flNextAttack{}, vuser4[3]{0, 90, 0};
    } client;
    std::array<weapon_data_t, csol::LegacyWeaponLimit> weapondata{};
};

void Apply(const Snapshot& from, Snapshot& to, int buttons = 0)
{
    struct Command { unsigned char msec; int buttons; };
    client::ApplyStockMasteryPrediction(from, to, Command{20, buttons});
}

std::array<std::byte, custom::MasteryPolicySize> Packet(std::array<float, 3> factors)
{
    std::array<std::byte, custom::MasteryPolicySize> bytes{};
    for (std::size_t field = 0; field < factors.size(); ++field)
    {
        const auto bits = std::bit_cast<std::uint32_t>(factors[field]);
        for (unsigned i = 0; i != 4; ++i) bytes[field * 4 + i] = std::byte((bits >> (8 * i)) & 255);
    }
    return bytes;
}
}

int main()
{
    Snapshot from;
    auto& source = from.weapondata[Rifle];
    source.m_iId = Rifle;
    source.m_iClip = 5;
    source.m_fReloadTime = custom::MasteryTierField(3);
    const auto reload = [&]
    {
        auto to = from;
        to.client.m_flNextAttack = 2.43f;
        to.weapondata[Rifle].m_flTimeWeaponIdle = 2.93f;
        to.weapondata[Rifle].m_fInReload = 1;
        Apply(from, to);
        return to;
    };
    Check(Near(reload().client.m_flNextAttack, 2.43f), "absent policy preserves stock even when a snapshot contains the sentinel");
    const auto policy = Packet({.85f, .70f, 1.0f / 1.10f});
    client::masteryPolicyReceived = custom::DecodeMasteryTiming(policy, client::masteryTiming);
    Check(client::masteryPolicyReceived, "three little-endian live timing values are accepted");
    Check(!custom::DecodeMasteryTiming(std::span(policy).first(11), client::masteryTiming) &&
        !custom::DecodeMasteryTiming(Packet({.85f, .70f, std::numeric_limits<float>::quiet_NaN()}), client::masteryTiming),
        "truncated and nonfinite timings are rejected");
    for (unsigned tier = 0; tier <= 3; ++tier)
    {
        source.m_fReloadTime = custom::MasteryTierField(tier);
        const auto to = reload();
        const float duration = 2.45f * (tier == 0 ? 1.0f : tier == 1 ? .85f : .70f);
        Check(Near(to.client.m_flNextAttack, duration - .02f) &&
            Near(to.weapondata[Rifle].m_flTimeWeaponIdle, duration + .5f - .02f),
            "native magazine reload uses the authoritative tier and preserves the half-second idle tail");
        auto fired = from;
        auto& item = fired.weapondata[Rifle];
        item.m_iClip = 4;
        item.m_flNextPrimaryAttack = item.m_flNextSecondaryAttack = .08f;
        Apply(from, fired);
        const float interval = tier == 3 ? .10f / 1.10f : .10f;
        Check(Near(item.m_flNextPrimaryAttack, interval - .02f) &&
            Near(item.m_flNextSecondaryAttack, interval - .02f),
            "only a real shot at tier three predicts the faster synchronized cooldown");
    }

    auto to = from;
    auto& item = to.weapondata[Rifle];
    source.m_iClip = item.m_iClip = 0;
    item.m_flNextPrimaryAttack = .18f;
    Apply(from, to);
    Check(Near(item.m_flNextPrimaryAttack, .18f), "dry fire keeps its original cooldown");
    source.m_fInReload = 1;
    to.client.vuser4[1] = from.client.vuser4[1] - 30;
    item.m_iClip = 29;
    item.m_flNextPrimaryAttack = .08f;
    Apply(from, to);
    Check(Near(item.m_flNextPrimaryAttack, .10f / 1.10f - .02f), "reload transfer and firing in one command still accelerate the committed shot");

    source.m_fInReload = 0;
    to = from;
    item.m_fInSpecialReload = 1;
    item.m_flTimeWeaponIdle = item.m_flNextPrimaryAttack = item.m_flNextSecondaryAttack = .53f;
    to.client.m_flNextAttack = .53f;
    Apply(from, to);
    Check(Near(to.client.m_flNextAttack, .55f * .70f - .02f) &&
        Near(item.m_flNextPrimaryAttack, to.client.m_flNextAttack) && Near(item.m_flNextSecondaryAttack, to.client.m_flNextAttack),
        "pump reload start scales the native lock and attack clocks together");
    source.m_fInSpecialReload = 1;
    to = from;
    item.m_fInSpecialReload = 2;
    item.m_flTimeWeaponIdle = item.m_flNextReload = .48f;
    Apply(from, to);
    Check(Near(item.m_flTimeWeaponIdle, .5f * .70f - .02f) && Near(item.m_flNextReload, item.m_flTimeWeaponIdle),
        "shell insertion scales both native reload clocks once");

    for (const auto shotgun : {5, 21})
    {
        Snapshot closing;
        closing.client.m_iId = shotgun;
        closing.weapondata[shotgun].m_iId = shotgun;
        closing.weapondata[shotgun].m_fInSpecialReload = 1;
        closing.weapondata[shotgun].m_fReloadTime = custom::MasteryTierField(2);
        auto closed = closing;
        closed.client.weaponanim = 4;
        auto& weapon = closed.weapondata[shotgun];
        weapon.m_fInSpecialReload = 0;
        weapon.m_flTimeWeaponIdle = 1.48f;
        Apply(closing, closed);
        Check(Near(weapon.m_flTimeWeaponIdle, 1.5f * .70f - .02f),
            "stock pump closing accelerates its idle deadline");
        closed.client.weaponanim = 2;
        weapon.m_flTimeWeaponIdle = 1.48f;
        Apply(closing, closed);
        Check(Near(weapon.m_flTimeWeaponIdle, 1.48f), "a shot ending reload does not inherit pump timing");
    }

    Snapshot knife;
    knife.client.m_iId = 29;
    auto& blade = knife.weapondata[29];
    blade.m_iId = 29;
    blade.m_iClip = -1;
    blade.m_fReloadTime = custom::MasteryTierField(3);
    for (const int button : {IN_ATTACK, IN_ATTACK2})
    {
        auto swung = knife;
        auto& next = swung.weapondata[29];
        next.m_flNextPrimaryAttack = .38f;
        next.m_flNextSecondaryAttack = .48f;
        Apply(knife, swung, button);
        Check(Near(next.m_flNextPrimaryAttack, .4f / 1.1f - .02f) &&
            Near(next.m_flNextSecondaryAttack, .5f / 1.1f - .02f),
            "both stock knife attacks scale the committed lock without a clip");
    }
    auto shield = knife;
    shield.weapondata[29].m_iWeaponState = 1;
    shield.weapondata[29].m_flNextPrimaryAttack = shield.weapondata[29].m_flNextSecondaryAttack = .38f;
    Apply(knife, shield, IN_ATTACK2);
    Check(Near(shield.weapondata[29].m_flNextPrimaryAttack, .38f), "shield toggle keeps its own cooldown");
    Check(Near(.6f + custom::MasteryRecovery(.6f, .6f, 1.f / 1.1f), 1.2f / 1.1f) &&
        Near(custom::MasteryRecovery(.6f, .6f, .01f), 0.f) &&
        custom::MasteryRecovery(.6f, .65f, 1.f) == .65f,
        "melee recovery scales the full attack interval while preserving its time of contact");

    client::MasteryReloadPlayback playback;
    playback.Begin(91, 3, .85f);
    Check(playback.Active() && Near(playback.Rate(91, 3, 1.5f), 1.0f / .85f) &&
        Near(playback.Rate(91, 3, 1.5f), 1.0f / .85f),
        "the event and render passes share one playback rate");
    playback.Begin(91, 3, .70f);
    Check(Near(playback.Rate(91, 3, 2.0f), 1.0f / .70f), "each shell can restart the same sequence");
    Check(Near(playback.Rate(91, 3, 2.6f), 1.0f) && !playback.Active(),
        "an unrelated restart of the sequence clears the previous rate");
    playback.Begin(91, 3, .85f);
    Check(Near(playback.Rate(92, 3, 3.0f), 1.0f) && !playback.Active(), "weapon change clears the old rate");
    playback.Begin(91, 3, .85f);
    Check(Near(playback.Rate(91, 4, 3.5f), 1.0f) && !playback.Active(), "normal animation clears the old rate");

    client::ResetMasteryPrediction();
    Check(client::MasteryTier(source) == 0 && Near(client::MasteryShotTime(source, .10f), .10f),
        "connection reset discards the previous map's timing policy");
    std::cout << "checks=" << checks << " failures=" << failures << '\n';
    return failures ? 1 : 0;
}
