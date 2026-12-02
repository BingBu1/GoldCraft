// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <optional>

namespace csol::balrog::gun1::clock
{
// Host ABI, verified against the installed ReHLDS delta and retail client's
// zero-ID slot transfer. Slot31 never becomes a weapon or the native HEV ID.
inline constexpr int Slot=31;
template<class Data>
void Write(Data& out,int identity,double commandEnd) noexcept
{
    out={};
    if((identity!=191&&identity!=244)||!std::isfinite(commandEnd)||commandEnd<0)return;
    const auto bits=std::bit_cast<std::uint64_t>(commandEnd);
    out.iuser1=identity;
    out.fuser1=float(bits&0xffffu)*.015625f;
    out.m_flNextReload=float((bits>>16)&0xffffu)*.015625f;
    out.m_flPumpTime=float((bits>>32)&0xffffu)*.015625f;
    out.m_fNextAimBonus=float(bits>>48)*.015625f;
}
template<class Data>
std::optional<double> Read(const Data& in,int identity) noexcept
{
    if(in.m_iId!=0||in.iuser1!=identity||(identity!=191&&identity!=244))return {};
    const std::array values{in.fuser1,in.m_flNextReload,in.m_flPumpTime,in.m_fNextAimBonus};
    std::uint64_t bits{};
    for(unsigned i=0;i<values.size();++i)
    {
        const float value=values[i];
        if(!std::isfinite(value)||value<0||value>1023.985f)return {};
        const auto half=static_cast<std::uint32_t>(value*64.f+.5f);
        if(half>0xffffu)return {};
        bits|=std::uint64_t(half)<<(16*i);
    }
    const double value=std::bit_cast<double>(bits);
    return std::isfinite(value)&&value>=0?std::optional{value}:std::nullopt;
}
inline std::optional<double> Advance(double anchor,unsigned msec) noexcept
{
    if(!std::isfinite(anchor)||anchor<0||msec>255)return {};
    // Actual split command step is rounded to float before adding to the
    // authoritative double command-end clock, independently of render time.
    const float step=static_cast<float>(static_cast<double>(msec)*.001);
    const double next=anchor+step;
    return std::isfinite(next)&&std::isfinite(static_cast<float>(next))?std::optional{next}:std::nullopt;
}
}
