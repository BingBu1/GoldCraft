// SPDX-License-Identifier: GPL-3.0-or-later
// Exercise the production rule templates, wire format and observer cache.
// No engine, balance, connection or AMXX callbacks are emulated here.
#include "../../native/csol/server/ammo_enchant_state.hpp"
#include "../../native/csol/scenario/custom/death_ray.hpp"
#include "../../native/csol/server/custom/ammo_enchant_config.hpp"
#include "../../native/csol/client/scenario/core/enchant_cache.hpp"

#include <array>
#include <bitset>
#include <climits>
#include <cstdio>
#include <cstdlib>
#include <string_view>
#include <type_traits>

namespace
{
using namespace csol::scenario::enchant;
static_assert(Count == 26 && std::is_trivially_copyable_v<Carry>);
static_assert(std::string_view(Message) == "GCEnchant" && sizeof(Message) <= 15);
static_assert(std::string_view(Capability) == "_gc_ench");
unsigned checks{}, draws{}, badPackets{}, views{};
void Check(bool passed, int line, const char* expression)
{
    if (!passed)
    {
        std::fprintf(stderr, "line=%d failed=%s after=%u draws=%u rejected=%u views=%u\n",
            line, expression, checks, draws, badPackets, views);
        std::exit(1);
    }
    ++checks;
}
#define CHECK(...) Check((__VA_ARGS__), __LINE__, #__VA_ARGS__)

bool Same(const PendingRollSession& a, const PendingRollSession& b)
{
    return a.valid == b.valid && a.packId == b.packId &&
        a.candidates == b.candidates && a.rerollCount == b.rerollCount;
}
bool Same(const Progress& a, const Progress& b)
{
    return a.id == b.id && a.level == b.level && a.branch == b.branch &&
        a.xp == b.xp && a.awakening == b.awakening && Same(a.roll, b.roll);
}
bool Same(const Carry& a, const Carry& b)
{
    return a.tickets == b.tickets && Same(a.hands[0], b.hands[0]) && Same(a.hands[1], b.hands[1]);
}
MenuOrder Order(Action action, int hand, int value = 0, int price = 0, bool ticket = false)
{
    return {1, hand, action, value, price, ticket};
}
void Reject(const Config& rules, Carry& state, const MenuOrder& order)
{
    const auto before = state;
    CHECK(!CanApply(rules, state, order));
    CHECK(!Apply(rules, state, order, [](int) { CHECK(false); return 0; }));
    CHECK(Same(before, state));
}
void Accept(const Config& rules, Carry& state, const MenuOrder& order, int desired = 0)
{
    const auto before = state;
    CHECK(CanApply(rules, state, order));
    CHECK(Same(before, state));
    int picks = 0;
    CHECK(Apply(rules, state, order, [&](int n) {
        CHECK(n > 0 && n <= Count);
        if (++picks == 1 && desired)
        {
            CHECK(order.action == Action::Roll);
            int index = 0;
            for (int i = 1; i < desired; ++i)
                index += Available(rules, i) && rules.entries[i].pack == order.value;
            CHECK(index < n);
            return index;
        }
        return n - 1;
    }));
    CHECK(picks == (order.action == Action::Roll || order.action == Action::Reroll ? 3 : 0));
    CHECK(Same(before.hands[2 - order.hand], state.hands[2 - order.hand]));
    CHECK(state.tickets == before.tickets - int(order.ticket));
}

void PricesAndXp()
{
    Config rules;
    for (int invalid : {INT_MIN, -1, 0, 5, INT_MAX}) CHECK(Required(rules, invalid) == 0);
    for (int id = 1; id <= Count; ++id)
    {
        CHECK(Available(rules, id) && ValidPack(Pack(id)) && *Name(id) && *Key(id));
        CHECK(*Branch(id, 1) && *Branch(id, 2) && !*Branch(id, 0) && !*Branch(id, 3));
        for (int j = 1; j < id; ++j) CHECK(std::string_view(Key(id)) != Key(j));
        Progress slot{id, 1};
        CHECK(!Award(rules, slot, 0) && !Award(rules, slot, INT_MIN));
        CHECK(Award(rules, slot, 59) && slot.level == 1 && slot.xp == 59);
        CHECK(Award(rules, slot, 1) && slot.level == 2 && slot.xp == 0);
        CHECK(Award(rules, slot, 15) && Award(rules, slot, 107) && slot.level == 3 && slot.xp == 2);
        CHECK(Award(rules, slot, INT_MAX) && slot.level == 3 && slot.xp == 240);
        CHECK(!Award(rules, slot, 1) && Quote(rules, slot) == 70);
        slot.awakening = true;
        CHECK(!Award(rules, slot, 1) && !Quote(rules, slot));
        slot = {id, 4, 1};
        CHECK(!Award(rules, slot, INT_MAX) && !Quote(rules, slot));
        slot = {id, 1};
        CHECK(Award(rules, slot, 182) && slot.level == 3 && slot.xp == 2);
        rules.entries[id].enabled = false;
        CHECK(!Award(rules, slot, 1) && !Quote(rules, slot) && !Available(rules, id));
        rules.entries[id].enabled = true;
    }
    for (int id : {INT_MIN, 0, Count + 1, INT_MAX})
    {
        Progress invalid{id, 1};
        CHECK(!Available(rules, id) && !Award(rules, invalid, 1) && !Quote(rules, invalid));
        CHECK(!*Key(id) && !*Name(id) && Pack(id) == 0);
    }
    // An independent integer oracle for the default 75% cap. Include the
    // largest legal price * XP product, which does not fit in a 32-bit int.
    for (bool maximum : {false, true})
    {
        if (maximum) { rules.upgrade.fill(1000000); rules.xp.fill(65535); }
        for (int level = 1; level <= 3; ++level)
        {
            const int need = rules.xp[level - 1], price = rules.upgrade[level - 1];
            CHECK(Required(rules, level) == need);
            int previous = price;
            for (int xp = 0; xp <= need; ++xp)
            {
                const int expected = price - int(3LL * price * xp / (4LL * need));
                const int quoted = Quote(rules, {1, level, 0, xp});
                CHECK(quoted == expected && quoted <= previous && quoted >= 1);
                previous = quoted;
            }
            CHECK(Quote(rules, {1, level, 0, INT_MIN}) == price);
            CHECK(Quote(rules, {1, level, 0, INT_MAX}) == previous);
        }
    }
    Progress slot{2, 1, 0, 65534};
    CHECK(Award(rules, slot, INT_MAX) && slot.level == 3 && slot.xp == 65535);
    rules.discount = 0;
    CHECK(Quote(rules, slot) == 1000000);
    rules.discount = .75f;
    rules.upgrade.fill(1);
    CHECK(Quote(rules, slot) == 1);
}

void Pools()
{
    Config rules;
    CHECK(PoolSize(rules, 1) == 11 && PoolSize(rules, 2) == 12 && PoolSize(rules, 3) == 3);
    Carry state;
    for (const int hand : {INT_MIN, -1, 0, 3, INT_MAX})
        Reject(rules, state, Order(Action::Roll, hand, 1, 40));
    for (const int pack : {INT_MIN, -1, 0, 4, INT_MAX})
        Reject(rules, state, Order(Action::Roll, 1, pack, 40));
    for (const auto action : {Action::Enable, Action::Glint, static_cast<Action>(INT_MAX)})
        Reject(rules, state, Order(action, 1, 1));
    // Enumerate every legal RNG path, for both an initial draw and a reroll
    // with three old choices. IDs are deliberately not consecutive.
    for (int n = 0; n <= Count; ++n)
    {
        std::array<int,Count> ids{};
        for (int i = 0; i < Count; ++i)
        {
            ids[i] = (i * 7) % Count + 1;
            auto& entry = rules.entries[ids[i]];
            entry.enabled = i < n || i % 2;
            entry.pack = i < n || i % 2 == 0 ? 1 : 2;
        }
        CHECK(PoolSize(rules, 1) == n);
        const auto roll = Order(Action::Roll, 1, 1, 40);
        if (n < 3)
        {
            Reject(rules, state, roll);
            CHECK(!Draw(rules, 1, {}, [](int) { CHECK(false); return 0; }).valid);
            continue;
        }
        CHECK(CanApply(rules, state, roll));
        for (bool repeat : {false, true})
        {
            PendingRollSession old;
            if (repeat) old = {1, {ids[0], ids[n / 2], ids[n - 1]}, 17, true};
            const int unseen = n - (repeat ? 3 : 0);
            std::array<int,3> limits{};
            for (int i = 0; i < 3; ++i) limits[i] = i < unseen ? unseen - i : 3 - (i - unseen);
            std::bitset<Count * Count * Count> visited;
            for (int a = 0; a < limits[0]; ++a)
            for (int b = 0; b < limits[1]; ++b)
            for (int c = 0; c < limits[2]; ++c)
            {
                const std::array choices{a, b, c};
                int calls = 0;
                const auto next = Draw(rules, 1, old, [&](int bound) {
                    CHECK(calls < 3 && bound == limits[calls]);
                    return choices[calls++];
                });
                CHECK(calls == 3 && next.valid && next.packId == 1 && next.rerollCount == (repeat ? 18 : 0));
                const auto& [x,y,z] = next.candidates;
                CHECK(x != y && y != z && x != z);
                int ordinal = 0;
                for (int i = 0; i < 3; ++i)
                {
                    const int id = next.candidates[i];
                    CHECK(Available(rules, id) && rules.entries[id].pack == 1);
                    CHECK(old.Contains(id) == (i >= unseen));
                    ordinal = ordinal * Count + id - 1;
                }
                CHECK(!visited.test(ordinal));
                visited.set(ordinal);
                ++draws;
            }
            CHECK(visited.count() == std::size_t(limits[0] * limits[1] * limits[2]));
        }
    }
}

void Sessions()
{
    Config rules;
    Carry state;
    const auto first = Order(Action::Roll, 1, 1, 40);
    const auto second = Order(Action::Roll, 2, 2, 40);
    const auto reroll = Order(Action::Reroll, 1, 0, 18);
    auto& primary = state.hands[0];
    auto& secondary = state.hands[1];
    for (int price : {INT_MIN, -1, 0, 39, 41, INT_MAX})
        Reject(rules, state, Order(Action::Roll, 1, 1, price));
    Reject(rules, state, Order(Action::Roll, 1, 1, 0, true));
    Reject(rules, state, reroll);
    Reject(rules, state, Order(Action::Select, 1, 1));
    Accept(rules, state, first);
    const auto opened = state;
    // Closing has no business command. Reading eligibility and reopening may
    // not mutate the offer. Re-playing the purchase cannot draw a new hand.
    for (int i = 0; i < 10; ++i)
    {
        Reject(rules, state, first);
        Reject(rules, state, Order(Action::Roll, 1, 2, 40));
        CHECK(CanApply(rules, state, reroll));
        CHECK(Same(state, opened));
    }
    Reject(rules, state, Order(Action::Reroll, 1, 1, 18));
    Reject(rules, state, Order(Action::Reroll, 1, 0, 17));
    Reject(rules, state, Order(Action::Select, 1, primary.roll.candidates[0], 1));
    Reject(rules, state, Order(Action::Select, 1, 24));
    Reject(rules, state, Order(Action::Select, 2, primary.roll.candidates[0]));
    Accept(rules, state, second);
    Reject(rules, state, second);
    Accept(rules, state, reroll);
    CHECK(primary.roll.rerollCount == 1 && !secondary.roll.rerollCount);
    for (int id : opened.hands[0].roll.candidates)
        Reject(rules, state, Order(Action::Select, 1, id));
    primary.roll.rerollCount = INT_MAX - 1;
    Accept(rules, state, reroll);
    CHECK(primary.roll.rerollCount == INT_MAX);
    CHECK(!Draw(rules, 1, primary.roll, [](int) { CHECK(false); return 0; }).valid);
    Reject(rules, state, reroll);

    const int id = primary.roll.candidates[1];
    const auto select = Order(Action::Select, 1, id);
    rules.enabled = false;
    Reject(rules, state, select);
    CHECK(RedeemCore(rules, state, 1) == -1 && !state.tickets);
    rules.enabled = true;
    rules.entries[id].enabled = false;
    Reject(rules, state, select);
    rules.entries[id].enabled = true;
    rules.entries[id].pack = 2;
    Reject(rules, state, select);
    rules.entries[id].pack = 1;
    Accept(rules, state, select);
    CHECK(Same(primary, {id, 1}) && secondary.roll.valid);
    Reject(rules, state, select);
    Reject(rules, state, reroll);
    Accept(rules, state, Order(Action::Select, 2, secondary.roll.candidates[0]));
    CHECK(secondary.level == 1 && !secondary.roll.valid);

    const auto black = Order(Action::Roll, 1, 3, 50);
    Accept(rules, state, black);
    CHECK(primary.roll.Contains(8) && primary.roll.Contains(23) && primary.roll.Contains(24));
    Reject(rules, state, reroll); // Three entries cannot yield a different offer.
    rules.entries[1].pack = 3;
    Accept(rules, state, reroll);
    CHECK(primary.roll.Contains(1));
    rules.entries[1].enabled = false;
    rules.entries[23].enabled = false;
    Reject(rules, state, reroll);
}

void UpgradesAndCores()
{
    Config rules;
    for (int hand : {1, 2})
    for (int id = 1; id <= Count; ++id)
    for (int branch : {1, 2})
    {
        Carry state;
        auto& slot = state.hands[hand - 1];
        slot = {id, 1, 0, 36};
        CHECK(Quote(rules, slot) == 39);
        Reject(rules, state, Order(Action::Upgrade, hand, 1, 39));
        Reject(rules, state, Order(Action::Upgrade, hand, 0, 70));
        Reject(rules, state, Order(Action::Upgrade, hand, 0, 0, true));
        Reject(rules, state, Order(Action::Awaken, hand, branch, 39));
        const auto before = Order(Action::Upgrade, hand, 0, 39);
        CHECK(Award(rules, slot, 2));
        Reject(rules, state, before); // XP changed after quotation.
        const auto upgrade = Order(Action::Upgrade, hand, 0, Quote(rules, slot));
        Accept(rules, state, upgrade);
        CHECK(Same(slot, {id, 2}));
        Reject(rules, state, upgrade);
        Accept(rules, state, Order(Action::Upgrade, hand, 0, 140));
        CHECK(Same(slot, {id, 3}));
        Reject(rules, state, Order(Action::Upgrade, hand, 0, 280));
        for (int invalid : {INT_MIN, 0, 3, INT_MAX})
            Reject(rules, state, Order(Action::Awaken, hand, invalid, 280));
        Reject(rules, state, Order(Action::Awaken, hand, branch, 0, true));
        Reject(rules, state, Order(Action::Awaken, hand, branch, 0));
        const auto awaken = Order(Action::Awaken, hand, branch, 280);
        Accept(rules, state, awaken);
        Reject(rules, state, awaken);
        CHECK(Same(slot, {id, 4, branch}));
        const int next = id == Count ? 1 : id + 1;
        Accept(rules, state, Order(Action::Roll, hand, Pack(next), rules.prices[Pack(next) - 1]), next);
        CHECK(slot.roll.candidates[0] == next);
        Accept(rules, state, Order(Action::Select, hand, next));
        CHECK(slot.awakening && slot.id == next && slot.level == 4 && !slot.branch);
        Reject(rules, state, Order(Action::Awaken, hand, branch, 280));
        const auto free = Order(Action::Awaken, hand, 3 - branch);
        Accept(rules, state, free);
        Reject(rules, state, free);
        CHECK(Same(slot, {next, 4, 3 - branch}));
        Accept(rules, state, Order(Action::Roll, hand, Pack(next), rules.prices[Pack(next) - 1]), next);
        CHECK(slot.roll.candidates[0] == next);
        Accept(rules, state, Order(Action::Select, hand, next));
        CHECK(Same(slot, {next, 4, 3 - branch})); // Same enchant keeps its branch.
    }

    Carry state;
    CHECK(RedeemCore(rules, state, 1) == 0 && RedeemCore(rules, state, 2) == 0);
    CHECK(RedeemCore(rules, state, 0) == -1 && state.tickets == 2);
    Reject(rules, state, Order(Action::Roll, 1, 1, 40, true));
    Accept(rules, state, Order(Action::Roll, 1, 1, 0, true));
    Reject(rules, state, Order(Action::Reroll, 1, 0, 0, true));
    auto& slot = state.hands[0];
    const int choice = slot.roll.candidates[0];
    Reject(rules, state, Order(Action::Select, 1, choice, 0, true));
    Accept(rules, state, Order(Action::Select, 1, choice));
    Accept(rules, state, Order(Action::Upgrade, 1, 0, 0, true));
    CHECK(!state.tickets && slot.level == 2);
    CHECK(RedeemCore(rules, state, 1) == 0 && state.tickets == 1);
    CHECK(Award(rules, slot, 130) && slot.level == 3 && slot.xp == 10);
    Reject(rules, state, Order(Action::Awaken, 1, 2, Quote(rules, slot), true));
    Accept(rules, state, Order(Action::Awaken, 1, 2, 0, true));
    CHECK(slot.level == 4 && !state.tickets);

    state.hands[0] = {1, 3, 0, 125};
    state.hands[1] = {6, 3, 0, 41};
    state.tickets = 2;
    CHECK(RedeemCore(rules, state, 2) == 2 && state.hands[1].awakening && !slot.awakening);
    CHECK(RedeemCore(rules, state, 2) == 1 && slot.awakening);
    CHECK(RedeemCore(rules, state, 2) == -1 && state.tickets == 2);
    Reject(rules, state, Order(Action::Awaken, 1, 2, 0, true));
    Accept(rules, state, Order(Action::Roll, 1, 2, 40));
    Accept(rules, state, Order(Action::Reroll, 1, 0, 18));
    Accept(rules, state, Order(Action::Roll, 2, 1, 40));
    // Only the Carry value object crosses chapters. Verify independent copies
    // including both open rolls, free branches, progress and unused tickets.
    const Carry snapshot = state;
    state = {};
    CHECK(!state.hands[0].roll.valid && !state.hands[1].id && !state.tickets);
    state = snapshot;
    CHECK(Same(state, snapshot) && slot.awakening && slot.roll.rerollCount == 1);
    const auto savedSecondary = state.hands[1];
    const int replacement = slot.roll.candidates[0];
    Accept(rules, state, Order(Action::Select, 1, replacement));
    CHECK(slot.id == replacement && slot.level == 3 && slot.xp == 125 && slot.awakening);
    Accept(rules, state, Order(Action::Awaken, 1, 1));
    CHECK(Same(slot, {replacement, 4, 1}) && Same(savedSecondary, state.hands[1]));
    CHECK(snapshot.hands[0].id == 1 && snapshot.hands[0].roll.valid && snapshot.hands[0].awakening);
    Accept(rules, state, Order(Action::Awaken, 2, 2));
    CHECK(state.hands[1].roll.valid && state.tickets == 2);
    rules.inherit = false;
    Accept(rules, state, Order(Action::Select, 2, savedSecondary.roll.candidates[1]));
    CHECK(Same(state.hands[1], {savedSecondary.roll.candidates[1], 1}));
}

Packet Wire(const Packet& packet)
{
    const auto data = Encode(packet);
    CHECK(data.size == WireSize(packet.kind) && data.size <= data.bytes.size());
    Packet copy;
    CHECK(Decode(data.Data(), copy));
    const auto again = Encode(copy);
    CHECK(data.size == again.size && data.bytes == again.bytes);
    return copy;
}

void Invalid(std::span<const std::byte> bytes)
{
    Packet output{Kind::Style, true, true};
    output.style = DefaultStyle(4);
    output.player = 32;
    output.id = 4;
    output.slots[1] = {10, 4, 2};
    output.hud.charge = 91;
    CHECK(!Decode(bytes, output));
    CHECK(output.kind == Kind::Style && output.enabled && output.glint && output.player == 32 &&
        output.id == 4 && output.style == DefaultStyle(4) && output.slots[1] == Slot{10, 4, 2} &&
        output.hud.charge == 91);
    ++badPackets;
}
void InvalidPacket(const Packet& packet) { Invalid(Encode(packet).Data()); }

void RayProtocol()
{
    CHECK(std::string_view(Name(25)) == "激光弹" && std::string_view(Key(25)) == "laser_round");
    CHECK(std::string_view(Name(26)) == "死亡射线弹" && std::string_view(Key(26)) == "death_ray_round");
    CHECK(std::string_view(Branch(25,1)) == "棱镜分光" && std::string_view(Branch(25,2)) == "熔芯聚焦");
    CHECK(std::string_view(Branch(26,1)) == "六角扩散" && std::string_view(Branch(26,2)) == "微型绿爆");
    Config rules;
    Carry both;
    for (int hand : {1,2})
    {
        const int id = 24 + hand;
        Accept(rules,both,Order(Action::Roll,hand,2,40),id);
        Accept(rules,both,Order(Action::Select,hand,id));
        CHECK(Award(rules,both.hands[hand-1],180));
        Accept(rules,both,Order(Action::Awaken,hand,hand,280));
    }
    CHECK(Same(both.hands[0],{25,4,1}) && Same(both.hands[1],{26,4,2}));
    for (unsigned actor : {1u,32u})
        for (bool blast : {false,true})
        {
            ray::ImpactFx hit{actor,blast,{-32768,32767,-9}};
            if (!blast) hit.lengths={0,1,65,128,896,4096};
            auto message=ray::EncodeImpact(hit);
            ray::ImpactFx decoded{};
            CHECK(message.size==(blast ? 8u : 20u));
            CHECK(ray::DecodeImpact(message.Data(),decoded) && decoded==hit);
            for (unsigned n=0;n<message.size;++n)
                CHECK(!ray::DecodeImpact(message.Data().first(n),decoded) && decoded==hit);
            ++message.size;
            CHECK(!ray::DecodeImpact(message.Data(),decoded));
            --message.size;
            if (!blast)
            {
                message.bytes[19]=std::byte{0x11};
                CHECK(!ray::DecodeImpact(message.Data(),decoded) && decoded==hit);
                hit.lengths[0]=4097;
                CHECK(!ray::EncodeImpact(hit).size);
                message.bytes[19]=std::byte{0x10};
            }
            message.bytes[1]=std::byte{33};
            CHECK(!ray::DecodeImpact(message.Data(),decoded));
        }
    CHECK(!ray::EncodeImpact({}).size && !ray::EncodeImpact({33}).size);
    CHECK(static_cast<std::byte>(Kind::Laser) < ray::Message);
    for (unsigned actor : {1u,32u})
        for (unsigned count = 0; count <= ray::Capacity; ++count)
            for (bool prism : {false,true})
            {
                if (!count && prism) continue;
                ray::Volley volley{actor,count};
                if (prism) volley.spread = 65535;
                for (unsigned i = 0; i < count; ++i)
                {
                    auto& sample = volley.pellets[i];
                    if (count > 1) { sample.horizontal = -32767; sample.vertical = 32767; }
                    if (prism) sample.fork = ray::Depth(float(i)*2048);
                }
                const auto payload = ray::Encode(volley);
                CHECK(payload.size <= 101 && (count > 1 || prism || payload.size == 3));
                ray::Volley result;
                CHECK(ray::Decode(payload.Data(), result) && result == volley);
                CHECK(!ray::Decode(payload.Data().first(payload.size-1), result) && result == volley);
                auto bad = payload;
                bad.bytes[1] = std::byte{33};
                CHECK(!ray::Decode(bad.Data(), result) && result == volley);
                bad.bytes[1] = std::byte{1};
                bad.bytes[2] = std::byte{17};
                CHECK(!ray::Decode(bad.Data(), result) && result == volley);
            }
    CHECK(!ray::Encode({1,17}).size && !ray::Encode({0,1}).size);
    ray::Volley refresh{32, 16};
    refresh.refresh = true;
    const auto update = ray::Encode(refresh);
    ray::Volley decoded;
    CHECK(update.size == 67 && ray::Decode(update.Data(), decoded) && decoded == refresh);
    refresh.count = 0;
    CHECK(!ray::Encode(refresh).size);
    auto stop = ray::Encode({32});
    stop.bytes[1] |= std::byte{128};
    CHECK(!ray::Decode(stop.Data(), decoded) && decoded.count == 16 && decoded.refresh);
}
void Protocol()
{
    Packet reset{Kind::Reset, true, true};
    Packet style{Kind::Style};
    style.id = 24;
    style.style = {0xAABBCC, 0x012345, .05f, 32.f};
    Packet full{Kind::Self};
    full.player = 32;
    full.active = 2;
    full.viewmodel = 0x1234;
    full.weaponmodel = 0xABCD;
    full.slots[0] = {24, 3, 0, 0xFE87, 65535};
    full.slots[1] = {1, 4, 2};
    Packet peer = full;
    peer.kind = Kind::Peer;
    Packet hud{Kind::Hud};
    hud.player = 32;
    hud.hud = {255, 100, 15, 725, .001f, 1000.f};
    Packet notice{Kind::Tip};
    notice.tip = Cleanse;
    Packet sample{Kind::Preview};
    sample.id = Count;
    sample.previewMode = 3;
    sample.viewmodel = 0x1234;
    Packet ray{Kind::Laser};
    ray.player = 32;
    ray.split = true;
    ray.beam = {-32768, 56, 700, 32767, 0, -3};
    ray.width = 80;
    const auto copy = Wire(ray);
    CHECK(copy.player == 32 && copy.split && copy.width == 80 && copy.beam == ray.beam);
    auto badRay = ray;
    badRay.player = 33;
    InvalidPacket(badRay);
    badRay = ray;
    badRay.width = 0;
    InvalidPacket(badRay);
    const std::array packets{reset, style, peer, full, hud, notice, sample, ray};
    constexpr std::array<std::size_t,8> sizes{2, 18, 13, 21, 15, 2, 5, 15};
    for (std::size_t i = 0; i < packets.size(); ++i)
    {
        const auto encoded = Encode(packets[i]);
        CHECK(encoded.size == sizes[i] && encoded.bytes[0] == std::byte(i));
        CHECK(Wire(packets[i]).kind == packets[i].kind);
        for (std::size_t j = 0; j < encoded.size; ++j)
            Invalid(encoded.Data().first(j));
        std::array<std::byte,22> extra{};
        std::copy_n(encoded.bytes.begin(), encoded.size, extra.begin());
        Invalid(std::span(extra).first(encoded.size + 1));
    }
    // Golden vectors independently pin the byte order and prevent XP or other
    // private fields from accidentally appearing on a third-person update.
    constexpr unsigned char expectedSelf[] = {3,32,2,0x34,0x12,0xCD,0xAB,
        24,3,0,0x87,0xFE,0xFF,0xFF,1,4,2,0,0,0,0};
    constexpr unsigned char expectedPeer[] = {2,32,2,0x34,0x12,0xCD,0xAB,24,3,0,1,4,2};
    const auto detail = Encode(full), publicData = Encode(peer);
    for (std::size_t i = 0; i < detail.size; ++i) CHECK(detail.bytes[i] == std::byte(expectedSelf[i]));
    for (std::size_t i = 0; i < publicData.size; ++i) CHECK(publicData.bytes[i] == std::byte(expectedPeer[i]));
    CHECK(Wire(full).slots[0] == full.slots[0] && Wire(peer).slots[0] == Slot{24, 3});
    CHECK(Wire(hud).hud == hud.hud && Wire(style).style == style.style);
    for (int code = Promotion; code <= Cleanse; ++code)
    {
        notice.tip = code;
        CHECK(Wire(notice).tip == code);
    }
    const auto audition = Encode(sample);
    constexpr unsigned char expectedSample[] = {6,26,3,0x34,0x12};
    for (std::size_t i = 0; i < audition.size; ++i)
        CHECK(audition.bytes[i] == std::byte(expectedSample[i]));
    for (sample.id = 0; sample.id <= 255; ++sample.id)
        for (sample.previewMode = 0; sample.previewMode <= 255; ++sample.previewMode)
        {
            sample.viewmodel = sample.previewMode == 2 ? 0 : 65535;
            if (sample.id >= 1 && sample.id <= Count && sample.previewMode >= 1 && sample.previewMode <= 3)
            {
                const auto received = Wire(sample);
                CHECK(received.id == sample.id && received.previewMode == sample.previewMode &&
                    received.viewmodel == sample.viewmodel && !received.player);
            }
            else InvalidPacket(sample);
        }
    sample.id = 1;
    sample.previewMode = 2;
    sample.viewmodel = 1;
    InvalidPacket(sample);
    for (unsigned code = 6; code < 256; ++code)
    {
        std::array bytes{std::byte(code), std::byte{0}};
        Invalid(bytes);
    }
    CHECK(!Wire(reset).dual);
    reset.dual = true;
    CHECK(Wire(reset).dual && Wire(reset).glint);
    reset.glint = false;
    CHECK(Wire(reset).dual && !Wire(reset).glint);
    for (unsigned bits = 4; bits < 256; ++bits)
    {
        if (bits == 5 || bits == 7) continue;
        std::array bytes{std::byte{0}, std::byte(bits)};
        Invalid(bytes);
    }
    for (int code : {0, Cleanse + 1, 255}) { notice.tip = code; InvalidPacket(notice); }
    for (auto packet : {peer, full, hud})
        for (int player : {0, 33, 255}) { packet.player = player; InvalidPacket(packet); }
    for (auto base : {peer, full})
    {
        auto packet = base;
        packet.active = 3;
        InvalidPacket(packet);
        packet.active = 0;
        packet.slots[0] = packet.slots[1] = {};
        packet.viewmodel = packet.weaponmodel = 0;
        CHECK(!Wire(packet).active);
        for (int hand : {1, 2})
        {
            for (Slot bad : {Slot{}, Slot{0, 1}, Slot{Count + 1, 1}, Slot{1, 0}, Slot{1, 5},
                             Slot{1, 3, 1, 2, 3}, Slot{1, 4, 3}})
            {
                packet = base;
                packet.active = hand;
                packet.slots[hand - 1] = bad;
                InvalidPacket(packet);
            }
        }
    }
    for (Slot bad : {Slot{0, 0, 0, 1, 1}, Slot{1, 3, 0, 5, 4}, Slot{4, 1},
                     Slot{4, 2}, Slot{4, 3}, Slot{1, 4, 2, 1, 1}, Slot{1, 4, 0, 0, 240}})
    {
        auto packet = full;
        packet.slots[0] = bad;
        InvalidPacket(packet);
    }
    for (int id : {0, Count + 1, 255})
    {
        auto p = style;
        p.id = id;
        InvalidPacket(p);
    }
    for (unsigned color : {0u, 0x1000000u, 0xFFFFFFFFu})
    {
        auto p = style;
        p.style.primary = color;
        InvalidPacket(p);
        p = style;
        p.style.secondary = color;
        InvalidPacket(p);
    }
    for (float invalid : {-1.f, std::numeric_limits<float>::infinity(),
            -std::numeric_limits<float>::infinity(), std::numeric_limits<float>::quiet_NaN()})
    {
        auto p = style;
        p.style.speed = invalid;
        InvalidPacket(p);
        p = style;
        p.style.pulse = invalid;
        InvalidPacket(p);
        p = hud;
        p.hud.shotTime = invalid;
        InvalidPacket(p);
        p = hud;
        p.hud.reloadTime = invalid;
        InvalidPacket(p);
    }
    for (float speed : {0.f, .049f, 5.001f})
    {
        auto p = style;
        p.style.speed = speed;
        InvalidPacket(p);
    }
    style.style.pulse = 32.01f;
    InvalidPacket(style);
    for (float duration : {0.f, .0009f, 1000.01f})
    {
        auto p = hud;
        p.hud.reloadTime = duration;
        InvalidPacket(p);
    }
    hud.hud.charge = 101;
    InvalidPacket(hud);
    hud.hud.charge = 0;
    hud.hud.flags = 16;
    InvalidPacket(hud);
}

void Observers()
{
    csol::client::EnchantCache cache;
    const auto send = [&](const Packet& p) { cache.Apply(Wire(p)); };
    for (int id = 1; id <= Count; ++id)
    {
        Packet style{Kind::Style};
        style.id = id;
        style.style = {0x123456,0x987654,5,0};
        for (int tier = 1; tier <= 6; ++tier)
        for (int player = 1; player <= 32; ++player)
        for (int hand : {1, 2})
        {
            const int local = player == 1 ? 2 : 1;
            const int model = 350 + hand, weapon = hand == 1 ? 725 : 26;
            const int level = std::min(4, tier);
            const int branch = tier > 4 ? tier - 4 : 0;
            const Slot slot{id, level, branch, level < 4 ? 26 : 0, level < 4 ? 120 : 0};
            Packet playerState{Kind::Peer};
            playerState.player = player;
            playerState.active = hand;
            playerState.viewmodel = model;
            playerState.weaponmodel = 65535;
            playerState.slots[hand - 1] = slot;
            Packet status{Kind::Hud};
            status.player = player;
            status.hud = {4, 75, Frenzy, weapon, .78f, .87f};
            cache.Observe(local, 4, player, 80, model, weapon); // OBS_IN_EYE
            send({Kind::Reset, true, true});
            CHECK(cache.enabled && cache.glint && !cache.armed && cache.styles[id] == DefaultStyle(id));
            send(style);
            CHECK(cache.styles[id] == style.style);
            send(playerState);
            send(status);
            auto view = cache.HudView();
            CHECK(cache.armed == (std::uint32_t{1} << (player - 1)));
            CHECK(view.observing && view.active == hand && view.slot == Slot{id,level,branch});
            CHECK(view.hud == Hud{}); // Peer data never accepts transient HUD.
            playerState.kind = Kind::Self;
            send(playerState);
            send(status);
            view = cache.HudView();
            CHECK(view.observing && view.slot == slot && view.hud == status.hud);
            cache.Observe(local, 4, player, 80, model, weapon + 1);
            CHECK(cache.HudView().hud == Hud{});
            cache.Observe(local, 4, player, 80, model + 1, weapon);
            CHECK(!cache.Equipped() && !cache.HudView().active);
            cache.Observe(local, 4, local, 80, model, weapon);
            CHECK(!cache.Equipped());
            cache.Observe(local, 0, 0, 100, model, weapon);
            CHECK(!cache.Equipped() && !cache.HudView().observing);
            cache.Observe(local, 4, player, 80, model, weapon);
            playerState.kind = Kind::Peer;
            send(playerState);
            CHECK(cache.HudView().hud == Hud{} && !cache.HudView().slot.xp);
            playerState.active = 0;
            playerState.viewmodel = playerState.weaponmodel = 0;
            send(playerState);
            CHECK(!cache.armed && !cache.Equipped() && !cache.HudView().active);
            ++views;
        }
    }
    CHECK(views == Count * 6 * 32 * 2);
    // All 32 slots together, then disconnect some and check bit independence.
    Packet peer{Kind::Peer};
    peer.active = 1;
    peer.viewmodel = 500;
    peer.weaponmodel = 510;
    peer.slots[0] = {14, 3};
    for (int player = 1; player <= 32; ++player) { peer.player = player; send(peer); }
    CHECK(cache.armed == 0xFFFFFFFFu);
    for (int player = 2; player <= 32; player += 2)
    {
        Packet clear{Kind::Peer};
        clear.player = player;
        send(clear);
    }
    CHECK(cache.armed == 0x55555555u);
    for (int target : {INT_MIN, 0, 33, INT_MAX})
    {
        cache.Observe(2, 4, target, 100, 500, 725);
        CHECK(!cache.Equipped() && !cache.HudView().observing);
    }
    cache.Observe(2, 3, 1, 100, 500, 725);
    CHECK(!cache.Equipped());
    cache.Observe(1, 0, 0, 0, 500, 725);
    CHECK(!cache.Equipped());
    cache.Observe(1, 0, 0, 100, 500, 725);
    CHECK(cache.HudView().slot.id == 14);
    send({Kind::Reset, true, false});
    peer.player = 1;
    send(peer);
    CHECK(!cache.glint && cache.HudView().slot.id == 14);
    send({Kind::Reset, false, false});
    send(peer);
    CHECK(!cache.enabled && !cache.armed && !cache.Equipped());
}
}

int main()
{
    PricesAndXp();
    Pools();
    Sessions();
    UpgradesAndCores();
    RayProtocol();
    Protocol();
    Observers();
    std::printf("checks=%u failures=0 enchants=%d draw_paths=%u rejected_packets=%u observer_views=%u\n",
        checks, Count, draws, badPackets, views);
}
