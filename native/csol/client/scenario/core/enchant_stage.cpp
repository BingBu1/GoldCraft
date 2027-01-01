// SPDX-License-Identifier: GPL-3.0-or-later
#include "enchant_stage.hpp"
#include "../../../scenario/custom/ammo_enchant.hpp"
#include "../../../scenario/custom/death_ray.hpp"
#include "../../../scenario/custom/enchant_stage_files.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <iterator>

namespace csol::client::preview::stage
{
namespace
{
using namespace csol::scenario::enchant::stage_files;
using V = Point;
constexpr float Pi = 3.141592654f, Tau = 2.f * Pi;
constexpr V X{1,0,0}, Y{0,1,0}, Z{0,0,1}, White{1,1,1};
constexpr V Warm{1.f,.49f,.13f}, Tungsten{1.f,.67f,.34f}, Sky{.24f,.65f,1.f};
constexpr V operator+(V a, V b) { return {a.x+b.x,a.y+b.y,a.z+b.z}; }
constexpr V operator-(V a, V b) { return {a.x-b.x,a.y-b.y,a.z-b.z}; }
constexpr V operator-(V a) { return {-a.x,-a.y,-a.z}; }
constexpr V operator*(V a, float s) { return {a.x*s,a.y*s,a.z*s}; }
constexpr V operator*(V a, V b) { return {a.x*b.x,a.y*b.y,a.z*b.z}; }
constexpr V mix(V a,V b,float f) { return a+(b-a)*f; }
constexpr float dot(V a,V b) { return a.x*b.x+a.y*b.y+a.z*b.z; }
constexpr V cross(V a,V b) { return {a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x}; }
constexpr float sq(float x) { return x*x; }
constexpr float sat(float x) { return x<0 ? 0 : (x>1 ? 1 : x); }
constexpr float ease(float x) { return 1-sq(1-sat(x))*(1-sat(x)); }
constexpr float ramp(float a,float b,float x)
{
    const float f=sat((x-a)/(b-a));
    return f*f*(3-2*f);
}
constexpr float unit(unsigned b) { float u=float(b & 255)/255; return u*u; }
constexpr V rgb(unsigned c) { return {unit(c>>16), unit(c>>8), unit(c)}; }
V norm(V a) { return a*(1.f/std::sqrt(std::max(dot(a,a),1.e-9f))); }
float pulse(float x,float duration)
{
    return x<0 || x>=duration ? 0 : sq(1-x/duration);
}
struct Random
{
    unsigned state;
    float next()
    {
        state=state*1664525u+1013904223u;
        unsigned u=state^(state>>16);
        return float(u>>8)*(1.f/16777216.f);
    }
    float range(float a,float b) { return a+(b-a)*next(); }
};
struct Axes
{
    V u,v,w;
    V map(V p) const { return u*p.x+v*p.y+w*p.z; }
};
Axes orient(float roll,float pitch,float yaw)
{
    float a=std::cos(roll), b=std::sin(roll), c=std::cos(pitch), d=std::sin(pitch);
    float e=std::cos(yaw), f=std::sin(yaw);
    return {{c*e,c*f,-d},{b*d*e-a*f,b*d*f+a*e,b*c},{a*d*e+b*f,a*d*f-b*e,a*c}};
}
// Negative alpha tags only opaque, untextured range surfaces. Positive
// alpha is premultiplied transparency, zero is the GoldSrc additive pass.
enum Material : int { Flat, Concrete, Steel, Cloth, Paint, Wood, Ground, Rubber };
constexpr V Dark{.013f,.018f,.019f}, Edge{.095f,.127f,.135f}, Iron{.044f,.064f,.064f};
constexpr V Yellow{.57f,.272f,.028f}, Rust{.17f,.059f,.021f};
struct Scene
{
    DrawList& list;
    const Library& lib;
    int id;
    float time, t;
    V primary, secondary;
    V eye, right, up, forward, light, impact, muzzle;
    float focal{}, kick{}, energy{};
    bool clipped{};

    Scene(DrawList& dl,const Library& m,int kind,float sec,V a,V b)
        :list(dl),lib(m),id(kind),time(sec),t(sec-FuseTimes[0]),primary(a),secondary(b)
    {
        const float strike=pulse(time-ThunderTime,.30f), collapse=pulse(time-CollapseTime,.35f);
        const float detonate=pulse(time-IgniteTime,.48f), last=pulse(time-FuseTimes[std::size(FuseTimes)-1],.42f);
        const float rupture=id==3?pulse(time-RuptureTime,.36f):0;
        const bool heavy=id==4 || id==15 || id==20 || id==22 || id==23;
        energy=pulse(t,heavy?.48f:.27f)*(heavy?1.6f:1.f);
        if (id==1) energy+=strike*1.75f;
        if (id==3) energy+=rupture*1.55f;
        if (id==5) energy=energy*.69f+ramp(1.76f,1.58f,time)*ramp(.29f,.62f,time)*.38f+collapse*2;
        if (id==9) energy+=detonate*1.6f+ramp(1.88f,1.06f,time)*ramp(.28f,.51f,time)*.32f;
        if (id==10) energy=energy*.59f+ramp(.39f,.72f,time)*ramp(2.4f,2.f,time)*.26f;
        if (id==14) energy=energy*.37f+ramp(.27f,.45f,time)*ramp(2.2f,1.93f,time)*.30f;
        if (id==11) energy+=pulse(t,.72f)*1.34f;
        if (id==24) energy=last*2.1f;
        light=mix(primary,secondary,.22f)*energy;
        if (id==23) light=mix(primary,Warm,.48f)*energy;
        if (id==24) light=Warm*energy;
        const float second=id==24?last : id==1?strike : id==5?collapse : id==9?detonate : rupture;
        kick=pulse(t,.44f)*(heavy?1.f:.33f)+second;
        // Closed camera rail, with a damped impulse only on the preview camera.
        float phase=Tau*sec/2.4f, slide=std::sin(phase), push=1-std::cos(phase);
        eye={-53+slide*4.7f,-221+push*4.6f-kick*2.1f,83+slide*1.4f};
        V focus={-1.6f+slide*.56f,0,37.9f+.37f*push};
        focus=focus+V{.36f*std::sin(70*sec),0,.47f*std::sin(89*sec)}*kick;
        forward=norm(focus-eye);
        right=norm(cross(forward,Z));
        up=cross(right,forward);
        focal=746.f;
        impact={8,-9,46};
        muzzle={-61,-65,36};
    }

