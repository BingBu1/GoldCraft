// SPDX-License-Identifier: GPL-3.0-or-later
// Included by ammo_enchant.cpp. Original client 025AD7A0, 02A3DE52.
// The shot authorizes a held effect. Tracking never fires a weapon or posts damage.
namespace death_ray
{
namespace ray = wire::ray;
using Vec = std::array<float, 3>;
struct Beam
{
    BEAM* effect{};
    float until{};
};
struct Actor
{
    ray::Volley volley;
    std::array<Beam, ray::Capacity * 3> beams{};
    unsigned used{};
    bool flashed{}, ending{};
};
struct Resources
{
    int beam{}, blast{};
    model_t* muzzle{};
    model_t* impact{};
};
Resources assets;
std::array<Actor, 33> actors;
std::uint32_t active{};
bool inputKnown{}, pressing{}, dual{};
unsigned hexHits{}, spokes{}, bursts{};
int HeldId() noexcept { return dual ? wire::DeathRayId : wire::LaserId; }
unsigned created{}, traces{}, rejectedRefresh{};

void Prepare() noexcept
{
    auto find = [](const char* name, int frames, int* id = nullptr) -> model_t* {
        const int index = engine.pEventAPI->EV_FindModelIndex(name);
        auto* model = index > 0 ? engine.hudGetModelByIndex(index) : nullptr;
        if (!model || model->type != mod_sprite || model->numframes != frames ||
            std::strncmp(model->name, name, sizeof(model->name))) return nullptr;
        if (id) *id = index;
        return model;
    };
    find(ray::Beam, 5, &assets.beam);
    assets.muzzle = find(ray::Muzzle, 2);
    assets.impact = find(ray::Impact, 12);
    find(wire::stage_files::SpritePaths[3], wire::stage_files::SpriteFrames[3], &assets.blast);
    if (renderer) ray_particles::smokeMask.Prepare(assets.impact);
}

constexpr std::uint32_t Bit(unsigned actor) noexcept { return std::uint32_t{1} << (actor - 1); }

bool Owns(const Beam& handle, float now) noexcept
{
    // Borrowed from the engine. Expiry can free a beam even with no message.
    const auto* p = handle.effect;
    return p && now < handle.until && p->die == handle.until && p->modelIndex == assets.beam &&
        !(p->flags & (FBEAM_STARTENTITY | FBEAM_ENDENTITY | FBEAM_FOREVER));
}
void Trim(Actor& state, unsigned used, float now) noexcept
{
    for (unsigned i = used; i < state.used; ++i)
    {
        auto& handle = state.beams[i];
        if (Owns(handle, now)) handle.effect->die = now;
        handle = {};
    }
    state.used = used;
}
void Hide(unsigned actor, float now) noexcept
{
    Trim(actors[actor], 0, now);
    StopDeathRayMuzzle(actor, now);
}
void Forget(unsigned actor) noexcept
{
    actors[actor].volley = {};
    actors[actor].flashed = actors[actor].ending = false;
    active &= ~Bit(actor);
}
void End(unsigned actor) noexcept
{
    if (!(active & Bit(actor))) return;
    if (engine.GetClientTime && ResourceReadsAllowed()) Hide(actor, engine.GetClientTime());
    else actors[actor].beams = {};
    Forget(actor);
}
void Clear(bool retire) noexcept
{
    // Only a protocol reset in the current session may touch old beam memory.
    // VidInit or disconnect can arrive after the engine reclaimed its pool.
    if (retire)
        for (auto mask = active; mask; mask &= mask - 1) End(1 + std::countr_zero(mask));
    if (!retire) ray_particles::smokeMask.Reset();
    assets = {};
    actors = {};
    active = 0;
    inputKnown = pressing = false;
}
void Receive(const ray::Volley& message) noexcept
{
    if (!cache.enabled) return;
    const unsigned actor = message.actor;
    auto& state = actors[actor];
    if (!message.count)
    {
        // A last cartridge or tap can start and stop before one render pass.
        // Show that single shot for its original .15 s, without renewing it.
        if (state.volley.count && !state.flashed) state.ending = true;
        else End(actor);
        return;
    }
    if (message.refresh && (!state.volley.count || state.ending))
    {
        ++rejectedRefresh;
        return;
    }
    if (!message.refresh) state.ending = state.flashed = false;
    state.volley = message;
    active |= Bit(actor);
}

float Squared(const Vec& v) noexcept { return v[0]*v[0] + v[1]*v[1] + v[2]*v[2]; }
Vec Unit(Vec v) noexcept
{
    const auto length = std::sqrt(Squared(v));
    if (!(length > 0)) return {1, 0, 0};
    for (auto& value : v) value /= length;
    return v;
}
Vec Along(Vec origin, float amount, const Vec& direction) noexcept
{
    for (int i = 0; i < 3; ++i) origin[i] += amount * direction[i];
    return origin;
}

// One-shot engine effects have their own short lifetime. They neither lease
// a tracked beam nor restart a shot when an unreliable impact arrives late.
void Impact(const ray::ImpactFx& hit) noexcept
{
    const auto* fx = engine.pEfxAPI;
    if (!dual || !cache.enabled || !fx || !ResourceReadsAllowed()) return;
    Vec from{hit.point[0] * .5f, hit.point[1] * .5f, hit.point[2] * .5f};
    // Keep a point-blank awakening readable without covering the scope.
    // View-relative sizing applies only to these one-shot custom particles.
    const Vec eye{view.vieworg[0] - from[0], view.vieworg[1] - from[1], view.vieworg[2] - from[2]};
    if (hit.blast)
    {
        if (!assets.blast || !fx->R_DefaultSprite || !engine.GetClientTime) return;
        if (auto* spark = fx->R_DefaultSprite(from.data(), assets.blast, 32))
        {
            spark->flags = FTENT_SPRANIMATE;
            auto& state = spark->entity.curstate;
            state.rendermode = kRenderTransAdd;
            state.rendercolor = {35, 255, 84};
            state.renderamt = 220;
            // The sheet is 160 units across. Limit its angular diameter up close.
            state.scale = std::clamp(std::sqrt(Squared(eye)) * .00125f, .01f, .40f);
            spark->die = engine.GetClientTime() + wire::stage_files::SpriteFrames[3] / 32.f;
            ++bursts;
        }
        return;
    }
    if (!assets.beam || !fx->R_BeamPoints) return;
    ++hexHits;
    for (unsigned i = 0; i < ray::Hex.size(); ++i)
    {
        if (!hit.lengths[i]) continue;
        const Vec axis{ray::Hex[i][0], ray::Hex[i][1], 0};
        const float length = hit.lengths[i] * .25f;
        auto to = Along(from, length, axis);
        // A spoke can pass directly in front of the camera even with the
        // impact far away. Measure the closest point on the clipped segment.
        const float depth = std::clamp(eye[0]*axis[0] + eye[1]*axis[1], 0.f, length);
        const float distance = std::sqrt(Squared(Along(eye, -depth, axis)));
        const float width = std::clamp(distance * .008f, .08f, 1.35f);
        const float light = std::clamp(distance * .006f, .24f, 1.f);
        if (auto* beam = fx->R_BeamPoints(from.data(), to.data(), assets.beam,
            .24f, width, 0, 1, 5, 0, 10, .52f * light, light, .12f * light))
        {
            beam->flags |= FBEAM_FADEOUT;
            ++spokes;
        }
    }
}

Vec Trace(Vec from, const Vec& direction) noexcept
{
    auto to = Along(from, 8192.f, direction);
    pmtrace_t hit{};
    engine.pEventAPI->EV_PlayerTrace(from.data(), to.data(), 2, -1, &hit);
    ++traces;
    return {hit.endpos[0], hit.endpos[1], hit.endpos[2]};
}

bool Draw(Beam& handle, Vec from, Vec to, float now, bool local, bool fork) noexcept
{
    // Match sfpistol R_BeamPoints, including its smoke sprite and the actual
    // color argument order. Server-configured material tint never colors it.
    if (!Owns(handle, now))
    {
        handle.effect = engine.pEfxAPI->R_BeamPoints(from.data(), to.data(), assets.beam,
            ray::Life, fork ? .6f : 1.2f, 0, 1, 5, 0, 10, .72f, 1.f, .11f);
        if (!handle.effect) return false;
        ++created;
    }
    auto& beam = *handle.effect;
    beam.die = handle.until = now + ray::Life;
    beam.width = fork ? .6f : 1.2f;
    Vec delta;
    for (unsigned axis = 0; axis < 3; ++axis)
    {
        beam.source[axis] = from[axis];
        beam.target[axis] = to[axis];
        beam.delta[axis] = delta[axis] = to[axis] - from[axis];
    }
    // 02A3E12B..201 suppresses near-vertical beams for remote viewers.
    const float length = local ? 0.f : std::sqrt(Squared(delta));
    beam.brightness = local || (length > 0 && std::fabs(delta[2]) <= .95f * length) ? 1.f : 0.f;
    return true;
}
void Track(unsigned actor, float now, const cl_entity_t* player) noexcept
{
    auto& state = actors[actor];
    const auto& equipment = cache.players[actor];
    const bool own = player && unsigned(player->index) == actor;
    const bool camera = unsigned(cache.owner) == actor && !CameraIsThirdPerson();
    const auto* pose = camera ? engine.GetViewModel() : engine.GetEntityByIndex(actor);
    if ((own && unsigned(cache.owner) != actor) ||
        equipment.Current().id != HeldId() || !pose || !pose->model ||
        (pose->curstate.effects & EF_NODRAW) ||
        (camera ? !cache.Equipped() :
            !pose->player || pose->curstate.weaponmodel != equipment.weaponmodel ||
            (player && pose->curstate.messagenum < player->curstate.messagenum)))
    {
        // A remote player can leave and re-enter the PVS mid-burst.
        Hide(actor, now);
        if (state.ending) Forget(actor);
        return;
    }
    if (own && state.flashed && inputKnown && !pressing)
    {
        Hide(actor, now);
        return;
    }
    Vec origin{pose->origin[0], pose->origin[1], pose->origin[2]};
    Vec angles{pose->angles[0], pose->angles[1], pose->angles[2]};
    if (camera)
    {
        if (own && engine.GetViewAngles) engine.GetViewAngles(angles.data());
        else std::copy_n(view.viewangles, 3, angles.begin());
    }
    else
    {
        origin[2] += 16.f;
        angles[0] = float(double(angles[0]) * -3.0340726356988985);
    }
    Vec start;
    std::copy_n(pose->attachment[0], 3, start.begin());
    // Some host weapons have no first attachment. Avoid a beam from the
    // world origin or a stale muzzle left at the previous weapon position.
    if (start == Vec{} || Squared(Along(start, -1, origin)) > 128.f * 128.f) start = origin;
    Vec forward, right, up;
    engine.pfnAngleVectors(angles.data(), forward.data(), right.data(), up.data());
    auto& ev = *engine.pEventAPI;
    ev.EV_SetUpPlayerPrediction(0, 1);
    ev.EV_PushPMStates();
    ev.EV_SetSolidPlayers(int(actor) - 1);
    ev.EV_SetTraceHull(2);
    auto& volley = state.volley;
    unsigned branch = volley.count;
    Vec impact{};
    bool visible = false;
    for (unsigned i = 0; i < volley.count; ++i)
    {
        const auto pellet = volley.pellets[i];
        const auto direction = volley.count == 1 ? forward :
            Unit(Along(Along(forward, pellet.horizontal / 32767.f, right), pellet.vertical / 32767.f, up));
        const auto end = Trace(origin, direction);
        if (Draw(state.beams[i], start, end, now, camera, false) && !visible)
        {
            visible = true;
            impact = end;
        }
        if (!pellet.fork || !volley.spread) continue;
        const float depth = pellet.fork * .25f;
        if (depth * depth > Squared(Along(end, -1, origin))) continue;
        const auto split = Along(origin, depth, direction);
        const auto side = Unit({-direction[1], direction[0], 0});
        for (float sign : {-1.f, 1.f})
        {
            const auto aim = Unit(Along(direction, sign * (volley.spread / 65535.f), side));
            Draw(state.beams[branch++], split, Trace(split, aim), now, camera, true);
        }
    }
    ev.EV_PopPMStates();
    Trim(state, branch, now);
    if (visible)
    {
        UpdateDeathRayParticles(actor, now, assets.muzzle, assets.impact, start, impact);
        state.flashed = true;
    }
    if (state.ending)
    {
        // Engine and particle pool own the remaining single-shot lifetime.
        state.beams = {};
        state.used = 0;
        Forget(actor);
    }
}

void Frame() noexcept
{
    if (!active || !assets.beam || !engine.GetClientTime || !engine.GetLocalPlayer ||
        !engine.GetViewModel || !engine.GetEntityByIndex || !engine.pfnAngleVectors ||
        !engine.pEfxAPI || !engine.pEfxAPI->R_BeamPoints || !ResourceReadsAllowed()) return;
    const auto* events = engine.pEventAPI;
    if (!events || !events->EV_SetUpPlayerPrediction || !events->EV_PushPMStates ||
        !events->EV_SetSolidPlayers || !events->EV_SetTraceHull || !events->EV_PlayerTrace ||
        !events->EV_PopPMStates) return;
    const auto now = engine.GetClientTime();
    const auto* player = engine.GetLocalPlayer();
    for (auto mask = active; mask; mask &= mask - 1)
        Track(1 + std::countr_zero(mask), now, player);
}
}
