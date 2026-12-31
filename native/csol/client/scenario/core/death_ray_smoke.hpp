// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "../../assets.hpp"
#include "studio_pixel_transfer.hpp"
#include <new>

namespace csol::client::ray_particles
{
// CSOL hw 378ED5AF enables GL_ALPHA_TEST before HUD_DrawTransparentTriangles.
// Core-profile TriAPI lacks that test. With ONE,ONE even white zero-alpha
// texels add light. Prepare an isolated copy with rejected texels blacked
// out at texel centers. Filtering still belongs to the host renderer.
struct SmokeMask
{
    HGLRC context{};
    GLuint texture{}, source{};
    const model_t* owner{};
    unsigned draws{};

    void Reset() noexcept
    {
        if (texture && context == wglGetCurrentContext()) glDeleteTextures(1, &texture);
        *this = {};
    }

    void Prepare(const model_t* sprite) noexcept
    {
        // smoke_ia.spr emits at 2 fps over .3 s. Only frame 0 is reachable.
        constexpr int side = 128;
        const auto* frame = SpriteFrameAt(sprite, 0);
        const auto current = wglGetCurrentContext();
        if (texture && current == context && sprite == owner && frame &&
            GLuint(frame->texture) == source) return;
        Reset();
        if (!current || !frame || !frame->texture || frame->width != side || frame->height != side ||
            !EnsureGraphics() || !glGetTextureImage || !glGetTextureLevelParameteriv ||
            !glCreateTextures || !glTextureStorage2D || !glTextureParameteri || !glTextureSubImage2D ||
            !glBindTextureUnit || !glIsTexture(frame->texture)) return;
        GLint width{}, height{};
        glGetTextureLevelParameteriv(frame->texture, 0, GL_TEXTURE_WIDTH, &width);
        glGetTextureLevelParameteriv(frame->texture, 0, GL_TEXTURE_HEIGHT, &height);
        if (width <= 0 || width > side || height <= 0 || height > side) return;
        const int count = width * height;
        std::unique_ptr<GLuint[]> pixels(new (std::nothrow) GLuint[count]{});
        if (!pixels) return;
        {
            PixelTransfer pack(GL_PIXEL_PACK_BUFFER, GL_PIXEL_PACK_BUFFER_BINDING, PackFields);
            glGetTextureImage(frame->texture, 0, GL_RGBA, GL_UNSIGNED_BYTE,
                GLsizei(count * sizeof(GLuint)), pixels.get());
        }
        const auto* cutoff = engine.pfnGetCvarPointer ? engine.pfnGetCvarPointer("gl_alphamin") : nullptr;
        // hw 37892D46 GL_GREATER, 38305DD0 default. Vertex alpha is 1 in mode 5.
        const float threshold = cutoff ? cutoff->value : .25f;
        for (int i = 0; i < count; ++i)
            if (!((pixels[i] >> 24) / 255.f > threshold)) pixels[i] = 0;

        glCreateTextures(GL_TEXTURE_2D, 1, &texture);
        if (!texture) return;
        context = current;
        glTextureStorage2D(texture, 1, GL_RGBA8, width, height);
        GLint allocated{};
        glGetTextureLevelParameteriv(texture, 0, GL_TEXTURE_WIDTH, &allocated);
        if (allocated != width) { Reset(); return; }
        glTextureParameteri(texture, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTextureParameteri(texture, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        PixelTransfer unpack(GL_PIXEL_UNPACK_BUFFER, GL_PIXEL_UNPACK_BUFFER_BINDING, UnpackFields);
        glTextureSubImage2D(texture, 0, 0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, pixels.get());
        owner = sprite;
        source = frame->texture;
    }
};
inline SmokeMask smokeMask;

// SpriteTexture has bound frame 0. Scope the override around Begin/End
// without changing the engine texture cache or the active texture unit.
struct SmokeBinding
{
    GLuint restore{};
    void Bind(const model_t* sprite) noexcept
    {
        if (!smokeMask.texture || sprite != smokeMask.owner) return;
        glBindTextureUnit(0, smokeMask.texture);
        restore = smokeMask.source;
        ++smokeMask.draws;
    }
    ~SmokeBinding()
    {
        if (restore) glBindTextureUnit(0, restore);
    }
};
}
