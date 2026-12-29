// SPDX-License-Identifier: GPL-3.0-or-later
// Hidden real-GL regression. Run from the project root with an optional
// path to a local models directory. Neither assets nor a game are bundled.
#define main ShadowFixtureMain
#include "../../external/MetaHookSv-20261007/Plugins/Renderer/tests/studio_shadow_face_gl_tests.cpp"
#undef main
#undef min
#undef max
#include <IMetaRendererStudioEnchant.h>
#include <IMetaRendererStudioStain.h>
#include "../../native/csol/client/scenario/core/enchant_glint.hpp"
#include <cstdlib>
#include <cstring>
#include <string_view>

namespace
{
namespace wire = csol::scenario::enchant;
namespace glint = csol::client::glint;
constexpr int Width = 128;
constexpr int Count = Width * Width * 3;
constexpr int Fibre = MetaRendererStudioEnchantTextureUnit;
constexpr int Blood = MetaRendererStudioStainTextureUnit;
const auto Shared = std::string(goldcraft::studio_stain::Shader) + goldcraft::studio_enchant::Shader;

GLuint SceneShader()
{
    // Compile the actual custom model shaders embedded in the CSOL client.
    const auto source = ReadPath("native/csol/client/scene.cpp");
    auto segment = [&](std::string marker)
    {
        auto begin = source.find(marker);
        Check(begin != std::string::npos, "CSOL shader prefix");
        begin += marker.size();
        const auto end = source.find(")\";", begin);
        Check(end != std::string::npos, "CSOL shader suffix");
        return source.substr(begin, end - begin);
    };
    const GLuint program = glCreateProgram();
    auto compile = [&](GLenum type, const std::string& code)
    {
        const auto shader = glCreateShader(type);
        const char* text = code.c_str();
        glShaderSource(shader, 1, &text, nullptr);
        glCompileShader(shader);
        GLint ok{};
        glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
        if (!ok)
        {
            char log[4096]{};
            glGetShaderInfoLog(shader, sizeof(log), nullptr, log);
            std::fprintf(stderr, "CSOL shader %u %s\n", type, log);
        }
        Check(ok != 0, "CSOL shader compiles");
        glAttachShader(program, shader);
        glDeleteShader(shader);
    };
    compile(GL_VERTEX_SHADER, segment("const char* vs=R\"("));
    compile(GL_FRAGMENT_SHADER, "#version 330 core\n" + Shared + segment("goldcraft::studio_enchant::Shader + R\"("));
    glLinkProgram(program);
    GLint ok{};
    glGetProgramiv(program, GL_LINK_STATUS, &ok);
    Check(ok != 0, "CSOL shader links");
    glUseProgram(program);
    auto u = [&](const char* key) { return glGetUniformLocation(program, key); };
    glUniform1i(u("diffuse"), 0);
    glUniform1i(u("environmentMap"), 1);
    glUniform1i(u("stainTexture"), Blood);
    glUniform1i(u("studioEnchantTex"), Fibre);
    constexpr GLfloat identity[]{1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
    glUniform4fv(u("bones"), 3, identity);
    glUniformMatrix4fv(u("world"), 1, GL_FALSE, identity);
    glUniformMatrix4fv(u("projection"), 1, GL_FALSE, identity);
    glUniform3f(u("light"), 0, 0, 1);
    glUniform3f(u("lightColor"), 1, 1, 1);
    glUniform3f(u("eye"), 0, 0, 4);
    glUniform4f(u("uvTransform"), 1, 1, 0, 0);
    glUniform4f(u("color"), 1, 1, 1, 1);
    glUniform2f(u("lightingSettings"), 0, 1.5f);
    return program;
}

struct Frame
{
    GLuint program;
    bool sceneShader, deferred;
    GLint params, coverage;
    Frame(GLuint id, bool custom, bool gbuffer) : program(id), sceneShader(custom), deferred(gbuffer)
    {
        params = glGetUniformLocation(id, "gcEnchant[0]");
        coverage = glGetUniformLocation(id, custom ? "stainUvTransform" : "r_surface_stain_uv");
        Check(params >= 0 && coverage >= 0, "both effect uniforms linked");
        GLint texture = -1;
        glGetUniformiv(id, glGetUniformLocation(id, "studioEnchantTex"), &texture);
        Check(texture == Fibre && texture != Blood, "independent texture units");
    }
    void Lighting(float ambient, bool gamma) const
    {
        glUseProgram(program);
        if (sceneShader)
        {
            glUniform1f(glGetUniformLocation(program, "ambient"), ambient);
            glUniform4f(glGetUniformLocation(program, "gammaSettings"), 2.2f, 2.f, 2.5f, gamma ? 1.f : 0.f);
        }
        else
        {
            studio.r_ambientlight = ambient;
            Upload(studioBuffer, studio);
        }
    }
    Pixels Draw(int id, int tier, float time, bool blood = false) const
    {
        glUseProgram(program);
        glUniform4f(coverage, blood ? 1.f : 0.f, 1, 0, 0);
        if (id)
        {
            const wire::Slot slot{id, std::min(4, tier), std::max(0, tier - 3)};
            const auto style = wire::DefaultStyle(id);
            float rows[5][4]{};
            glint::Prepare(rows, slot, {}, style, time * glint::Speed(slot, {}, style), time, 0);
            glUniform4fv(params, 5, rows[0]);
        }
        else glUniform4f(params, 0, 0, 0, 0);
        glDrawArrays(GL_TRIANGLES, 0, 6);
        Pixels result(Count);
        glReadBuffer(GL_COLOR_ATTACHMENT0);
        glReadPixels(0, 0, Width, Width, GL_RGB, GL_FLOAT, result.data());
        if (deferred)
        {
            Pixels light(Count);
            glReadBuffer(GL_COLOR_ATTACHMENT1);
            glReadPixels(0, 0, Width, Width, GL_RGB, GL_FLOAT, light.data());
            for (int i = 0; i < Count; ++i) result[i] *= light[i];
        }
        Check(glGetError() == GL_NO_ERROR, "production colour readback");
        return result;
    }
};

struct Difference { float mean{}, maximum{}; };
Difference CompareRgb(const Pixels& a, const Pixels& b)
{
    Difference out{};
    double sum{};
    for (int i = 0; i < Count; ++i)
    {
        const float delta = std::abs(a[i] - b[i]);
        if (!std::isfinite(delta)) { Check(false, "finite RGB channels"); std::exit(1); }
        out.maximum = std::max(out.maximum, delta);
        sum += delta;
    }
    out.mean = float(sum / Count);
    ++comparisons;
    return out;
}

void Material(const Frame& frame, std::string root, const char* model, const char* texture, bool excluded)
{
    const auto data = ReadPath(root + "/" + model);
    auto word = [&](size_t at)
    {
        std::uint32_t value;
        Check(at + sizeof(value) <= data.size(), "studio header bounds");
        std::memcpy(&value, data.data() + at, sizeof(value));
        return value;
    };
    Check(data.substr(0, 4) == "IDST" && word(4) == 10, "studio model v10");
    const unsigned count = word(180), offset = word(184);
    Check(count < 4096 && size_t(offset) + count * 80 <= data.size(), "studio material table bounds");
    for (unsigned i = 0; i < count; ++i)
    {
        const size_t pos = offset + i * 80;
        const std::string_view name{data.data() + pos, strnlen(data.data() + pos, 64)};
        if (name != texture) continue;
        const bool skip = glint::Arm(model, name) || glint::Effect(name);
        Check(skip == excluded, "real material filter");
        const unsigned w = word(pos + 68), h = word(pos + 72), start = word(pos + 76);
        const size_t palette = size_t(start) + w * size_t(h);
        Check(w > 0 && h > 0 && w <= 4096 && h <= 4096 && palette + 768 <= data.size(), "studio texture bounds");
        std::vector<unsigned char> rgba(size_t(w) * h * 4, 255);
        for (size_t k = 0; k < size_t(w) * h; ++k)
            std::memcpy(rgba.data() + k * 4, data.data() + palette + 3 * std::uint8_t(data[start + k]), 3);
        const auto diffuse = Texture2D(w, h, rgba);
        const auto clean = frame.Draw(0, 0, 0);
        const auto enchanted = frame.Draw(skip ? 0 : 2, 4, .44f);
        const auto delta = CompareRgb(clean, enchanted);
        Check(excluded ? delta.maximum == 0 : delta.mean > .005f, "expected material pixel changes");
        Check(CompareRgb(clean, frame.Draw(0, 0, 0)).maximum == 0, "next material clean");
        glDeleteTextures(1, &diffuse);
        return;
    }
    Check(false, "material present");
}

void RunEffects(const char* models)
{
    glViewport(0, 0, Width, Width);
    glGenVertexArrays(1, &vao);
    glGenBuffers(1, &vbo);
    SetupMesh({{{-1,-1,0},{0,0}},{{1,-1,0},{1,0}},{{1,1,0},{1,1}},
        {{-1,-1,0},{0,0}},{{1,1,0},{1,1}},{{-1,1,0},{0,1}}});
    glEnableVertexAttribArray(STUDIO_VA_POSITION);
    glVertexAttribPointer(STUDIO_VA_POSITION, 3, GL_FLOAT, GL_FALSE, sizeof(Vertex), reinterpret_cast<void*>(offsetof(Vertex, position)));
    glEnableVertexAttribArray(STUDIO_VA_TEXCOORD);
    glVertexAttribPointer(STUDIO_VA_TEXCOORD, 2, GL_FLOAT, GL_FALSE, sizeof(Vertex), reinterpret_cast<void*>(offsetof(Vertex, uv)));
    glVertexAttribI4i(STUDIO_VA_PACKEDBONE, 0, 0, 0, 0);
    glVertexAttrib3f(STUDIO_VA_NORMAL, 0, 0, 1);
    glVertexAttrib3f(STUDIO_VA_SMOOTHNORMAL, 0, 0, 1);
    glVertexAttrib3f(STUDIO_VA_TANGENT, 1, 0, 0);
    glVertexAttrib3f(STUDIO_VA_BITANGENT, 0, 1, 0);
    glGenBuffers(1, &cameraBuffer); glBindBufferBase(GL_UNIFORM_BUFFER, BINDING_POINT_CAMERA_UBO, cameraBuffer);
    glGenBuffers(1, &sceneBuffer); glBindBufferBase(GL_UNIFORM_BUFFER, BINDING_POINT_SCENE_UBO, sceneBuffer);
    glGenBuffers(1, &studioBuffer); glBindBufferBase(GL_UNIFORM_BUFFER, BINDING_POINT_STUDIO_UBO, studioBuffer);
    glGenBuffers(1, &bonesBuffer); glBindBufferBase(GL_UNIFORM_BUFFER, BINDING_POINT_STUDIO_BONES_UBO, bonesBuffer);
    auto camera = Camera(false);
    camera.numViews = 1;
    camera.views[0].viewpos[2] = 4;
    Upload(cameraBuffer, camera);
    scene = {};
    scene.r_g = 1.f / 2.2f;
    scene.v_gamma = 2.2f;
    scene.v_lightgamma = 2.5f;
    scene.v_texgamma = 2.f;
    scene.v_lambert = 1.5f;
    scene.r_g3 = .125f;
    Upload(sceneBuffer, scene);
    Bones(false);
    GLuint fbo{}, targets[4]{};
    GLenum points[4]{};
    glGenFramebuffers(1, &fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glGenTextures(4, targets);
    for (unsigned i = 0; i < 4; ++i)
    {
        points[i] = GL_COLOR_ATTACHMENT0 + i;
        glBindTexture(GL_TEXTURE_2D, targets[i]);
        glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA16F, Width, Width);
        glFramebufferTexture2D(GL_FRAMEBUFFER, points[i], GL_TEXTURE_2D, targets[i], 0);
    }
    glDrawBuffers(4, points);
    Check(glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE, "half-float Studio targets");
    glActiveTexture(GL_TEXTURE0 + Blood);
    const auto blood = Texture2D(1, 1, {97, 9, 3, 220});
    glActiveTexture(GL_TEXTURE0 + Fibre);
    GLuint fibre{};
    glGenTextures(1, &fibre);
    glBindTexture(GL_TEXTURE_2D, fibre);
    glint::Pixels pixels{};
    glint::Fibres(pixels);
    glTexStorage2D(GL_TEXTURE_2D, 9, GL_R8, glint::Side, glint::Side);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, glint::Side, glint::Side, GL_RED, GL_UNSIGNED_BYTE, pixels.data());
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glGenerateMipmap(GL_TEXTURE_2D);
    glActiveTexture(GL_TEXTURE0);
    const auto dark = Texture2D(1, 1, {0, 0, 0, 255});
    const auto grey = Texture2D(1, 1, {61, 79, 98, 255});
    const Frame custom{SceneShader(), true, false};
    for (bool gamma : {true, false})
    {
        auto shader = [&](bool deferred)
        {
            std::string defines = gamma ? "#define GAMMA_BLEND_ENABLED\n" : "";
            if (deferred) defines += "#define GBUFFER_ENABLED\n";
            const auto fragment = defines + Shared;
            return Frame{Program(defines, nullptr, nullptr, &fragment), false, deferred};
        };
        const auto forward = shader(false), deferred = shader(true);
        for (int condition = 0; condition < 3; ++condition)
        {
            glBindTexture(GL_TEXTURE_2D, condition == 2 ? dark : grey);
            const float light = condition == 0 ? 255.f : 0.f;
            for (auto& frame : {custom, forward, deferred}) frame.Lighting(light, gamma);
            const auto clean = forward.Draw(0, 0, 0);
            const auto plain = custom.Draw(0, 0, 0);
            float meanMin = 1, worst = 0, mismatch = 0;
            for (int id = 1; id <= wire::Count; ++id)
            for (int tier = 1; tier <= 5; ++tier)
            {
                auto image = forward.Draw(id, tier, .34f);
                const auto change = CompareRgb(clean, image);
                const auto check = CompareRgb(image, deferred.Draw(id, tier, .34f));
                const auto scenePixels = custom.Draw(id, tier, .34f);
                const auto customChange = CompareRgb(plain, scenePixels);
                meanMin = std::min({meanMin, change.mean, customChange.mean});
                worst = std::max(worst, check.maximum);
                mismatch = std::max(mismatch, CompareRgb(scenePixels, image).maximum);
            }
            std::printf("gamma=%d condition=%d min mean delta=%.7g, forward/deferred max=%.7g, CSOL/forward max=%.7g\n",
                gamma, condition, meanMin, worst, mismatch);
            Check(meanMin > .0001f, "every style and level affects both Studio shaders");
            Check(worst < .004f, "deferred product matches forward, including unlit black albedo");
            Check(mismatch < .004f, "CSOL matches native Studio");
            for (auto& frame : {custom, forward, deferred})
            {
                const auto unstained = frame.Draw(1, 4, .36f);
                Check(CompareRgb(unstained, frame.Draw(1, 4, .57f)).mean > .001f, "flow across frames");
                Check(CompareRgb(unstained, frame.Draw(1, 4, .36f, true)).mean > .001f, "blood and fibres coexist");
                glVertexAttrib3f(STUDIO_VA_NORMAL, 1, 0, 0);
                Check(CompareRgb(unstained, frame.Draw(1, 4, .36f)).mean > .001f, "grazing view rim");
                glVertexAttrib3f(STUDIO_VA_NORMAL, 0, 0, 1);
            }
        }
        if (models && gamma)
        {
            for (auto& frame : {custom, forward, deferred})
            {
                frame.Lighting(255.f, gamma);
                Material(frame, models, "v_ak47.mdl", "forearm.bmp", false);
                Material(frame, models, "v_ak47.mdl", "view_glove.bmp", true);
                Material(frame, models, "v_ak47.mdl", "reticle.bmp", true);
                Material(frame, models, "v_balrog11.mdl", "balrog-11_v.bmp", false);
                Material(frame, models, "v_balrog11.mdl", "balrog-11_light.bmp", true);
                Material(frame, models, "v_balrog11.mdl", "CSO_HighQ_Hand__Long_512.BMP", true);
                Material(frame, models, "guest/cof/browning/v_browning.mdl", "test.bmp", true);
                Material(frame, models, "guest/cof/browning/v_browning.mdl", "slide.bmp", false);
            }
        }
        glDeleteProgram(forward.program);
        glDeleteProgram(deferred.program);
    }
    glUseProgram(0);
    glDeleteProgram(custom.program);
    glDeleteFramebuffers(1, &fbo);
    glDeleteTextures(4, targets);
    const GLuint textures[]{grey, dark, fibre, blood};
    glDeleteTextures(4, textures);
    const GLuint buffers[]{cameraBuffer, sceneBuffer, studioBuffer, bonesBuffer, vbo};
    glDeleteBuffers(5, buffers);
    glDeleteVertexArrays(1, &vao);
    Check(glGetError() == GL_NO_ERROR, "clean release");
}
}

int main(int argc, char** argv)
{
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    if (!glfwInit()) return 2;
    for (int profile : {GLFW_OPENGL_COMPAT_PROFILE, GLFW_OPENGL_CORE_PROFILE})
    {
        glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
        glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 4);
        glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
        glfwWindowHint(GLFW_OPENGL_PROFILE, profile);
        auto* window = glfwCreateWindow(Size, Size, "ammo enchant regression", nullptr, nullptr);
        if (!window) { glfwTerminate(); return 2; }
        glfwMakeContextCurrent(window);
        glewExperimental = GL_TRUE;
        if (glewInit() != GLEW_OK) { glfwDestroyWindow(window); glfwTerminate(); return 2; }
        while (glGetError() != GL_NO_ERROR) {}
        std::printf("%s / %s profile=%d materials=%s\n", glGetString(GL_RENDERER), glGetString(GL_VERSION),
            profile, argc > 1 ? "AK47 BALROG11 Browning" : "skipped");
        RunEffects(argc > 1 ? argv[1] : nullptr);
        glfwDestroyWindow(window);
    }
    glfwTerminate();
    std::printf("PASS %u checks, %u full RGB comparisons\n", checks, comparisons);
}
