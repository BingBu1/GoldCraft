// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cmath>

namespace csol::sfsniper {
inline constexpr int Id=181,ItemId=495,Category=4;
inline constexpr int Clip=20,Reserve=20,AmmoCost=180,AmmoBuyAmount=1,Weight=25;
inline constexpr int BasePrice=6500,OriginalBulletType=37,PenetrationPower=100;
inline constexpr float PenetrationDistance=10000.f,Distance=8192.f,MaxSpeed=190.f;
inline constexpr const char* Classname="weapon_sfsniper";
inline constexpr const char* Ammo="railbeam";
inline constexpr const char* ViewModel="models/v_sfsniper.mdl";
inline constexpr const char* PlayerModel="models/p_sfsniper.mdl";
inline constexpr const char* WorldModel="models/w_sfsniper.mdl";
inline constexpr const char* Event="events/sfsniper.sc";
// MP39f962f3: 1034C960 ->10F597D0 ->10F5D140 ->10F59C10.
// Only the original, unenhanced defaults are represented here.
struct Properties {
    float damage=138.f,damageZombie=1000.f,damageScenario=1700.f;
    float penetration=10.f,rangeMod=1.f,aniShootTime=2.6f,cycleTime=2.6f;
    float zoomFov1=35.f,zoomFov2=15.f,spreadNoZoom=.01f;
    float spreadJump=.5f,spreadMove=.08f,spreadBreak=.04f;
    float spreadDuck=0.f,spreadStand=0.f,kickBack=2.f;
};
inline constexpr Properties Defaults{};
inline constexpr int NormalFov=90,ZoomFov1=35,ZoomFov2=15;
inline constexpr float DeployTime=1.3666666746139526f,IdleTime=60.f,TargetInterval=.1f;
inline constexpr int IdleAnimation=0,FireAnimation=1,DrawAnimation=2;
inline constexpr const char* FireSound="weapons/sfsniper-1.wav";
inline constexpr const char* InsightSound="weapons/sfsniper_insight1.wav";
inline constexpr const char* ZoomSound="weapons/sfsniper_zoom.wav";
inline constexpr const char* IdleSound="weapons/sfsniper_idle.wav";
// MP1140CA50 ->114D7B60 adds directly to the chamber, clamped to capacity.
constexpr int AddClipAmmo(int& clip,int count) noexcept
{
    if(count<=0 || clip>=Clip)return 0;
    const int added=count<Clip-clip?count:Clip-clip;clip+=added;return added;
}

// MP111999A9..111999C7; equality is allowed to fire.
constexpr bool AttackDue(float next,float now) noexcept {return !(next>now);}
inline float HorizontalSpeed(float x,float y) noexcept
{
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
    const float squared=x*x+y*y;
    return float(std::sqrt(double(squared)));
}
// MP111999F7..11199B6D. Moving crouched players still use movement spread.
constexpr float Spread(bool ground,float speed,bool duck,
    const Properties& p=Defaults) noexcept
{
    return !ground?p.spreadJump:speed>120.f?p.spreadMove:
        speed>10.f?p.spreadBreak:duck?p.spreadDuck:p.spreadStand;
}
// MP1119ACA3..1119ACB8; the original adds this only at normal FOV.
inline float ShotSpread(float spread,bool scoped,const Properties& p=Defaults) noexcept
{
    return scoped?spread:float(double(spread)+double(p.spreadNoZoom));
}
// MP1119A0C6..1119A19D, base unenhanced properties.
constexpr int NextFov(int fov) noexcept
{return fov==NormalFov?ZoomFov1:fov==ZoomFov1?ZoomFov2:NormalFov;}
} // namespace csol::sfsniper
