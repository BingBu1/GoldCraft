// SPDX-License-Identifier: GPL-3.0-or-later
#include "enchant_preview_gl.hpp"
#include "enchant_preview.hpp"
#include "enchant_stage.hpp"
#include "../../gl_state.hpp"
#include "../../resource_refresh.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <memory>
#include <ostream>

namespace csol::client::preview
{
namespace
{
// Keep the internal resolution independent of the desktop, rank panel,
// selection list, and transient text which can resize the final rectangle.
constexpr int W = 960, H = 432, BW = W / 4, BH = H / 4;
constexpr char SceneVertex[] = R"(#version 330 core
layout(location=0) in vec4 point;
layout(location=1) in vec2 texcoord;
layout(location=2) in vec4 radiance;
out vec2 uv;
out vec4 tint;
void main() { gl_Position = point; uv = texcoord; tint = radiance; }
)";
constexpr char SceneFragment[] = R"(#version 330 core
uniform sampler2D atlas;
in vec2 uv;
in vec4 tint;
layout(location=0) out vec4 color;
// Sub-pixel grit, wet seams and oxidized paint in range-space coordinates.
// Material IDs are private to this preview. No textures from the loaded map.
float grain(vec2 p) {
    uvec2 v = uvec2(ivec2(floor(p)));
    uint k = v.x * 0x7feb352du + v.y * 0x846ca68bu;
    k ^= k >> 16; k *= 0x21f0aaadu;
    k ^= k >> 15; k *= 0x735a2d97u;
    return float(k ^ (k >> 15)) * (1.0 / 4294967296.0);
}
float irregular(vec2 p) {
    vec2 f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    return mix(mix(grain(p), grain(p + vec2(1,0)), f.x),
               mix(grain(p + vec2(0,1)), grain(p + vec2(1,1)), f.x), f.y);
}
float belt(float x, float w) { return max(0.0, 1.0 - abs(x)/w); }
vec3 surface(int kind, vec2 p, vec3 base) {
    float rough = irregular(p * 0.174) * 0.42 + irregular(p * 0.44) * 0.28
                + irregular(p * 1.29) * 0.19 + irregular(p * 2.16) * 0.11;
    float grainy = grain(p * 2.63);
    float mottle = irregular(p * 0.046 + rough * 0.23);
    float patina = rough * 0.61 + mottle * 0.39;
    float leaks = irregular(p * vec2(1.3, 0.057) + rough * 0.55);
    float chip = smoothstep(0.56, 0.79, patina*0.44 + grainy*0.34 + leaks*0.22);
    float grit = 0.78 + grainy*0.36;
    if (kind == 6) {
        // Sealed, pitted concrete. Long reflections break up in the rough areas.
        vec2 cell = vec2(47, 36);
        vec2 st = p + vec2(18, 13);
        vec2 seam = abs(mod(st + 0.5*cell, cell) - 0.5*cell);
        float e = min(seam.x, seam.y) + grainy*0.32;
        float slab = grain(st/cell);
        float joint = 0.37 + 0.63*smoothstep(0.13,0.75,e);
        float lip = belt(e - 0.98, 0.34);
        float stain = irregular(p * vec2(0.038,0.065) + 0.43*rough);
        float gloss = smoothstep(0.35, 0.67, rough*0.4 + stain*0.6);
        float damp = mix(1.0,0.49,gloss);
        float edge = smoothstep(0.0,1.0,1.1-abs(p.x)/197.0);
        float shadow = 0.19+edge*0.67;
        shadow *= 0.57+0.43*(1.0-smoothstep(16.0,132.0,p.y));
        shadow *= 0.73+0.27*smoothstep(-87.0,-21.0,p.y);
        vec3 ground = base*vec3(.77,.90,.97)*damp*shadow*grit*(0.26+1.14*patina+slab*.26);
        float noise = (rough-.5)*13.0 + (grainy-.5)*3.2;
        float broad = belt(p.x-14.0+noise*.62,52.0);
        float narrow = belt(p.x-14.0+noise,17.0);
        float lamp = (0.31*broad*broad + narrow*narrow)*mix(0.13,1.0,gloss);
        ground += vec3(.065,.117,.153)*lamp*(0.17+0.83*smoothstep(-71.0,72.0,p.y));
        ground += vec3(.022,.029,.034)*lip;
        float skid = belt(abs(p.x + 20.0 - p.y*.11)-62.0,4.8);
        return ground*joint*(1.0-.43*skid*rough);
    }
    if (kind == 1) {
        float v = 0.37 + patina*.76 + leaks*.21;
        vec2 seam = abs(mod(p+vec2(28,0),vec2(58,26))-vec2(29,13));
        float joint = 0.68+0.32*smoothstep(.0,.75,min(seam.x,seam.y));
        float damp = 0.28 + 0.72*smoothstep(4.0,65.0,p.y+8.0*leaks);
        base = mix(base,vec3(.118,.083,.046),chip*.36);
        return base * v*grit * joint * damp * (0.54+0.28*mottle);
    }
    if (kind == 5) {
        float wood = irregular(p*vec2(1.3,.081)+rough*.43);
        float rings = sin((p.x + (wood-.5)*1.49)*4.36);
        return base * vec3(1.13,1.05,.93) * grit * (.35 + .51*wood + .14*rings + .46*patina);
    }
    if (kind == 3 || kind == 7) {
        float weave = irregular(p*vec2(1.15,3.17));
        return base * (.76+rough*.48) * (kind == 3 ? .67+.64*weave : .95) * grit;
    }
    float ox = smoothstep(.49,.72,leaks*.31 + rough*.40 + mottle*.29);
    float tarnish = 1.12 - .46*ox + .36*(patina-.5);
    float scratch = smoothstep(.75,.93,irregular(p*vec2(.31,2.76)));
    if (kind == 4) {
        base = mix(base, vec3(.033,.038,.035), .86*chip);
        return base * tarnish*grit*(.55+.66*rough+.16*leaks);
    }
    // Worn steel. A small fraction of the surface is exposed under the paint.
    base = mix(base, mix(vec3(.092,.036,.013),base,.29),ox*chip*.58);
    return base * grit * tarnish * (.56 + .63*patina + .21*leaks) + vec3(.032,.041,.043)*scratch;
}
void main() {
    if (tint.a < 0.0) {
        color = vec4(surface(int(0.5-tint.a), uv, tint.rgb), 1.0);
        return;
    }
    vec4 sampleColor = texture(atlas, uv);
    float coverage = max(sampleColor.r,max(sampleColor.g,sampleColor.b));
    color = vec4(sampleColor.rgb * sampleColor.rgb * tint.rgb, coverage * tint.a);
}
)";
constexpr char PostVertex[] = R"(#version 330 core
out vec2 uv;
void main() {
    uv = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);
    gl_Position = vec4(uv * 2.0 - 1.0, 0.0, 1.0);
}
)";
constexpr char PostFragment[] = R"(#version 330 core
uniform sampler2D image;
uniform sampler2D halo;
uniform int pass;
uniform vec4 fit;
in vec2 uv;
layout(location=0) out vec4 color;
void main() {
    vec2 texel = 1.0 / vec2(textureSize(image, 0));
    vec3 rgb;
    if (pass == 0) {
        // Each filtered sample averages four source texels. Extract the
        // bright part before blurring so the dark backdrop stays dark.
        vec2 d = texel * vec2(1.0, -1.0);
        rgb = 0.25 * (texture(image, uv + texel).rgb + texture(image, uv - texel).rgb
                    + texture(image, uv + d).rgb + texture(image, uv - d).rgb);
        float peak = max(rgb.r, max(rgb.g, rgb.b));
        rgb *= smoothstep(0.35, 1.4, peak);
    } else if (pass < 3) {
        vec2 d = pass == 1 ? vec2(texel.x, 0.0) : vec2(0.0, texel.y);
        rgb = texture(image, uv).rgb * 0.227027;
        rgb += (texture(image, uv - d * 1.384615).rgb + texture(image, uv + d * 1.384615).rgb) * 0.316216;
        rgb += (texture(image, uv - d * 3.230769).rgb + texture(image, uv + d * 3.230769).rgb) * 0.070270;
    } else {
        // Preserve the camera aspect even when a long HUD title, rankings
        // or weapon selection squeezes the available preview rectangle.
        vec2 q = (uv - vec2(0.5)) * fit.xy + vec2(0.5);
        if (any(lessThan(q, vec2(0.0))) || any(greaterThan(q, vec2(1.0)))) {
            rgb = vec3(0.0012, 0.0028, 0.0057);
        } else {
            vec2 d = fit.zw;
            if (d.x > 0.0) {
                vec2 e = vec2(d.x, -d.y);
                rgb = 0.25 * (texture(image, q + d).rgb + texture(image, q - d).rgb
                            + texture(image, q + e).rgb + texture(image, q - e).rgb);
            } else {
                rgb = texture(image, q).rgb;
            }
            rgb = max(vec3(0.0), rgb + texture(halo, q).rgb * 0.22);
            vec2 edge = (q - 0.5) * 2.0;
            rgb *= 1.03 - .38 * dot(edge, edge) + .12 * edge.x*edge.x;
            rgb = max(rgb * vec3(.98,1.01,1.05) - vec3(.0031,.0024,.0017),vec3(.0005,.0009,.0012));
        }
        rgb = sqrt(rgb / (1.0 + rgb));
    }
    color = vec4(rgb, 1.0);
}
)";

