// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstdint>

namespace csol::scenario::enchant
{
inline constexpr int MenuLastId = 25;

// All IDs use the server's 1-based catalog. A paid quotation belongs to
// this player and hand and must be verified again before delivery.
struct MenuState
{
    bool enabled{}, glint{}, pending{}, configured{}, awakening{};
    std::uint32_t revision{};
    int tickets{}, enabledPacks{}, price[3]{}, rerollPrice{}, rerollCount{};
    int offered[3]{}, pack{}, upgradePrice{};
    int id{}, level{}, branch{}, xp{}, xpNeed{};
};

struct MenuOrder
{
    std::uint32_t revision{};
    int hand{};
    enum class Action : int { Roll, Reroll, Select, Upgrade, Awaken, Enable, Glint, Preview = 7 };
    Action action{};
    int value{}, price{};
    bool ticket{};

    // 1 = visual only, 2 = sound only, 3 = both. Validate the entire
    // signed cell before narrowing it for the recipient's preview message.
    constexpr bool ValidPreview() const noexcept
    {
        const int mode = value / 32, id = value % 32;
        return action == Action::Preview && (hand == 1 || hand == 2) && !price && !ticket &&
            mode >= 1 && mode <= 3 && id >= 1 && id <= MenuLastId;
    }
};

static_assert(sizeof(MenuState) == 80 && sizeof(MenuOrder) == 24);
}
