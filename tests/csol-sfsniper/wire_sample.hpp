// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <array>
#include <cstdint>
#include <fstream>
#include <stdexcept>
// Private x86 SDK stream shared by matching engine and client headers, not a game protocol.
namespace sfsniper_wire {
struct Sample { std::uint32_t phase{}, serial{}; clientdata_t client{}; std::array<weapon_data_t,64> weapons{}; };
inline void Require(bool value,const char* why){if(!value)throw std::runtime_error(why);}
inline void Write(std::ostream& out,const Sample& value){out.write(reinterpret_cast<const char*>(&value),sizeof(value));Require(bool(out),"write complete snapshot");}
inline bool Read(std::istream& in,Sample& value){in.read(reinterpret_cast<char*>(&value),sizeof(value));if(in.gcount()==0)return false;Require(in.gcount()==sizeof(value),"truncated SDK snapshot");return true;}
}
