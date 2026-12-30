// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "../gl_state.hpp"
#include "scene.hpp"
#include "warehouse_mesh.hpp"
#include <cmath>
#include <utility>

namespace csol::client::roomsui::shop {

struct View {
    float yaw{},x{},y{},scale{9.f},target{9.f};
    void Advance(float dt) {
        const float difference=target-scale;
        if (std::abs(difference)>.01f)
            scale=std::clamp(scale+difference*8.f*dt,7.2f,18.f);
    }
};

class Renderer {
    // Draw with independent depth at twice the authored panel size. The final
    // composite is premultiplied, including transparent silhouette edges.
    static constexpr int Width=471,Height=549;
    static constexpr auto Vertex=R"(#version 330 core
layout(location=0) in vec3 local;
layout(location=1) in vec2 uv;
layout(location=2) in uvec2 binding;
uniform vec4 pose[99];
uniform vec4 materials[122];
uniform vec4 camera;
uniform float size;
out vec2 st;
flat out vec4 tile;
void main(){
    int k=int(binding.x)*3;
    vec4 v=vec4(local*(1.0/256.0),1.0);
    vec3 p=vec3(dot(pose[k],v),dot(pose[k+1],v),dot(pose[k+2],v))*size;
    vec2 d=vec2(dot(camera.xy,vec2(p.x,-p.y)), -p.z)+camera.zw;
    const float nearPlane=274.5/tan(radians(10.0));
    const float farPlane=nearPlane+3524.0;
    float w=nearPlane+512.0+dot(camera.yx,p.xy);
    float depth=((farPlane+nearPlane)*w-2.0*farPlane*nearPlane)/3524.0;
    gl_Position=vec4(d*nearPlane/vec2(235.5,-274.5),depth,w);
    st=uv;
    tile=materials[binding.y];
}
)";
    static constexpr auto Fragment=R"(#version 330 core
in vec2 st;
flat in vec4 tile;
uniform sampler2D atlas;
out vec4 pixel;
void main(){
    vec2 wrapped=tile.xy+fract(st)*tile.zw;
    vec4 c=textureGrad(atlas,wrapped,dFdx(st)*tile.zw,dFdy(st)*tile.zw);
    if(c.a<0.5) discard;
    pixel=vec4(c.rgb,1.0);
}
)";
    static constexpr auto Quad=R"(#version 330 core
out vec2 uv;
void main(){
    uv=vec2(float((gl_VertexID<<1)&2),float(gl_VertexID&2));
    gl_Position=vec4(uv*2.0-1.0,0.0,1.0);
}
)";
    static constexpr auto Composite=R"(#version 330 core
