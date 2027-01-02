// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "../core/classic_maps.hpp"
#include "../core/classic_survival.hpp"
#include "../core/map_catalog.hpp"
#include "../core/rules_profile.hpp"
#include "monster_types.hpp"

namespace csol::scenario::trapgate
{
// These are host record keys, not indices in the original model catalog.
// A white shadow in an early round is not the invulnerable tracker.
inline constexpr int BerserkTracker = 2845;
inline constexpr int PurpleHeavy = 2823;
inline constexpr int RushGiant = 2844;
inline constexpr int WarningBase = 7000;
enum class Timed : unsigned char { None, Standard, LongStealth, Tracker, Heavy };

// Resolve once for the new borrower. A modern base pursuit map can have
// the same map ID as a classic pursuit or a distinct challenge ticket.
constexpr Timed Skill(int ticket, bool classic, const MonsterType& type)
{
    if (type.champion || type.propensity != 0) return Timed::None;
    if (ticket == TrapgateTicket)
    {
        if (type.id == BerserkTracker && type.skill == 7) return Timed::Tracker;
        if (type.id == PurpleHeavy && type.skill == 1) return Timed::Heavy;
        if (type.skill == 2) return Timed::LongStealth;
    }
    if ((type.skill == 1 || type.skill == 2) && FindClassicMap(ticket) &&
        (classic || ticket == TrapgateTicket || FindSurvivalMapVariant(ticket)))
        return Timed::Standard;
    return Timed::None;
}
}
