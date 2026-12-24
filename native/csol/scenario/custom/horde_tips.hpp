// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <array>
#include <string_view>

namespace csol::scenario::custom
{
// Plain UTF-8 also keeps a readable HudTextArgs hint on older clients.
// Matched clients recognize only these complete, zero-argument messages.
struct HordeTip
{
    std::string_view wire;
    std::wstring_view text;
};
#define CSOL_HORDE_TIP(line) HordeTip{"TIPS  " line, L##line}
inline constexpr std::array HordeTips{
    CSOL_HORDE_TIP("尸潮来了！刚才嫌怪少的，去开门。"),
    CSOL_HORDE_TIP("谁点的加量套餐？僵尸送上门了。"),
    CSOL_HORDE_TIP("别数了，后面的僵尸还在排队。"),
    CSOL_HORDE_TIP("好消息，来援军了。坏消息，是它们的。")
};
#undef CSOL_HORDE_TIP
static_assert([] {
    for (const auto& tip : HordeTips)
        if (tip.wire.size() + 3 > 192) return false;
    return true;
}());
}
