// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <GL/glew.h>
#include <array>
#include <cstddef>
#include <string_view>

namespace goldcraft {

struct SpriteInstance {
    std::array<GLfloat, 4> bounds, color, originScale;
    GLfloat fraction;
    GLuint current, previous;
};

// The shader pair must both advertise the exact layout. Old resource packs
// continue to use the renderer's uniform-based path.
constexpr bool supportsSpriteBatch(std::string_view source) {
    constexpr std::string_view marker = "#define GOLDCRAFT_SPRITE_BATCH_ABI 1";
    while (!source.empty()) {
        const auto end = source.find('\n');
        auto line = source.substr(0, end);
        if (line.ends_with('\r')) line.remove_suffix(1);
        if (line == marker) return true;
        if (end == std::string_view::npos) break;
        source.remove_prefix(end + 1);
    }
    return false;
}

// One queue per transparent list. Only the populated prefixes are read.
class SpriteBatch {
public:
    static constexpr unsigned instanceCapacity = 32;
    static constexpr unsigned textureCapacity = 8;
    // Dedicated to the sprite pass. The legacy renderer uses units 0–15.
    static constexpr GLuint firstTextureUnit = 16;

    SpriteBatch() = default;
    SpriteBatch(const SpriteBatch&) = delete;
    SpriteBatch& operator=(const SpriteBatch&) = delete;

    class Stream;
    unsigned count() const { return count_; }
    void clear() { count_ = textureCount_ = 0; }

    [[nodiscard]] bool append(SpriteInstance instance, GLuint current, GLuint previous) {
        if (!current || !previous || count_ == instanceCapacity) return false;
        const unsigned currentSlot = slot(current);
        const unsigned previousSlot = previous == current ? currentSlot : slot(previous);
        const bool newCurrent = currentSlot == textureCount_;
        const bool newPrevious = previous != current && previousSlot == textureCount_;
        if (textureCount_ + newCurrent + newPrevious > textureCapacity) return false;
        if (newCurrent) textures_[textureCount_++] = current;
        instance.current = currentSlot;
        instance.previous = previousSlot;
        if (newPrevious) {
            instance.previous = textureCount_;
            textures_[textureCount_++] = previous;
        }
        data_[count_++] = instance;
        return true;
    }

private:
    unsigned slot(GLuint texture) const {
        unsigned index = 0;
        while (index < textureCount_ && textures_[index] != texture) ++index;
        return index;
    }

    std::array<SpriteInstance, instanceCapacity> data_;
    std::array<GLuint, textureCapacity> textures_;
    unsigned count_{}, textureCount_{};
};

// Only the render thread's GL objects outlive a transparent list.
class SpriteBatch::Stream {
public:
    Stream() = default;
    Stream(const Stream&) = delete;
    Stream& operator=(const Stream&) = delete;

    bool init() {
        if (vao_) return true;
        if (!glBindTextures || !glNamedBufferData) return false;
        GLint available{};
        glGetIntegerv(GL_MAX_COMBINED_TEXTURE_IMAGE_UNITS, &available);
        if (available < static_cast<GLint>(firstTextureUnit + textureCapacity)) return false;
        GLint oldVao{}, oldBuffer{};
        glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &oldVao);
        glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &oldBuffer);
        glGenVertexArrays(1, &vao_);
        glGenBuffers(1, &elements_);
        glGenBuffers(1, &instances_);
        if (!vao_ || !elements_ || !instances_) {
            shutdown();
            return false;
        }

        glBindVertexArray(vao_);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, elements_);
        constexpr GLuint indices[]{0, 1, 2, 2, 3, 0};
        glBufferData(GL_ELEMENT_ARRAY_BUFFER, sizeof(indices), indices, GL_STATIC_DRAW);
        GLint elementBytes{};
        glGetBufferParameteriv(GL_ELEMENT_ARRAY_BUFFER, GL_BUFFER_SIZE, &elementBytes);

        glBindBuffer(GL_ARRAY_BUFFER, instances_);
        glBufferData(GL_ARRAY_BUFFER, sizeof(SpriteBatch::data_), nullptr, GL_STREAM_DRAW);
        GLint instanceBytes{};
        glGetBufferParameteriv(GL_ARRAY_BUFFER, GL_BUFFER_SIZE, &instanceBytes);

        const auto floatAttribute = [](GLuint index, GLint count, std::size_t offset) {
            glVertexAttribPointer(index, count, GL_FLOAT, GL_FALSE, sizeof(SpriteInstance),
                                  reinterpret_cast<const void*>(offset));
            glEnableVertexAttribArray(index);
            glVertexAttribDivisor(index, 1);
        };
        floatAttribute(0, 4, offsetof(SpriteInstance, bounds));
        floatAttribute(1, 4, offsetof(SpriteInstance, color));
        floatAttribute(2, 4, offsetof(SpriteInstance, originScale));
        floatAttribute(3, 1, offsetof(SpriteInstance, fraction));
        glVertexAttribIPointer(4, 2, GL_UNSIGNED_INT, sizeof(SpriteInstance),
                              reinterpret_cast<const void*>(offsetof(SpriteInstance, current)));
        glEnableVertexAttribArray(4);
        glVertexAttribDivisor(4, 1);
        glBindVertexArray(static_cast<GLuint>(oldVao));
        glBindBuffer(GL_ARRAY_BUFFER, static_cast<GLuint>(oldBuffer));
        if (elementBytes == sizeof(indices) && instanceBytes == sizeof(SpriteBatch::data_)) return true;
        shutdown();
        return false;
    }

    void shutdown() {
        if (vao_) glDeleteVertexArrays(1, &vao_);
        if (elements_) glDeleteBuffers(1, &elements_);
        if (instances_) glDeleteBuffers(1, &instances_);
        vao_ = elements_ = instances_ = 0;
    }

    bool ready() const { return vao_ != 0; }

    // The owning pass sets program, blending and stencil and restores its
    // conventional VAO afterward. Dedicated texture units are scoped here.
    void submit(const SpriteBatch& batch) const {
        if (!batch.count_) return;
        glNamedBufferData(instances_, batch.count_ * sizeof(SpriteInstance), batch.data_.data(), GL_STREAM_DRAW);
        glBindTextures(firstTextureUnit, static_cast<GLsizei>(batch.textureCount_), batch.textures_.data());
        glBindVertexArray(vao_);
        glDrawElementsInstanced(GL_TRIANGLES, 6, GL_UNSIGNED_INT, nullptr, static_cast<GLsizei>(batch.count_));
        glBindTextures(firstTextureUnit, static_cast<GLsizei>(batch.textureCount_), nullptr);
    }

private:
    GLuint vao_{}, elements_{}, instances_{};
};

static_assert(offsetof(SpriteInstance, previous) == offsetof(SpriteInstance, current) + sizeof(GLuint));

} // namespace goldcraft