struct Counters
{
    unsigned warm{}, failures{}, frames{}, fallback{}, resets{}, lastVertices{};
    const char* reason = "cold";
} counts;

struct Handles
{
    HGLRC context{};
    GLuint scene{}, post{}, vao{}, vbo{}, depth{};
    GLuint texture[4]{}; // HDR, two quarter-resolution blur targets, sprite/model atlas
    GLuint fbo[3]{};
    GLint pass{}, fit{};
    bool compatibility{};

    void Destroy() noexcept
    {
        if (scene) glDeleteProgram(scene);
        if (post) glDeleteProgram(post);
        if (vao) glDeleteVertexArrays(1, &vao);
        if (vbo) glDeleteBuffers(1, &vbo);
        if (depth) glDeleteRenderbuffers(1, &depth);
        if (fbo[0]) glDeleteFramebuffers(3, fbo);
        if (texture[0]) glDeleteTextures(4, texture);
        *this = {};
    }
};

struct Pipeline
{
    Handles gpu;
    stage::Library media;
    std::unique_ptr<stage::DrawList> list;
    DWORD thread{};
    bool ready{};
} pipeline;

// The engine can make a temporary foreign GL context current around a
// video reset. Never delete a recycled integer name in that context.
Handles pending;
void Collect(HGLRC current)
{
    if (current && current == pending.context) pending.Destroy();
}
void Retire(HGLRC current)
{
    Collect(current);
    if (pipeline.gpu.context)
    {
        if (pipeline.gpu.context == current) pipeline.gpu.Destroy();
        else if (pipeline.ready) pending = pipeline.gpu;
    }
    pipeline = {};
}

