// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// ReHLDS internal. STEP presentation shifts the rendered origin, while
// animation continues on the live clock. Move the query into bone space,
// never the edict, its area links, its trigger bounds or its animation.
namespace csol::zombie
{
constexpr int Bullet = 1 << 16; // ReGameDLL_CS common/const.h, FTRACE_BULLET
constexpr float Teleport = 128.f; // RemoteMotion::Teleported / SV_UnlagCheckTeleport
constexpr float Window = .1f;
constexpr float Reach = 128.f; // conservative candidate extent, not a damage hull

struct Binding
{
    double since;
    int serial;
    int model;
};
inline Binding bindings[MAX_EDICTS]{};
inline bool present{};

struct Command
{
    client_t* client;
    int interpolation;
};
inline Command active{};

inline void Reset()
{
    Q_memset(bindings, 0, sizeof(bindings));
    present = false;
    active = {};
}

// The pool calls SET_MODEL for each borrow even if the edict, serial
// and model are identical to the previous occupant.
inline void Bind(const edict_t* actor, const char* name)
{
    if (!g_psv.edicts || !actor) return;
    const auto index = actor - g_psv.edicts;
    if (index <= g_psvs.maxclients || index >= MAX_EDICTS) return;
    auto& binding = bindings[index];
    binding = {};
    if (!(actor->v.flags & FL_MONSTER) || actor->v.movetype != MOVETYPE_STEP ||
        !actor->v.classname || Q_strcmp(STRING(actor->v.classname), "monster_entity") ||
        Q_strnicmp(name, "models/player/", 14)) return;
    binding = {realtime, actor->serialnumber, actor->v.modelindex};
    present = true;
}

// SV_RunCmd can nest for bots. Restrict history to this shooter's command
// after the normal server and client lag-compensation gates succeeded.
struct CommandScope
{
    Command previous = active;
    CommandScope(client_t* client, int interpolation)
    {
        active = {client, interpolation};
    }
    ~CommandScope() { active = previous; }
};

inline const entity_state_t* Find(const packet_entities_t& pack, int id)
{
    // SV_WriteEntitiesToClient packs in increasing edict order.
    if (!pack.entities) return nullptr;
    int first = 0, last = pack.num_entities;
    while (first < last)
    {
        const int mid = first + (last - first) / 2;
        const auto& entity = pack.entities[mid];
        if (entity.number == id) return &entity;
        if (entity.number < id) first = mid + 1;
        else last = mid;
    }
    return nullptr;
}

struct Shot
{
    float padding{};
    int oldest{};
    float fraction{};

    explicit Shot(const moveclip_t& clip)
    {
        if (!present || !clip.passedict || !(clip.passedict->v.flags & FL_CLIENT) ||
#ifdef SOLID_CSOL_CONTACT
            g_csolContactMode != CSOL_CONTACT_SOLID ||
#endif
            clip.type != MOVE_NORMAL ||
            (gGlobalVariables.trace_flags & FTRACE_SIMPLEBOX) ||
            !VectorIsZero(clip.mins2) || !VectorIsZero(clip.maxs2)) return;
        padding = Reach;
        const auto* client = active.client;
        if (!(gGlobalVariables.trace_flags & Bullet) || !client || client != host_client ||
            client->edict != clip.passedict || !client->active || !client->frames ||
            active.interpolation <= 0 || SV_UPDATE_BACKUP < 2) return;

        // The high-refresh renderer buffers 2.5 observed packet intervals,
        // capped at 100 ms. Estimate cadence from the shooter's sent frames.
        const double newest = Frame(0).senttime;
        if (!(newest > 0 && newest <= realtime && realtime - newest <= 2 * Window)) return;
        int samples = 0;
        double oldestTime = newest;
        while (samples < 8 && samples + 1 < SV_UPDATE_BACKUP)
        {
            const double time = Frame(samples + 1).senttime;
            if (!(time > 0 && time < oldestTime && oldestTime - time <= 2 * Window)) break;
            oldestTime = time;
            ++samples;
        }
        if (!samples) return;
        const double cadence = (newest - oldestTime) / samples;
        const double delay = Q_min(double(Window), Q_max(active.interpolation * .001, cadence * 2.5));
        const float limit = sv_maxunlag.value > 0 ? Q_min(1.5f, sv_maxunlag.value) : 1.5f;
        const double latency = Q_min(limit, Q_max(0.f, client->latency));
        const double target = realtime - latency - delay + sv_unlagpush.value;
        if (!(target < newest)) return;
        double right = newest;
        for (int i = 1; i < SV_UPDATE_BACKUP; ++i)
        {
            const double left = Frame(i).senttime;
            if (!(left > 0 && left < right && right - left <= 2 * Window)) return;
            if (left <= target)
            {
                oldest = i;
                fraction = float((target - left) / (right - left));
                padding += Teleport;
                return;
            }
            right = left;
        }
    }