    Vertex project(V p,V c,float alpha,float u,float v) const
    {
        // Near 2, far 1024. Preserve clip W for perspective-correct atlas interpolation.
        V d=p-eye;
        float w=dot(d,forward);
        return {dot(d,right)*(focal/480),dot(d,up)*(focal/216),
                (1026.f/1022.f)*w-4096.f/1022.f,w,u,v,c.x,c.y,c.z,alpha};
    }
    Vertex* reserve(int n)
    {
        if (n<=0 || n>MaxVertices-list.count) { clipped=true; return nullptr; }
        Vertex* q=list.triangles+list.count;
        list.count+=n;
        return q;
    }
    void quad(Vertex a,Vertex b,Vertex c,Vertex d)
    {
        if (auto* q=reserve(6))
        {
            q[0]=a; q[1]=b; q[2]=c;
            q[3]=a; q[4]=c; q[5]=d;
        }
    }
    void image(Tile tile,V p,V w,V h,V c,float alpha=0)
    {
        quad(project(p-w+h,c,alpha,tile.u0,tile.v0),project(p+w+h,c,alpha,tile.u1,tile.v0),
             project(p+w-h,c,alpha,tile.u1,tile.v1),project(p-w-h,c,alpha,tile.u0,tile.v1));
    }
    void flat(V p,V w,V h,V c,float alpha=1)
    {
        image(lib.white,p,w,h,c,alpha);
    }
    void face(V a,V b,V c,V d,V colour,Material mat=Steel)
    {
        if (!mat)
        {
            const float u=lib.white.u0, v=lib.white.v0;
            quad(project(a,colour,1,u,v),project(b,colour,1,u,v),
                 project(c,colour,1,u,v),project(d,colour,1,u,v));
            return;
        }
        // Lock texture coordinates to each planar face in world units.
        V n=cross(b-a,c-a);
        const bool horizontal=std::abs(n.z)>std::max(std::abs(n.x),std::abs(n.y));
        const bool side=std::abs(n.x)>std::abs(n.y);
        const auto point=[&](V p) {
            return project(p,colour,-float(mat),horizontal || !side?p.x:p.y,horizontal?p.y:p.z);
        };
        quad(point(a),point(b),point(c),point(d));
    }
    void panel(V p,V w,V h,V c,Material mat=Steel)
    {
        face(p-w+h,p+w+h,p+w-h,p-w-h,c,mat);
    }
    V shade(V n,V p,V c,float accent=1) const
    {
        const float sun=sat(dot(n,{-.54f,-.44f,.712f}));
        const float rim=sat(dot(n,{.70f,.58f,.415f}));
        V d=impact-p;
        float local=accent/(1+dot(d,d)*.0028f);
        return c*(V{.225f,.274f,.342f}+V{1.02f,1.13f,1.24f}*sun+
                  V{.93f,.55f,.245f}*rim+light*(local*3.8f))+light*(local*.023f);
    }
    void box(V p,V x,V y,V z,V c,Material mat=Steel,float accent=1)
    {
        // Cull the three rear faces on the CPU for small solid details.
        const auto side=[&](V w,V u,V v) {
            const float s=dot(eye-p,w)>0?1.f:-1.f;
            w=w*s;
            panel(p+w,u,v,shade(norm(w),p+w,c,accent),mat);
        };
        side(x,y,z); side(y,x,z); side(z,x,y);
    }
    void block(V p,V half,V c,Material mat=Steel,float accent=1)
    {
        box(p,X*half.x,Y*half.y,Z*half.z,c,mat,accent);
    }
    void tube(V a,V b,float ra,float rb,V c,Material mat=Steel,int count=8,float squash=1)
    {
        V axis=norm(b-a);
        V u=norm(cross(axis,std::abs(axis.z)>.88f?Y:Z)),v=cross(axis,u)*squash;
        const float cs=std::cos(Tau/count),sn=std::sin(Tau/count);
        V last=u;
        float x=1,y=0;
        for (int i=0;i<count;++i)
        {
            float nx=x*cs-y*sn;
            y=y*cs+x*sn; x=nx;
            V next=i==count-1?u:u*x+v*y;
            V p=a+last*ra,q=a+next*ra,r=b+next*rb,s=b+last*rb;
            V n=cross(q-p,s-p);
            if (dot(n,eye-p)>0) face(p,q,r,s,shade(norm(n),(p+r)*.5f,c),mat);
            if (dot(axis,eye-a)<0) face(a,p,q,a,shade(-axis,a,c),mat);
            if (dot(axis,eye-b)>0) face(b,s,r,b,shade(axis,b,c),mat);
            last=next;
        }
    }
    void line(V a,V b,float radius,V colour,float opacity=1)
    {
        V u=(b-a)*.5f;
        V w=norm(cross(forward,u))*radius;
        flat(a+u,u,w,colour,opacity);
    }
    void band(V p,V u,V v,float inner,V colour,float alpha=1,int count=24)
    {
        float cs=std::cos(Tau/count),sn=std::sin(Tau/count),x=1,y=0;
        V first=u;
        for (int i=0;i<count;++i)
        {
            float nx=x*cs-y*sn;
            y=y*cs+x*sn; x=nx;
            V next=i==count-1?u:u*x+v*y;
            auto pt=[&](V q){return project(p+q,colour,alpha,lib.white.u0,lib.white.v0);};
            quad(pt(first),pt(next),pt(next*inner),pt(first*inner));
            first=next;
        }
    }
    const Tile& tile(int n,int frame=0) const { return lib.sprites[n-1].frames[frame]; }
    void glow(V p,float w,float h,V c)
    {
        image(tile(29),p,right*w,up*h,c);
    }
    void beam(V a,V b,float radius,V c)
    {
        auto w=norm(cross(b-a,forward))*radius;
        image(tile(30),(a+b)*.5f,(b-a)*.56f,w,c);
    }
    void arc(V a,V b,float amp,V c,unsigned seed,int pieces=17)
    {
        // Subdivide the major bends first. Small leaders leave the main
        // conductor at an oblique angle and die before the next contact.
        Random r{seed};
        V d=b-a, side=norm(cross(forward,d));
        V pt[17];
        pt[0]=a; pt[16]=b;
        float variation=amp*1.6f;
        for (int h=8;h;h/=2)
        {
            for (int i=h;i<16;i+=2*h)
                pt[i]=mix(pt[i-h],pt[i+h],r.range(.29f,.70f))+
                    side*r.range(-variation,variation)+forward*r.range(-.22f*variation,.22f*variation);
            variation*=.6f;
        }
        V core=mix(c,White*(.55f*c.y+.45f*c.z),.62f);
        for (int i=0;i<16;++i)
        {
            V s=pt[i], e=pt[i+1];
            float f=r.range(.76f,1.44f);
            beam(s,e,5.4f,c*(.38f*f));
            beam(s,e,1.82f,c*(1.59f*f));
            line(s,e,.26f*f,core*2.9f,0);
            if (pieces<=9 || (i!=2 && i!=7 && i!=12)) continue;
            float angle=r.range(.54f,1.27f)*(r.next()<.5f?-1.f:1.f);
            V q=e;
            for (int k=0;k<5;++k)
            {
                V l=q;
                q=l+d*r.range(.014f,.061f)+side*(angle*r.range(.11f,.92f)*amp);
                float fade=1-k*.18f;
                beam(l,q,1.01f,c*(.71f*fade));
                line(l,q,.14f,core*(.97f*fade),0);
            }
        }
    }
    // Bring the flash in front of the helmet and raised chest plate along the
    // eye ray. The projected hit stays fixed and foreground debris still occludes it.
    V flashLayer(V center) const { return mix(center,eye,.041f); }
    void sheet(int n,V p,float age,float fps,float width,float anchor=.5f,float fade=1,float turns=0)
    {
        if (age<0 || fade<=0) return;
        const int j=int(age*fps);
        if (j>=SpriteFrames[n-1]) return;
        if (p.z>20 && p.y>-45)
        {
            p=flashLayer(p);
            width*=.959f;
        }
        float height=width*float(SpriteHeights[n-1])/SpriteWidths[n-1];
        V u=right*std::cos(turns)+up*std::sin(turns);
        V v=up*std::cos(turns)-right*std::sin(turns);
        p=p+v*((anchor-.5f)*height)+Z*(8*age-4*SpriteFrames[n-1]/fps);
        const Tile frame=tile(n,j);
        if (p.z-v.z*(height*.5f)>13 || turns!=0)
        {
            image(frame,p,u*(width*.5f),v*(height*.5f),White*fade);
            return;
        }
        // Fold the low part onto the floor. A single camera-facing quad would
        // lose its bottom half when crossing the depth plane under the feet.
        const V towards=norm(V{-forward.x,-forward.y,0});
        auto edge=[&](float y) {
            V q=p+v*((.5f-y)*height);
            if (q.z<13.f)
            {
                float below=13.f-q.z;
                q.z=.48f+12.52f*std::exp(-below/12.52f);
                q=q+towards*(below-13.f+q.z);
            }
            return q;
        };
        V prev=edge(0);
        float top=frame.v0;
        V half=u*(width*.5f);
        for (int k=1;k<=14;++k)
        {
            const float s=k/14.f, bottom=frame.v0+s*(frame.v1-frame.v0);
            V next=edge(s);
            quad(project(prev-half,White*fade,0,frame.u0,top),project(prev+half,White*fade,0,frame.u1,top),
                 project(next+half,White*fade,0,frame.u1,bottom),project(next-half,White*fade,0,frame.u0,bottom));
            prev=next;
            top=bottom;
        }
    }

