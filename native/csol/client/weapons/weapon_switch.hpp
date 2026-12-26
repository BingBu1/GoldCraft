// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "../runtime.hpp"
#include "../../weapons/weapon_slots.hpp"

namespace csol::client
{
// The viewmodel can change before the first live command. Only the pose
// comes from clientdata. Current still owns selection and ammunition.
struct WeaponSwitch
{
    enum class ServerPose { None, Preview, Confirm, Playing };
    ServerPose serverPose{};
    int weapon{}, player{}, model{}, sequence{}, awaitingFrom{};
    const char* openingView{};
    float playingSince{};
    bool shown{};

    void Select(const WeaponCurrent& before, const WeaponCurrent& after)
    {
        // With cl_lw off, the datagram carries a pose but no weapon ID.
        // Only the next reliable change may confirm an already drawn pose.
        if (serverPose == ServerPose::Preview && shown && before.state && before.id == weapon &&
            after.state && ValidWeaponId(after.id) && after.id != before.id)
        {
            serverPose = ServerPose::Confirm;
            weapon = after.id;
            return;
        }
        // A reliable confirmation after the first draw must not restart it.
        if (awaitingFrom && before.state && before.id == awaitingFrom && after.state && after.id == weapon)
        {
            awaitingFrom = 0;
            return;
        }
        *this = {};
        if (after.state && ValidWeaponId(after.id) && (!before.state || before.id != after.id) &&
            (ExtendedWeaponId(after.id) || (before.state && ExtendedWeaponId(before.id))))
            weapon = after.id;
    }

    void Observe(const clientdata_t& source, int owner)
    {
        if (!weapon) return;
        if (source.health <= 0 || source.deadflag || source.iuser1 ||
            ((awaitingFrom || openingView) && source.m_iId != weapon))
        {
            *this = {};
            return;
        }
        if (serverPose != ServerPose::None)
        {
            if (source.m_iId || owner != player || source.viewmodel != model || source.weaponanim != sequence)
                *this = {};
            return;
        }
        if (shown) return;
        playingSince = 0;
        if (source.m_iId != weapon || owner <= 0 || source.viewmodel <= 0 ||
            source.weaponanim < 0 || source.weaponanim > 255)
        {
            model = 0;
            return;
        }
        player = owner;
        model = source.viewmodel;
        sequence = source.weaponanim;
    }
};
inline WeaponSwitch weaponSwitch;

void ObserveWeaponSwitch(const clientdata_t& source, int owner);
}