// The general client GLState restores blend factors globally. Renderer uses
// distinct indexed factors for its diffuse/lightmap and normal attachments.
// Limit both blend writes and restores here to attachment zero. The read FBO,
// pack buffer and host texture cache remain untouched by all stage calls.
struct Bindings
{
    GLint program{}, vao{}, array{}, active{}, texture[2]{}, sampler[2]{};
    explicit Bindings()
    {
        glGetIntegerv(GL_CURRENT_PROGRAM, &program);
        glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &vao);
        glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &array);
        glGetIntegerv(GL_ACTIVE_TEXTURE, &active);
        for (int i = 1; i >= 0; --i)
        {
            glActiveTexture(GL_TEXTURE0 + i);
            glGetIntegerv(GL_TEXTURE_BINDING_2D, &texture[i]);
            glGetIntegerv(GL_SAMPLER_BINDING, &sampler[i]);
            if (sampler[i]) glBindSampler(i, 0);
        }
    }
    ~Bindings()
    {
        glUseProgram(program);
        glBindVertexArray(vao);
        glBindBuffer(GL_ARRAY_BUFFER, array);
        for (int i = 0; i < 2; ++i)
        {
            glActiveTexture(GL_TEXTURE0 + i);
            glBindTexture(GL_TEXTURE_2D, texture[i]);
            if (sampler[i]) glBindSampler(i, sampler[i]);
        }
        glActiveTexture(active);
    }
};
struct UploadState
{
    Bindings bindings;
    GLint unpack{}, modes[4]{};
    static constexpr GLenum Keys[]{GL_UNPACK_ALIGNMENT, GL_UNPACK_ROW_LENGTH, GL_UNPACK_SKIP_ROWS, GL_UNPACK_SKIP_PIXELS};
    UploadState()
    {
        glGetIntegerv(GL_PIXEL_UNPACK_BUFFER_BINDING, &unpack);
        glBindBuffer(GL_PIXEL_UNPACK_BUFFER, 0);
        for (int i = 0; i < 4; ++i)
        {
            glGetIntegerv(Keys[i], &modes[i]);
            glPixelStorei(Keys[i], i ? 0 : 1);
        }
    }
    ~UploadState()
    {
        for (int i = 0; i < 4; ++i) glPixelStorei(Keys[i], modes[i]);
        glBindBuffer(GL_PIXEL_UNPACK_BUFFER, unpack);
    }
};