    void crate(V base,float size)
    {
        const float r=size*.5f;
        V centre=base+Z*r;
        V olive{.088f,.084f,.038f};
        block(centre,{r,r,r},olive,Wood);
        for (float s:{-1.f,1.f})
        {
            for (float v:{-1.f,1.f})
                block(centre+V{(r-.65f)*s,r*v,0},{1.17f,.64f,r},Iron);
            block(centre+V{0,-r,(r-1.6f)*s},{r,.56f,1.54f},olive*1.38f,Wood);
            block(centre+V{0,0,r} + X*(s*.62f*r),{.95f,r+.3f,.34f},Iron);
            block(centre+V{s*r*.62f,-r-.59f,0},{.95f,.15f,r},Iron);
        }
        V front=centre-Y*(r+.08f);
        for (int i=1;i<5;++i)
            panel(front+X*(r*(.4f*i-1)),X*.099f,Z*(r-.55f),Dark);
        panel(front+Y*(-.16f)+Z*(r*.32f),X*5,Z*2.7f,V{.22f,.196f,.119f},Paint);
        for (int i=0;i<5;++i)
            flat(front+Y*(-.23f)+Z*(r*.32f)+X*(i*1.38f-3.1f),X*(i%3?.42f:.2f),Z*1.8f,Dark);
        box(front-Y*.84f,X*(r-.42f)+Z*(r-2.35f),Y*.25f,V{-1.3f,0,1.3f},olive*1.23f,Wood);
    }
    void shutter(V p,int phase)
    {
        block(p+Z*57,{68,3,57},Dark);
        const V steel{.052f,.069f,.07f};
        for (int i=0;i<19;++i)
        {
            V b=p+Z*(3.08f+6.f*i)-Y*3.3f;
            float t=i/18.f;
            V c=steel*(.21f+.58f*t+phase*.043f);
            panel(b,X*65,Z*2.91f,c);
            flat(b-Y*.065f+Z*2.48f,X*65,Z*.14f,c*2.2f);
            panel(b-Y*.11f-Z*2.01f,X*65,Z*.78f,c*.47f);
        }
        for (float s:{-1.f,1.f})
        {
            V b=p+X*(s*67)-Y*4;
            block(b+Z*56,{2.4f,1.2f,56},Iron);
            block(b+Z*25-Y*3,{4.8f,2.43f,25},Dark);
            for (int i=0;i<5;++i)
                panel(b-Y*5.49f+Z*(5+9.f*i),X*4.24f+Z*(s*2.7f),Z*2.1f,Yellow*.66f,Paint);
            block(b+Z*50.1f-Y*3,{5,2.85f,.51f},Edge);
            for (int n=0;n<6;++n) flat(b-Y*1.32f+Z*(54+n*10.f),X*.51f,Z*.43f,Edge);
        }
        block(p+Z*113-Y*5,{72,3,2.2f},Edge);
        block(p+Z*2-Y*5,{65,2,1.92f},Iron*.51f);
    }
    // Industrial stencil cut from seven segments. Centred in the local lane.
    void number(V p,int mask,float scale,V colour)
    {
        for (int k=0;k<7;++k)
        {
            if (!(mask&(1<<k))) continue;
            bool across=k<3;
            V offset=across ? V{0,0,1.f-k} : V{(k&1)?-.5f:.5f,0,k<5?.5f:-.5f};
            V w=(across?X:Z)*(.464f*scale),h=(across?Z:X)*(.116f*scale);
            panel(p+offset*scale,w,h,colour,Paint);
        }
    }
    void room()
    {
        // Deep backstop with recessed bays, a service gantry and a steam riser.
        V wall{.094f,.121f,.125f};
        panel({0,148,108},X*440,Z*124,wall,Concrete);
        panel({0,147.86f,29},X*420,Z*29,V{.032f,.063f,.055f},Paint);
        panel({0,147.73f,59},X*420,Z*.94f,Yellow*.51f,Paint);
        shutter({4,140,0},1);
        shutter({218,140,0},0);
        for (float x:{-180.f,-96.f,92.f,130.f,299.f})
        {
            block({x,139,72},{6.8f,9,90},wall,Concrete);
            block({x,133,19},{7.95f,5,19},Dark);
            block({x,129,42},{6.82f,1.f,3},Yellow*.77f,Paint);
            block({x-5,129,92},{.52f,1,52},Edge);
        }
        V sign{-135,145.6f,78};
        number(sign-X*12,0x7d,14,V{.26f,.25f,.18f});
        number(sign+X*12,0x51,14,V{.26f,.25f,.18f});
        panel(sign-Z*20,X*29,Z*1,Yellow*.62f,Paint);
        for (int i=0;i<11;++i)
            panel(sign-Z*24+X*(5.f*i-25.f),X*(i%3==2?.52f:1.52f),Z*1.22f,Edge);
        for (int i=0;i<3;++i)
        {
            float x=-207.f+11.2f*i, y=115.f+1.5f*i;
            V c=i?Iron:Rust;
            tube({x,y,0},{x,y,182},4.8f,4.8f,c);
            for (int j=0;j<3;++j) tube({x,y,19+j*48.f},{x,y,22+j*48.f},5.8f,5.8f,c*1.6f);
        }
        for (float z:{79.f,88.f})
            tube({-324,115,z},{-203,115,z},3.28f,3.28f,Rust);
        for (int i=0;i<4;++i)
        {
            float x=-82.f+67*i;
            block({x,130,124},{32,4,8},Dark);
            for (int j=0;j<5;++j)
            {
                V p{x-24.f+j*12.f,125,124};
                flat(p,X*5.46f,Z*7,V{.079f,.14f,.20f}*(j%3==0?.55f:1.12f));
                flat(p-Y*.1f,Z*.28f,X*5.5f,Dark);
            }
        }
        block({0,111,110},{325,13,3},Dark);
        for (float z:{110.f,124.f,137.f}) block({0,98,z},{319,.81f,.9f},Iron);
        for (int n=-6;n<=6;++n)
        {
            float x=n*45.f;
            block({x,98,123},{.87f,1,14},Iron);
            box({x,110,100},X*1.01f,V{0,13,-9},V{0,1.3f,1.83f},Iron);
        }
        for (V c:std::array<V,3>{{{-120,103,103},{18,103,103},{171,103,103}}})
        {
            block(c,{21,3,.97f},Dark);
            V tone=c.x>100?Tungsten:V{.57f,.8f,1};
            flat(c-Z*1.24f-Y*2.94f,X*18.77f,Z*.63f,tone*3.72f);
            flat(c-Z*1.24f,X*18.77f,Y*2.92f,tone*1.53f);
        }
        // Recessed concrete sides and utility conduit.
        block({-228,70,85},{5,130,105},wall,Concrete);
        block({237,70,85},{5,130,105},wall,Concrete);
        for (float z:{26.f,35.f,54.f})
        {
            tube({228,-84,z},{228,135,z},2.4f,2.4f,Iron);
            tube({-220,-84,z},{-220,135,z},2.4f,2.4f,Rust);
        }
        block({115,105,47},{8,10,47},Iron);
        for (int j=0;j<2;++j)
        {
            V c={110+10.f*j,95,47};
            tube(c-Z*47,c+Z*59,3,3,Rust);
            for (float z:{-29.f,0.f,22.f}) tube(c+Z*z,c+Z*(z+1.7f),3.51f,3.51f,Edge);
        }
        for (int j=0;j<5;++j)
        {
            V c{62.f+j*5,96,108-j*.98f};
            for (int k=0;k<12;++k)
            {
                float a=k/12.f,b=(k+1)/12.f;
                auto wire=[&](float q){return c+V{125*q,0,-(21+2.f*j)*q*(1-q)*4};};
                line(wire(a),wire(b),.34f,Dark*.45f);
            }
        }
        // Concrete and lane markings share the same world-space wear.
        panel({0,8,0},X*364,Y*158,wall,Ground);
        for (float x:{-114.f,129.f})
        {
            panel({x,0,.032f},X*1.6f,Y*143,Yellow*.48f,Paint);
            for (int i=0;i<10;++i)
                panel({x+(x<0?5.3f:-5.3f),-103.f+24*i,.034f},X*.57f,Y*7.2f,Iron*2.6f,Paint);
        }
        for (float y:{-43.f,50.f})
        {
            panel({9,y,.031f},X*116,Y*.44f,V{.19f,.18f,.14f},Paint);
            for (float x:{-102.f,120.f})
                panel({x,y,.035f},X*4.8f,Y*1.89f,Yellow*.52f,Paint);
        }
        for (float x:{-152.f,169.f})
        {
            block({x,21,.11f},{4.3f,98,.138f},Dark);
            for (int k=0;k<57;++k) flat({x,-75+k*3.4f,.34f},X*4.18f,Y*.48f,Iron*1.4f);
        }
        crate({-141,61,0},47);
        crate({-186,85,0},38);
        crate({-154,62,47},34);
        crate({-114,16,0},30);
        crate({164,71,0},53);
        crate({183,75,53},36);
        crate({133,47,0},29);
        for (float x:{-129.f,155.f})
        {
            V p{x,5,0};
            V c{.077f,.091f,.088f};
            tube(p,p+Z*38,13,13,c,Steel,16);
            for (float h:{.41f,11.f,27.f,37.f})
                tube(p+Z*h,p+Z*(h+1),13.45f,13.45f,Dark,Steel,16);
            tube(p+Z*15,p+Z*23,13.1f,13.1f,Yellow*.48f,Paint,16);
        }
        // Low steel wheel stops. Highlights along the folded edges make them legible at HUD scale.
        for (float x:{-84.f,92.f})
        {
            V c{x,88,3};
            block(c,{30,6,3},Dark);
            for (int j=0;j<6;++j)
                panel(c-Y*6.13f+X*(j*10.f-25),X*2.42f,Z*2.63f+X*2.32f,Yellow*.71f,Paint);
            panel(c+Z*3.03f,X*29,Y*3,Iron);
        }
    }

