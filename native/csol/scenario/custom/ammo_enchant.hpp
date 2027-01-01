// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <span>

namespace csol::scenario::enchant
{
// ReHLDS refuses names of length 15 and up. Multiplex the logical
// AmmoEnchantSync / AmmoEnchantHud on one negotiated user message.
inline constexpr char Message[] = "GCEnchant";
inline constexpr char Capability[] = "_gc_ench";
inline constexpr char LaserCapability[] = "_gc_lsr";
inline constexpr char LaserSprite[] = "sprites/goldcraft/ench/ef_laserfist_laserbeam.spr";
inline constexpr int LaserId = 25;
inline constexpr int DeathRayId = 26;
inline constexpr int Count = DeathRayId;

struct Style
{
    std::uint32_t primary{}, secondary{}; // RGB, high byte first
    float speed{1}, pulse{};
    constexpr bool operator==(const Style&) const = default;
};
struct Descriptor
{
    const char* key;
    const char* name;
    const char* a;
    const char* b;
    int pack;
    Style style;
};

inline constexpr Descriptor Catalog[] = {
    {"", "", "", "", 0, {}},
    {"arc_lightning", "电弧弹", "雷暴天罚", "超载瘫痪", 1, {0x38C8FF,0xD8FAFF,1.65f,15}},
    {"cryo_frost", "极寒弹", "绝对零度", "脆化粉碎", 1, {0x6BE4FF,0xFFFFFF,.46f,2}},
    {"corrosive_acid", "腐蚀弹", "强酸融甲", "毒爆扩散", 1, {0x4CFF3B,0xD4FF38,.68f,3}},
    {"high_explosive", "高爆破片弹", "集束破片", "攻城重炮", 2, {0xFF9E2C,0xFF3B1F,1.14f,7}},
    {"gravity_singularity", "引力奇点弹", "坍缩处决", "虚空虹吸", 2, {0x8F3BFF,0xD67DFF,.78f,3.5f}},
    {"behead_refund", "斩首回弹", "穿颅连锁", "无尽弹幕", 2, {0xFF2E4C,0xFFF0C2,1.52f,6}},
    {"bloodlust_fury", "嗜血狂怒弹", "狂战永动", "溢血护盾", 1, {0xC8182E,0xFFB84D,.94f,8}},
    {"blood_pact", "鲜血契约弹", "血怒不死", "血刺反击", 3, {0x9E0B1C,0xFF1744,1.06f,11}},
    {"dragon_breath", "龙息弹", "焦土火海", "爆燃引爆", 1, {0xFF5A1F,0xFFD23F,1.23f,6.5f}},
    {"plague_pool", "瘟疫毒雾弹", "瘟疫蔓延", "腐毒爆囊", 1, {0x22B14C,0x99FF66,.49f,3.3f}},
    {"holy_flash", "圣光致盲弹", "圣辉破邪", "圣佑回能", 1, {0xFFF2A6,0xFFFFFF,.79f,2.5f}},
    {"midas_bounty", "点金赏金弹", "财阀火力", "黄金空投", 1, {0xFFD700,0xFFF8B8,1.04f,9}},
    {"medical_nano", "医疗纳米弹", "纳米医疗雾", "纳米护盾", 1, {0x2EFFC6,0xA8FFF0,.77f,3.8f}},
    {"hunter_mark", "猎手标记弹", "猎杀赏补", "连锁追踪", 1, {0xFF7A00,0xFFE066,1.18f,5}},
    {"shockwave_push", "震荡冲击弹", "气浪清场", "保龄球连锁", 1, {0xB8D4FF,0x5C9EFF,1.42f,14}},
    {"ricochet_core", "跳弹核心", "动能增幅", "精准索头", 2, {0x70FFE0,0xFFFFFF,1.54f,8}},
    {"armor_pierce", "穿甲贯通弹", "灼痕贯通", "绝对破甲", 2, {0x3366FF,0x80D4FF,1.64f,5.5f}},
    {"shrapnel_split", "分裂破片弹", "穿心爆头", "锯齿撕裂", 2, {0xFF7F50,0xFFDAB9,1.32f,9}},
    {"execute_reaper", "处决收割弹", "死神装填", "亡灵恐惧", 2, {0x6600CC,0xFF2A6D,1.1f,5}},
    {"final_act", "终幕重击弹", "终章爆裂", "极速谢幕", 2, {0xFF4500,0xFFEA00,1.2f,6}},
    {"overclock_stream", "超频过载弹", "永动过载", "过热融穿", 2, {0x00E5FF,0xFF00AA,1.28f,8}},
    {"charge_beam", "蓄能光束弹", "灼热激光带", "能量回流", 2, {0x00FFCC,0x80FFFF,.82f,4}},
    {"roulette_gamble", "轮盘狂赌弹", "庄家保底", "筹码核爆", 3, {0xFF00FF,0x00FF88,1.68f,17}},
    {"living_bomb", "活体炸弹", "连锁引信", "定向破甲弹", 3, {0xFF2400,0xFFEE00,1.15f,10}},
    {"laser_round", "激光弹", "棱镜分光", "熔芯聚焦", 2, {0xFF405C,0xFFF4DA,1.72f,12}},
    {"death_ray_round", "死亡射线弹", "六角扩散", "微型绿爆", 2, {0xB8FF1C,0xB9FA1E,1.72f,12}},
};
static_assert(std::size(Catalog) == Count + 1);
constexpr bool ValidId(int id) { return id >= 1 && id <= Count; }
constexpr const Descriptor& Describe(int id) { return Catalog[ValidId(id) ? id : 0]; }
constexpr const char* Name(int id) { return Describe(id).name; }
constexpr const char* Key(int id) { return Describe(id).key; }
constexpr const char* Branch(int id, int branch)
{
    return branch == 1 ? Describe(id).a : branch == 2 ? Describe(id).b : "";
}
constexpr Style DefaultStyle(int id) { return Describe(id).style; }
constexpr int Pack(int id) { return Describe(id).pack; }

// A server can already have faster custom mastery. Do not slow it down.
constexpr float CombinedTime(float mastery, float effect)
{
    if (effect == 1.0f) return mastery;
    const float floor = mastery < 1.0f / 3 ? mastery : 1.0f / 3;
    const float value = mastery * effect;
    return value < floor ? floor : value;
}
struct Slot
{
    int id{}, level{}, branch{}, xp{}, need{};
    constexpr bool operator==(const Slot&) const = default;
};
struct Hud
{
    int stacks{}, charge{}, flags{}, weapon{};
    float shotTime{1}, reloadTime{1};
    constexpr bool operator==(const Hud&) const = default;
};
enum class Kind : std::uint8_t { Reset, Style, Peer, Self, Hud, Tip, Preview, Laser };
enum Tip : int { Promotion = 1, Awakening, Core, Medical, Blood, Jackpot, Ticket, LastStand, Charged, Cleanse };
enum HudFlags : int { FinalClip = 1, Frenzy = 2, BeamReady = 4, MarkedRound = 8 };
struct Packet
{
    Kind kind{};
    bool enabled{}, glint{};
    int player{}, active{}, id{}, viewmodel{}, weaponmodel{};
    Style style;
    Slot slots[2]{};
    Hud hud;
    int tip{}, previewMode{};
    // Half-unit world coordinates and quarter-unit half-width. Split beams
    // start at the first target, so they never follow a muzzle attachment.
    std::array<std::int16_t, 6> beam{};
    int width{};
    bool split{};
    bool dual{}; // Reset bit 2, negotiated by _gc_r26. R17 used ID 25 for type 8.
};
constexpr std::size_t WireSize(Kind kind)
{
    switch (kind)
    {
        case Kind::Reset: return 2;
        case Kind::Style: return 18;
        case Kind::Peer: return 13;
        case Kind::Self: return 21;
        case Kind::Hud: return 15;
        case Kind::Tip: return 2;
        case Kind::Preview: return 5;
        case Kind::Laser: return 15;
    }
    return 0;
}
struct Payload
{
    std::array<std::byte, 21> bytes{};
    std::size_t size{};
    std::span<const std::byte> Data() const { return {bytes.data(),size}; }
};
inline Payload Encode(const Packet& packet)
{
    Payload out;
    const auto put = [&](std::uint32_t value, int width = 1) {
        for (int i = 0; i < width; ++i)
            out.bytes[out.size++] = static_cast<std::byte>((value >> (8*i)) & 255);
    };
    const auto real = [&](float value) { put(std::bit_cast<std::uint32_t>(value), 4); };
    put(static_cast<unsigned>(packet.kind));
    switch (packet.kind)
    {
        case Kind::Reset:
            put(int(packet.enabled) | (packet.glint ? 2 : 0) | (packet.dual ? 4 : 0)); break;
        case Kind::Style:
            put(packet.id); put(packet.style.primary, 4); put(packet.style.secondary, 4);
            real(packet.style.speed); real(packet.style.pulse); break;
        case Kind::Peer:
        case Kind::Self:
            put(packet.player); put(packet.active); put(packet.viewmodel, 2); put(packet.weaponmodel, 2);
            for (const Slot& slot : packet.slots)
            {
                put(slot.id); put(slot.level); put(slot.branch);
                if (packet.kind == Kind::Self) { put(slot.xp, 2); put(slot.need, 2); }
            }
            break;
        case Kind::Hud:
            put(packet.player); put(packet.hud.stacks); put(packet.hud.charge);
            put(packet.hud.flags); put(packet.hud.weapon, 2);
            real(packet.hud.shotTime); real(packet.hud.reloadTime); break;
        case Kind::Laser:
            put(packet.player | (packet.split ? 128 : 0));
            put(packet.width);
            for (const auto coordinate : packet.beam) put(coordinate, 2);
            break;
        case Kind::Tip: put(packet.tip); break;
        case Kind::Preview:
            put(packet.id); put(packet.previewMode); put(packet.viewmodel, 2); break;
    }
    return out;
}
inline bool Decode(std::span<const std::byte> bytes, Packet& output)
{
    if (bytes.empty()) return false;
    Packet packet;
    packet.kind = static_cast<Kind>(bytes.front());
    if (WireSize(packet.kind) != bytes.size()) return false;
    std::size_t offset = 1;
    const auto get = [&](int width = 1) {
        std::uint32_t value = 0;
        for (int i = 0; i < width; ++i)
            value |= std::to_integer<std::uint32_t>(bytes[offset++]) << (8*i);
        return value;
    };
    const auto real = [&]() { return std::bit_cast<float>(get(4)); };
    switch (packet.kind)
    {
        case Kind::Reset:
        {
            const unsigned bits = get();
            if (bits > 3 && bits != 5 && bits != 7) return false;
            packet.dual = (bits & 4) != 0;
            packet.enabled = (bits & 1) != 0;
            packet.glint = (bits & 2) != 0;
            break;
        }
        case Kind::Style:
        {
            packet.id = get();
            auto& style = packet.style;
            style.primary = get(4); style.secondary = get(4);
            style.speed = real(); style.pulse = real();
            if (!ValidId(packet.id) || !style.primary || !style.secondary ||
                (style.primary | style.secondary) > 0xFFFFFF || !(style.speed >= .05f &&
                style.speed <= 5 && style.pulse >= 0 && style.pulse <= 32)) return false;
            break;
        }
        case Kind::Peer:
        case Kind::Self:
            packet.player = get(); packet.active = get();
            packet.viewmodel = get(2); packet.weaponmodel = get(2);
            if (packet.player < 1 || packet.player > 32 || packet.active > 2) return false;
            for (Slot& slot : packet.slots)
            {
                slot.id = get(); slot.level = get(); slot.branch = get();
                if (packet.kind == Kind::Self) { slot.xp = get(2); slot.need = get(2); }
                if (slot.id == 0) { if (slot != Slot{}) return false; continue; }
                if (!ValidId(slot.id) || slot.level < 1 || slot.level > 4 ||
                    slot.branch > 2 || (slot.branch && slot.level != 4) || slot.xp > slot.need ||
                    (packet.kind == Kind::Self && (slot.level == 4 ? slot.need != 0 : slot.need == 0))) return false;
            }
            if (packet.active && !packet.slots[packet.active-1].id) return false;
            break;
        case Kind::Hud:
        {
            packet.player = get();
            auto& h = packet.hud;
            h.stacks = get(); h.charge = get(); h.flags = get(); h.weapon = get(2);
            h.shotTime = real(); h.reloadTime = real();
            if (packet.player < 1 || packet.player > 32 || h.charge > 100 ||
                h.flags > 15 || !(h.shotTime >= .001f && h.shotTime <= 1000 &&
                h.reloadTime >= .001f && h.reloadTime <= 1000)) return false;
            break;
        }
        case Kind::Preview:
            packet.id = get();
            packet.previewMode = get();
            packet.viewmodel = get(2);
            if (!ValidId(packet.id) || packet.previewMode < 1 || packet.previewMode > 3 ||
                (!(packet.previewMode & 1) && packet.viewmodel)) return false;
            break;
        case Kind::Laser:
        {
            const auto owner = get();
            packet.player = owner & 127;
            packet.split = (owner & 128) != 0;
            packet.width = get();
            if (packet.player < 1 || packet.player > 32 || !packet.width) return false;
            for (auto& coordinate : packet.beam) coordinate = static_cast<std::int16_t>(get(2));
            break;
        }
        case Kind::Tip:
            packet.tip = get();
            if (packet.tip < Promotion || packet.tip > Cleanse) return false;
            break;
    }
    output = packet;
    return true;
}
}
