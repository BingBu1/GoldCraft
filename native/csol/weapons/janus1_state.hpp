// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// Original MP 39f962f3: 11092780,1108F9E0,11092A30,1108FBD0,1108FA70.
// Original state only; the separately authorized host projectile adapter lives on the server.
namespace csol::janus1 {
enum class Mode:int {Normal=1,Crazy=7,Signal=12};
struct Properties {
    float shootNormal=2.83f,shootCrazy=.33f,hitThreshold=5.f,signalTime=30.f,crazyTime=6.f;
    float changeToCrazy=2.03f,changeToNormal=1.7f;
};
inline constexpr Properties Defaults{};
struct State {Mode mode=Mode::Normal;int clip{};float counter{},deadline{},primary{},secondary{},idle{};int special{};};
struct Effects {int animation=-1,playerAnimation=-1,playbackAnimation=-1;bool empty{},baseHolster{};};
inline void Reset(State& state)noexcept
{state.mode=Mode::Normal;state.counter=0;state.deadline=0;state.special=0;}
inline bool Update(State& state,float now,Effects& fx,const Properties& p=Defaults)noexcept
{
    if(state.mode==Mode::Crazy) {
        if(now>state.deadline){Reset(state);fx.animation=10;state.primary=state.secondary=state.idle=p.changeToNormal;return false;}
    }else if(state.mode==Mode::Signal&&now>state.deadline){Reset(state);state.idle=0;}
    if(state.mode==Mode::Normal&&state.counter>=p.hitThreshold){
        state.counter=0;state.mode=Mode::Signal;
        const float first=now+p.shootNormal;
        state.deadline=float(double(first)+double(p.signalTime));
    }
    return true;
}
inline void Secondary(State& state,float now,Effects& fx,const Properties& p=Defaults)noexcept
{
    if(state.mode!=Mode::Signal)return;
    state.mode=Mode::Crazy;
    const float first=now+p.changeToCrazy;
    state.deadline=float(double(first)+double(p.crazyTime));
    state.special=255;fx.animation=5;state.primary=state.secondary=state.idle=p.changeToCrazy;
}
inline void Fire(State& state,int coin,Effects& fx,const Properties& p=Defaults)noexcept
{
    int animation;float interval;
    if(state.mode==Mode::Crazy){animation=coin>0?8:9;interval=p.shootCrazy;}
    else{--state.clip;const bool empty=state.clip<=0;
        animation=state.mode==Mode::Signal?(empty?13:4):(empty?3:2);
        interval=empty?1.03f:p.shootNormal;}
    fx.animation=fx.playbackAnimation=animation;
    fx.playerAnimation=state.mode==Mode::Crazy?5:9;
    state.primary=state.secondary=state.idle=interval;
}
inline void Primary(State& state,float now,int coin,Effects& fx,const Properties& p=Defaults)noexcept
{
    if(state.primary>0)return;
    if(state.mode!=Mode::Crazy&&state.clip<=0){fx.empty=true;state.primary=.4f;return;}
    if(Update(state,now,fx,p))Fire(state,coin,fx,p);
}
inline void Idle(State& state,float now,Effects& fx,const Properties& p=Defaults)noexcept
{
    Update(state,now,fx,p);
    if(state.idle>0)return;
    state.idle=20.f;
    fx.animation=state.mode==Mode::Normal?0:state.mode==Mode::Crazy?6:11;
}
inline void Holster(State& state,Effects& fx)noexcept{Reset(state);fx.baseHolster=true;}
}
