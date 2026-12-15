// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "studio_pose_cache.hpp"
#include <ostream>

namespace csol::client
{
// Retail CS 10210 x86. The two math functions are called directly, without
// modifying the client's per-bone functions or the renderer's virtual table.
struct StudioPoseBindings
{
    const std::byte* table{};
    StudioPoseFunctions functions;
    const void* adjust{};
    const void* quaternion{};
    int* nativeError{};

    static StudioPoseBindings Resolve(metahook_api_t* hooks, std::uint32_t header, std::uint32_t model)
    {
        static_assert(sizeof(void*) == 4 && sizeof(mstudioanim_t) == 12 && sizeof(mstudiobone_t) == 112);
        static_assert(offsetof(cl_entity_t, curstate.framerate) == 0x310);
        static_assert(offsetof(mstudiobone_t, value) == 0x40 && offsetof(mstudiobone_t, scale) == 0x58);
        if (!hooks || !hooks->GetClientBase || !hooks->GetClientSize || !hooks->GetModuleCRC64 ||
            !hooks->ResolveGameSymbol || header != 0x44 || model != 0x34) return {};
        auto* base = static_cast<std::byte*>(hooks->GetClientBase());
        std::uint64_t crc{};
        if (!base || hooks->GetClientSize() < 0xcf164 + 18 * 4 ||
            hooks->GetModuleCRC64(base, &crc) != MH_GAMESYMBOL_OK || crc != 0x124d6034a6b28b40ULL)
            return {};
        auto resolve = [&](const char* name, std::uint32_t rva, mh_gamesymbol_kind_t kind)
        {
            void* target{};
            if (hooks->ResolveGameSymbol(base, name, kind, &target) != MH_GAMESYMBOL_OK)
                return static_cast<void*>(nullptr);
            return target == base + rva ? target : nullptr;
        };
        constexpr auto method = MH_GAMESYMBOL_KIND_VIRTUAL_FUNCTION;
        constexpr auto function = MH_GAMESYMBOL_KIND_FUNCTION;
        const auto angle = resolve("GoldCraftStudio_AngleQuaternion", 0x14e80, function);
        const auto slerp = resolve("GoldCraftStudio_QuaternionSlerp", 0x15440, function);
        const auto time = resolve("GameStudioRenderer_StudioEstimateInterpolant", 0x67b20, method);
        const auto adjust = resolve("GameStudioRenderer_StudioCalcBoneAdj", 0x662f0, method);
        const auto quaternion = resolve("GameStudioRenderer_StudioCalcBoneQuaternion", 0x66720, method);
        const auto position = resolve("GameStudioRenderer_StudioCalcBonePosition", 0x66560, method);
        if (!angle || !slerp || !time || !adjust || !quaternion || !position) return {};

        // This DLL uses /MT. The original client imports the dynamic CRT.
        const auto crt = GetModuleHandleW(L"ucrtbase.dll");
        const auto getError = crt ? reinterpret_cast<int* (__cdecl*)()>(GetProcAddress(crt, "_errno")) : nullptr;
        if (!getError) return {};
        return {base + 0xcf164, {
            reinterpret_cast<StudioPoseFunctions::Angle>(angle),
            reinterpret_cast<StudioPoseFunctions::Slerp>(slerp),
            reinterpret_cast<StudioPoseFunctions::Position>(position),
            reinterpret_cast<StudioPoseFunctions::Interpolant>(time)},
            adjust, quaternion, getError()};
    }

    template<class T>
    static T Read(const void* ptr, std::size_t offset)
    {
        T value;
        std::memcpy(&value, static_cast<const std::byte*>(ptr) + offset, sizeof(value));
        return value;
    }

    bool Matched(const void* self) const
    {
        return Read<const void*>(self, 0) == table &&
            Read<StudioPoseFunctions::Interpolant>(table, 10*4) == functions.interpolant &&
            Read<const void*>(table, 14*4) == adjust && Read<const void*>(table, 15*4) == quaternion &&
            Read<StudioPoseFunctions::Position>(table, 16*4) == functions.position;
    }
};

class StudioPoseHost
{
    struct Counts
    {
        std::uint64_t calls{}, hits{}, misses{}, bypasses{}, differences{}, invalid{};
        std::uint64_t checked{}, bones{}, rotating{}, moving{}, linear{}, untagged{}, badRoot{};
        bool positionMismatch{}, rotationMismatch{}, sseMismatch{}, x87Mismatch{}, errorMismatch{};
    } count_;
    StudioPoseCache cache_;
    StudioPoseBindings bindings_;
    const cvar_t* option_{};
    const cl_entity_t* view_{};
    int mode_{};
    bool scenario_{};

