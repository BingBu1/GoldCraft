// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "runtime.hpp"
#include <array>
#include <cstdint>
#include <cstring>
#include <cmath>
#include <xmmintrin.h>

namespace csol::client
{
struct StudioSample
{
    std::uint64_t generation{};
    int index{};
    float fraction{};
};

struct StudioPoseFunctions
{
    using Angle = float* (__cdecl*)(const float*, float*);
    using Slerp = float* (__cdecl*)(const float*, float*, float, float*);
    using Position = void (__fastcall*)(void*, int, int, float, const mstudiobone_t*,
        const mstudioanim_t*, const float*, float*);
    using Interpolant = float (__fastcall*)(void*, int);

    Angle angle{};
    Slerp slerp{};
    Position position{};
    Interpolant interpolant{};
};

// Only accepts the live internal track and normalized frame just validated by
// SequenceOwnerRegistry::Sample. No storage from the model is held by a pose.
class StudioPoseCache
{
public:
    static constexpr int maxBones = 128;
    struct Key
    {
        std::uint64_t generation;
        const studiohdr_t* header;
        const mstudioanim_t* animation;
        int frame;
        std::uint32_t controls;
        bool operator==(const Key&) const = default;
    };

    struct Pose
    {
        std::uint32_t raised;
        int rotating, moving;
        std::uint8_t rotations[maxBones], translations[maxBones];
        float first[maxBones][4];
        float second[maxBones][4];
        float base[maxBones][3];
    };

    void Reset()
    {
        if (++epochIndex_ == UINT32_MAX)
        {
            stamps_.fill(0);
            epochIndex_ = 0;
        }
    }

    const Pose* Find(const Key& key) const
    {
        const auto begin = First(key);
        for (auto i = begin; i < begin + ways; ++i)
            if (stamps_[i] == Epoch() && keys_[i] == key) return &values_[i];
        return nullptr;
    }

    const Pose* Prepare(const Key& key, const mstudiobone_t* bones, int count,
        StudioPoseFunctions::Angle angle, int* nativeError)
    {
        if (!key.generation || !key.header || !key.animation || key.frame < 0 ||
            !bones || count <= 0 || count > maxBones || !angle || !nativeError) return nullptr;
        for (int i = 0; i < count; ++i)
            for (int channel : bones[i].bonecontroller)
                if (channel != -1) return nullptr;

        const auto begin = First(key);
        auto& cursor = next_[begin / ways];
        const auto slot = begin + (cursor++ % ways);
        stamps_[slot] = 0;
        auto& pose = values_[slot];
        pose.rotating = pose.moving = 0;

        // Record only exceptions contributed by decoding the endpoints. Sticky
        // flags already set by other work must never leak into a later draw.
        const auto previousFlags = _mm_getcsr();
        const int previousError = *nativeError;
        // Probe the host CRT independently of any preexisting errno. The
        // matched math path uses SSE. Reject an unexpected x87 side effect.
        unsigned char environment[28];
        std::uint16_t x87Before{}, x87After{};
        __asm {
            fnstenv environment
            fnclex
            fnstsw x87Before
        }
        *nativeError = 0;
        _mm_setcsr(previousFlags & ~0x3fu);
        bool valid = true;
        for (int i = 0; i < count; ++i)
        {
            const auto& bone = bones[i];
            const auto& track = key.animation[i];
            std::memcpy(pose.base[i], bone.value, sizeof(pose.base[i]));
            if (track.offset[0] || track.offset[1] || track.offset[2])
                pose.translations[pose.moving++] = static_cast<std::uint8_t>(i);

            float start[3], end[3];
            for (int axis = 0; axis < 3; ++axis)
            {
                const int channel = axis + 3;
                start[axis] = end[axis] = bone.value[channel];
                if (track.offset[channel])
                {
                    const auto values = Pair(track, channel, key.frame);
                    start[axis] = values[0] * bone.scale[channel] + bone.value[channel];
                    end[axis] = values[1] * bone.scale[channel] + bone.value[channel];
                }
            }
            for (int axis = 0; axis < 3; ++axis)
                if (!std::isfinite(start[axis]) || !std::isfinite(end[axis])) valid = false;
            if (!valid) break;
            angle(start, pose.first[i]);
            if (start[0] != end[0] || start[1] != end[1] || start[2] != end[2])
            {
                pose.rotations[pose.rotating] = static_cast<std::uint8_t>(i);
                angle(end, pose.second[pose.rotating++]);
            }
        }
        const auto observed = _mm_getcsr();
        pose.raised = observed & 0x3fu;
        _mm_setcsr(previousFlags);
        __asm {
            fnstsw x87After
            fldenv environment
        }
        const int error = *nativeError;
        *nativeError = previousError;
        if (!valid || error || x87Before != x87After || ((observed ^ previousFlags) & ~0x3fu))
            return nullptr;
        keys_[slot] = key;
        stamps_[slot] = Epoch();
        return &pose;
    }

