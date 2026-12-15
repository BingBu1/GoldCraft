// SPDX-License-Identifier: GPL-3.0-or-later
#include "gl_local.h"
#include <goldcraft/sprite_batch.hpp>
#include <GLFW/glfw3.h>
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <string>

namespace {
void check(bool result, int line) {
    if (!result) {
        std::fprintf(stderr, "Sprite batch test failed at line %d\n", line);
        std::exit(1);
    }
}
#define CHECK(expression) check((expression), __LINE__)

static_assert(goldcraft::supportsSpriteBatch("#version 430\r\n#define GOLDCRAFT_SPRITE_BATCH_ABI 1\r\n"));
static_assert(goldcraft::supportsSpriteBatch("#define GOLDCRAFT_SPRITE_BATCH_ABI 1"));
static_assert(!goldcraft::supportsSpriteBatch("#version 430\n"));
static_assert(!goldcraft::supportsSpriteBatch("// #define GOLDCRAFT_SPRITE_BATCH_ABI 1\n"));
static_assert(!goldcraft::supportsSpriteBatch("#define GOLDCRAFT_SPRITE_BATCH_ABI 10\n"));
static_assert(!goldcraft::supportsSpriteBatch("#define GOLDCRAFT_SPRITE_BATCH_ABI 2\n"));

void checkCapacity() {
    using goldcraft::SpriteBatch;
    const goldcraft::SpriteInstance instance{};
    SpriteBatch outer;
    CHECK(!outer.append(instance, 0, 1));
    CHECK(!outer.append(instance, 1, 0));
    CHECK(outer.count() == 0);
    for (unsigned i = 1; i < SpriteBatch::textureCapacity; ++i)
        CHECK(outer.append(instance, i, i));
    // Both new textures must fit. A refusal must leave room for a different eighth texture.
    CHECK(!outer.append(instance, 8, 9));
    CHECK(outer.count() == 7 && outer.append(instance, 10, 4));
    CHECK(!outer.append(instance, 10, 9));
    CHECK(!outer.append(instance, 9, 10));
    CHECK(outer.append(instance, 1, 10));
    {
        SpriteBatch inner;
        CHECK(inner.count() == 0);
        for (unsigned i = 0; i < SpriteBatch::instanceCapacity; ++i)
            CHECK(inner.append(instance, 31, 31));
        CHECK(!inner.append(instance, 31, 31) && inner.count() == 32);
        // Abandon an unflushed list without affecting its caller.
    }
    CHECK(outer.count() == 9 && !outer.append(instance, 11, 12));
    outer.clear();
    CHECK(outer.append(instance, 11, 12) && outer.count() == 1);
    SpriteBatch next;
    CHECK(next.count() == 0);
}

GLuint binding(GLenum name) {
    GLint value{};
    glGetIntegerv(name, &value);
    return static_cast<GLuint>(value);
}

std::string read(const std::string& path) {
    std::ifstream stream(path, std::ios::binary);
    CHECK(stream.good());
    return {std::istreambuf_iterator<char>(stream), {}};
}

GLuint shader(GLenum type, const std::string& dir, bool stream, bool lerp) {
    const bool vertex = type == GL_VERTEX_SHADER;
    auto text = read(dir + "/sprite_shader." + (vertex ? "vert" : "frag") + ".glsl");
    CHECK(goldcraft::supportsSpriteBatch(text));
    const std::string include = "#include \"common.h\"";
    const auto version = text.find('\n');
    CHECK(version != std::string::npos && text.starts_with("#version 430"));
    std::string flags = vertex ? "#define IS_VERTEX_SHADER\n" : "#define IS_FRAGMENT_SHADER\n";
    flags += "#define ADDITIVE_BLEND_ENABLED\n#define PARALLEL_ENABLED\n"
        "#define GAMMA_BLEND_ENABLED\n#define ALPHA_TEST_ENABLED\n";
    if (stream) flags += "#define SPRITE_BATCH_ENABLED\n";
    if (lerp) flags += "#define LERP_ENABLED\n";
    text.insert(version + 1, flags);
    const auto includeAt = text.find(include);
    CHECK(includeAt != std::string::npos);
    text.replace(includeAt, include.size(), read(dir + "/common.h"));
    const auto id = glCreateShader(type);
    const char* source = text.c_str();
    glShaderSource(id, 1, &source, nullptr);
    glCompileShader(id);
    GLint ok{};
    glGetShaderiv(id, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char info[4096]{};
        glGetShaderInfoLog(id, sizeof(info), nullptr, info);
        std::fprintf(stderr, "%s\n", info);
    }
    CHECK(ok);
    return id;
}

GLuint program(const std::string& dir, bool stream, bool lerp) {
    const auto vs = shader(GL_VERTEX_SHADER, dir, stream, lerp);
    const auto fs = shader(GL_FRAGMENT_SHADER, dir, stream, lerp);
    const auto id = glCreateProgram();
    glAttachShader(id, vs);
    glAttachShader(id, fs);
    glLinkProgram(id);
    GLint ok{};
    glGetProgramiv(id, GL_LINK_STATUS, &ok);
    if (!ok) {
        char info[4096]{};
        glGetProgramInfoLog(id, sizeof(info), nullptr, info);
        std::fprintf(stderr, "%s\n", info);
    }
    CHECK(ok);
    glDeleteShader(vs);
    glDeleteShader(fs);
    return id;
}

constexpr int side = 96;
constexpr GLuint indices[]{0, 1, 2, 2, 3, 0};
using Pixel = std::array<GLubyte, 4>;
using Image = std::array<Pixel, side * side>;

Image screenshot() {
    Image result{};
    glReadPixels(0, 0, side, side, GL_RGBA, GL_UNSIGNED_BYTE, result.data());
    CHECK(glGetError() == GL_NO_ERROR);
    CHECK(std::any_of(result.begin(), result.end(), [](const Pixel& p) { return p[0] > 4; }));
    return result;
}

void setTexture(GLuint unit, GLuint name) {
    glActiveTexture(GL_TEXTURE0 + unit);
    glBindTexture(GL_TEXTURE_2D, name);
}

GLuint makeTexture(unsigned i) {
    GLuint name{};
    glGenTextures(1, &name);
    setTexture(0, name);
    std::array<Pixel, 64 * 64> data{};
    for (unsigned y = 0; y < 64; ++y)
        for (unsigned x = 0; x < 64; ++x) {
            data[y * 64 + x] = {GLubyte(9 + (x + i * 3) % 47),
                GLubyte(3 + (y + i * 5) % 31), GLubyte(7 + ((x ^ y) + i * 6) % 29),
                GLubyte((x / 16 + y / 16 + i) % 5 ? 255 : 0)};
        }
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 64, 64, 0, GL_RGBA, GL_UNSIGNED_BYTE, data.data());
    glGenerateMipmap(GL_TEXTURE_2D);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    return name;
}