    static std::uint32_t X87()
    {
        std::uint16_t control{}, status{};
        __asm {
            fnstcw control
            fnstsw status
        }
        return control | (std::uint32_t(status) << 16);
    }

    static void CalculateLocal(const StudioPoseCache::Pose& pose, const StudioPoseFunctions& functions,
        void* self, const mstudiobone_t* bones, int count, const mstudioanim_t* animation,
        StudioSample sample, const mstudioseqdesc_t* sequence, float (*positions)[3], float (*quaternions)[4])
    {
        // The host always computes the interpolant, even if there are no
        // controllers. Keep its rounding and x87 effects on the calling thread.
        const volatile float interpolant = functions.interpolant(self, 0);
        (void)interpolant;
        StudioPoseCache::Evaluate(pose, functions, self, bones, count, animation, sample, positions, quaternions);
        if (sequence->motiontype & STUDIO_X) positions[sequence->motionbone][0] = 0;
        if (sequence->motiontype & STUDIO_Y) positions[sequence->motionbone][1] = 0;
        if (sequence->motiontype & STUDIO_Z) positions[sequence->motionbone][2] = 0;
        // 10210 multiplies by +0.0 in double before narrowing. Retain signed
        // zero and sticky exceptions, including on sequences with no root mask.
        const auto* entity = StudioPoseBindings::Read<cl_entity_t*>(self, 0x30);
        const double ratio = (1.0 - sample.fraction) / double(sequence->numframes);
        const volatile float delta = float((ratio * 0.0) * entity->curstate.framerate);
        if (sequence->motiontype & (STUDIO_LX | STUDIO_LY | STUDIO_LZ))
        {
            auto* root = positions[sequence->motionbone];
            for (int axis = 0; axis < 3; ++axis)
                if (sequence->motiontype & (STUDIO_LX << axis))
                    root[axis] = delta * sequence->linearmovement[axis] + root[axis];
        }
    }

    template<class Native>
    __declspec(noinline) void Verify(const StudioPoseCache::Pose& pose, void* self,
        const mstudiobone_t* bones, int count, mstudioanim_t* animation, StudioSample sample,
        mstudioseqdesc_t* sequence, float frame, float (*positions)[3], float (*quaternions)[4], Native original)
    {
        float predicted[StudioPoseCache::maxBones][3];
        float rotations[StudioPoseCache::maxBones][4];
        const auto before = _mm_getcsr();
        const auto savedError = *bindings_.nativeError;
        unsigned char environment[28];
        __asm {
            fnstenv environment
            fldenv environment
        }
        CalculateLocal(pose, bindings_.functions, self, bones, count, animation, sample, sequence, predicted, rotations);
        const auto mxcsr = _mm_getcsr();
        const auto x87 = X87();
        const int error = *bindings_.nativeError;
        __asm { fldenv environment }
        _mm_setcsr(before);
        *bindings_.nativeError = savedError;
        original(self, 0, positions, quaternions, sequence, animation, frame);

        ++count_.checked;
        count_.sseMismatch = _mm_getcsr() != mxcsr;
        count_.x87Mismatch = X87() != x87;
        count_.errorMismatch = *bindings_.nativeError != error;
        count_.positionMismatch = std::memcmp(predicted, positions, count * sizeof(*positions)) != 0;
        count_.rotationMismatch = std::memcmp(rotations, quaternions, count * sizeof(*quaternions)) != 0;
        if (count_.sseMismatch || count_.x87Mismatch || count_.errorMismatch ||
            count_.positionMismatch || count_.rotationMismatch) ++count_.differences;
    }

public:
    bool Initialize(StudioPoseBindings bindings, const cl_enginefunc_t& engine)
    {
        Shutdown();
        if (!bindings.table || !bindings.nativeError || !bindings.adjust || !bindings.quaternion ||
            !bindings.functions.angle || !bindings.functions.slerp || !bindings.functions.position ||
            !bindings.functions.interpolant || !engine.pfnRegisterVariable ||
            !engine.ServerInfo_ValueForKey || !engine.GetViewModel) return false;
        option_ = engine.pfnRegisterVariable("csol_studio_pose_cache", "1", 0);
        if (!option_) return false;
        bindings_ = bindings;
        return true;
    }

    void Invalidate() { cache_.Reset(); }
    void ResetScene()
    {
        Invalidate();
        view_ = nullptr;
        scenario_ = false;
        mode_ = 0;
    }