    const client_frame_t& Frame(int back) const
    {
        const auto& client = *active.client;
        return client.frames[(client.netchan.outgoing_sequence - 1 - back) & SV_UPDATE_MASK];
    }

    bool Offset(int id, const edict_t* actor, vec3_t shift) const
    {
        const auto& binding = bindings[id];
        if (!oldest || !active.client || active.client != host_client ||
            Frame(oldest).senttime <= binding.since ||
            (actor->v.effects & EF_NOINTERP)) return false;
        // Reject gaps in visibility, changes of solid/model and jumps, even
        // if a later sample returns to the same point.
        const vec_t* previous = actor->v.origin;
        for (int i = 0; i <= oldest; ++i)
        {
            const auto* state = Find(Frame(i).entities, id);
            if (!state || state->modelindex != binding.model || state->movetype != MOVETYPE_STEP ||
                state->solid != SOLID_SLIDEBOX || (state->effects & (EF_NOINTERP | EF_NODRAW))) return false;
            for (int axis = 0; axis < 3; ++axis)
                if (!(fabsf(state->origin[axis] - previous[axis]) <= Teleport)) return false;
            if (i == oldest)
            {
                for (int axis = 0; axis < 3; ++axis)
                {
                    const float a = state->origin[axis];
                    const float displayed = a + fraction * (previous[axis] - a);
                    shift[axis] = actor->v.origin[axis] - displayed;
                    if (!(fabsf(shift[axis]) <= Teleport)) return false;
                }
            }
            previous = state->origin;
        }
        return true;
    }

    bool Candidate(const edict_t* actor, const moveclip_t& clip, vec3_t shift) const
    {
        if (!padding || !(actor->v.flags & FL_MONSTER) || actor->v.solid != SOLID_SLIDEBOX ||
            actor->v.movetype != MOVETYPE_STEP || actor->v.deadflag != DEAD_NO ||
            actor->v.health <= 0 || actor->v.takedamage == DAMAGE_NO ||
            (actor->v.effects & EF_NODRAW))
            return BoundsIntersect(clip.boxmins, clip.boxmaxs, actor->v.absmin, actor->v.absmax);
        const int id = int(actor - g_psv.edicts);
        if (id <= 0 || id >= MAX_EDICTS || !bindings[id].model ||
            bindings[id].serial != actor->serialnumber || bindings[id].model != actor->v.modelindex)
            return BoundsIntersect(clip.boxmins, clip.boxmaxs, actor->v.absmin, actor->v.absmax);

        const auto* origin = actor->v.origin;
        for (int i = 0; i < 3; ++i)
            if (origin[i] < clip.boxmins[i] - padding || origin[i] > clip.boxmaxs[i] + padding)
                return false;
        if (!Offset(id, actor, shift)) VectorClear(shift);

        // Reject distant corners of long diagonal traces before building
        // studio bones. The final decision always goes through the MDL.
        vec3_t delta, relative;
        VectorSubtract(clip.end, clip.start, delta);
        VectorSubtract(origin, shift, relative);
        VectorSubtract(relative, clip.start, relative);
        for (int i = 0; i < 3; ++i)
        {
            const int j = (i + 1) % 3;
            if (relative[i] < Q_min(0.f, delta[i]) - Reach ||
                relative[i] > Q_max(0.f, delta[i]) + Reach ||
                fabsf(relative[i] * delta[j] - relative[j] * delta[i]) >
                    Reach * (fabsf(delta[i]) + fabsf(delta[j]))) return false;
        }
        return true;
    }
};

inline trace_t Clip(edict_t* target, const moveclip_t& clip, const vec3_t shift)
{
    if (VectorIsZero(shift))
        return SV_ClipMoveToEntity(target, clip.start, clip.mins2, clip.maxs2, clip.end);
    vec3_t start, end;
    VectorAdd(clip.start, shift, start);
    VectorAdd(clip.end, shift, end);
    auto hit = SV_ClipMoveToEntity(target, start, clip.mins2, clip.maxs2, end);
    VectorSubtract(hit.endpos, shift, hit.endpos);
    // The engine returns a plane only for an entry from outside the hull.
    if (hit.fraction < 1.f && !hit.allsolid) hit.plane.dist -= _DotProduct(hit.plane.normal, shift);
    return hit;
}
}