    V stance(float age) const
    {
        if (age<0) return {8,0,0};
        float x=kick*1.2f, y=kick*2.73f;
        if (id==15 || id==20)
        {
            float follow=ease(age*1.55f)*(1-ramp(1.12f,1.97f,age));
            x+=follow*(id==15?49:22);
            y+=follow*14;
        }
        if (id==5)
        {
            float drift=ramp(0,1.29f,age)*ramp(1.68f,1.34f,age);
            x-=drift*14; y+=drift*6;
        }
        return {8+x,y,0};
    }
    void gong(V bull,float k)
    {
        // Height follows the bore line. Only the stand length changes.
        const V p{bull.x,bull.y+4,0};
        const V q=bull+Y*4-Z*2;
        V muted{.057f,.070f,.074f};
        V base=p+Z*2;
        block(base,{16,8,2},Iron*.63f);
        for (float s:{-1.f,1.f})
        {
            tube(p+X*(s*11.f),q+X*(s*3.f),1.19f,1.34f,muted);
            block(p+X*(s*11)+Z*4,{1.82f,2,3},Edge);
        }
        tube(q-Z*12,q+Z*10,11,13,muted,Steel,10,.29f);
        tube(q+Z*10,q+Z*14,13,5,muted,Steel,10,.29f);
        tube(q+Z*14,q+Z*26,4.8f,4.6f,muted,Steel,8,.41f);
        tube(q+Z*26,q+Z*28,4.6f,3,muted,Steel,8,.41f);
        band(bull,X*6,Z*6,.88f,Edge*1.38f);
        band(bull,X*3,Z*3,.71f,Yellow*.83f+primary*k);
        flat(bull,X*.75f,Z*.75f,Yellow+White*k);
        block(p+Z*5-Y*2,{7,.7f,1},Yellow*.6f);
    }
    void dummy(V p)
    {
        // Padded articulated range mannequin. Helmet rim, double filters,
        // chest plates, webbing, joint gaps and weighted soles are separate solids.
        const V cloth{.025f,.035f,.033f}, body{.063f,.086f,.079f};
        const V leather{.024f,.019f,.014f}, armor{.14f,.169f,.164f};
        const V black{.005f,.008f,.011f};
        V accent=id==13?V{.14f,.68f,.51f}:V{.71f,.204f,.026f};
        if (id==14) accent=accent+primary*ramp(.26f,.42f,time)*1.05f;
        V pelvis=p+Z*33;
        V tilt{kick*.82f,1.86f*kick,-kick*.61f};
        V chest=p+Z*46+tilt;
        V neck=chest+Z*12+tilt*.36f;
        V head=neck+Z*5.6f+tilt*.39f;
        for (float s:{-1.f,1.f})
        {
            V foot=p+V{10*s,-4*s,1.8f},ankle=foot+Z*4;
            V knee=foot+V{-2.6f*s,-1.78f-1.1f*s,16};
            V hip=pelvis+X*(s*4.15f);
            V boot=foot-Y*1.43f+X*(s*.64f);
            V leg=norm(knee-ankle);
            block(boot,{3.57f,5.32f,1.32f},black,Rubber);
            block(boot-Y*.7f+Z*1.7f,{3.3f,4.43f,1.3f},leather,Rubber);
            tube(foot,ankle+Z*4.73f,3.32f,3.88f,leather,Rubber);
            tube(ankle+leg*3.83f,knee,4.02f,3.74f,cloth,Cloth);
            tube(ankle+leg*5,ankle+leg*6.81f,4.12f,4.21f,body,Rubber);
            tube(knee,hip,4.21f,5.03f,body,Cloth);
            tube(knee+Z*6,knee+Z*8,4.82f,4.88f,leather,Rubber);
            block(knee+V{4.62f*s,0,7.11f},{1.53f,2.94f,3.04f},cloth,Cloth);
            block(knee+V{4.84f*s,0,9.21f},{1.74f,3.1f,.77f},body,Cloth);
            V pad=knee-Y*3.16f;
            tube(pad-Z*3.42f,pad,2.61f,3.87f,armor*.74f,Steel,7,.51f);
            tube(pad,pad+Z*3.82f,3.87f,3.21f,armor*.8f,Steel,7,.51f);
            block(pad-Y*1.91f,{1.91f,.32f,2.06f},Iron,Rubber);
            // The arms pivot back at the shoulder, with different elbow and wrist angles.
            V shoulder=chest+V{12.4f*s,-.67f,6.64f};
            V elbow=shoulder+V{4.76f*s,1.74f,-12.71f}+tilt*.41f;
            V wrist=elbow+V{-.96f*s,-6.84f-s*2.87f,-10.08f+s*1.76f};
            tube(elbow,shoulder,3.71f,4.81f,body,Cloth);
            tube(mix(elbow,shoulder,.67f),shoulder+Z*2.57f,5.17f,4.18f,armor*.72f);
            tube(shoulder+Z*2.56f,shoulder+Z*4.11f,4.18f,2.64f,armor);
            tube(mix(elbow,shoulder,.51f),mix(elbow,shoulder,.66f),4.59f,4.87f,accent,Paint);
            tube(wrist,elbow,2.94f,3.88f,cloth,Cloth);
            tube(mix(wrist,elbow,.13f),mix(wrist,elbow,.62f),3.22f,3.71f,Iron);
            tube(wrist-Z*.83f,wrist+Z*1.27f,3.16f,3.25f,black);
            tube(wrist-Z*5.34f,wrist,2.29f,2.96f,leather,Rubber);
            for (int n=0;n<3;++n)
                block(wrist-Z*(2.f+n*1.2f)-Y*1.83f,{2.03f,.92f,.44f},cloth,Rubber);
        }
        tube(pelvis-Z*4,pelvis+Z*3,8,9.45f,cloth,Cloth,10,.67f);
        tube(pelvis,chest+Z*6.6f,8,12.12f,cloth,Cloth,10,.69f);
        tube(chest+Z*6.6f,neck,12.12f,5.19f,body,Cloth,10,.69f);
        tube(pelvis-Z*.92f,pelvis+Z*2,9.67f,9.72f,leather,Rubber,10,.67f);
        block(pelvis-Y*6.77f,{2.2f,.98f,1.43f},Edge);
        block(pelvis-Y*7.8f,{1.52f,.15f,.86f},Dark);
        for (float s:{-1.f,1.f})
        {
            block(pelvis+V{s*6.32f,-5.31f,.27f},{2.46f,1.87f,2.73f},body,Cloth);
            block(pelvis+V{s*6.32f,-7.24f,1.45f},{2.52f,.22f,.83f},cloth,Cloth);
            V strap=chest+X*(s*7.29f)-Y*5.67f;
            box(strap+Z*2.5f,X*1.21f,Y*1.23f,Z*7.15f+Y*1.27f,leather,Cloth);
            block(strap+Z*6-Y*.26f,{1.57f,.57f,.73f},Edge);
            block(strap+Z*6-Y*.86f,{1.09f,.06f,.32f},black);
        }
        V plate=chest-Y*7.03f;
        block(plate,{7.4f,1.42f,7.54f},Iron);
        V f=plate-Y*1.44f;
        panel(f,X*6.87f,Z*7.07f,shade(-Y,f,armor),Paint);
        for (float s:{-1.f,1.f})
        {
            for (float y:{-1.f,1.f})
                flat(f+X*(5.97f*s)+Z*(y*6.14f)-Y*.05f,X*.23f,Z*.22f,Dark);
            flat(f+X*(5.88f*s)-Y*.07f,X*.27f,Z*2.7f,accent);
        }
        f=f-Y*.12f;
        V target=shade(-Y,f,accent);
        band(f,X*4.77f,Z*4.77f,.79f,target);
        band(f,X*2.86f,Z*2.86f,.83f,White*.48f);
        band(f,X*1.62f,Z*1.62f,0,target*1.6f);
        block(chest+V{0,-6.7f,-9.04f},{6.82f,1,1.23f},Dark);
        for (int k=0;k<4;++k) block(chest+V{(k-1.5f)*3.3f,-7.81f,-8.77f},{1.41f,.78f,1.29f},body,Cloth);
        tube(neck-Z*2,head,4.13f,3.42f,black);
        tube(neck+Z*.75f,head+Z*2,4.17f,5.34f,body,Rubber,9,.94f);
        tube(head+Z*1.94f,head+Z*5.39f,6.53f,5.86f,armor,Steel,12,.94f);
        tube(head+Z*5.39f,head+Z*7.42f,5.86f,3.67f,armor,Steel,12,.94f);
        tube(head+Z*7.42f,head+Z*7.91f,3.67f,1.61f,armor,Steel,12,.94f);
        tube(head+Z*1.78f,head+Z*2.64f,6.76f,6.68f,Dark,Steel,12);
        block(head+V{0,-6.12f,3.42f},{1.46f,.57f,1.43f},Iron);
        block(head+V{0,-6.73f,3.42f},{.95f,.12f,.83f},Dark);
        V mask=head-Y*4.42f;
        block(mask,{4.63f,1.25f,1.58f},black,Rubber);
        for (float s:{-1.f,1.f})
        {
            V lens=mask+V{s*2.12f,-1.32f,0};
            panel(lens,X*1.83f,Z*1.03f,accent*.84f);
            flat(lens-Y*.07f+Z*.65f,X*1.81f,Z*.18f,Tungsten*.93f);
            V filter=mask+V{3.11f*s,.17f,-3.66f};
            tube(filter,filter-Y*1.76f,1.81f,1.64f,Iron);
            tube(filter-Y*1.77f,filter-Y*1.98f,1.24f,1.17f,black);
            block(head+X*(s*5.43f)-Z*.54f,{1.18f,1.97f,2.25f},Dark);
        }
        tube(mask-Z*3.86f,mask-Z*1.21f,1.49f,2.24f,Iron,Steel,7);
        for (int k=0;k<3;++k) flat(mask-Y*1.73f-Z*(2.f+.69f*k),X*1.36f,Z*.17f,black);
    }