    void Shutdown()
    {
        ResetScene();
        option_ = nullptr;
        bindings_ = {};
        count_ = {};
    }

    void Frame(const cl_enginefunc_t& engine)
    {
        const auto* marker = engine.ServerInfo_ValueForKey("gc_sc_keys");
        const bool active = marker && !std::strcmp(marker, "1");
        const int mode = option_->value == 1 ? 1 : option_->value == 2 ? 2 : 0;
        if (scenario_ != active || mode_ != mode) Invalidate();
        scenario_ = active;
        mode_ = mode;
        view_ = Enabled() ? engine.GetViewModel() : nullptr;
    }

    bool Enabled() const { return scenario_ && mode_ && !count_.differences; }

    template<class Native>
    bool Calculate(void* self, model_t* model, StudioSample sample, const studiohdr_t* header,
        mstudioseqdesc_t* sequence, mstudioanim_t* animation, float frame,
        float (*positions)[3], float (*quaternions)[4], Native original)
    {
        ++count_.calls;
        if (!sample.generation || !bindings_.Matched(self))
        {
            ++count_.untagged;
            ++count_.bypasses;
            return false;
        }
        const auto* entity = bindings_.Read<cl_entity_t*>(self, 0x30);
        const auto count = header->numbones;
        const auto pos = std::uintptr_t(positions), quat = std::uintptr_t(quaternions);
        const auto mxcsr = _mm_getcsr(), x87 = X87();
        if (sequence->motionbone < 0 || sequence->motionbone >= count) ++count_.badRoot;
        if (!entity || entity->player || entity == view_ || entity->model != model ||
            !positions || !quaternions || count <= 0 || count > StudioPoseCache::maxBones ||
            (pos <= quat ? quat - pos < count * sizeof(*positions) : pos - quat < count * sizeof(*quaternions)) ||
            header->numbonecontrollers || sequence->seqgroup || !std::isfinite(entity->curstate.framerate) ||
            !std::isfinite(sequence->linearmovement[0]) || !std::isfinite(sequence->linearmovement[1]) ||
            !std::isfinite(sequence->linearmovement[2]) ||
            sequence->motionbone < 0 || sequence->motionbone >= count ||
            (mxcsr & 0x1f80) != 0x1f80 || (x87 & 0x3f) != 0x3f)
        {
            ++count_.bypasses;
            return false;
        }

        const auto* bones = reinterpret_cast<const mstudiobone_t*>(
            reinterpret_cast<const std::byte*>(header) + header->boneindex);
        const StudioPoseCache::Key key{sample.generation, header, animation, sample.index,
            (mxcsr & 0xffc0u) | (x87 << 16)};
        auto* pose = cache_.Find(key);
        if (pose) ++count_.hits;
        else
        {
            ++count_.misses;
            pose = cache_.Prepare(key, bones, count, bindings_.functions.angle, bindings_.nativeError);
            if (!pose)
            {
                ++count_.invalid;
                return false;
            }
        }
        if (mode_ == 2)
        {
            count_.linear += (sequence->motiontype & (STUDIO_LX | STUDIO_LY | STUDIO_LZ)) != 0;
            count_.bones += count;
            count_.rotating += pose->rotating;
            count_.moving += pose->moving;
            Verify(*pose, self, bones, count, animation, sample, sequence, frame, positions, quaternions, original);
        }
        else
            CalculateLocal(*pose, bindings_.functions, self, bones, count, animation, sample, sequence, positions, quaternions);
        return true;
    }

    void Diagnostics(std::ostream& out) const
    {
        out << ",\"studioPose\":{\"matched\":" << bool(bindings_.table) << ",\"scenario\":" << scenario_
            << ",\"mode\":" << mode_ << ",\"calls\":" << count_.calls << ",\"hits\":" << count_.hits
            << ",\"misses\":" << count_.misses << ",\"bypasses\":" << count_.bypasses
            << ",\"linear\":" << count_.linear << ",\"untagged\":" << count_.untagged << ",\"badRoot\":" << count_.badRoot
            << ",\"invalid\":" << count_.invalid << ",\"checked\":" << count_.checked
            << ",\"bones\":" << count_.bones << ",\"rotating\":" << count_.rotating
            << ",\"moving\":" << count_.moving << ",\"differences\":" << count_.differences
            << ",\"position\":" << count_.positionMismatch << ",\"rotation\":" << count_.rotationMismatch
            << ",\"sse\":" << count_.sseMismatch << ",\"x87\":" << count_.x87Mismatch
            << ",\"error\":" << count_.errorMismatch << '}';
    }
};
}