void Blend(GLenum src, GLenum dst, GLenum alphaSrc, GLenum alphaDst, GLenum rgb, GLenum alpha)
{
    if (GLEW_VERSION_4_0)
    {
        glBlendFuncSeparatei(0, src, dst, alphaSrc, alphaDst);
        glBlendEquationSeparatei(0, rgb, alpha);
    }
    else if (GLEW_ARB_draw_buffers_blend)
    {
        glBlendFuncSeparateiARB(0, src, dst, alphaSrc, alphaDst);
        glBlendEquationSeparateiARB(0, rgb, alpha);
    }
    else
    {
        glBlendFuncSeparate(src, dst, alphaSrc, alphaDst);
        glBlendEquationSeparate(rgb, alpha);
    }
}
struct TargetState
{
    Bindings bindings;
    GLint framebuffer{}, viewport[4]{}, mode[2]{}, depthFunc{}, blend[6]{};
    GLdouble range[2]{};
    GLboolean mask[4]{}, alpha{}, cull{}, depth{}, depthMask{}, stencil{}, blending{}, scissor{};
    const bool compatibility;
    static constexpr GLenum Caps[] = {GL_FRAMEBUFFER_SRGB, GL_RASTERIZER_DISCARD, GL_COLOR_LOGIC_OP,
        GL_SAMPLE_ALPHA_TO_COVERAGE, GL_POLYGON_OFFSET_FILL};
    GLboolean was[std::size(Caps)]{};

