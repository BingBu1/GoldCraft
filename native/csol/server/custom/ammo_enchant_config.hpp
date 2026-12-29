// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "../../scenario/custom/ammo_enchant.hpp"
#include "../../weapons/weapon_slots.hpp"
#include "../ammo_enchant_effects_config.hpp"
#include <array>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>

namespace csol::scenario::enchant
{
struct WeaponRule
{
    float procMult{1}, powerMult{1};
    bool perShotOnly{};
    int pactShots{10};
    bool operator==(const WeaponRule&) const = default;
};
struct WeaponOverride
{
    enum : unsigned { Proc = 1, Power = 2, PerShot = 4, Pact = 8 };
    unsigned mask{};
    WeaponRule rule{};
    bool operator==(const WeaponOverride&) const = default;
};
struct Entry
{
    bool enabled{};
    int pack{};
    Style style;
    bool operator==(const Entry&) const = default;
};

// All tunables belong to this custom PvE mode. The host slot/class
// classification is authoritative even if an override exists for an ID.
struct Config
{
    bool enabled{true}, glint{true}, inherit{true};
    std::array<int, 3> prices{40, 40, 50}, xp{60, 120, 240}, upgrade{70, 140, 280};
    int reroll{18};
    float discount{.75f}, coreSeconds{45}, vulnerabilityCap{2}, jackpotCap{5000};
    int coreLimit{6}, gravityLimit{8}, poolLimit{16}, perSecond{8}, perFrame{16}, lights{4};
    std::array<Entry, Count + 1> entries = [] {
        std::array<Entry, Count + 1> result{};
        for (int id = 1; id <= Count; ++id) result[id] = {true, Pack(id), DefaultStyle(id)};
        return result;
    }();
    fx::Config effects;
    // Sniper, pistol, rifle, SMG, MG, shotgun. Pact cost uses the number
    // of real shots, never pellet count or nominal magazine capacity.
    std::array<WeaponRule, 6> classes{{
        {3, 1.5f, false, 4}, {1.8f, 1.2f, false, 6}, {1, 1, false, 10},
        {.7f, .9f, false, 14}, {.5f, .8f, false, 20}, {1, 1, true, 4}
    }};
    std::array<WeaponOverride, WeaponIdLimit> weapons{};
    WeaponRule Rule(int weaponId, int classIndex) const noexcept
    {
        WeaponRule value = classes[classIndex >= 0 && classIndex < int(classes.size()) ? classIndex : 2];
        if (ValidWeaponId(weaponId))
        {
            const auto& change = weapons[weaponId];
            if (change.mask & WeaponOverride::Proc) value.procMult = change.rule.procMult;
            if (change.mask & WeaponOverride::Power) value.powerMult = change.rule.powerMult;
            if (change.mask & WeaponOverride::PerShot) value.perShotOnly = change.rule.perShotOnly;
            if (change.mask & WeaponOverride::Pact) value.pactShots = change.rule.pactShots;
        }
        return value;
    }
    bool operator==(const Config&) const = default;
};

// Parse a bounded, versioned overlay on the defaults. Failure leaves output
// untouched. A missing file is created only by OpenConfig on cold startup.
bool ParseConfig(std::string_view json, Config& output, std::string& error);
std::string SerializeConfig(const Config& config);

// Server thread only. Open at startup with the trusted absolute game directory,
// Close at process shutdown. Zero revision means unavailable / fail closed.
bool OpenConfig(const std::filesystem::path& gameDirectory, std::string& error);
void CloseConfig();
const Config& Settings() noexcept;
std::uint64_t ConfigRevision() noexcept;
bool ConfigBusy() noexcept;
bool SaveSwitches(std::uint64_t expectedRevision, bool enabled, bool glint);
enum class SaveResult { Idle, Saved, Failed };
// Poll even while disabled. The in-memory snapshot changes only on Saved.
SaveResult PollConfig(std::string& error);
}
