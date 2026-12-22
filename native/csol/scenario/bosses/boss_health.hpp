// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <span>
#include <vector>

namespace csol::boss_health
{
enum class ParseResult { Unrelated, Accepted, Malformed };
struct Message { int appearance{}, entity{}, maximum{}; float ratio{}; bool initialize{}; };
ParseResult Decode(std::span<const std::byte>, Message&);
struct AbilityMessage { int appearance{}; std::vector<int> abilities; };
ParseResult DecodeAbilities(std::span<const std::byte>, AbilityMessage&);
struct Entry { int entity{}, maximum{}; float ratio{}; };
struct Rectangle { int x{}, y{}, width{}, height{}; };
struct Layout
{
    std::array<Rectangle, 3> background;
    Rectangle gauge;
    std::array<int, 4> color;
};
Layout MakeLayout(int width, int height, float ratio);
inline constexpr std::array Resources{
    "resource/helperHud/bosshp_bg_left_oberon.tga",
    "resource/helperHud/bosshp_bg_center.tga",
    "resource/helperHud/bosshp_bg_right.tga",
    "resource/helperHud/bosshp_bg_left.tga",
    "resource/helperHud/BossHP_bg_left_jun00.tga"};
inline constexpr std::array<std::array<int, 2>, 5> Dimensions{{{134,106},{1,106},{13,106},{134,106},{134,106}}};
inline constexpr std::array AbilityResources{
    "resource/Hud/ZBS/bossreinforce_bg_left.tga", "resource/Hud/ZBS/bossreinforce_bg_center.tga",
    "resource/Hud/ZBS/bossreinforce_bg_right.tga"};
// CSO client 029C7970 (client.dll f4145136...): for rules service mode 15 it
// indexes table 0x35720C0 by Boss appearance; a null entry keeps the previously
// selected left image. File names follow the actual common resources
// (analysis/boss-health-left-20261110/table.json; jun00 keeps the server's
// existing BossHP_ spelling). Entries 45/46 are 144x121.
struct LeftImageEntry { int appearance; const char* path; };
inline constexpr std::array<LeftImageEntry, 50> LeftImages{{
    {12, "resource/helperHud/bosshp_bg_left.tga"}, {16, "resource/helperHud/bosshp_bg_left_big01.tga"},
    {18, "resource/helperHud/bosshp_bg_left_oberon.tga"},
    {19, "resource/helperHud/BossHP_bg_left_jun00.tga"}, {20, "resource/helperHud/bosshp_bg_left_jun01.tga"},
    {25, "resource/helperHud/bosshp_bg_left_dione.tga"}, {26, "resource/helperHud/bosshp_bg_left_dione.tga"},
    {27, "resource/helperHud/bosshp_bg_left_revenant.tga"},
    {28, "resource/helperHud/bosshp_bg_left_angra.tga"},
    {34, "resource/helperHud/bosshp_bg_left_fallentitan.tga"},
    {36, "resource/helperHud/bosshp_bg_left_scorpion.tga"},
    {37, "resource/helperHud/bosshp_bg_left_ampsuit.tga"},
    {39, "resource/helperHud/bosshp_bg_left_kraken01.tga"},
    {40, "resource/helperHud/bosshp_bg_left_kraken02.tga"},
    {41, "resource/helperHud/bosshp_bg_left_kraken03.tga"},
    {42, "resource/helperHud/bosshp_bg_left_frozenterror.tga"},
    {44, "resource/helperHud/bosshp_bg_left_gluttony.tga"},
    {45, "resource/helperHud/bosshp_bg_left_envy.tga"}, {46, "resource/helperHud/bosshp_bg_left_envy.tga"},
    {48, "resource/helperHud/bosshp_bg_left_bearboss.tga"},
    {50, "resource/helperHud/bosshp_bg_left_rex.tga"},
    {51, "resource/helperHud/bosshp_bg_left_grasshopper.tga"},
    {54, "resource/helperHud/bosshp_bg_left_armorgiant.tga"},
    {55, "resource/helperHud/bosshp_bg_left_zombiejack.tga"},
    {56, "resource/helperHud/bosshp_bg_left_cronobotics53.tga"},
    {57, "resource/helperHud/bosshp_bg_left_cronobotics54.tga"},
    {59, "resource/helperHud/bosshp_bg_left_mx2000.tga"},
    {60, "resource/helperHud/bosshp_bg_left_mr_x_zb.tga"},
    {63, "resource/helperHud/bosshp_bg_left_lightzombieboss.tga"},
    {64, "resource/helperHud/bosshp_bg_left_bootleg_1.tga"},
    {65, "resource/helperHud/bosshp_bg_left_bootleg_2.tga"},
    {66, "resource/helperHud/bosshp_bg_left_zombiebrachyura.tga"},
    {67, "resource/helperHud/bosshp_bg_left_zbs64.tga"},
    {68, "resource/helperHud/bosshp_bg_left_cmch00.tga"},
    {70, "resource/helperHud/bosshp_bg_left_colossus.tga"},
    {71, "resource/helperHud/bosshp_bg_left_zbs72.tga"}, {72, "resource/helperHud/bosshp_bg_left_zbs73.tga"},
    {125, "resource/helperHud/BossHP_bg_left_jun00.tga"},
    {126, "resource/helperHud/bosshp_bg_left_zbs74.tga"},
    {127, "resource/helperHud/bosshp_bg_left_zbs81midboss.tga"},
    {128, "resource/helperHud/bosshp_bg_left_zbs81.tga"},
    {129, "resource/helperHud/bosshp_bg_left_zbs82.tga"},
    {130, "resource/helperHud/bosshp_bg_left_zbs83.tga"},
    {133, "resource/helperHud/bosshp_bg_left_zbs83midboss.tga"},
    {134, "resource/helperHud/bosshp_bg_left_zbs84midboss.tga"},
    {135, "resource/helperHud/bosshp_bg_left_zbs84.tga"},
    {136, "resource/helperHud/bosshp_bg_left_ampsuit.tga"},
    {137, "resource/helperHud/bosshp_bg_left_zbs91boss.tga"},
    {138, "resource/helperHud/bosshp_bg_left_zbs92boss.tga"},
    {139, "resource/helperHud/bosshp_bg_left_zbs91boss.tga"}}};
constexpr const char* LeftImage(int appearance)
{
    for (const auto& entry : LeftImages) if (entry.appearance == appearance) return entry.path;
    return nullptr;
}
// Original cso_chn labels, in the original ability-table order.
inline constexpr std::array AbilityNames{L"迅速",L"分身",L"强力",L"火球",L"冰环",L"瞬移",L"火墙",
    L"雷击",L"无敌",L"重甲",L"再生",L"抗性",L"黑洞",L"蜘网"};

class State
{
public:
    void Reset() { entries_.clear(); selected_ = abilityAppearance_ = -1; abilities_.clear(); }
    void Apply(const Message&);
    void ApplyAbilities(const AbilityMessage&);
    std::span<const int> Abilities() const
    { return selected_ == abilityAppearance_ ? std::span<const int>(abilities_) : std::span<const int>{}; }
    const Entry* Current() const;
    int Appearance() const { return selected_; }
private:
    std::map<int, Entry> entries_;
    int selected_{-1};
    int abilityAppearance_{-1};
    std::vector<int> abilities_;
};
}