    explicit TargetState(bool compat) : compatibility(compat)
    {
        glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &framebuffer);
        glGetIntegerv(GL_VIEWPORT, viewport);
        glGetIntegerv(GL_POLYGON_MODE, mode);
        glGetDoublev(GL_DEPTH_RANGE, range);
        glGetBooleani_v(GL_COLOR_WRITEMASK, 0, mask);
        glGetBooleanv(GL_DEPTH_WRITEMASK, &depthMask);
        glGetIntegerv(GL_DEPTH_FUNC, &depthFunc);
        cull = glIsEnabled(GL_CULL_FACE);
        depth = glIsEnabled(GL_DEPTH_TEST);
        stencil = glIsEnabled(GL_STENCIL_TEST);
        blending = glIsEnabledi(GL_BLEND, 0);
        constexpr GLenum keys[] = {GL_BLEND_SRC_RGB, GL_BLEND_DST_RGB, GL_BLEND_SRC_ALPHA,
            GL_BLEND_DST_ALPHA, GL_BLEND_EQUATION_RGB, GL_BLEND_EQUATION_ALPHA};
        for (int i = 0; i < 6; ++i) glGetIntegerv(keys[i], &blend[i]);
        for (unsigned i = 0; i < std::size(Caps); ++i)
            if ((was[i] = glIsEnabled(Caps[i]))) glDisable(Caps[i]);
        if (compatibility && (alpha = glIsEnabled(GL_ALPHA_TEST))) glDisable(GL_ALPHA_TEST);
        if (scissor = glIsEnabled(GL_SCISSOR_TEST); scissor) glDisable(GL_SCISSOR_TEST);
        glColorMaski(0, GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        if (range[0] != 0 || range[1] != 1) glDepthRange(0, 1);
        if (mode[0] != GL_FILL || mode[1] != GL_FILL) glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
        glDisable(GL_CULL_FACE);
        glDisable(GL_STENCIL_TEST);
    }
    ~TargetState()
    {
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, framebuffer);
        glViewport(viewport[0], viewport[1], viewport[2], viewport[3]);
        if (compatibility && mode[0] != mode[1])
        {
            glPolygonMode(GL_FRONT, mode[0]);
            glPolygonMode(GL_BACK, mode[1]);
        }
        else if (mode[0] != GL_FILL) glPolygonMode(GL_FRONT_AND_BACK, mode[0]);
        if (range[0] != 0 || range[1] != 1) glDepthRange(range[0], range[1]);
        if (alpha) glEnable(GL_ALPHA_TEST);
        if (scissor) glEnable(GL_SCISSOR_TEST);
        if (blending) glEnablei(GL_BLEND, 0); else glDisablei(GL_BLEND, 0);
        Blend(blend[0], blend[1], blend[2], blend[3], blend[4], blend[5]);
        GLState::Enable(GL_DEPTH_TEST, depth);
        GLState::Enable(GL_CULL_FACE, cull);
        GLState::Enable(GL_STENCIL_TEST, stencil);
        glDepthFunc(depthFunc);
        glDepthMask(depthMask);
        for (unsigned i = 0; i < std::size(Caps); ++i)
            if (was[i]) glEnable(Caps[i]);
        glColorMaski(0, mask[0], mask[1], mask[2], mask[3]);
    }
};

GLuint Link(const char* vs, const char* fs) noexcept
{
    const GLuint program = glCreateProgram();
    if (!program) return 0;
    for (const auto type : {GL_VERTEX_SHADER, GL_FRAGMENT_SHADER})
    {
        const GLuint shader = glCreateShader(type);
        if (!shader) { glDeleteProgram(program); return 0; }
        const char* source = type == GL_VERTEX_SHADER ? vs : fs;
        glShaderSource(shader, 1, &source, nullptr);
        glCompileShader(shader);
        GLint ok{};
        glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
        if (ok) glAttachShader(program, shader);
        glDeleteShader(shader);
        if (!ok) { glDeleteProgram(program); return 0; }
    }
    glLinkProgram(program);
    GLint linked{};
    glGetProgramiv(program, GL_LINK_STATUS, &linked);
    if (!linked) { glDeleteProgram(program); return 0; }
    return program;
}