struct Draw {
    goldcraft::SpriteInstance instance;
    GLuint current, previous;
};

void drawNative(const Draw& draw, GLuint prog, bool lerp) {
    const auto& in = draw.instance;
    glUniform4fv(glGetUniformLocation(prog, "in_up_down_left_right"), 1, in.bounds.data());
    glUniform4fv(glGetUniformLocation(prog, "in_color"), 1, in.color.data());
    glUniform3fv(glGetUniformLocation(prog, "in_origin"), 1, in.originScale.data());
    glUniform1f(glGetUniformLocation(prog, "in_scale"), in.originScale[3]);
    if (lerp) glUniform1f(glGetUniformLocation(prog, "in_lerp"), in.fraction);
    setTexture(0, draw.current);
    if (lerp) setTexture(1, draw.previous);
    glDrawElements(GL_TRIANGLES, 6, GL_UNSIGNED_INT, indices);
}

template <class Ubo>
GLuint makeUbo(const Ubo& data, unsigned binding) {
    GLuint handle{};
    glGenBuffers(1, &handle);
    glBindBuffer(GL_UNIFORM_BUFFER, handle);
    glBufferData(GL_UNIFORM_BUFFER, sizeof(data), &data, GL_STATIC_DRAW);
    glBindBufferBase(GL_UNIFORM_BUFFER, binding, handle);
    return handle;
}
}

