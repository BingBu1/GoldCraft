// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace csol::client
{
// Presentation only. The engine still owns the network state and prediction.
// A STEP model can move on several snapshots with the same animation time.
class RemoteMotion
{
public:
    using Point = std::array<float, 3>;

    // The client clock is corrected on packet arrival. A repeated timestamp
    // or a sub-frame correction must not freeze or rewind the display clock.
    void Begin(unsigned session, double now, double wall, float delay)
    {
        ++frame_;
        players_ = 0;
        probes_ = tracks_.size();
        if (!session || !std::isfinite(now) || !std::isfinite(wall) ||
            !(delay > 0 && delay <= .2f)) { Stop(); return; }
        const double elapsed = wall - wall_;
        const double window = std::max(delay, DefaultWindow);
        if (session != session_ || now < time_ - elapsed || now - time_ > 2 * window ||
            elapsed <= 0 || elapsed > 2 * window || delay != delay_)
        {
            ++frame_; // Do not join samples from different clocks.
            smooth_ = now;
        }
        else
        {
            smooth_ += elapsed;
            const double drift = now - smooth_;
            if (elapsed >= window || std::abs(drift) >= window) smooth_ = now;
            else smooth_ += elapsed * std::clamp(drift / window, -.125, .125);
        }
        time_ = now;
        wall_ = wall;
        session_ = session;
        delay_ = delay;
        elapsed_ = float(elapsed);
    }

    void Stop() { session_ = 0; }
    bool Active() const { return session_ != 0; }

    void Forget(unsigned id)
    {
        if (id > 0 && id <= drawing_.size()) players_ &= ~(1u << (id - 1));
        if (id >= slots_.size()) return;
        auto& track = tracks_[slots_[id]];
        if (track.id == id) track.count = 0;
    }

    // The host may interpolate a player again after HUD_CreateEntities.
    // Only repair a return to the exact input of this frame's presentation.
    // Leave third-person offsets, ragdolls and other deliberate edits alone.
    void RestorePlayer(unsigned session, unsigned id, int model, int message, float stamp, float* position) const
    {
        if (!session || session != session_ || !id || id > drawing_.size() ||
            !(players_ & (1u << (id - 1)))) return;
        const auto& draw = drawing_[id - 1];
        if (draw.position != position || draw.model != model || draw.message != message || draw.stamp != stamp)
            return;
        for (unsigned i = 0; i < 3; ++i)
            if (position[i] != draw.input[i]) return;
        for (unsigned i = 0; i < 3; ++i) position[i] = draw.output[i];
    }

    bool Sample(unsigned id, int model, int message, float stamp, const Point& origin, Point& out,
                const float* position = nullptr, bool player = true)
    {
        if (!Active() || !id || id >= slots_.size()) return false;
        if (id <= drawing_.size()) players_ &= ~(1u << (id - 1));
        if (model <= 0 || message <= 0 || !std::isfinite(stamp) ||
            !std::isfinite(origin[0]) || !std::isfinite(origin[1]) || !std::isfinite(origin[2]))
        { Forget(id); return false; }

        auto* track = &tracks_[slots_[id]];
        if (track->id != id)
        {
            // Recycle only stale entries. At most one pool scan per frame
            // even if the entire packet's set of visible entities changes.
            do
            {
                if (!probes_) return false;
                --probes_;
                slots_[id] = next_;
                track = &tracks_[next_];
                next_ = (next_ + 1) % tracks_.size();
            } while (track->count && frame_ - track->frame <= 1);
            track->id = id;
            track->count = 0;
        }
        auto* walk = player && position && id <= walks_.size() ? &walks_[id - 1] : nullptr;
        if (track->count && (track->walking != bool(walk) || track->model != model ||
            track->position != position || frame_ - track->frame > 1 || message < track->message)) track->count = 0;
        const bool presenting = track->count && track->presented;
        track->position = position;
        track->presented = false;
        track->walking = bool(walk);
        const bool firstThisFrame = track->frame != frame_;
        track->frame = frame_;
        track->model = model;
        track->message = message;
        if (track->count)
        {
            const auto& last = track->samples[track->head];
            if (stamp < last.time || stamp - last.time > 2 * std::max(delay_, DefaultWindow) ||
                (stamp == last.time && last.origin != origin) || Teleported(last.origin, origin))
                track->count = 0;
        }
        if (!track->count || stamp > track->samples[track->head].time)
        {
            if (!track->count)
            {
                track->cycle = {};
                track->interval = 0;
                track->delay = std::max(delay_, DefaultWindow);
                // A newly visible STEP may have a different native origin on
                // every packet before we have a bracket. Use just its first
                // visible origin as a lead-in, outside the network history.
                track->entered = smooth_;
                track->entry = position && !walk ? Point{position[0], position[1], position[2]} : origin;
            }
            else if (delay_ < DefaultWindow)
            {
                const float interval = stamp - track->samples[track->head].time;
                if (track->count == 1)
                {
                    track->interval = interval;
                    track->delay = Buffer(interval);
                }
                else track->interval += (interval - track->interval) * .125f;
            }
            if (walk)
            {
                const auto head = track->head;
                if (track->count >= 2 && !walk->used)
                    Balance(*walk, *track, stamp, origin);
                walk->used = false;
                walk->draw[(head + 1) & Mask] = origin;
            }
            track->head = (track->head + 1) & Mask;
            track->samples[track->head] = {stamp, origin};
            if (track->count < Capacity) ++track->count;
        }
        // Approach a changing packet cadence gradually, once per frame even
        // when the same entity is submitted by several render passes.
        if (firstThisFrame && track->count >= 2 && delay_ < DefaultWindow)
        {
            const float limit = elapsed_ * .125f;
            track->delay += std::clamp(Buffer(track->interval) - track->delay, -limit, limit);
        }
        double target = smooth_ - track->delay;
        if (target > stamp)
        {
            if (walk) walk->used = true;
            // A late packet must not switch a moving model back to native
            // STEP interpolation. Hold the newest received point, never
            // extrapolate, and retire the override on a prolonged outage.
            if (!presenting || !position || target - stamp > track->delay) return false;
            target = stamp;
        }
        auto newer = track->head;
        for (unsigned i = 1; i < track->count; ++i)
        {
            const auto older = (newer - 1) & Mask;
            const auto& a = track->samples[older];
            if (a.time <= target)
            {
                const auto& b = track->samples[newer];
                const float f = float((target - a.time) / (b.time - a.time));
                const auto& from = walk ? walk->draw[older] : a.origin;
                const auto& to = walk ? walk->draw[newer] : b.origin;
                for (unsigned axis = 0; axis < 3; ++axis)
                    out[axis] = from[axis] + f * (to[axis] - from[axis]);
                if (walk)
                {
                    if (newer == track->head && f > 0) walk->used = true;
                    drawing_[id - 1] = {position, model, message, stamp,
                        {position[0], position[1], position[2]}, out};
                    players_ |= 1u << (id - 1);
                }
                track->presented = true;
                return true;
            }
            newer = older;
        }
        const auto& first = track->samples[newer];
        const double age = smooth_ - track->entered;
        if (walk || !position || age <= 0 || target >= first.time ||
            Teleported(track->entry, first.origin)) return false;
        const float fraction = float(age / (age + first.time - target));
        for (unsigned axis = 0; axis < 3; ++axis)
            out[axis] = track->entry[axis] + fraction * (first.origin[axis] - track->entry[axis]);
        return true;
    }

    // Studio can draw the same entity repeatedly, including a previous-pose
    // blend. Bind only the submitted entity and its exact current snapshot.
    struct Cycle
    {
        unsigned frame{};
        int sequence{}, frames{};
        float native{}, phase{};
    };

    Cycle* Prepared(unsigned id, const float* actor, bool player, int model, int message, float stamp)
    {
        if (!Active() || !actor || !id || id >= slots_.size()) return nullptr;
        auto& track = tracks_[slots_[id]];
        if (track.id != id || track.frame != frame_ || !track.count || !track.presented || track.position != actor ||
            track.walking != player || track.model != model || track.message != message ||
            track.samples[track.head].time != stamp) return nullptr;
        return &track.cycle;
    }

    // Player gait is distance-driven and wraps at numframes. The last
    // key duplicates the first, so Studio only samples numframes-1 intervals.
    static float GaitFrame(float raw, int frames)
    {
        return frames > 1 && raw >= 0 && raw < frames ? raw * ((frames - 1.f) / frames) : raw;
    }

    float StepFrame(Cycle& cycle, int sequence, int frames, float rate, float raw) const
    {
        const float span = frames - 1.f;
        if (frames <= 1 || !(raw >= 0 && raw <= span) || !(rate > 0 && std::isfinite(rate)))
            return raw;
        const bool same = cycle.sequence == sequence && cycle.frames == frames;
        if (same && cycle.frame == frame_)
            return raw == cycle.native ? cycle.phase : raw;

        float phase = raw;
        const float step = rate * elapsed_;
        if (same && frame_ - cycle.frame == 1 && step > 0 && step < span * .5f)
        {
            // Follow the native loop over the shorter arc. Packet time is
            // quantized, so correct phase over a window, never in one frame.
            phase = cycle.phase + step;
            if (phase >= span) phase -= span;
            float error = raw - phase;
            if (error > span * .5f) error -= span;
            if (error < -span * .5f) error += span;
            const float limit = step * .25f;
            phase += std::clamp(error * (elapsed_ / DefaultWindow), -limit, limit);
            if (phase < 0) phase += span;
            if (phase >= span) phase -= span;
        }
        cycle = {frame_, sequence, frames, raw, phase};
        return phase;
    }

private:
    // Cover one missing update and half a packet of jitter without changing
    // ex_interp. Do not grow a short setting beyond the normal 100 ms window.
    static constexpr float DefaultWindow = .1f;
    float Buffer(float interval) const
    {
        return std::clamp(2.5f * interval, delay_, DefaultWindow);
    }
    // Match ReHLDS SV_UnlagCheckTeleport and the 64-entry client history.
    static bool Teleported(const Point& a, const Point& b)
    {
        for (unsigned axis = 0; axis < 3; ++axis)
            if (!(std::abs(b[axis] - a[axis]) <= 128.f)) return true;
        return false;
    }
    static constexpr unsigned Capacity = 64, Mask = Capacity - 1;
    struct PlayerDraw
    {
        const float* position;
        int model, message;
        float stamp;
        Point input, output;
    };
    std::array<PlayerDraw, 32> drawing_{};
    std::uint32_t players_{};
    struct Snapshot { float time; Point origin; };
    struct Track
    {
        unsigned id, frame, head, count;
        int model, message;
        float interval, delay;
        const float* position;
        double entered;
        Point entry;
        Cycle cycle;
        std::array<Snapshot, Capacity> samples;
        bool walking, presented;
    };
    // Commands arrive in batches. Two consecutive server updates can
    // represent one and then two movement commands at constant input.
    // Adjust only an unseen middle point on a straight, level walk. Keep
    // the raw snapshots and times for discontinuity checks and future fits.
    struct Walk
    {
        std::array<Point, Capacity> draw;
        bool used;
    };
    std::array<Walk, 32> walks_{};
    static void Balance(Walk& walk, const Track& track, float time, const Point& c)
    {
        const auto& a = track.samples[(track.head - 1) & Mask];
        const auto& b = track.samples[track.head];
        if (a.origin[2] != b.origin[2] || b.origin[2] != c[2]) return;
        const float x = b.origin[0] - a.origin[0], y = b.origin[1] - a.origin[1];
        const float u = c[0] - b.origin[0], v = c[1] - b.origin[1];
        if (x*u + y*v <= 0) return;
        // Player origins have 1/32-unit resolution. Allow for quantization
        // of both the middle point and the line between its neighbors.
        if (std::abs(x*v - y*u) > (std::abs(x+u) + std::abs(y+v)) * (2.f/32)) return;
        const float t = (b.time - a.time) / (time - a.time);
        const float dx = (t*(x+u) - x) * (2.f/3), dy = (t*(y+v) - y) * (2.f/3);
        const float limit = 4 * (dx*dx + dy*dy);
        if (limit > x*x + y*y || limit > u*u + v*v) return;
        auto& point = walk.draw[track.head];
        point[0] += dx;
        point[1] += dy;
    }
    // Index range and negotiated packet capacity are independent limits.
    std::array<std::uint16_t, 8192> slots_{};
    std::array<Track, 1024> tracks_{};
    unsigned session_{}, frame_{}, probes_{};
    std::uint16_t next_{};
    double time_{}, wall_{}, smooth_{};
    float delay_{}, elapsed_{};
};

// Valid only between scene submission and the next HUD_Frame.
inline RemoteMotion* renderMotion{};
}
