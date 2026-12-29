// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

class CBasePlayer;
struct entvars_s;

// A single explicit GrabTick execution owns this tag. A stomp, world crush,
// or nested attack during a hook must still use the ordinary pact rules.
class CSOLAmmoEnchantSwallow final
{
public:
    CSOLAmmoEnchantSwallow(const entvars_s* source, const entvars_s* victim) noexcept
        : previous_(current_), source_(source), victim_(victim) { current_ = this; }
    ~CSOLAmmoEnchantSwallow() { current_ = previous_; }
    CSOLAmmoEnchantSwallow(const CSOLAmmoEnchantSwallow&) = delete;
    CSOLAmmoEnchantSwallow& operator=(const CSOLAmmoEnchantSwallow&) = delete;
private:
    friend class CSOLAmmoEnchantIncoming;
    inline static thread_local CSOLAmmoEnchantSwallow* current_{};
    bool Matches(const entvars_s* victim, const entvars_s* inflictor,
        const entvars_s* attacker, bool crush) const noexcept
    {
        return crush && victim && attacker && victim_ == victim && source_ == attacker && attacker == inflictor;
    }
    CSOLAmmoEnchantSwallow* previous_{};
    const entvars_s *source_{}, *victim_{};
    unsigned depth_{};
    bool claimed_{}, matched_{};
};

class CSOLAmmoEnchantIncoming final
{
public:
    CSOLAmmoEnchantIncoming() = default;
    ~CSOLAmmoEnchantIncoming() { if (tag_) --tag_->depth_; }
    CSOLAmmoEnchantIncoming(const CSOLAmmoEnchantIncoming&) = delete;
    CSOLAmmoEnchantIncoming& operator=(const CSOLAmmoEnchantIncoming&) = delete;
    // ReAPI hooks can nest another hit or change the inflictor. Check both
    // the incoming and the final tuple, exactly once per GrabTick execution.
    void Enter(const entvars_s* victim, const entvars_s* inflictor, const entvars_s* attacker, bool crush) noexcept
    {
        tag_ = CSOLAmmoEnchantSwallow::current_;
        if (tag_ && ++tag_->depth_ == 1)
        {
            tag_->matched_ = !tag_->claimed_ && tag_->Matches(victim, inflictor, attacker, crush);
            tag_->claimed_ = true;
        }
    }
    static bool Swallowed(const entvars_s* victim, const entvars_s* inflictor,
        const entvars_s* attacker, bool crush) noexcept
    {
        const auto* tag = CSOLAmmoEnchantSwallow::current_;
        return tag && tag->depth_ == 1 && tag->matched_ && tag->Matches(victim, inflictor, attacker, crush);
    }
    bool Block(CBasePlayer& target, const entvars_s* inflictor, const entvars_s* attacker, int type);
    static bool Commit(CBasePlayer& target, const entvars_s* inflictor, const entvars_s* attacker,
        int type, float& damage);
private:
    CSOLAmmoEnchantSwallow* tag_{};
};