    void model(int index,V p,const Axes& axes,float scale)
    {
        const auto& mesh=lib.models[index].triangles;
        Vertex* out=reserve(int(mesh.size()));
        if (!out) return;
        const V l=norm(V{-.43f,-.74f,.68f});
        const V halfV=norm(l+norm(eye-p));
        const V bounce=light*(.91f/(1+.0014f*dot(p-impact,p-impact)));
        const V alloy=index==3 || index==2?Tungsten:index==4?V{.58f,.50f,.43f}:White;
        for (const auto& corner:mesh)
        {
            V n=axes.map(corner.normal);
            float k=sat(dot(n,l)),hot=sat(dot(n,halfV));
            float rim=sq(1-std::abs(dot(n,forward)));
            V radiance=White*(.72f+2.43f*k)+alloy*(sq(sq(sq(hot)))*1.39f+rim*.31f)+bounce;
            if (index==4) radiance=radiance*V{.66f,.67f,.65f};
            *out++=project(p+axes.map(corner.position)*scale,radiance,1,corner.u,corner.v);
        }
    }
    void eject(bool shadow)
    {
        // Analytic trajectories keep seeking, pause and slow frames deterministic.
        int type=id==2?0:id==16||id==18?1:id==6?2:id==12?3:id==4||id==15?4:-1;
        if (type<0 || t<0) return;
        const int count=type==2?2:type==3?7:type==1?5:6;
        Random gen{791u+unsigned(id)*71};
        for (int k=0;k<count;++k)
        {
            float age=t-k*.012f,angle=(k+gen.range(.09f,.91f))*Tau/count;
            float lateral=gen.range(63,136),rate=gen.range(6,18);
            float lift=gen.range(75,151);
            V origin=impact-Y*5;
            V v{std::cos(angle)*lateral,std::sin(angle)*lateral*.57f-28,0};
            if (type==3 || type==4 || type==0)
            {
                v.x=(k%2?-1.f:1.f)*lateral*(.64f+gen.next()*.61f);
                v.y=v.y*.63f;
                origin=origin+V{v.x*.044f,v.y*.038f,gen.range(-3.f,4.f)};
            }
            if (type==2) { origin=impact-Z*2; v={-89.f+17*k,-34,0}; lift=68.f+36*k; }
            if (type==1) { v={69.f+12*k,gen.range(-21,51),0}; lift=gen.range(-42,80); }
            if (type==0) origin.z=13;
            if (type==4) origin.z=id==4?31.f:16.f;
            const float scale=gen.range(.71f,1.18f)*(type==3?.97f:1.f);
            if (age<0 || age>1.76f) continue;
            constexpr float gravity=620.f;
            float h=scale*(type==2?1.8f:type==3?1.09f:type==0?2.2f:3.13f);
            float bound=std::sqrt(sq(lift)+2*gravity*(origin.z-h));
            const float landing=(lift+bound)/gravity;
            float life=age,us=age,spin=age;
            V p=origin;
            if (age>landing)
            {
                us=age-landing;
                float rebound=bound*.32f;
                float dt=std::min(us,2*rebound/gravity);
                float drag=std::max(0.f,us-dt);
                float skid=(1-std::exp(-8*drag))*.125f;
                p.z=h+std::max(0.f,rebound*dt-.5f*gravity*dt*dt);
                life=landing+.57f*dt+.34f*skid;
                spin=landing+.68f*dt+.42f*skid;
            }
            else p.z+=lift*age-gravity*.5f*age*age;
            p=p+v*life;
            float size=scale*ramp(1.75f,1.32f,age);
            if (type==4) size*=.81f;
            if (size<.001f) continue;
            if (shadow)
            {
                V q=p+V{.22f,.16f,-1}*p.z+Z*.17f;
                image(tile(29),q,X*(size*8),Y*(size*5),{},.57f/(1+p.z*.027f));
                if (type==0 || type==3) glow(p-forward*2.4f,size*8,size*8,primary*(.27f*pulse(age,.88f)));
                continue;
            }
            const float airborne=1-ramp(landing,landing+.24f,age);
            float rotation=angle+spin*rate;
            float roll=rotation*airborne,pitch=(angle+spin*(.67f*rate))*airborne;
            if (type==0) pitch+=1.52f*(1-airborne);
            if (type==3) pitch+=.73f*airborne;
            model(type,p,orient(roll,pitch,rotation*.63f),size);
        }
    }
    void atmosphere(V base,V left,V back)
    {
        auto shadow=[&](V p,float w,float h,float a) {
            p.z=.14f;
            image(tile(29),p,X*w,Y*h,{},a);
        };
        for (float x:{-141.f,-186.f,-114.f,164.f,133.f,-129.f,155.f})
            shadow({x,x==-129.f||x==155.f?8.f:44.f,0},61,56,.59f);
        for (V p:std::array<V,3>{{{-120,103,101},{18,103,101},{171,103,101}}})
        {
            V colour=p.x>100?Tungsten:V{.63f,.87f,1};
            glow(p,62,29,colour*.16f);
            glow(p-Z*16,52,43,colour*.041f);
            glow(p-Z*.12f,46,1.1f,colour*.41f);
            image(tile(29),{p.x,77,.32f},X*21,Y*69,colour*.098f);
        }
        shadow(base+V{5,4,0},36,22,.66f);
        for (float s:{-1.f,1.f}) shadow(base+V{10*s,-4*s,0},10,17,.93f);
        // Broken projected silhouette in the spill from the overhead lamps.
        auto smudge=[&](V a,V b,float width,float opacity){
            a.z=b.z=.19f;
            V delta=(b-a)*.5f;
            V across=norm(cross(delta,Z));
            flat((a+b)*.5f,delta,across*width,{},opacity);
        };
        for (float s:{-1.f,1.f})
            smudge(base+V{9*s,-4*s,0},base+V{5*s+15,12,0},4,.43f);
        smudge(base+V{15,12,0},base+V{29,19,0},9,.46f);
        smudge(base+V{29,19,0},base+V{33,23,0},5,.39f);
        Random rand{18972};
        for (int k=0;k<100;++k)
        {
            float f=rand.next(),x=rand.range(-174,172),y=rand.range(22,97),z=rand.range(6,111);
            float size=rand.range(.11f,.64f);
            float theta=Tau*(f+time/2.4f);
            V p{x+3.8f*std::sin(theta),y,z+5*std::cos(theta)};
            V tint=V{.71f,.74f,.65f}*(.21f+.17f*std::cos(theta));
            image(tile(32),p,right*(size*1.74f),up*(size*1.54f),tint);
        }
        // Back layer of the smoke rises independently behind the target.
        for (int j=0;j<5;++j)
        {
            float heat=std::sin(j+Tau*time/2.4f);
            V p{-106.f+j*51.f+8*heat,75,16+4*heat};
            image(tile(Smoke,4),p,right*(63+2*heat),up*(28+heat),V{.035f,.043f,.046f}*.33f);
        }
        shadow(left+Y*4,31,17,.51f);
        shadow(back+Y*4,31,17,.51f);
        if (energy>0)
        {
            image(tile(29),{impact.x,impact.y,.3f},X*64,Y*57,light*.37f);
            image(tile(29),{impact.x,-35,.39f},X*12,Y*35,light*.126f);
        }
    }
    void burst(V origin,float age,V colour,int count,float force=1,float lift=0,float spread=Pi,float dir=0)
    {
        if (age<0 || age>1.41f) return;
        Random r{unsigned(id)*1849+49};
        for (int i=0;i<count;++i)
        {
            float s=age-r.range(0,.087f);
            float duration=r.range(.28f,1.24f);
            float a=r.range(-spread,spread)+dir;
            float d=r.range(43,228)*force;
            float dy=r.range(-69,27);
            float w=r.range(.11f,.56f);
            if (s<0 || s>duration) continue;
            float t0=(1-std::exp(-3.12f*s))*.32051f;
            V v{std::cos(a)*d,dy,std::sin(a)*d+lift};
            V p=origin+v*t0-Z*(118.f*s*s);
            V q=p-v*((i%4==0?.049f:.015f)*std::max(.067f,1-3.12f*t0))+Z*(4.1f*s);
            if (p.z<.45f || q.z<.45f) continue;
            float power=sq(1-s/duration)*2.9f;
            V c=mix(colour,White,(i%6)*.034f)*power;
            beam(p,q,1.67f*w,c*1.42f);
            image(tile(32),p,right*w*3.37f,up*w*2.74f,c);
        }
    }
    void fog(V p,float age,V c,float radius,float duration,float density,bool rise=true)
    {
        if (age<0 || age>duration) return;
        Random r{73u+unsigned(id)*147};
        for (int i=0;i<8;++i)
        {
            float s=age/duration-r.range(0,.21f);
            float ang=r.range(-Pi,Pi);
            float drift=r.range(.22f,.74f);
            float scale=r.range(.31f,.62f);
            float spin=r.range(-1.8f,1.8f);
            if (s<0 || s>=1) continue;
            float l=radius*(.26f+.91f*ease(s));
            float f=radius*(.29f+.9f*ease(s))*drift;
            V q=p+V{std::cos(ang)*f,std::sin(ang)*f,rise?l*s*.58f:4.3f};
            V u=right*std::cos(s*spin)+up*std::sin(s*spin);
            V v=cross(u,forward);
            image(tile(Smoke,3),q,u*(l*scale*1.34f),v*(l*scale*(rise?1.f:.39f)),c*(density*(1-s)*ramp(0,.16f,s)),.27f*(1-s)*ramp(0,.21f,s));
        }
    }
    void smoke(V c,float age,float width)
    {
        constexpr float rate=18.f;
        if (age<0) return;
        const int frame=int(age*rate);
        if (frame>=SpriteFrames[Smoke-1]) return;
        V p=flashLayer(c)+Z*(30*age-3.f);
        // HL10210 shades the white SPR_INDEXALPHA with grey 20..35.
        float r=width*.4795f;
        image(tile(Smoke,frame),p,right*r,up*r,{.013f,.012f,.011f},1.f);
    }
    void ripple(V p,float age,V c,float radius,float duration)
    {
        if (age<0 || age>duration) return;
        const float x=age/duration, s=1-x;
        float v=radius*(.075f+.925f*ease(x));
        // A single pressure front. The fine vapour tears at its outer edge.
        // Avoid stacks of concentric, uniformly bright lines across the floor.
        const V front=c*(.68f*s);
        constexpr int segments=52;
        constexpr float step=Tau/segments;
        const float cs=std::cos(step), sn=std::sin(step);
        V dir=X;
        Random seed{1713u+unsigned(id)*47};
        float amplitude=.76f, lip=1.4f;
        for (int k=0;k<segments;++k)
        {
            V next=k+1==segments?X:V{dir.x*cs-dir.y*sn,dir.x*sn+dir.y*cs,0};
            const float f=k+1==segments?.76f:seed.range(.26f,1.f);
            const float w=k+1==segments?1.4f:seed.range(.55f,2.26f);
            auto edge=[&](V d,float radius,float lum){
                return project(p+d*radius,front*lum,0,lib.white.u0,lib.white.v0);
            };
            const auto a=edge(dir,v,amplitude), b=edge(next,v,f);
            quad(a,b,edge(next,v-w,.0f),edge(dir,v-lip,.0f));
            dir=next;
            amplitude=f;
            lip=w;
        }
    }
    void tracer(V a,V b,float age,float span,float width,V tint)
    {
        if (age<0 || age>span) return;
        float p=ease(age/std::min(.13f,span*.39f)+.12f),f=ramp(span,span*.44f,age);
        V to=mix(a,b,p);
        beam(a,to,width*4.8f,tint*(.347f*f));
        beam(a,to,width*1.26f,(tint+White*.14f)*(2.43f*f));
        line(a,to,.14f*width,White*(1.12f*f),0);
        glow(to,width*3.18f,width*2.84f,tint*(1.51f*f));
    }

