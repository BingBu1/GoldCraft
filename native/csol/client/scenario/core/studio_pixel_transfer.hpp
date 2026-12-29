// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <GL/glew.h>
#include <array>

namespace csol::client
{
// Studio uploads can run between resource transfers. Preserve the host
// pixel transfer buffers and row layout while reading and uploading.
inline constexpr std::array<GLenum, 6> PackFields{GL_PACK_ALIGNMENT, GL_PACK_ROW_LENGTH,
    GL_PACK_SKIP_ROWS, GL_PACK_SKIP_PIXELS, GL_PACK_IMAGE_HEIGHT, GL_PACK_SKIP_IMAGES};
inline constexpr std::array<GLenum, 6> UnpackFields{GL_UNPACK_ALIGNMENT, GL_UNPACK_ROW_LENGTH,
    GL_UNPACK_SKIP_ROWS, GL_UNPACK_SKIP_PIXELS, GL_UNPACK_IMAGE_HEIGHT, GL_UNPACK_SKIP_IMAGES};

class PixelTransfer
{
public:
    PixelTransfer(GLenum target, GLenum binding, const std::array<GLenum, 6>& fields) noexcept :
        target_(target), fields_(fields)
    {
        glGetIntegerv(binding, &buffer_);
        glBindBuffer(target_, 0);
        for (std::size_t i = 0; i < fields_.size(); ++i)
        {
            glGetIntegerv(fields_[i], &values_[i]);
            glPixelStorei(fields_[i], i == 0 ? 1 : 0);
        }
    }

    ~PixelTransfer()
    {
        for (std::size_t i = 0; i < fields_.size(); ++i) glPixelStorei(fields_[i], values_[i]);
        glBindBuffer(target_, buffer_);
    }

private:
    GLenum target_;
    const std::array<GLenum, 6>& fields_;
    std::array<GLint, 6> values_{};
    GLint buffer_{};
};
}
