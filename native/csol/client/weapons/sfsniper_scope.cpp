// SPDX-License-Identifier: GPL-3.0-or-later
#include "sfsniper_scope.hpp"
#include "../assets.hpp"
#include "../gl_state.hpp"
#include "../../weapons/sfsniper_scope.hpp"
#include <algorithm>
#include <array>

namespace csol::client {
namespace {
namespace scope=csol::sfsniper::scope;
GLuint scopeProgram{},scopeVao{},scopeVbo{},scopeArc{},scopeTarget{},scopeAtlas{};
HGLRC scopeContext{};GLint scopeViewport{},scopeMode{},scopeCell{};bool scopeCompatibility{};
int cachedWidth{},cachedHeight{};bool cachedExpanded{};
scope::Clock scopeClock;scope::TargetState targetState;
struct ScopeVertex{float x,y,u,v;};
std::array<ScopeVertex,78> scopeVertices{};
float RealTime(){return float(engine.GetAbsoluteTime?engine.GetAbsoluteTime():engine.GetClientTime?engine.GetClientTime():0);}
void Geometry(int width,int height,bool expanded)
{
    if(width==cachedWidth&&height==cachedHeight&&expanded==cachedExpanded)return;
    const auto g=scope::Geometry(width,height,expanded);unsigned count{};
    const auto quad=[&](int l,int t,int r,int b){
        const ScopeVertex a{float(l),float(t),0,0},c{float(r),float(b),1,1};
        scopeVertices[count++]=a;scopeVertices[count++]={float(r),float(t),1,0};scopeVertices[count++]=c;
        scopeVertices[count++]=a;scopeVertices[count++]=c;scopeVertices[count++]={float(l),float(b),0,1};};
    // Original02AB885A..88B4 mirrors a single quadrant by reversing rect ends.
    quad(g.left,g.top,g.cx,g.cy);quad(g.right,g.top,g.cx,g.cy);
    quad(g.left,g.bottom,g.cx,g.cy);quad(g.right,g.bottom,g.cx,g.cy);
    quad(0,0,width,g.top+1);quad(0,g.bottom-1,width,height);
    quad(0,g.top,g.left+1,height);quad(g.right-1,g.top,width,height);
    quad(g.movie.x,g.movie.y,g.movie.x+g.movie.width,g.movie.y+g.movie.height);
    const auto& t=g.target;
    quad(t.x,t.y,t.x+t.width,t.y+t.height);quad(width-t.x,t.y,width-t.x-t.width,t.y+t.height);
    quad(t.x,height-t.y,t.x+t.width,height-t.y-t.height);
    quad(width-t.x,height-t.y,width-t.x-t.width,height-t.y-t.height);
    glBufferSubData(GL_ARRAY_BUFFER,0,sizeof(scopeVertices),scopeVertices.data());
    cachedWidth=width;cachedHeight=height;cachedExpanded=expanded;
}
GLuint Texture(const char* path,unsigned width,unsigned height)
{
    const auto image=DecodeTGA(ReadResource(path));
    if(image.Width!=width||image.Height!=height)throw std::runtime_error("unexpected original rail scope dimensions");
    const auto result=UploadImage(image);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
    return result;
}
}
void ResetSfsniperScope()
{
    if(scopeContext&&wglGetCurrentContext()==scopeContext){
        if(scopeProgram)glDeleteProgram(scopeProgram);
        if(scopeVao)glDeleteVertexArrays(1,&scopeVao);
        if(scopeVbo)glDeleteBuffers(1,&scopeVbo);
        const GLuint textures[]{scopeArc,scopeTarget,scopeAtlas};glDeleteTextures(3,textures);
    }
    scopeProgram=scopeVao=scopeVbo=scopeArc=scopeTarget=scopeAtlas=0;
    scopeContext=nullptr;scopeCompatibility=false;cachedWidth=cachedHeight=0;
    scopeClock={};targetState={};
}
bool PrepareSfsniperScope()
{
    ResetSfsniperScope();
    if (!EnsureGraphics()) return false;
    GLState saved;scopeContext=wglGetCurrentContext();
    try {
        GLint profile{},maximum{};glGetIntegerv(GL_CONTEXT_PROFILE_MASK,&profile);glGetIntegerv(GL_MAX_TEXTURE_SIZE,&maximum);
        scopeCompatibility=(profile&GL_CONTEXT_COMPATIBILITY_PROFILE_BIT)!=0;
        if(maximum<scope::AtlasSide)throw std::runtime_error("rail scope requires the existing 4096px texture capability");
        const char* vertex=R"(#version 330 core
layout(location=0) in vec4 point;uniform vec2 viewportSize;out vec2 uv;
void main(){uv=point.zw;gl_Position=vec4(point.x*2/viewportSize.x-1,1-point.y*2/viewportSize.y,0,1);})";
        const char* fragment=R"(#version 330 core
in vec2 uv;uniform sampler2D image;uniform int mode;uniform ivec2 frameCell;out vec4 color;
void main(){if(mode==0){color=vec4(0,0,0,1);return;}
if(mode==2){vec2 p=clamp(uv,vec2(.5/512),vec2(511.5/512));
color=texture(image,(vec2(frameCell)+p)/8)*vec4(96./255,250./255,250./255,1);}
else color=texture(image,uv);})";
        const GLuint vs=glCreateShader(GL_VERTEX_SHADER),fs=glCreateShader(GL_FRAGMENT_SHADER);
        glShaderSource(vs,1,&vertex,nullptr);glCompileShader(vs);glShaderSource(fs,1,&fragment,nullptr);glCompileShader(fs);
        scopeProgram=glCreateProgram();glAttachShader(scopeProgram,vs);glAttachShader(scopeProgram,fs);glLinkProgram(scopeProgram);
        glDeleteShader(vs);glDeleteShader(fs);GLint linked{};glGetProgramiv(scopeProgram,GL_LINK_STATUS,&linked);
        if(!linked)throw std::runtime_error("rail scope shader link failed");
        scopeViewport=glGetUniformLocation(scopeProgram,"viewportSize");scopeMode=glGetUniformLocation(scopeProgram,"mode");
        scopeCell=glGetUniformLocation(scopeProgram,"frameCell");glUseProgram(scopeProgram);glUniform1i(glGetUniformLocation(scopeProgram,"image"),0);
        glGenVertexArrays(1,&scopeVao);glBindVertexArray(scopeVao);glGenBuffers(1,&scopeVbo);glBindBuffer(GL_ARRAY_BUFFER,scopeVbo);
        glBufferData(GL_ARRAY_BUFFER,sizeof(scopeVertices),nullptr,GL_DYNAMIC_DRAW);glEnableVertexAttribArray(0);
        glVertexAttribPointer(0,4,GL_FLOAT,GL_FALSE,sizeof(ScopeVertex),nullptr);
        scopeArc=Texture(scope::Arc,256,256);scopeTarget=Texture(scope::Target,85,85);
        scopeAtlas=Texture(scope::Atlas,scope::AtlasSide,scope::AtlasSide);
        scopeClock.Start(RealTime());
    } catch(const std::exception& error) {
        ResetSfsniperScope();if(engine.Con_DPrintf)engine.Con_DPrintf("CSOLSupport: rail scope: %s\n",error.what());
        return false;
    }
    return true;
}
void AdvanceSfsniperScope(float realTime){scopeClock.Advance(realTime);}
void HideSfsniperScope(){targetState.Reset();}
bool DrawSfsniperScope(int width,int height,bool target,float gameTime)
{
    if(width<=0||height<=0||!scopeProgram||scopeContext!=wglGetCurrentContext())return false;
    const bool expanded=targetState.Expanded(gameTime,true,target);GLState saved;
    const GLboolean scissor=glIsEnabled(GL_SCISSOR_TEST),alpha=scopeCompatibility?glIsEnabled(GL_ALPHA_TEST):GL_FALSE;
    GLboolean mask[4];glGetBooleanv(GL_COLOR_WRITEMASK,mask);
    glDisable(GL_SCISSOR_TEST);glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE);if(scopeCompatibility)glDisable(GL_ALPHA_TEST);
    glUseProgram(scopeProgram);glBindVertexArray(scopeVao);glBindBuffer(GL_ARRAY_BUFFER,scopeVbo);Geometry(width,height,expanded);
    glUniform2f(scopeViewport,float(width),float(height));glActiveTexture(GL_TEXTURE0);
    glDisable(GL_DEPTH_TEST);glDepthMask(GL_FALSE);glDisable(GL_STENCIL_TEST);glDisable(GL_CULL_FACE);
    glEnable(GL_BLEND);glBlendEquation(GL_FUNC_ADD);glBlendFunc(GL_SRC_ALPHA,GL_ONE_MINUS_SRC_ALPHA);
    glBindTexture(GL_TEXTURE_2D,scopeArc);glUniform1i(scopeMode,1);glDrawArrays(GL_TRIANGLES,0,24);
    glUniform1i(scopeMode,0);glDrawArrays(GL_TRIANGLES,24,24);
    if(target){glBindTexture(GL_TEXTURE_2D,scopeTarget);glUniform1i(scopeMode,1);glDrawArrays(GL_TRIANGLES,54,24);}
    else {
        const int frame=scopeClock.Frame()-1;glUniform2i(scopeCell,frame%scope::Columns,frame/scope::Columns);
        glBindTexture(GL_TEXTURE_2D,scopeAtlas);glUniform1i(scopeMode,2);glDrawArrays(GL_TRIANGLES,48,6);
    }
    GLState::Enable(GL_SCISSOR_TEST,scissor);if(scopeCompatibility)GLState::Enable(GL_ALPHA_TEST,alpha);
    glColorMask(mask[0],mask[1],mask[2],mask[3]);
    return true;
}
}