bool PrepareGL(Handles& g, const stage::Library& media)
{
    UploadState saved;
    GLint profile{}, maxTexture{}, renderbuffer{};
    glGetIntegerv(GL_CONTEXT_PROFILE_MASK, &profile);
    g.compatibility = (profile & GL_CONTEXT_COMPATIBILITY_PROFILE_BIT) != 0;
    glGetIntegerv(GL_MAX_TEXTURE_SIZE, &maxTexture);
    if (media.width < 1 || media.height < 1 || media.width > maxTexture || media.height > maxTexture ||
        media.rgba.size() != std::uint64_t(media.width) * media.height * 4)
    {
        counts.reason = "atlas";
        return false;
    }
    counts.reason = "shader";
    g.scene = Link(SceneVertex, SceneFragment);
    g.post = Link(PostVertex, PostFragment);
    if (!g.scene || !g.post) return false;
    glUseProgram(g.scene);
    glUniform1i(glGetUniformLocation(g.scene, "atlas"), 0);
    glUseProgram(g.post);
    glUniform1i(glGetUniformLocation(g.post, "image"), 0);
    glUniform1i(glGetUniformLocation(g.post, "halo"), 1);
    g.pass = glGetUniformLocation(g.post, "pass");
    g.fit = glGetUniformLocation(g.post, "fit");
    if (g.pass < 0 || g.fit < 0) return false;

    counts.reason = "vertices";
    glGenVertexArrays(1, &g.vao);
    glGenBuffers(1, &g.vbo);
    if (!g.vao || !g.vbo) return false;
    glBindVertexArray(g.vao);
    glBindBuffer(GL_ARRAY_BUFFER, g.vbo);
    using V = stage::Vertex;
    static_assert(sizeof(V) == sizeof(float) * 10);
    glBufferData(GL_ARRAY_BUFFER, sizeof(V) * stage::MaxVertices, nullptr, GL_STREAM_DRAW);
    GLint bytes{};
    glGetBufferParameteriv(GL_ARRAY_BUFFER, GL_BUFFER_SIZE, &bytes);
    if (bytes != sizeof(V) * stage::MaxVertices) return false;
    for (GLuint n = 0; n < 3; ++n) glEnableVertexAttribArray(n);
    glVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, sizeof(V), nullptr);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(V), reinterpret_cast<void*>(offsetof(V, u)));
    glVertexAttribPointer(2, 4, GL_FLOAT, GL_FALSE, sizeof(V), reinterpret_cast<void*>(offsetof(V, r)));

    counts.reason = "texture";
    glGenTextures(4, g.texture);
    for (int i = 0; i < 4; ++i)
    {
        const int w = i == 3 ? media.width : i ? BW : W;
        const int h = i == 3 ? media.height : i ? BH : H;
        if (!g.texture[i]) return false;
        glBindTexture(GL_TEXTURE_2D, g.texture[i]);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        if (i == 3) glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, media.rgba.data());
        else glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB16F, w, h, 0, GL_RGB, GL_FLOAT, nullptr);
        GLint allocated{};
        glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_WIDTH, &allocated);
        if (allocated != w) return false;
    }
    counts.reason = "framebuffer";
    glGetIntegerv(GL_RENDERBUFFER_BINDING, &renderbuffer);
    glGenRenderbuffers(1, &g.depth);
    if (!g.depth) return false;
    glBindRenderbuffer(GL_RENDERBUFFER, g.depth);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, W, H);
    glBindRenderbuffer(GL_RENDERBUFFER, renderbuffer);
    GLint host{};
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &host);
    glGenFramebuffers(3, g.fbo);
    for (int i = 0; i < 3; ++i)
    {
        if (!g.fbo[i]) { glBindFramebuffer(GL_DRAW_FRAMEBUFFER, host); return false; }
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, g.fbo[i]);
        glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, g.texture[i], 0);
        if (!i) glFramebufferRenderbuffer(GL_DRAW_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, g.depth);
        glDrawBuffer(GL_COLOR_ATTACHMENT0);
        if (glCheckFramebufferStatus(GL_DRAW_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
        {
            glBindFramebuffer(GL_DRAW_FRAMEBUFFER, host);
            return false;
        }
    }
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, host);
    return true;
}

struct Generation
{
    std::uint64_t value{};
    DWORD thread{};
    HGLRC context{};
} loading;
std::uint64_t generation = 1;

bool Current() noexcept
{
    return loading.value == generation && loading.thread == GetCurrentThreadId() &&
        loading.context == wglGetCurrentContext() && ResourceReadsAllowed() && ResourceContentReadsAllowed();
}

