// Exercise the production persistent rings on a real GL context. Queue copies
// into independent storage so the CPU cannot mask an early reuse by reading
// back each tiny upload before the next one.
#include "gl_local.h"
#include <GLFW/glfw3.h>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace
{
[[noreturn]] void Fail(const char* expr, int line)
{
    std::fprintf(stderr, "ring GL test failed at line %d (%s)\n", line, expr);
    std::exit(1);
}
#define CHECK(x) do { if (!(x)) Fail(#x, __LINE__); } while (false)

cvar_t enabled{};
unsigned submitted{}, fences{}, warnings{};

void Warning(const char*, ...) { ++warnings; }
}

cvar_t* r_ring_frame_fence = &enabled;
cl_enginefunc_t gEngfuncs{};
IPMBRingBuffer* g_TriAPIVertexBuffer{};
IPMBRingBuffer* g_TriAPIIndexBuffer{};
IPMBRingBuffer* g_TexturedRectVertexBuffer{};
IPMBRingBuffer* g_FilledRectVertexBuffer{};
IPMBRingBuffer* g_RectInstanceBuffer{};
IPMBRingBuffer* g_RectIndexBuffer{};

double R_ProfileBegin() { return 0; }
void R_ProfileEnd(RProfileStage, double) {}
void R_ProfileRingFrame(double, unsigned buffers, unsigned syncs)
{
    submitted += buffers;
    fences += syncs;
}
GLuint GL_GenBuffer()
{
    GLuint buffer{};
    glGenBuffers(1, &buffer);
    return buffer;
}
void GL_DeleteBuffer(GLuint buffer) { glDeleteBuffers(1, &buffer); }
void GL_BindVAO(GLuint vao) { glBindVertexArray(vao); }

int main()
{
    if (!glfwInit()) return 2;
    glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 4);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 5);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_COMPAT_PROFILE);
    auto* window = glfwCreateWindow(32, 32, "Persistent buffer test", nullptr, nullptr);
    if (!window)
    {
        glfwTerminate();
        return 2;
    }
    glfwMakeContextCurrent(window);
    CHECK(glewInit() == GLEW_OK);
    while (glGetError() != GL_NO_ERROR) {}
    gEngfuncs.Con_Printf = Warning;
    std::array slots{&g_TriAPIVertexBuffer, &g_TriAPIIndexBuffer, &g_TexturedRectVertexBuffer,
                     &g_FilledRectVertexBuffer, &g_RectInstanceBuffer, &g_RectIndexBuffer};
    constexpr unsigned frames = 384;
    constexpr size_t capacity = 1024;
    constexpr size_t maxBytes = frames * 6 * 3 * 128;
    GLuint destination = GL_GenBuffer();
    glBindBuffer(GL_COPY_WRITE_BUFFER, destination);
    glBufferStorage(GL_COPY_WRITE_BUFFER, maxBytes, nullptr, 0);
    std::vector<unsigned char> expected;
    expected.reserve(maxBytes);
    unsigned copies{}, totalBuffers{}, totalSyncs{};

    // Alternate old/new ownership without forcing GPU completion at a switch.
    for (unsigned frame = 0; frame < frames; ++frame)
    {
        enabled.value = (frame / 37) % 3 == 0 ? 0.f : 1.f;
        submitted = fences = 0;
        unsigned active{};
        R_BeginRingBufferFrame();
        for (unsigned i = 0; i < slots.size(); ++i)
        {
            if ((i + frame) % 11 == 0) continue;
            auto& ring = *slots[i];
            if (!ring)
                ring = R_CreatePMBRingBuffer("test", capacity,
                    i == 1 || i == 5 ? GL_ELEMENT_ARRAY_BUFFER : GL_ARRAY_BUFFER);
            CHECK(ring && ring->GetGLBufferObject());
            ++active;
            glBindBuffer(GL_COPY_READ_BUFFER, ring->GetGLBufferObject());
            for (unsigned j = 0; j < 3; ++j)
            {
                const size_t count = 16 * (1 + (i * 17 + frame * 13 + j * 3) % 8);
                CPMBRingBufferAllocation span;
                CHECK(ring->Allocate(count, span) && span.valid && span.ptr && span.size == count);
                CHECK(span.offset <= capacity - count && ring->GetUsedSize() <= capacity);
                auto begin = expected.size();
                for (size_t b = 0; b < count; ++b)
                    expected.push_back(static_cast<unsigned char>(frame * 37 + i * 31 + j * 19 + b));
                std::memcpy(span.ptr, expected.data() + begin, count);
                glCopyBufferSubData(GL_COPY_READ_BUFFER, GL_COPY_WRITE_BUFFER, span.offset, begin, count);
                ++copies;
            }
        }
        glBindBuffer(GL_COPY_READ_BUFFER, 0);
        R_EndRingBufferFrame();
        CHECK(active == submitted);
        CHECK(enabled.value ? fences == 1 : fences == active);
        totalBuffers += submitted;
        totalSyncs += fences;
        if (frame % 19 == 0)
        {
            auto& ring = *slots[frame % slots.size()];
            if (ring) ring->Destroy();
            ring = nullptr;
        }
        CHECK(glGetError() == GL_NO_ERROR);
    }
    for (auto slot : slots)
    {
        if (*slot) (*slot)->Destroy();
        *slot = nullptr;
    }
    std::vector<unsigned char> received(expected.size());
    glGetBufferSubData(GL_COPY_WRITE_BUFFER, 0, received.size(), received.data());
    glBindBuffer(GL_COPY_WRITE_BUFFER, 0);
    GL_DeleteBuffer(destination);
    CHECK(received == expected && warnings == 0 && glGetError() == GL_NO_ERROR);
    std::printf("Persistent GL rings: %u frames, %u copies, %zu bytes exact, %u active slots, %u fences\n",
                frames, copies, received.size(), totalBuffers, totalSyncs);
    glfwDestroyWindow(window);
    glfwTerminate();
}