    static void Evaluate(const Pose& pose, const StudioPoseFunctions& functions, void* self,
        const mstudiobone_t* bones, int count, const mstudioanim_t* animation,
        StudioSample sample, float (*positions)[3], float (*quaternions)[4])
    {
        const auto flags = _mm_getcsr();
        if (pose.raised & ~flags) _mm_setcsr(flags | pose.raised);
        std::memcpy(positions, pose.base, count * sizeof(*positions));
        std::memcpy(quaternions, pose.first, count * sizeof(*quaternions));
        for (int i = 0; i < pose.rotating; ++i)
        {
            const auto bone = pose.rotations[i];
            // The native shortest-arc path may negate the second argument.
            alignas(16) float next[4];
            std::memcpy(next, pose.second[i], sizeof(next));
            functions.slerp(pose.first[bone], next, sample.fraction, quaternions[bone]);
        }
        for (int i = 0; i < pose.moving; ++i)
        {
            const auto bone = pose.translations[i];
            functions.position(self, 0, sample.index, sample.fraction, &bones[bone],
                &animation[bone], nullptr, positions[bone]);
        }
    }

private:
    static constexpr std::size_t ways = 4, sets = 128, capacity = ways * sets;
    std::array<Key, capacity> keys_{};
    std::array<std::uint32_t, capacity> stamps_{};
    std::array<std::uint8_t, sets> next_{};
    // Keep the static pose pool in zero-fill storage. The on-slot stamp
    // remains one-based, so zero always denotes an unpublished pose.
    std::uint32_t epochIndex_{};
    std::uint32_t Epoch() const { return epochIndex_ + 1u; }
    std::array<Pose, capacity> values_{};

    static std::size_t First(const Key& key)
    {
        const auto address = static_cast<std::uint32_t>(std::uintptr_t(key.animation));
        const auto hash = ((address >> 1) ^ (key.frame * 0x9e3779b9u)) * 0x85ebca6bu;
        return ((hash ^ (hash >> 16)) & (sets - 1)) * ways;
    }

    // sequence_safety.hpp checks each run, including the four trailing bytes
    // read when an endpoint is the first sample after a run boundary.
    static std::array<float, 2> Pair(const mstudioanim_t& animation, int axis, int frame)
    {
        const auto* run = reinterpret_cast<const std::uint8_t*>(&animation) + animation.offset[axis];
        while (frame >= run[1])
        {
            frame -= run[1];
            run += (1 + run[0]) * 2;
        }
        const int valid = run[0];
        const int first = frame < valid ? frame + 1 : valid;
        const int second = frame + 1 < valid ? frame + 2 : frame + 1 < run[1] ? valid : valid + 2;
        const auto value = [run](int index)
        {
            std::int16_t sample;
            std::memcpy(&sample, run + index * 2, sizeof(sample));
            return float(sample);
        };
        return {value(first), value(second)};
    }
};
}