bool Build(Pipeline& next)
{
    if (!EnsureGraphics() || !GLEW_VERSION_3_3 || !Current()) return false;
    next.thread = loading.thread;
    next.gpu.context = loading.context;
    counts.reason = "media";
    const auto read = [](const char* path) -> std::vector<std::byte> {
        if (!Current()) return {};
        auto file = ReadResource(path);
        if (!Current()) return {};
        return file;
    };
    if (!stage::Load(next.media, read) || !Current()) return false;
    next.list = std::make_unique_for_overwrite<stage::DrawList>();
    if (!PrepareGL(next.gpu, next.media) || !Current()) return false;
    // The UV table, model geometry and atlas dimensions remain CPU-side.
    std::vector<std::uint8_t>().swap(next.media.rgba);
    return true;
}

bool Submit(const Handles& g, const stage::DrawList& list, scenario::custom::ActionHudRect bounds,
    int width, int height) noexcept
{
    const TargetState state(g.compatibility);
    const auto& vp = state.viewport;
    if (vp[2] <= 0 || vp[3] <= 0) return false;
    // Use both edges to avoid one-pixel seams when the host scales the HUD.
    const auto x = [=](int q) { return vp[0] + (q * vp[2] + width / 2) / width; };
    const auto y = [=](int q) { return vp[1] + vp[3] - (q * vp[3] + height / 2) / height; };
    const int left = x(bounds.x), bottom = y(bounds.Bottom());
    const int w = x(bounds.Right()) - left, h = y(bounds.y) - bottom;
    if (w <= 0 || h <= 0) return false;

    glBindVertexArray(g.vao);
    glBindBuffer(GL_ARRAY_BUFFER, g.vbo);
    const auto size = GLsizeiptr(sizeof(stage::Vertex) * list.count);
    auto* data = glMapBufferRange(GL_ARRAY_BUFFER, 0, size, GL_MAP_WRITE_BIT | GL_MAP_INVALIDATE_BUFFER_BIT);
    if (!data) return false;
    std::memcpy(data, list.triangles, size);
    if (!glUnmapBuffer(GL_ARRAY_BUFFER)) return false;

    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, g.fbo[0]);
    glViewport(0, 0, W, H);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    glDepthMask(GL_TRUE);
    glDisablei(GL_BLEND, 0);
    constexpr GLfloat black[] = {.0012f, .0028f, .0057f, 1};
    constexpr GLfloat depth = 1;
    glClearBufferfv(GL_COLOR, 0, black);
    glClearBufferfv(GL_DEPTH, 0, &depth);
    glUseProgram(g.scene);
    glBindTexture(GL_TEXTURE_2D, g.texture[3]);
    if (list.solid) glDrawArrays(GL_TRIANGLES, 0, list.solid);
    glDepthMask(GL_FALSE);
    if (list.count > list.solid)
    {
        glEnablei(GL_BLEND, 0);
        Blend(GL_ONE, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA, GL_FUNC_ADD, GL_FUNC_ADD);
        glDrawArrays(GL_TRIANGLES, list.solid, list.count - list.solid);
        glDisablei(GL_BLEND, 0);
    }
    glDisable(GL_DEPTH_TEST);
    glUseProgram(g.post);
    glViewport(0, 0, BW, BH);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, 0);
    glActiveTexture(GL_TEXTURE0);
    // 0 -> 1 downsample, 1 -> 2 horizontal, 2 -> 1 vertical.
    for (int i = 0; i < 3; ++i)
    {
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, g.fbo[i == 1 ? 2 : 1]);
        glBindTexture(GL_TEXTURE_2D, g.texture[i]);
        glUniform1i(g.pass, i);
        glDrawArrays(GL_TRIANGLES, 0, 3);
    }
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, state.framebuffer);
    glViewport(left, bottom, w, h);
    glBindTexture(GL_TEXTURE_2D, g.texture[0]);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, g.texture[1]);
    const float aspect = float(w * H) / float(h * W);
    const float sx = std::max(1.f, aspect), sy = std::max(1.f, 1.f / aspect);
    const float footprint = w < W || h < H ? .25f : 0;
    glUniform4f(g.fit, sx, sy, footprint * sx / w, footprint * sy / h);
    glUniform1i(g.pass, 3);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    return true;
}
} // namespace

