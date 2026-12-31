// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "../../../scenario/custom/ammo_enchant.hpp"
#include "../../../scenario/custom/enchant_audio.hpp"
#include "../../../scenario/custom/enchant_stage_files.hpp"

namespace csol::client::preview
{
// A local, non-authoritative timeline. No entity lookup, weapon prediction,
// world-space effects or server commands are permitted here.
struct Playback
{
    int id{}, mode{}, model{}, nextCue{};
    float seconds{};
    static constexpr float Duration = 2.4f;
    static constexpr auto& FuseTimes = scenario::enchant::stage_files::FuseTimes;

    bool Visible() const noexcept { return (mode & 1) != 0; }
    bool OnGun(int current) const noexcept { return Visible() && model && model == current; }

    void Start(const scenario::enchant::Packet& packet, int viewmodel, bool glint) noexcept
    {
        *this = {packet.id, packet.previewMode,
            glint && packet.viewmodel == viewmodel ? viewmodel : 0};
    }

    scenario::enchant::PreviewSound Tick(float dt) noexcept
    {
        using namespace scenario::enchant;
        if (!id) return {};
        if (!(dt >= 0) || (seconds += dt) >= Duration)
        {
            *this = {};
            return {};
        }
        if (!(mode & 2)) return {};
        const float now = Visible() ? seconds : seconds + FuseTimes[0];
        if (id != 24)
        {
            if (now < FuseTimes[0]) return {};
            // Drop an overdue onset when a long frame reaches the second
            // impact. A new Start discards both events from the old sample.
            const float follow = id == 1 ? stage_files::ThunderTime :
                id == 3 ? stage_files::RuptureTime : id == 5 ? stage_files::CollapseTime :
                id == 9 ? stage_files::IgniteTime : Duration + 1.f;
            if (nextCue < 2 && now >= follow)
            {
                nextCue = 2;
                return PreviewAudio(id == 1 ? audio::Strike : id == 3 ? audio::Rupture :
                    id == 5 ? audio::Collapse : audio::Detonation);
            }
            if (nextCue) return {};
            ++nextCue;
            return PreviewAudio(id);
        }
        // Coalesce missed beeps after a slow frame. Never play a backlog.
        const int first = nextCue;
        while (nextCue < int(std::size(FuseTimes)) && now >= FuseTimes[nextCue]) ++nextCue;
        if (first == nextCue) return {};
        if (nextCue == 1) return PreviewAudio(24);
        const auto cue = nextCue == int(std::size(FuseTimes)) ? audio::Explosion :
            audio::Fuse((FuseTimes[std::size(FuseTimes)-1] - FuseTimes[nextCue - 1]) * (2.f / 1.8f));
        return PreviewAudio(cue);
    }
};
static_assert(scenario::enchant::audio::LastId == scenario::enchant::Count);
}
