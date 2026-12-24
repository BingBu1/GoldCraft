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
    CSOL_HORDE_TIP("好消息，来援军了。坏消息，是它们的。"),
    CSOL_HORDE_TIP("说好一对一，怎么对面是一队？"),
    CSOL_HORDE_TIP("谁喊的再来一波？请上前签收。"),
    CSOL_HORDE_TIP("门口说就来俩，原来是俩团。"),
    CSOL_HORDE_TIP("子弹按箱买，它们按车来。"),
    CSOL_HORDE_TIP("谁把安全屋的地址发群里了？"),
    CSOL_HORDE_TIP("我喊的是队友集合！你们来干嘛？"),
    CSOL_HORDE_TIP("这阵仗，咱们才是隐藏首领吧？"),
    CSOL_HORDE_TIP("刚换成刀，生意就上门了。"),
    CSOL_HORDE_TIP("前排别挤，后排的子弹过不去。"),
    CSOL_HORDE_TIP("尸潮来了！你先换弹，我也在换。"),
    CSOL_HORDE_TIP("这怪拉得漂亮。拿火车拉的吧？"),
    CSOL_HORDE_TIP("麻烦排成一列，我这枪能省点。"),
    CSOL_HORDE_TIP("门挺结实的，谁去扶一下门框？"),
    CSOL_HORDE_TIP("好家伙，跑在最前面的都被挤飞了。"),
    CSOL_HORDE_TIP("说好了堵门。等会儿，门呢？"),
    CSOL_HORDE_TIP("这波打完，枪管能烤串了。"),
    CSOL_HORDE_TIP("谁在门口挂了个自助餐的牌子？"),
    CSOL_HORDE_TIP("尸潮到了。刚才说包场的那位呢？"),
    CSOL_HORDE_TIP("打头就行，别挨个给它们量身高。"),
    CSOL_HORDE_TIP("这么多张嘴，咱几个哪够分啊？"),
    CSOL_HORDE_TIP("瞄准最丑的打！算了，随便打。"),
    CSOL_HORDE_TIP("援军堵在路上，堵路的全来了。"),
    CSOL_HORDE_TIP("谁开的团？把半张图都叫来了。"),
    CSOL_HORDE_TIP("这回不用找怪了，怪知道你住哪。"),
    CSOL_HORDE_TIP("门外说来串个门，串了整条街。"),
    CSOL_HORDE_TIP("这波谁断后？别同时看我啊！"),
    CSOL_HORDE_TIP("领头的慢点，后面的踩着你鞋了。"),
    CSOL_HORDE_TIP("你们那边也刷了？那我这儿是谁的？")
};
#undef CSOL_HORDE_TIP
static_assert([] {
    for (const auto& tip : HordeTips)
        if (tip.wire.size() + 3 > 192) return false;
    return true;
}());
}