    void vortex(V c)
    {
        float z=time-CollapseTime;
        if (z<.1f)
        {
            float power=ramp(0,.17f,t)*ramp(.07f,-.055f,z);
            const float b=power*10.31f;
            if (power>.001f)
            {
                band(c,right*b,up*b,0,{},.96f,42);
                sheet(5,c-forward*.25f,std::fmod(t,.5f),20,118*power,.5f,1.89f);
                for (int k=0;k<19;++k)
                {
                    float x=std::fmod(t*(.75f+.07f*(k%5))+.171f*k,1.f);
                    float u=k*23.64f+x*4.1f;
                    float r=(13+sq(1-x)*55)*power;
                    auto loc=[&](float s,float d){
                        return c+V{d*std::cos(s),d*.47f*std::sin(s)-2,d*.39f*std::sin(s)-d*.23f*std::cos(s)};
                    };
                    beam(loc(u,r),loc(u-.18f,r+3),.83f,mix(primary,secondary,x)*(power*.91f));
                }
            }
        }
        sheet(26,c,z,24,122,.5f,2.13f);
        ripple(c-Z*10,z,secondary,85,.41f);
        burst(c,z+.011f,secondary,22,1.12f,6,.9f,.11f);
    }
    void fire(V c,V base)
    {
        float post=time-IgniteTime;
        if (post<.47f)
        {
            float power=ramp(.48f,0,post);
            sheet(9,c-Z*19,std::fmod(t,12/17.f),17,68,.75f,power*1.24f);
            sheet(9,c+V{-15,2,-14},std::fmod(t+.28f,.5f),24,36,.75f,power*.76f);
            sheet(9,c+V{14,4,-16},std::fmod(t+.11f,.5f),24,32,.75f,power*.59f);
            glow(base+Z*21,49,33,Warm*(power*.37f));
        }
        sheet(27,c,post,25,113,.5f,2.15f);
        burst(c,post,Warm,36,1.19f,46,1.3f,1.56f);
        fog(c-Y*5,post,{.17f,.108f,.055f},67,1.27f,.55f);
        glow(base+Z*22,52,37,Warm*(pulse(post,.79f)*.44f));
    }
    void fuses(V c)
    {
        for (std::size_t i=0;i+1<std::size(FuseTimes);++i)
        {
            const float age=time-FuseTimes[i];
            if (age<0 || age>=.1f) continue;
            if (!(i%2)) sheet(24,c,age,FuseRate,65,.5f,2.14f);
            else
            {
                const V lamp=flashLayer(c);
                const V dye=V{1,.75f,.021f}*ramp(.10f,.015f,age);
                image(tile(32),lamp,right*23,up*14,dye*2.42f);
                glow(lamp,22,16,dye*1.14f);
            }
        }
        const float age=time-FuseTimes[std::size(FuseTimes)-1];
        sheet(25,c,age,26,122,.5f,2.14f);
        burst(c,age,Warm,43,1.53f,14);
        fog(c,age,{.21f,.14f,.083f},79,.91f,.43f);
        ripple(c,age,Warm,89,.34f);
    }
    void effects(V p,V a,V b)
    {
        V c=impact, ground=p-Y*14+Z*1.35f;
        if (id==6 || id==19) c.z+=16;
        V hue=mix(primary,secondary,.36f);
        if (id==22 && t<.04f)
        {
            float f=ramp(-.30f,.0f,t)*ramp(.04f,0,t);
            glow(muzzle,27,19,hue*f);
            image(tile(32),muzzle,right*(27*f),up*(18*f),White*f*4);
        }
        if ((id==20 || id==21 || id==22) && t>=0 && t<.66f)
        {
            const float fade=ramp(.66f,.09f,t);
            image(tile(Smoke,int(t*18)),muzzle+Z*(17*t),right*(9+17*t),up*(7+14*t),
                  V{.063f,.072f,.081f}*fade,.51f*fade);
        }
        // Short lead-in to the authored cue. Delay the damage flash until its sample.
        if (t<0)
        {
            if (t>=-.105f && id!=20 && id!=21 && id!=22)
            {
                float f=(t+.105f)/.105f;
                V head=mix(muzzle,c,f);
                V tail=mix(muzzle,c,std::max(0.f,f-.37f));
                beam(tail,head,1.95f,(id==22?hue:Tungsten)*2.2f);
                image(tile(32),head,right*3,up*2.4f,White*2.8f);
            }
            return;
        }
        switch (id)
        {
        case 1:
        {
            sheet(1,c,t,27,61,.5f,2.05f);
            const V start=flashLayer(c);
            for (int n=0;n<2;++n)
            {
                float age=t-n*.072f;
                if (age<0 || age>.241f) continue;
                V q=flashLayer(n?b:a);
                const int tick=int(age*28);
                float power=(tick==2?.39f:1.f)*ramp(.241f,.10f,age);
                V colour=V{.077f,.42f,1.f}*power;
                arc(start,q,n?6.1f:7.7f,colour,91+n*721+tick*1039);
                glow(q,14,12,colour*.65f);
                burst(q,age,Sky,11,.42f,12,1.37f,n?.51f:2.55f);
            }
            float age=time-ThunderTime;
            sheet(28,c,age,26,109,.80f,2.76f);
            burst(start,age,Sky,32,1.12f,42);
            if (age>=0 && age<.193f)
                arc(start+Z*125,start,4.71f,Sky*pulse(age,.21f),19+int(age*37),19);
            break;
        }
        case 2:
            sheet(2,ground+Z*5,t,26,115,.71f,1.97f);
            image(tile(29),ground,X*47,Y*28,primary*(.87f*pulse(t,1.1f)));
            fog(ground+Z*8,t,{.33f,.71f,1.f},70,1.56f,.28f,false);
            burst(ground+Z*11,t+.013f,Sky,22,.82f,36,1.4f,1.5f);
            ripple(ground,t,secondary,81,.61f);
            break;
        case 3:
        {
            // The liquid skin ruptures on impact. Secondary droplets keep
            // falling after the short IDSP cycle has finished.
            V acid{.29f,1.f,.018f};
            V plate=flashLayer(c);
            sheet(3,c,t,21,74,.5f,1.47f);
            fog(c-Y*6,t,{.13f,.51f,.017f},43,1.14f,.255f);
            // Keep the second impact in sync with the private audition.
            const float ageBurst=time-RuptureTime;
            if (ageBurst>=0)
            {
                sheet(3,c,ageBurst,21,133,.5f,1.82f);
                ripple(ground,ageBurst,acid,95,.41f);
                burst(plate,ageBurst,acid,24,1.04f,24);
                fog(c-Y*6,ageBurst,{.24f,.72f,.04f},65,.82f,.27f);
            }
            Random rnd{978};
            for (int i=0;i<33;++i)
            {
                float age=t-rnd.range(.035f,.136f);
                float drag=rnd.range(3.1f,7.f);
                float w=rnd.range(.19f,.85f);
                V v{rnd.range(-116.f,177.f),rnd.range(-42.f,18.f),rnd.range(-33.f,139.f)};
                if (age<0 || age>.98f) continue;
                float k=(1-std::exp(-age*drag))/drag;
                V q=plate+v*k-Z*(age*age*128.f);
                V trailing=q-v*((1-k*drag)*.029f)+Z*(age*4.58f);
                if (q.z<1) continue;
                float power=ramp(.0f,.074f,age)*ramp(.87f,.22f,age);
                beam(q,trailing,w*.94f,acid*(power*.78f));
                glow(q,w*1.92f,w*2.2f,acid*(power*.94f));
                glow(q-right*(.34f*w)+up*(.47f*w),w*.68f,w*.74f,White*power);
            }
            break;
        }
        case 4:
            // The dark veil passes behind the hot fragments. No decorative
            // shock ring is added to the high explosive impact.
            smoke(c,t,96);
            sheet(4,c,t,27,99,.5f,2.12f);
            burst(flashLayer(c),t,Tungsten,32,1.31f,43,1.38f,1.28f);
            break;
        case 5: vortex({-9,-21,42}); break;
        case 6:
            sheet(6,c,t,25,73,.5f,1.83f);
            fog(c,t,primary,53,.81f,.19f);
            tracer(muzzle,c,t,.38f,1.12f,secondary);
            burst(c,t,primary,15,.78f,3,.73f,2.7f);
            break;
        case 7:
            sheet(7,c,t,24,72,.5f,2.16f);
            for (int n=0;n<11;++n)
            {
                const float f=(t-.046f*n)/(.64f+.062f*(n%5));
                if (f<0 || f>1) continue;
                auto point=[&](float u){
                    const float arc=u*(1-u);
                    return mix(c,muzzle,u)+Z*(arc*(n%2?47.f+4*n:-51.f-7*n))+
                        Y*(arc*std::sin(n*2.62f)*59.f);
                };
                const V q=point(f);
                const float power=ramp(.0f,.14f,f)*ramp(1.f,.83f,f);
                beam(q,point(std::max(0.f,f-.12f)),1.65f,primary*(1.65f*power));
                glow(q,2.28f,2.1f,V{1,.085f,.054f}*(power*1.46f));
            }
            break;
        case 8:
            tracer(muzzle,c,t,.21f,1.25f,primary);
            sheet(8,c,t,24,81,.5f,1.65f);
            for (int n=0;n<2;++n)
            {
                const float f=(t-.119f-.056f*n)*3.4f;
                if (f<0 || f>1.58f) continue;
                auto path=[&](float u){return mix(c,n?a:b,u)+Z*(u*(1-u)*(n?59.f:-45.f));};
                const float power=ramp(1.58f,.79f,f);
                V tip=path(sat(f));
                for (int k=1;k<=6;++k)
                {
                    const V tail=path(sat(f-.039f*k));
                    beam(tip,tail,1.44f-.16f*k,secondary*(power*(1.87f-.22f*k)));
                    tip=tail;
                }
                glow(path(sat(f)),4,3,primary*power);
            }
            break;
        case 9: fire(c,ground); break;
        case 10:
        {
            float g=ramp(2.1f,1.81f,t);
            sheet(10,ground+Z*5,std::fmod(t,.50f),20,139,.65f,1.86f*g);
            image(tile(29),ground,X*58,Y*37,primary*(.69f*g));
            fog(ground,t,hue,86,2.31f,.16f,false);
            ripple(ground,t,primary,65,.60f);
            for (int k=0;k<18;++k)
            {
                float f=std::fmod(k*.23f+t*.84f,1.f);
                float x=std::sin(k*18.19f)*37;
                V q=ground+V{x+1.33f*std::sin(5*f+k),std::cos(k*8.1f)*21,f*(23+16*std::cos(float(k)))};
                float r=.58f+f*(k%4+.88f)*.33f;
                band(q,right*r,up*r,.78f,hue*(ramp(1,.56f,f)*g),0,12);
            }
            break;
        }
        case 11:
            sheet(11,c,t,26,121,.5f,1.85f);
            glow(flashLayer(c),100,78,hue*(pulse(t,.76f)*.61f));
            burst(c,t,secondary,14,.87f,23,1.39f,1.31f);
            break;
        case 12:
            sheet(12,c,t,26,91,.5f,2.09f);
            burst(c,t,Tungsten,18,.89f,32,1.2f,1.54f);
            break;
        case 13:
            sheet(13,c,t,26,67,.5f,1.63f);
            sheet(13,ground+Z*14,t-.22f,20,103,.5f,1.96f);
            ripple(ground,t,primary,72,.88f);
            fog(ground,t,hue,59,1.72f,.17f,false);
            for (int i=0;i<24;++i)
            {
                float f=(t-.043f*i)*1.27f;
                if (f<0 || f>1) continue;
                float a=i*7.4f;
                V q=ground+V{24*std::cos(a),24*std::sin(a),f*65};
                image(tile(32),q,right*2.33f,up*4,hue*(3.f*std::sin(f*Pi)));
            }
            break;
        case 14:
        {
            sheet(14,c,t,24,87,.5f,2.33f);
            float v=ramp(.07f,.31f,t)*ramp(1.96f,1.65f,t);
            if (v>0)
            {
                V hit=p-Y*12+Z*75;
                sheet(14,hit,.139f,24,42,.5f,v*ramp(.25f,.42f,t)*1.61f);
                glow(flashLayer(c),33,49,primary*(.22f*v));
            }
            break;
        }
        case 15:
            sheet(15,c,t,26,114,.5f,2.17f);
            ripple(c,t,secondary,94,.57f);
            fog(c,t,hue,81,1.02f,.12f);
            break;
        case 16:
            sheet(16,c,t,28,65,.5f,2.08f);
            tracer(muzzle,c,t,.12f,.57f,hue);
            tracer(c,b,t,.23f,.77f,hue);
            tracer(b,a,t-.077f,.24f,.70f,hue);
            sheet(16,b,t-.063f,28,43,.5f,1.52f,1.39f);
            burst(flashLayer(b),t-.063f,Tungsten,18,.68f,13,.53f,2.41f);
            burst(flashLayer(a),t-.154f,Tungsten,11,.57f,5,.63f,.83f);
            break;
        case 17:
        {
            V end=c+(c-muzzle)*1.46f;
            sheet(17,c,t,28,71,.5f,2.15f);
            tracer(muzzle,end,t,.23f,1.22f,hue);
            tracer(muzzle,end,t+.06f,1.31f,.62f,primary*.44f);
            burst(flashLayer(b),t-.056f,Tungsten,14,.75f,9,.79f,.6f);
            burst(end,t-.071f,Tungsten,11,.79f,7,.45f,.09f);
            break;
        }
        case 18:
        {
            sheet(18,c,t,27,85,.5f,1.98f);
            // Spread in depth too. Each short-lived piece crosses its own
            // plane of impact and leaves a different length of hot metal.
            constexpr V pieces[]{{85,32,-36},{72,53,-18},{98,25,5},{59,48,23},{84,54,46}};
            constexpr float starts[]{.018f,.047f,.0f,.025f,.012f};
            for (int i=0;i<5;++i)
            {
                V q=c+pieces[i];
                const float age=t-starts[i];
                const float flight=.044f+.0007f*pieces[i].x;
                if (age>=0 && age<flight+.06f)
                {
                    const V to=mix(c,q,sat(age/flight));
                    const V tail=mix(c,q,sat((age-.060f)/flight));
                    const float f=ramp(flight+.060f,flight,age);
                    beam(tail,to,2.28f,Warm*(.47f*f));
                    beam(tail,to,.59f,mix(hue,White,.46f)*(2.04f*f));
                    glow(to,1.61f,1.37f,Tungsten*(1.21f*f));
                }
                burst(q,age-flight,Tungsten,4+i,.43f,14,.45f,.61f-.33f*i);
            }
            break;
        }
        case 19:
            sheet(19,c,t,27,98,.5f,2.07f);
            fog(c,t,primary,48,.81f,.15f);
            burst(c,t-.045f,secondary,19,.98f,4,.29f,.61f);
            burst(c,t-.017f,primary,11,.73f,11,.37f,2.63f);
            break;
        case 20:
            sheet(20,muzzle,t,28,55,.5f,2.23f);
            tracer(muzzle,c,t+.035f,.21f,1.69f,Warm);
            sheet(20,c,t-.048f,24,89,.5f,1.89f);
            burst(c,t-.041f,Warm,39,1.31f,12,.78f,.19f);
            fog(c,t-.068f,{.43f,.181f,.031f},62,1.02f,.19f);
            break;
        case 21:
            sheet(21,muzzle,t,28,61,.5f,2.25f);
            for (int k=0;k<3;++k)
            {
                const float u=t-.119f*k;
                tracer(muzzle,c,u,.118f,.65f,k%2?secondary:primary);
                if (u>=0 && u<.146f)
                {
                    arc(muzzle,muzzle+V{16,8,13.f-13*k},2.83f,hue*pulse(u,.16f),223+int(t*34)+k,9);
                    glow(muzzle,19,13,(k%2?primary:secondary)*pulse(u,.13f));
                }
                burst(c,u-.025f,k%2?primary:secondary,9,.61f,0,.88f,.72f-.49f*k);
            }
            break;
        case 22:
        {
            const V end=c+(c-muzzle)*1.39f;
            const float rise=ramp(.43f,.067f,t);
            // Short white bore and an ion sheath, then a thin residual line.
            if (rise>0)
            {
                beam(muzzle,end,11.9f,primary*(rise*.33f));
                beam(muzzle,end,4.42f,hue*(rise*1.82f));
                beam(muzzle,end,1.34f,White*(rise*3.17f));
                glow(muzzle,17.f*rise,13.f*rise,hue*rise);
            }
            beam(muzzle,end,1.55f,secondary*(ramp(1.36f,.02f,t)*.46f));
            sheet(22,c,t,26,105,.5f,1.82f,.223f);
            burst(c,t,secondary,29,1.07f,16,1.08f,.76f);
            burst(flashLayer(b),t-.023f,hue,17,.64f,14,.64f,-.15f);
            fog(c,t,primary,43,.97f,.077f);
            break;
        }
        case 23:
            sheet(23,c,t,24,127,.5f,2.08f);
            ripple(c,t,Tungsten,109,.56f);
            burst(c,t-.046f,Tungsten,38,1.29f,26);
            burst(c,t+.038f,primary,21,1.11f,18,.94f,2.52f);
            break;
        case 24: fuses(c); break;
        case 25:
        {
            const auto end=c+(c-muzzle)*1.39f;
            const float age=t-.5f*std::floor(t*2);
            const float width=3.f+2.f*std::min(2,int(t*2));
            const float energy=1.f-age*2;
            beam(muzzle,end,width,primary*(energy*.88f));
            beam(muzzle,end,width*.25f,White*(energy*2.1f));
            glow(c,11,11,secondary*energy);
            break;
        }
        case 26:
        {
            const V end=c+(c-muzzle)*1.39f;
            const float age=t-.5f*std::floor(t*2);
            beam(muzzle,end,1.2f,primary*1.9f);
            glow(muzzle,8,8,primary*1.7f);
            glow(c,7,7,secondary*1.9f);
            if (t<1)
            {
                const float strength=ramp(.35f,.09f,age);
                const float radius=96*ease(age*12);
                for (const auto& axis:scenario::enchant::ray::Hex)
                {
                    const V tip=c+V{axis[0],axis[1],0}*radius;
                    beam(c,tip,2,primary*(1.7f*strength));
                    glow(tip,5,5,secondary*strength);
                }
            }
            else
            {
                constexpr V green{.081f,1,.22f};
                const int frame=int(age*32);
                if (frame<SpriteFrames[3])
                    image(tile(4,frame),flashLayer(c),right*38,up*38,green*2.6f);
                burst(c,age,green,18,.82f,8);
                glow(c,21,21,green*(2.3f*pulse(age,.32f)));
            }
            break;
        }
        }
    }

