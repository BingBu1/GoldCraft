// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <array>
#include <string_view>

namespace csol::client::aim_options
{
struct Color { int r, g, b; const char* setting; const wchar_t* caption; };
inline constexpr std::array<Color,5> Colors{{
    {50,250,50,"50 250 50",L"绿色"},
    {250,50,50,"250 50 50",L"红色"},
    {50,50,250,"50 50 250",L"蓝色"},
    {250,250,50,"250 250 50",L"黄色"},
    {50,250,250,"50 250 250",L"淡蓝"}
}};
inline constexpr std::array<const wchar_t*,5> Shapes{L"十字型",L"点射型",L"枪靶型",L"复合型",L"圆点型"};
inline constexpr std::array<const wchar_t*,4> Sizes{L"自动调整",L"小",L"普通",L"大"};
inline constexpr std::array<const char*,4> Settings{"auto","small","medium","large"};
constexpr int Size(std::string_view setting)
{
    for (int i=1;i<int(Settings.size());++i)
        if (setting==Settings[i] || (setting.size()==1 && setting[0]=='0'+i)) return i;
    return 0;
}
// The stock multiplayer page always queues its remembered size. Reapply
// the selected command after it without copying console text into a command.
constexpr const char* SizeCommand(std::string_view setting)
{
    constexpr std::array<const char*,4> presets{
        "cl_crosshair_size auto\n","cl_crosshair_size small\n",
        "cl_crosshair_size medium\n","cl_crosshair_size large\n"
    };
    constexpr std::array<const char*,4> numeric{
        "cl_crosshair_size 0\n","cl_crosshair_size 1\n",
        "cl_crosshair_size 2\n","cl_crosshair_size 3\n"
    };
    if (setting.size()==1 && setting[0]>='0' && setting[0]<='3')
        return numeric[setting[0]-'0'];
    const int i=Size(setting);
    return setting==Settings[i] ? presets[i] : nullptr;
}
constexpr int Palette(int r,int g,int b)
{
    for (int i=0;i<int(Colors.size());++i)
        if (Colors[i].r==r && Colors[i].g==g && Colors[i].b==b) return i;
    return 0;
}
struct Selection
{
    int size{}, color{}, type{};
    bool translucent{};
    bool operator==(const Selection&) const = default;
};

void Create(void* page);
void Apply(void* page, bool post);
void Frame();
void Shutdown();
}