in vec2 uv;
uniform sampler2D image;
out vec4 pixel;
void main(){pixel=texture(image,uv);}
)";

    struct Handles {
        GLuint model{},screen{},vao{},vbo{},ebo{},textures[2]{},target{},depth{};
        GLint palette{-1},camera{-1},size{-1};
        bool compatibility{};
        HGLRC context{};
    } gl_;
    Library library_;
    struct Surface {
        GLState saved;
        GLint framebuffer{},viewport[4]{};
        GLboolean mask[4]{};
        bool scissor{},alpha{},srgb{};
        explicit Surface(bool compatibility) {
            glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING,&framebuffer);
            glGetIntegerv(GL_VIEWPORT,viewport);
            glGetBooleani_v(GL_COLOR_WRITEMASK,0,mask);
            scissor=glIsEnabled(GL_SCISSOR_TEST);
            alpha=compatibility && glIsEnabled(GL_ALPHA_TEST);
            srgb=glIsEnabled(GL_FRAMEBUFFER_SRGB);
            if (scissor) glDisable(GL_SCISSOR_TEST);
            if (alpha) glDisable(GL_ALPHA_TEST);
            if (srgb) glDisable(GL_FRAMEBUFFER_SRGB);
            glColorMaski(0,GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE);
            glDisable(GL_CULL_FACE);
            glDisable(GL_STENCIL_TEST);
        }
        ~Surface() {
            glBindFramebuffer(GL_DRAW_FRAMEBUFFER,framebuffer);
            glViewport(viewport[0],viewport[1],viewport[2],viewport[3]);
            glColorMaski(0,mask[0],mask[1],mask[2],mask[3]);
            if (alpha) glEnable(GL_ALPHA_TEST);
            if (scissor) glEnable(GL_SCISSOR_TEST);
            if (srgb) glEnable(GL_FRAMEBUFFER_SRGB);
        }
    };
    static Bytes Resource() {
        static const int anchor=2302;
        HMODULE module{};
        Require(GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                   reinterpret_cast<LPCWSTR>(&anchor),&module)!=FALSE);
        const auto entry=FindResourceW(module,MAKEINTRESOURCEW(anchor),MAKEINTRESOURCEW(10));
        Require(entry!=nullptr);
        const auto data=static_cast<const std::byte*>(LockResource(LoadResource(module,entry)));
        Require(data!=nullptr);
        return {data,SizeofResource(module,entry)};
    }
    static void Link(GLuint& program,const char* vs,const char* fs) {
        program=glCreateProgram();
        Require(program!=0);
        for (const auto type:{GL_VERTEX_SHADER,GL_FRAGMENT_SHADER}) {
            const auto shader=glCreateShader(type);
            Require(shader!=0);
            const auto* source=type==GL_VERTEX_SHADER?vs:fs;
            glShaderSource(shader,1,&source,nullptr);
            glCompileShader(shader);
            GLint ok{};
            glGetShaderiv(shader,GL_COMPILE_STATUS,&ok);
            if (!ok) {
                char log[1024]{};
                glGetShaderInfoLog(shader,sizeof(log),nullptr,log);
                glDeleteShader(shader);
                throw std::runtime_error(log);
            }
            glAttachShader(program,shader);
            glDeleteShader(shader);
        }
        glLinkProgram(program);
        GLint ok{};
        glGetProgramiv(program,GL_LINK_STATUS,&ok);
        if (!ok) {
            char log[1024]{};
            glGetProgramInfoLog(program,sizeof(log),nullptr,log);
            throw std::runtime_error(log);
        }
    }
    static void Texture(GLuint id,int w,int h,const void* data) {
        Require(id!=0);
        glBindTexture(GL_TEXTURE_2D,id);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,data?GL_LINEAR_MIPMAP_LINEAR:GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
        glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,w,h,0,GL_RGBA,GL_UNSIGNED_BYTE,data);
        GLint actual{};
        glGetTexLevelParameteriv(GL_TEXTURE_2D,0,GL_TEXTURE_WIDTH,&actual);
        Require(actual==w);
        if (data) {
            // The packed tiles have 4 texels of wrap padding on every edge.
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAX_LEVEL,2);
            glGenerateMipmap(GL_TEXTURE_2D);
        }
    }
    static void Geometry(GLenum type,GLuint id,const void* data,GLsizeiptr bytes) {
        Require(id!=0);
        glBindBuffer(type,id);
        glBufferData(type,bytes,data,GL_STATIC_DRAW);
        GLint actual{};
        glGetBufferParameteriv(type,GL_BUFFER_SIZE,&actual);
        Require(actual==bytes);
    }
    void Upload(const Media& media,const Image& atlas) {
        const GLState restore;
        auto& g=gl_;
        GLint profile{};
        glGetIntegerv(GL_CONTEXT_PROFILE_MASK,&profile);
        g.compatibility=(profile&GL_CONTEXT_COMPATIBILITY_PROFILE_BIT)!=0;
        Link(g.model,Vertex,Fragment);
        Link(g.screen,Quad,Composite);
        glUseProgram(g.screen);
        glUniform1i(glGetUniformLocation(g.screen,"image"),0);
        glUseProgram(g.model);
        glUniform1i(glGetUniformLocation(g.model,"atlas"),0);
        const auto tiles=glGetUniformLocation(g.model,"materials[0]");
        g.palette=glGetUniformLocation(g.model,"pose[0]");
        g.camera=glGetUniformLocation(g.model,"camera");
        g.size=glGetUniformLocation(g.model,"size");
        Require(tiles>=0 && g.palette>=0 && g.camera>=0 && g.size>=0);
        glUniform4fv(tiles,GLsizei(media.tiles.size()/4),media.tiles.data());
        glGenVertexArrays(1,&g.vao);
        Require(g.vao!=0);
        glBindVertexArray(g.vao);
        glGenBuffers(1,&g.vbo);
        glGenBuffers(1,&g.ebo);
        Geometry(GL_ARRAY_BUFFER,g.vbo,media.vertices.data(),GLsizeiptr(media.vertices.size()));
        Geometry(GL_ELEMENT_ARRAY_BUFFER,g.ebo,media.indices.data(),GLsizeiptr(media.indices.size()*2));
        for (unsigned i=0;i<3;++i) glEnableVertexAttribArray(i);
        glVertexAttribPointer(0,3,GL_SHORT,GL_FALSE,Stride,nullptr);
        glVertexAttribPointer(1,2,GL_HALF_FLOAT,GL_FALSE,Stride,reinterpret_cast<const void*>(6));
        glVertexAttribIPointer(2,2,GL_UNSIGNED_BYTE,Stride,reinterpret_cast<const void*>(10));
        glGenTextures(2,g.textures);
        Texture(g.textures[0],int(atlas.Width),int(atlas.Height),atlas.RGBA.data());
        Texture(g.textures[1],Width*2,Height*2,nullptr);
        glGenFramebuffers(1,&g.target);
        glGenRenderbuffers(1,&g.depth);
        Require(g.target && g.depth);
        GLint host{},depth{};
        glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING,&host);
        glGetIntegerv(GL_RENDERBUFFER_BINDING,&depth);
        glBindRenderbuffer(GL_RENDERBUFFER,g.depth);
        glRenderbufferStorage(GL_RENDERBUFFER,GL_DEPTH_COMPONENT24,Width*2,Height*2);
        glBindRenderbuffer(GL_RENDERBUFFER,depth);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER,g.target);
        glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,g.textures[1],0);
        glFramebufferRenderbuffer(GL_DRAW_FRAMEBUFFER,GL_DEPTH_ATTACHMENT,GL_RENDERBUFFER,g.depth);
        glDrawBuffer(GL_COLOR_ATTACHMENT0);
        const auto status=glCheckFramebufferStatus(GL_DRAW_FRAMEBUFFER);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER,host);
        Require(status==GL_FRAMEBUFFER_COMPLETE);
    }
    static void Submit(const Mesh& mesh) {
        if (mesh.count) glDrawElementsBaseVertex(GL_TRIANGLES,GLsizei(mesh.count),GL_UNSIGNED_SHORT,
            reinterpret_cast<const void*>(std::size_t(mesh.first)*2),GLint(mesh.base));
    }
