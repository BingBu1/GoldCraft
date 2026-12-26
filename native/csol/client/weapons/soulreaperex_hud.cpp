// SPDX-License-Identifier: GPL-3.0-or-later
#include "soulreaperex.hpp"
#include "../assets.hpp"
#include "../gl_state.hpp"
#include "../../image_codec.hpp"
#include "../../sprite_codec.hpp"
#include "../../weapons/soulreaperex.hpp"
#include "../../weapons/soulreaperex_resources.hpp"
#include <cstring>

namespace csol::client
{
namespace
{
constexpr int Count = 15+12+12+20;
struct HudAssets
{
    std::array<GLuint,4> gauge{};
    std::array<GLuint,Count> frames{};
    GLuint program{}, vao{};
    GLint bounds{}, opacity{};
} art;
void ClampTexture()
{
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
}
void PrepareProgram()
{
    const char* vertex = R"(#version 330 core
uniform vec4 bounds;
uniform vec2 opacity;
out vec2 uv;
void main(){
    vec2 unit=vec2(gl_VertexID & 1,gl_VertexID >> 1);
    gl_Position=vec4(bounds.xy+unit*bounds.zw,0,1);
    uv=unit*vec2(opacity.x,1);
})";
    const char* fragment = R"(#version 330 core
in vec2 uv;
uniform sampler2D image;
uniform vec2 opacity;
out vec4 color;
void main(){color=texture(image,uv);color.a*=opacity.y;})";
    const auto vs=glCreateShader(GL_VERTEX_SHADER), fs=glCreateShader(GL_FRAGMENT_SHADER);
    glShaderSource(vs,1,&vertex,nullptr); glCompileShader(vs);
    glShaderSource(fs,1,&fragment,nullptr); glCompileShader(fs);
    art.program=glCreateProgram();
    glAttachShader(art.program,vs); glAttachShader(art.program,fs); glLinkProgram(art.program);
    glDeleteShader(vs); glDeleteShader(fs);
    GLint ok{};
    glGetProgramiv(art.program,GL_LINK_STATUS,&ok);
    if (!ok) throw std::runtime_error("soul HUD shader failed");
    glUseProgram(art.program);
    glUniform1i(glGetUniformLocation(art.program,"image"),0);
    art.bounds=glGetUniformLocation(art.program,"bounds");
    art.opacity=glGetUniformLocation(art.program,"opacity");
    glGenVertexArrays(1,&art.vao);
}
void LoadFrames()
{
    // Validate every DDS, then keep the original BC3 blocks on the GPU.
    // No video decoder, disk read or texture upload in HUD_Redraw.
    if (!GLEW_EXT_texture_compression_s3tc) throw std::runtime_error("BC3 extension unavailable");
    int slot = 0;
    constexpr int width=1024, height=768, stride=128+width*height;
    glGenTextures(Count,art.frames.data());
    for (const auto& page : soul::Overlays)
    {
        const auto bytes=ReadResource(page.path);
        if (bytes.size() != 40 + page.frames*stride) throw std::runtime_error("invalid soul page length");
        const auto sprite=DecodeSpriteV3(bytes,false);
        if (sprite.Width!=width || sprite.Height!=height || sprite.Frames.size()!=page.frames)
            throw std::runtime_error("invalid soul page layout");
        for (int n=0; n<page.frames; ++n)
        {
            const auto* frame=bytes.data()+40+n*stride;
            if (slot>=Count || std::memcmp(frame+84,"DXT5",4)) throw std::runtime_error("invalid soul page codec");
            glBindTexture(GL_TEXTURE_2D,art.frames[slot++]);
            glCompressedTexImage2D(GL_TEXTURE_2D,0,GL_COMPRESSED_RGBA_S3TC_DXT5_EXT,width,height,
                0,width*height,frame+128);
            ClampTexture();
        }
    }
    if (slot!=Count) throw std::runtime_error("invalid soul frame count");
}
}
void ReleaseSoulHud()
{
    if (art.program && glewReady && wglGetCurrentContext())
    {
        glDeleteTextures(GLsizei(art.gauge.size()),art.gauge.data());
        glDeleteTextures(Count,art.frames.data());
        if (art.vao) glDeleteVertexArrays(1,&art.vao);
        glDeleteProgram(art.program);
    }
    art = {};
}
void PrepareSoulHud(std::span<model_t* const> effects)
{
    if (art.program || !EnsureGraphics()) return;
    GLState saved;
    for (auto* model : effects)
    {
        if (!model || model->type != mod_studio) continue;
        try
        {
            if (auto* asset = GetAsset(model)) EnsureGeometry(*asset);
        }
        catch (const std::exception& e)
        {
            engine.Con_Printf("CSOLSupport: soul model %s: %s\n",model->name,e.what());
        }
    }
    try
    {
        PrepareProgram();
        for (int i=0; i<4; ++i)
        {
            const auto image=DecodeTGA(ReadResource(soul::Gauges[i]));
            if (image.Width!=(i?36:124) || image.Height!=(i?4:8)) throw std::runtime_error("invalid soul gauge dimensions");
            art.gauge[i]=UploadImage(image);
            ClampTexture();
        }
    }
    catch (const std::exception& e)
    {
        ReleaseSoulHud();
        engine.Con_Printf("CSOLSupport: soul HUD: %s\n",e.what());
        return;
    }
    try { LoadFrames(); }
    catch (const std::exception& e)
    {
        glDeleteTextures(Count,art.frames.data());
        art.frames={};
        engine.Con_Printf("CSOLSupport: soul overlays: %s\n",e.what());
    }
}
void DrawSoulHud(const SoulHud& state, int width, int height)
{
    if (!art.program || !art.vao || width<=0 || height<=0) return;
    GLState saved;
    glUseProgram(art.program);
    glBindVertexArray(art.vao);
    glDisable(GL_DEPTH_TEST); glDepthMask(GL_FALSE); glDisable(GL_STENCIL_TEST); glDisable(GL_CULL_FACE);
    glEnable(GL_BLEND); glBlendEquation(GL_FUNC_ADD); glBlendFunc(GL_SRC_ALPHA,GL_ONE_MINUS_SRC_ALPHA);
    const auto quad = [&](GLuint id, int x, int y, int w, int h, float u=1.f, float alpha=1.f)
    {
        if (!id || w<=0) return;
        glBindTexture(GL_TEXTURE_2D,id);
        glUniform4f(art.bounds,2.f*x/width-1.f,1.f-2.f*y/height,2.f*w/width,-2.f*h/height);
        glUniform2f(art.opacity,u,alpha);
        glDrawArrays(GL_TRIANGLE_STRIP,0,4);
    };
    const auto overlay = [&](float elapsed, int offset, int length)
    {
        if (!(elapsed>=0.f && elapsed<length/25.f)) return;
        const int frame=std::min(length-1,int(elapsed*25.f));
        quad(art.frames[offset+frame],0,0,width,height);
    };
    overlay(state.loop,39,20);
    overlay(state.orb,0,15);
    overlay(state.avoid,15,24);
    if (state.jade < 0) return;
    const int x=width/2-62, y=height/2+25;
    quad(art.gauge[0],x,y,124,8);
    for (int i=0; i<3; ++i)
    {
        const auto segment=soul::GaugeSegment(state.jade,i);
        quad(art.gauge[i+1],x+4+i*40,y+2,segment.width,4,segment.width/36.f,segment.alpha/255.f);
    }
}
}