int main(int argc, char** argv) {
    CHECK(argc == 2);
    checkCapacity();
    if (!glfwInit()) return 2;
    glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 4);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 5);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_COMPAT_PROFILE);
    auto window = glfwCreateWindow(side, side, "Sprite batch test", nullptr, nullptr);
    if (!window) { glfwTerminate(); return 2; }
    glfwMakeContextCurrent(window);
    CHECK(glewInit() == GLEW_OK);
    glViewport(0, 0, side, side);
    glDisable(GL_DITHER);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE);
    camera_ubo_t camera{};
    camera.numViews = 1;
    auto& view = camera.views[0];
    for (unsigned i = 0; i < 4; ++i) view.worldMatrix[i][i] = view.projMatrix[i][i] = 1;
    view.vright_znear[0] = 1;
    view.vup_zfar[1] = 1;
    view.vpn[2] = 1;
    scene_ubo_t scene{};
    scene.v_gamma = 2.2f;
    scene.v_texgamma = 1.9f;
    const GLuint uniforms[]{makeUbo(scene, BINDING_POINT_SCENE_UBO), makeUbo(camera, BINDING_POINT_CAMERA_UBO)};
    std::array<GLuint, 13> textures{};
    for (unsigned i = 0; i < textures.size(); ++i) textures[i] = makeTexture(i);
    GLuint empty{}, previous{}, priorBuffer{};
    glGenVertexArrays(1, &empty);
    glGenVertexArrays(1, &previous);
    glGenBuffers(1, &priorBuffer);

    constexpr auto below = goldcraft::SpriteBatch::firstTextureUnit - 1;
    constexpr auto above = goldcraft::SpriteBatch::firstTextureUnit + goldcraft::SpriteBatch::textureCapacity;
    const bool hasAbove = binding(GL_MAX_COMBINED_TEXTURE_IMAGE_UNITS) > above;
    setTexture(below, textures[2]);
    if (hasAbove) setTexture(above, textures[3]);
    goldcraft::SpriteBatch::Stream stream;
    goldcraft::SpriteBatch batch;
    unsigned comparisons{}, submissions{};
    for (bool lerp : {false, true}) {
        const auto native = program(argv[1], false, lerp);
        const auto streamed = program(argv[1], true, lerp);
        for (unsigned cycle = 0; cycle < 3; ++cycle) {
            CHECK(!stream.ready() && batch.count() == 0);
            glBindVertexArray(previous);
            glBindBuffer(GL_ARRAY_BUFFER, priorBuffer);
            glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, priorBuffer);
            CHECK(stream.init() && stream.init());
            CHECK(binding(GL_VERTEX_ARRAY_BINDING) == previous);
            CHECK(binding(GL_ELEMENT_ARRAY_BUFFER_BINDING) == priorBuffer);
            CHECK(binding(GL_ARRAY_BUFFER_BINDING) == priorBuffer);
            stream.submit(batch);
            CHECK(binding(GL_VERTEX_ARRAY_BINDING) == previous && glGetError() == GL_NO_ERROR);

            for (float scale : {.13f, .47f, .92f, 1.61f}) {
                std::array<Draw, 59> draws{};
                for (unsigned i = 0; i < draws.size(); ++i) {
                    const auto slot = (cycle ? (2 * i + i / 9) : (i < 34 ? 2 : i)) % textures.size();
                    draws[i] = {{ { .78f, -.63f, -.62f, .57f },
                        {.1f * (i % 6 + 1), .23f, .31f, 1.0f},
                        {.21f * float(int(i % 11) - 5), .16f * float(int(i % 9) - 4), 0.f, scale},
                        float(i % 9) / 8.0f, 0, 0}, textures[slot],
                        textures[lerp ? (slot + i % 5) % textures.size() : slot] };
                }
                glClear(GL_COLOR_BUFFER_BIT);
                glBindVertexArray(empty);
                glUseProgram(native);
                for (const auto& item : draws) drawNative(item, native, lerp);
                const auto expected = screenshot();

                glClear(GL_COLOR_BUFFER_BIT);
                glUseProgram(streamed);
                const auto flush = [&] {
                    CHECK(batch.count() > 0);
                    const auto active = binding(GL_ACTIVE_TEXTURE);
                    stream.submit(batch);
                    CHECK(binding(GL_ACTIVE_TEXTURE) == active);
                    CHECK(binding(GL_ARRAY_BUFFER_BINDING) == priorBuffer);
                    CHECK(binding(GL_CURRENT_PROGRAM) == streamed);
                    batch.clear();
                    ++submissions;
                };
                for (const auto& item : draws) {
                    if (!batch.append(item.instance, item.current, item.previous)) {
                        flush();
                        CHECK(batch.append(item.instance, item.current, item.previous));
                    }
                }
                if (batch.count()) flush();
                CHECK(screenshot() == expected);
                for (unsigned i = 0; i < goldcraft::SpriteBatch::textureCapacity; ++i) {
                    glActiveTexture(GL_TEXTURE0 + goldcraft::SpriteBatch::firstTextureUnit + i);
                    CHECK(binding(GL_TEXTURE_BINDING_2D) == 0);
                }
                glActiveTexture(GL_TEXTURE0);
                CHECK(binding(GL_TEXTURE_BINDING_2D) == draws.back().current);
                if (lerp) {
                    glActiveTexture(GL_TEXTURE1);
                    CHECK(binding(GL_TEXTURE_BINDING_2D) == draws.back().previous);
                }
                glActiveTexture(GL_TEXTURE0 + below);
                CHECK(binding(GL_TEXTURE_BINDING_2D) == textures[2]);
                if (hasAbove) {
                    glActiveTexture(GL_TEXTURE0 + above);
                    CHECK(binding(GL_TEXTURE_BINDING_2D) == textures[3]);
                }
                ++comparisons;
            }
            const auto vao = binding(GL_VERTEX_ARRAY_BINDING);
            const auto elements = binding(GL_ELEMENT_ARRAY_BUFFER_BINDING);
            glBindVertexArray(previous);
            stream.shutdown();
            stream.shutdown();
            CHECK(!glIsBuffer(elements) && !glIsVertexArray(vao));
            CHECK(binding(GL_VERTEX_ARRAY_BINDING) == previous);
            CHECK(binding(GL_ELEMENT_ARRAY_BUFFER_BINDING) == priorBuffer);
        }
        glUseProgram(0);
        glDeleteProgram(native);
        glDeleteProgram(streamed);
    }
    glBindVertexArray(0);
    glDeleteVertexArrays(1, &empty);
    glDeleteVertexArrays(1, &previous);
    glDeleteBuffers(1, &priorBuffer);
    glDeleteBuffers(2, uniforms);
    glDeleteTextures(static_cast<GLsizei>(textures.size()), textures.data());
    CHECK(glGetError() == GL_NO_ERROR);
    std::printf("GL %s, %u original shader pixel matches, %u instanced batches, six reset passes\n",
                glGetString(GL_VERSION), comparisons, submissions);
    glfwDestroyWindow(window);
    glfwTerminate();
}
