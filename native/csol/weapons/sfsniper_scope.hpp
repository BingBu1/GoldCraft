// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <algorithm>
#include <cmath>
namespace csol::sfsniper::scope {
inline constexpr int Frames=61,FrameWidth=512,AtlasSide=4096,Columns=8;
inline constexpr const char* Atlas="sprites/csol/sfsniper_scope.tga";
inline constexpr const char* Arc="sprites/scope_square.tga";
inline constexpr const char* Target="sprites/sfscopetarget.tga";
struct Rect{int x{},y{},width{},height{};};
struct Layout {int left{},right{},top{},bottom{},cx{},cy{};float sx{},sy{};Rect movie{},target{};};
inline Layout Geometry(int width,int height,bool expanded) noexcept
{
    Layout out;out.top=height/16;out.bottom=height-out.top;
    out.left=(width-height)/2+out.top;out.right=width-out.left;
    out.cx=width/2;out.cy=height/2;
    out.sx=float((out.right-out.left)/2)/256.f;
    out.sy=float((out.bottom-out.top)/2)/256.f;
    const float movieWidth=float(double(out.sx*512.f)*.9),movieHeight=float(double(out.sy*512.f)*.9);
    out.movie={int(float(double(float(width)-movieWidth)*.5)),int(float(double(float(height)-movieHeight)*.5)),int(movieWidth),int(movieHeight)};
    if(expanded)out.target={out.left,out.top,int(85.f*out.sx),int(85.f*out.sy)};
    else out.target={int(double((out.right-out.left)/2)*.6+double(out.left)),
        int(double((out.bottom-out.top)/2)*.6+double(out.top)),
        int(double(85.f*out.sx)*.32),int(double(85.f*out.sy)*.32)};
    return out;
}
class Clock {
    float previous_{},elapsed_{};int frame_=2;bool active_{};
public:
    void Start(float now)noexcept{previous_=now;elapsed_=0;frame_=2;active_=std::isfinite(now);}
    void Advance(float now)noexcept {
        if(!active_||!std::isfinite(now))return;
        const float delta=now-previous_;previous_=now;elapsed_=(delta*1.f)+elapsed_;
        const float number=30.f*elapsed_;if(!std::isfinite(number)||number< -2147483648.f||number>=2147483648.f){active_=false;return;}
        int current=int(number);
        if(current>Frames){const float duration=float(Frames)/30.f;
            elapsed_=float(std::fmod(double(elapsed_-duration),double(duration)));current=int(30.f*elapsed_);}
        frame_=std::clamp(current,2,Frames);
    }
    int Frame()const noexcept{return frame_;}
    float Elapsed()const noexcept{return elapsed_;}
};
class TargetState {
    bool first_=true;float deadline_{};
public:
    void Reset()noexcept{first_=true;}
    bool Expanded(float now,bool visible,bool target)noexcept {
        if(!visible||!target){first_=true;return false;}
        if(first_)deadline_=now+.05f;
        const bool expanded=deadline_>now;
        if(expanded)first_=false;
        return expanded;
    }
};
}
