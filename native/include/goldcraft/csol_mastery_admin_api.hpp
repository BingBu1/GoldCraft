// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

namespace csol
{
inline constexpr char MasteryAdminVersion[] = "CSOLMasteryAdmin001";

struct HeldMastery
{
    int tier{}, kills{}, nextThreshold{};
    float reloadTime{}, damage{}, fireRate{};
};

// The existing plugin ABI reads or advances the player's shared map progress. AMXX checks ADMIN_CFG.
// Returns -1 when unavailable, 0 for inspection or a full tier, 1 on promotion.
class IMasteryAdmin : public IBaseInterface
{
public:
    virtual int HeldWeapon(int playerSlot, int userId, bool advance, HeldMastery& result) = 0;
};
}
