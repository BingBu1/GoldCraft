// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "../../scenario/custom/ammo_enchant.hpp"
#include <algorithm>

namespace csol::client
{
struct EnchantPrediction
{
    int weapon{};
    float shot{1}, reload{1};
    bool pact{};

    bool Matches(int id) const noexcept { return weapon != 0 && weapon == id; }

    bool FreeReload(int id) const noexcept { return pact && Matches(id); }

    float Shot(int id, float mastery) const noexcept
    {
        return Matches(id) ? scenario::enchant::CombinedTime(mastery, shot) : mastery;
    }

    float Reload(int id, float mastery) const noexcept
    {
        return Matches(id) ? scenario::enchant::CombinedTime(mastery, reload) : mastery;
    }
};

inline EnchantPrediction enchantPrediction{};

// Local custom weapon predictors borrow the real reserve. Blood Pact only
// changes magazine transfers, never secondary ammo or a HUD reserve value.
struct PredictedMagazine
{
    float& reserve;
    bool free;

    bool Available() const noexcept { return free || reserve > 0; }
    void Load(int& clip, int capacity) const noexcept
    {
        const int space = std::max(0, capacity - clip);
        const int loaded = free ? space : std::clamp(int(reserve), 0, space);
        clip += loaded;
        if (!free) reserve -= loaded;
    }
};

// The native CS predictor owns both the stock reload state machine and its
// automatic retry on an empty clip. It only understands a finite ammo budget.
// Borrow that input for this one command and restore the authoritative count
// after the native transfer has been measured (including shell + fire).
template<class Snapshot> class StockPactReload
{
public:
    StockPactReload(Snapshot& from, Snapshot& to, bool predict) noexcept :
        from_(from), to_(to), original_(from.client.vuser4[1])
    {
        const int id = from.client.m_iId;
        if (!predict || !enchantPrediction.FreeReload(id) || from.client.deadflag ||
            from.client.health <= 0 || id < 1 || id >= 31 ||
            from.weapondata[id].m_iId != id || from.weapondata[id].m_iClip < 0) return;
        // ReGameDLL weapontype.h ClipSizeType in CS weapon-ID order.
        constexpr int sizes[]{0, 13, 0, 10, 0, 7, 0, 30, 30, 0, 30, 20, 25, 30, 35, 25,
            12, 20, 10, 30, 100, 8, 30, 30, 20, 0, 7, 30, 30, 0, 50};
        if (!sizes[id]) return;
        active_ = true;
        from_.client.vuser4[1] = std::max(original_, float(sizes[id]));
    }

    ~StockPactReload()
    {
        if (!active_) return;
        from_.client.vuser4[1] = original_;
        if (to_.client.m_iId == from_.client.m_iId || to_.client.vuser4[0] == from_.client.vuser4[0])
            to_.client.vuser4[1] = original_;
    }
    StockPactReload(const StockPactReload&) = delete;
    StockPactReload& operator=(const StockPactReload&) = delete;

private:
    Snapshot& from_;
    Snapshot& to_;
    float original_;
    bool active_{};
};
}
