// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "janus1_state.hpp"
#include <array>
namespace csol::janus1 {
inline constexpr int Id=228,ItemId=598,Category=1,Clip=5,Reserve=5,BasePrice=2200,Weight=5;
inline constexpr int AmmoCost=400,AmmoBuyAmount=1,MaxRockets=20;
inline constexpr float MaxSpeed=250.f,Gravity=.5f,ShootPower=500.f;
inline constexpr const char* Classname="weapon_janus1";
inline constexpr const char* RocketClassname="janus1_rocket";
inline constexpr const char* ViewModel="models/v_janus1.mdl";
inline constexpr const char* PlayerModel="models/p_janus1.mdl";
inline constexpr const char* WorldModel="models/w_janus1.mdl";
inline constexpr const char* RocketModel="models/shell_svdex.mdl";
inline constexpr const char* Event="events/janus1.sc";
inline constexpr const char* Ammo="janus1";
inline constexpr std::array<const char*,2> FireSounds{"weapons/janus1-1.wav","weapons/janus1-2.wav"};
inline constexpr const char* ExplosionSound="weapons/janus1_exp.wav";
inline constexpr std::array<std::array<float,2>,3> Damage{{{60,80},{200,400},{120,160}}};
inline constexpr std::array<std::array<float,2>,3> Radius{{{2,4},{3,5},{2,3}}};
inline constexpr float RadiusUnits=39.37f,SelfDamage=.1f;
inline constexpr float DeployTime=.75f,DeployIdle=1.5f;
constexpr int AddClipAmmo(int& clip,int count)noexcept{if(count<=0||clip>=Clip)return 0;const int n=count<Clip-clip?count:Clip-clip;clip+=n;return n;}
}
