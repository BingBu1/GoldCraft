// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "../../assets.hpp"
#include "blood_flow.hpp"
#include "../core/body_stains.hpp"
#include "../../../../include/goldcraft/ragdoll_joint.hpp"
#include "../../../scenario/monsters/monster_impact.hpp"
#include <event_api.h>
#include <r_efx.h>
#include <algorithm>
#include <bit>
#include <cmath>

namespace csol::client::sever
{
using Point = std::array<float, 3>;
struct Wound
{
    double start{}, next{}, retryUntil{-1};
    unsigned pulses{};
    flow::Handle stream;
    int fragment{-1}, token{};
};
struct Victim
{
    unsigned id{}, seen{}, mask{}, physical{};
    const model_t* model{};
    std::array<Wound, 5> wounds{};
};
// Live attacks have no death ragdoll yet. Let GoldSrc do world collision,
// rotating the original limb about its cut instead of spawning a gib model.
struct Fragment
{
    TEMPENTITY* motion{};
    int serial{};
    Bones pose{};
};
inline std::array<Fragment, 24> pieces;
inline std::array<Victim, scenario::custom::BodyStainSlotCount> victims;
inline IGoldCraftRagdollJoint* physics{};
inline cvar_t* enabled{};
inline int serial{};
inline int sprayModel{-1}, dropModel{-1};
inline struct Stats
{
    unsigned hits{}, cuts{}, released{}, jets{}, caps{}, live{};
    unsigned groups[5]{};
    unsigned lastBone{}, lastPart{};
    int solid{}, activity{};
} stats;

inline void Initialize()
{
    enabled = engine.pfnRegisterVariable("csol_dismemberment", "1", FCVAR_ARCHIVE);
    if (!api || !api->GetPluginModuleHandleByBaseFileName) return;
    auto module = api->GetPluginModuleHandleByBaseFileName("BulletPhysics");
    if (!module) module = api->GetPluginModuleHandleByBaseFileName("BulletPhysics_AVX2");
    const auto factory = module ? Sys_GetFactory(module) : nullptr;
    if (factory) physics = static_cast<IGoldCraftRagdollJoint*>(factory(GoldCraftRagdollJointVersion, nullptr));
}

inline bool Current(const Fragment& piece)
{
    return piece.motion && piece.motion->entity.curstate.iuser4 == piece.serial &&
        (piece.motion->flags & FTENT_NOMODEL);
}
inline void Reset()
{
    for (auto& piece : pieces) piece.motion = nullptr;
    for (auto& victim : victims) victim.id = 0;
    sprayModel = dropModel = -1;
    flow::Clear();
    flow::counts = {};
    stats = {};
}
inline int Drop(const Bones& bones, int joint, const Point& kick, double now)
{
    if (!engine.pEfxAPI || !engine.pEfxAPI->CL_TempEntAllocNoModel) return -1;
    auto it = std::find_if(pieces.begin(), pieces.end(), [now](const Fragment& piece) {
        return !Current(piece) || now > piece.motion->die;
    });
    if (it == pieces.end()) return -1;
    Point origin;
    for (int k = 0; k < 3; ++k) origin[k] = bones[joint][k][3];
    auto* temp = engine.pEfxAPI->CL_TempEntAllocNoModel(origin.data());
    if (!temp) return -1;
    if (serial == INT_MAX) serial = 0;
    temp->entity.curstate.iuser4 = ++serial;
    temp->flags = FTENT_NOMODEL | FTENT_GRAVITY | FTENT_COLLIDEWORLD | FTENT_ROTATE;
    temp->bounceFactor = .28f;
    temp->die = float(now + 3);
    for (int k = 0; k < 3; ++k)
    {
        temp->entity.baseline.origin[k] = kick[k];
        temp->entity.baseline.angles[k] = k == 0 ? 250.f : -145.f;
    }
    it->motion = temp;
    it->serial = serial;
    it->pose = bones;
    return int(it - pieces.begin());
}

inline void MovePiece(const CutMesh& mesh, unsigned j, Wound& wound, Bones& bones, int count, double now)
{
    const auto* piece = wound.fragment >= 0 ? &pieces[wound.fragment] : nullptr;
    if (!piece || piece->serial != wound.token || !Current(*piece) || now >= piece->motion->die)
    {
        for (int i = 0; i < count; ++i)
            if (mesh.part[i] == (1u << j)) bones[i] = {};
        return;
    }
    const auto& moving = piece->motion->entity;
    const auto& anchor = piece->pose[mesh.joints[j].bone];
    const float angle = moving.angles[0] * .017453293f;
    const float c = std::cos(angle), s = std::sin(angle);
    for (int i = 0; i < count; ++i)
    {
        if (mesh.part[i] != (1u << j)) continue;
        const auto& src = piece->pose[i];
        auto& dst = bones[i];
        for (int k = 0; k < 4; ++k)
        {
            const float x = src[0][k] - (k == 3 ? anchor[0][3] : 0);
            const float z = src[2][k] - (k == 3 ? anchor[2][3] : 0);
            dst[0][k] = c*x + s*z;
            dst[1][k] = src[1][k];
            dst[2][k] = c*z - s*x;
        }
        dst[0][3] += moving.origin[0];
        dst[1][3] += moving.origin[1] - anchor[1][3];
        dst[2][3] += moving.origin[2];
    }
}

inline void Spray(const CutJoint& joint, const Bones& bones, Wound& wound, double now)
{
    if (now < wound.start || now - wound.start > flow::Duration + .15 || !enabled || enabled->value <= 0) return;
    Point origin, direction;
    const auto& parent = bones[joint.parent];
    float length = 0;
    for (int k = 0; k < 3; ++k)
    {
        const auto& row = parent[k];
        direction[k] = row[0]*joint.offset[0] + row[1]*joint.offset[1] + row[2]*joint.offset[2];
        origin[k] = row[3] + direction[k];
        length += direction[k]*direction[k];
    }
    if (!(length > .001f)) return;
    const float scale = 1.f / std::sqrt(length);
    for (auto& x : direction) x *= scale;
    flow::Feed(wound.stream, origin, direction, now);

    // Fine mist and satellite drops accompany the high-pressure burst.
    auto* fx = engine.pEfxAPI;
    if (wound.pulses >= 7 || now < wound.next || now - wound.start > .83 || !fx) return;
    direction[2] += .22f;
    if (sprayModel < 0 && engine.pEventAPI && engine.pEventAPI->EV_FindModelIndex)
    {
        sprayModel = engine.pEventAPI->EV_FindModelIndex(monster_impact::BloodSpray);
        dropModel = engine.pEventAPI->EV_FindModelIndex(monster_impact::BloodDrop);
    }
    if (fx->R_TempSprite && sprayModel > 0 && dropModel > 0)
    {
        // The stock sprites are greyscale masks. Tint the plume and give
        // individual drops their own speed and gravity along the stump axis.
        const float strength = 1.f - .095f * wound.pulses;
        for (int i = 0; i < 4; ++i)
        {
            Point velocity;
            for (int k = 0; k < 3; ++k)
                velocity[k] = direction[k] * strength * (54.f + 43.f*i) +
                    31.f * std::sin(float(13*i + 7*k + 5*wound.pulses));
            auto* jet = fx->R_TempSprite(origin.data(), velocity.data(), (i ? .055f : .19f) * strength,
                i ? dropModel : sprayModel, kRenderTransTexture, kRenderFxNone, .93f,
                i ? .42f : .18f, FTENT_SPRANIMATE | FTENT_FADEOUT | (i ? FTENT_GRAVITY : 0));
            if (!jet) break;
            jet->entity.curstate.rendercolor = {156, 12, 9};
            jet->entity.curstate.framerate = i ? 20.f : 42.f;
        }
    }
    else if (fx->R_BloodStream)
        fx->R_BloodStream(origin.data(), direction.data(), monster_impact::BloodColor, 105 - 15 * wound.pulses);
    else return;
    ++stats.jets;
    ++wound.pulses;
    wound.next = now + .115;
}

inline unsigned Update(const cl_entity_t* entity, const Asset& asset, Bones& bones,
    MonsterContacts contacts, double now)
{
    if (!contacts.id || contacts.hits.empty() || !asset.cuts || !std::isfinite(now)) return 0;
    auto& victim = victims[entity->index];
    if (victim.id != contacts.id || victim.model != entity->model)
    {
        victim = {};
        victim.id = contacts.id;
        victim.model = entity->model;
    }
    const auto& mesh = *asset.cuts;
    // Studio death activities used by BulletPhysics::StudioGetActivityType.
    const auto& header = asset.Header();
    const auto sequence = entity->curstate.sequence;
    const auto activity = sequence >= 0 && sequence < header.numseq ?
        asset.Data<mstudioseqdesc_t>(header.seqindex, header.numseq)[sequence].activity : 0;
    const bool dead = entity->curstate.solid == 0 || (activity >= 36 && activity <= 39) ||
        (activity >= 66 && activity <= 69);
    // Death and the reliable mark may arrive in either order. An earlier
    // non-lethal head/leg hit only qualifies if it is the final contact.
    auto group = [&](const auto& hit) -> unsigned {
        return hit.bone < asset.Header().numbones ? mesh.hit[hit.bone] & mesh.available : 0;
    };
    stats.solid = entity->curstate.solid;
    stats.activity = activity;
    stats.lastBone = contacts.hits.back().bone;
    stats.lastPart = group(contacts.hits.back());
    unsigned pending = dead ? group(contacts.hits.back()) : 0;
    while (victim.seen < contacts.hits.size())
    {
        pending |= group(contacts.hits[victim.seen++]) & 3u;
        ++stats.hits;
    }
    if (!enabled || enabled->value <= 0) pending = 0;
    for (unsigned bits = pending & ~victim.mask; bits; bits &= bits - 1)
    {
        const unsigned j = std::countr_zero(bits);
        const auto& joint = mesh.joints[j];
        auto& wound = victim.wounds[j];
        // The death snapshot can precede Bullet's entity refresh. Keep the
        // mesh intact during that short handover, then use local collision
        // if automatic ragdolls are unavailable or the pool is full.
        const auto& hit = *std::find_if(contacts.hits.rbegin(), contacts.hits.rend(),
            [&](const auto& mark) { return group(mark) == (1u << j); });
        Point kick{};
        for (int k = 0; k < 3; ++k)
        {
            const auto& row = bones[hit.bone][k];
            kick[k] = -(row[0]*hit.normal[0] + row[1]*hit.normal[1] + row[2]*hit.normal[2])
                * (90.f / scenario::custom::MonsterStainNormalScale);
            kick[k] += std::clamp((bones[joint.bone][k][3] - entity->origin[k]) * 4.f, -50.f, 50.f);
        }
        kick[2] += 84.f;
        const auto mask = 1u << j;
        if (dead && physics && physics->Detach(entity, entity->model, joint.bone, kick.data()))
        {
            victim.physical |= mask;
            ++stats.released;
        }
        else
        {
            if (dead && physics)
            {
                if (wound.retryUntil < 0) wound.retryUntil = now + .10;
                if (now < wound.retryUntil) continue;
            }
            wound.fragment = Drop(bones, joint.bone, kick, now);
            if (wound.fragment >= 0) wound.token = pieces[wound.fragment].serial;
            if (!dead) ++stats.live;
        }
        wound.start = wound.next = now;
        wound.stream = flow::Begin(now);
        victim.mask |= mask;
        ++stats.groups[j];
        ++stats.cuts;
    }
    for (unsigned bits = victim.mask; bits; bits &= bits - 1)
    {
        const unsigned j = std::countr_zero(bits);
        auto& wound = victim.wounds[j];
        if (!(victim.physical & (1u << j))) MovePiece(mesh, j, wound, bones, asset.Header().numbones, now);
        Spray(mesh.joints[j], bones, wound, now);
    }
    return victim.mask;
}
}