public:
    Renderer()=default;
    Renderer(const Renderer&)=delete;
    Renderer& operator=(const Renderer&)=delete;
    void Release() noexcept {
        auto& g=gl_;
        if (g.context && g.context==wglGetCurrentContext()) {
            if (g.target) glDeleteFramebuffers(1,&g.target);
            if (g.depth) glDeleteRenderbuffers(1,&g.depth);
            if (g.vao) glDeleteVertexArrays(1,&g.vao);
            if (g.vbo) glDeleteBuffers(1,&g.vbo);
            if (g.ebo) glDeleteBuffers(1,&g.ebo);
            if (g.textures[0] || g.textures[1]) glDeleteTextures(2,g.textures);
            if (g.model) glDeleteProgram(g.model);
            if (g.screen) glDeleteProgram(g.screen);
        }
        g={};
        library_={};
    }
    bool Ready() const {return gl_.target && gl_.context==wglGetCurrentContext();}
    void Prepare() {
        if (Ready()) return;
        Release();
        try {
            if (!EnsureGraphics()) throw std::runtime_error("OpenGL 3.3 unavailable");
            gl_.context=wglGetCurrentContext();
            auto media=Decode(Resource());
            auto atlas=InventoryPhoto(media.jpeg,media.width,media.height);
            for (unsigned i=0;i<media.mask.size();++i)
                for (unsigned j=0;j<8;++j)
                    atlas.RGBA[(i*8+j)*4+3]=media.mask[i]&(128u>>j)?255:0;
            Upload(media,atlas);
            library_=std::move(media.library);
        } catch (const std::exception& error) {
            Release();
            if (engine.Con_Printf) engine.Con_Printf("[Rooms] Model preview unavailable: %s\n",error.what());
        }
    }
    void Draw(const layout::Canvas& canvas,layout::Rect region,const View& view,
              unsigned primary,unsigned secondary,double time) const {
        if (!Ready() || canvas.width<=0 || canvas.height<=0) return;
        const auto& g=gl_;
        const Mesh gun=primary && primary<=DefaultPrimary?library_.models[primary]:Mesh{};
        const Mesh holster=secondary && secondary<=DefaultPrimary?library_.models[secondary]:Mesh{};
        const auto cycle=library_.cycles[gun.clip];
        const double frame=std::fmod(time*30.,double(cycle.count-1));
        const auto index=cycle.first+unsigned(frame);
        const auto& a=library_.frames[index];
        const auto& b=library_.frames[index+1];
        const auto mix=float(frame-unsigned(frame));
        Frame pose;
        for (unsigned i=0;i<Channels;++i) pose[i]=a[i]+(b[i]-a[i])*mix;
        const auto angle=(view.yaw-90.f)*.01745329252f;
        const Surface restore(g.compatibility);
        const auto& vp=restore.viewport;
        const auto x=[&](int u){return vp[0]+(canvas.X(u)*vp[2]+canvas.width/2)/canvas.width;};
        const auto y=[&](int v){return vp[1]+vp[3]-(canvas.Y(v)*vp[3]+canvas.height/2)/canvas.height;};
        const int left=x(region.x),bottom=y(region.Bottom());
        const int width=x(region.Right())-left,height=y(region.y)-bottom;
        if (width<=0 || height<=0) return;
        glBindVertexArray(g.vao);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER,g.target);
        glViewport(0,0,Width*2,Height*2);
        glDisablei(GL_BLEND,0);
        glEnable(GL_DEPTH_TEST);
        glDepthFunc(GL_LEQUAL);
        glDepthMask(GL_TRUE);
        constexpr GLfloat zero[4]={},one=1.f;
        glClearBufferfv(GL_COLOR,0,zero);
        glClearBufferfv(GL_DEPTH,0,&one);
        glUseProgram(g.model);
        glBindTexture(GL_TEXTURE_2D,g.textures[0]);
        glUniform4fv(g.palette,Channels/4,pose.data());
        glUniform4f(g.camera,std::cos(angle),std::sin(angle),float(int(view.x)),float(int(view.y-80.f)));
        glUniform1f(g.size,view.scale);
        Submit(library_.models[0]);
        if (gun.slot==1) Submit(gun);
        if (holster.slot==2) Submit(holster);

        glBindFramebuffer(GL_DRAW_FRAMEBUFFER,restore.framebuffer);
        glViewport(left,bottom,width,height);
        glDisable(GL_DEPTH_TEST);
        glDepthMask(GL_FALSE);
        glEnablei(GL_BLEND,0);
        glBlendEquation(GL_FUNC_ADD);
        glBlendFunc(GL_ONE,GL_ONE_MINUS_SRC_ALPHA);
        glUseProgram(g.screen);
        glBindTexture(GL_TEXTURE_2D,g.textures[1]);
        glDrawArrays(GL_TRIANGLES,0,3);
    }
};

} // namespace csol::client::roomsui::shop