bool WarmPreviewGraphics() noexcept
{
    if (!ResourceReadsAllowed() || !ResourceContentReadsAllowed() || loading.value ||
        !interfaces || (!interfaces->FileSystem && !interfaces->FileSystem_HL25)) return false;
    const auto current = wglGetCurrentContext();
    if (!current || (pipeline.thread && pipeline.thread != GetCurrentThreadId())) return false;
    if (pipeline.gpu.context == current) return pipeline.ready;
    Retire(current);
    loading = {generation, GetCurrentThreadId(), current};
    Pipeline next;
    counts.reason = "opengl";
    bool ok{};
    try { ok = Build(next); }
    catch (...) { counts.reason = "setup"; }
    const bool valid = Current();
    loading = {};
    if (!ok || !valid)
    {
        if (next.gpu.context && next.gpu.context == wglGetCurrentContext()) next.gpu.Destroy();
        if (valid)
        {
            // Do not reread a damaged asset every frame. The next VFS or
            // video invalidation starts a new generation and permits retry.
            pipeline.gpu.context = current;
            pipeline.thread = GetCurrentThreadId();
            ++counts.failures;
        }
        else counts.reason = "invalidated";
        return false;
    }
    pipeline = std::move(next);
    pipeline.ready = true;
    ++counts.warm;
    counts.reason = "ready";
    return true;
}

void ResetPreviewGraphics() noexcept
{
    if (pipeline.thread && pipeline.thread != GetCurrentThreadId()) return;
    ++generation;
    Retire(wglGetCurrentContext());
    counts.reason = "reset";
    ++counts.resets;
}

bool DrawPreviewGraphics(int id, float seconds, const scenario::enchant::Style& style,
    scenario::custom::ActionHudRect bounds, int width, int height) noexcept
{
    if (!scenario::enchant::ValidId(id) || !(seconds >= 0 && seconds < Playback::Duration) ||
        width <= 0 || height <= 0 || width > 16384 || height > 16384 ||
        bounds.width <= 0 || bounds.height <= 0 || bounds.x < 0 || bounds.y < 0 ||
        bounds.width > width - bounds.x || bounds.height > height - bounds.y) return false;
    if (!pipeline.ready || !ResourceReadsAllowed() || pipeline.thread != GetCurrentThreadId() ||
        pipeline.gpu.context != wglGetCurrentContext())
    {
        ++counts.fallback;
        return false;
    }
    auto& list = *pipeline.list;
    list.solid = list.count = 0;
    if (!stage::Compose(list, pipeline.media, id, seconds, style.primary, style.secondary) ||
        list.count <= 0 || list.count > stage::MaxVertices || list.solid < 0 ||
        list.solid > list.count || list.count % 3 || list.solid % 3)
    {
        ++counts.fallback;
        counts.reason = "geometry";
        return false;
    }
    if (!Submit(pipeline.gpu, list, bounds, width, height))
    {
        ++counts.fallback;
        counts.reason = "submit";
        return false;
    }
    counts.reason = "ready";
    counts.lastVertices = list.count;
    ++counts.frames;
    return true;
}

void PreviewGraphicsDiagnostics(std::ostream& out)
{
    out << "enchantPreviewGL ready=" << pipeline.ready << " state=" << counts.reason
        << " generation=" << generation << " warm=" << counts.warm << " frames=" << counts.frames
        << " fallback=" << counts.fallback << " failures=" << counts.failures << " resets=" << counts.resets
        << " sprites=" << pipeline.media.sprites.size() << " models=" << pipeline.media.models.size()
        << " atlas=" << pipeline.media.width << 'x' << pipeline.media.height
        << " vertices=" << counts.lastVertices << '\n';
}
} // namespace csol::client::preview