    void projector()
    {
        // Small fixed test barrel. Its bore and all tracers use the same muzzle.
        const V axis=norm(impact-muzzle);
        const V w=norm(cross(axis,Z)),h=cross(w,axis);
        const auto part=[&](float a,float b,float r,float end,V col){
            tube(muzzle-axis*a,muzzle-axis*b,r,end,col,Steel,12);
        };
        part(72,23,4.62f,4.19f,Dark);
        part(46,13,2.89f,2.89f,Iron);
        part(18,12,3.05f,3.21f,Edge);
        part(12,6,2.11f,2.14f,Iron);
        part(6,0,2.86f,2.77f,Iron);
        for (int k=0;k<4;++k) part(34-k*2.5f,33-k*2.5f,4.87f,4.87f,Edge);
        for (int k=0;k<3;++k) part(6-k*2.f,5-k*2.f,2.94f,2.94f,Dark);
        const V mount=muzzle-axis*27;
        box(mount-Z*6,axis*6.64f,w*3.74f,h*3.52f,Dark);
        box(mount-Z*12,axis*3.84f,w*2.7f,h*4.14f,Edge);
        tube({mount.x,mount.y,0},mount-Z*13,5.21f,4.2f,Iron);
        box(mount-Z*7,axis*5.99f,w*3.94f,h*.83f,Yellow,Paint);
    }
    bool draw()
    {
        V p=stance(t);
        const bool bounce=id==16;
        const V left=bounce ? V{-68,44,61} : V{-70,49,43};
        const bool straight=id==17 || id==22 || id==25 || id==26;
        const V back=straight ? impact+(impact-muzzle)*1.09f :
                     bounce ? V{87,36,22} : V{87,33,43};
        const float leftTime=id==1?.0f : id==8?.427f : bounce?.154f : -1.f;
        const float backTime=id==1?.072f : id==8?.369f : bounce?.063f :
                             id==17?.056f : (id==22 || id==25 || id==26)?.023f : id==18?.098f : -1.f;
        room();
        gong(left,leftTime>=0?pulse(t-leftTime,.29f):0.f);
        gong(back,backTime>=0?pulse(t-backTime,.29f):0.f);
        dummy(p);
        projector();
        eject(false);
        list.solid=list.count;
        atmosphere(p,left,back);
        eject(true);
        effects(p,left,back);
        return !clipped;
    }
};
} // namespace

bool Compose(DrawList& out,const Library& media,int id,float seconds,
             unsigned primary,unsigned secondary) noexcept
{
    out.count=out.solid=0;
    if (!scenario::enchant::ValidId(id) || !(seconds>=0 && seconds<2.4f) ||
        media.sprites.size()!=std::size(SpriteFrames) ||
        media.models.size()!=std::size(ModelPaths)) return false;
    for (std::size_t i=0;i<std::size(SpriteFrames);++i)
        if (media.sprites[i].frames.size()!=std::size_t(SpriteFrames[i])) return false;
    Scene scene(out,media,id,seconds,rgb(primary),rgb(secondary));
    if (scene.draw()) return true;
    out.count=out.solid=0;
    return false;
}
} // namespace csol::client::preview::stage
