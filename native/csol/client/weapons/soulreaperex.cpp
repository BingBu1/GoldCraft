// SPDX-License-Identifier: GPL-3.0-or-later
#include "soulreaperex.hpp"
#include "beamgun.hpp"
#include "weapon_module.hpp"
#include "weapon_inventory.hpp"
#include "mastery_prediction.hpp"
#include "../scenario/core/human_kick.hpp"
#include "../camera.hpp"
#include "../../weapons/soulreaperex.hpp"
#include "../../weapons/soulreaperex_resources.hpp"
#include <event_api.h>
#include <r_efx.h>
#include <in_buttons.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <ostream>

namespace csol::client
{
namespace
{
namespace s = soul;
using s::Event;
using Point = std::array<float,3>;
struct Viewer
{
    WeaponCurrent current{};
    s::State predicted;
    bool valid{}, striking{};
    int model{}, jade{}, presentedSequence{-1};
    float orb{-1}, avoid{-1}, loop{-1};
} local;
struct Stats
{
    unsigned predicted{}, received{}, rejected{}, draws{}, casts{}, launches{}, counters{}, segments{};
} stats;
SCREENINFO screen{};
std::array<int, std::size(s::Visuals)> models{};
std::array<model_t*, std::size(s::Visuals)> visuals{};
bool prepared{};
std::array<unsigned,33> generation{};
std::array<int,33> charges{};
float Time() { return engine.GetClientTime ? float(engine.GetClientTime()) : 0; }
bool Selected()
{
    return local.current.id == s::Id && local.current.state &&
        ActiveWeaponHudId() == s::Id && WeaponPresentationAllowed(s::Id);
}
bool Predicted()
{
    return local.valid && (!engine.pfnGetCvarFloat || engine.pfnGetCvarFloat("cl_lw") != 0);
}
void ClearPresentation()
{
    local.valid = local.striking = false;
    local.model = local.jade = 0;
    local.orb = -1;
}
void Reset()
{
    ReleaseSoulHud();
    for (auto& value : generation) ++value;
    charges = {};
    models = {};
    visuals = {};
    screen = {};
    local = {};
    prepared = false;
}
void Video()
{
    ReleaseSoulHud();
    models = {};
    visuals = {};
    screen = {};
    prepared = false;
}
void Native(int)
{
    local.current = {};
    ClearPresentation();
}
void Receive(const WeaponCurrent& value)
{
    if (!value.state || value.id != s::Id) ClearPresentation();
    if (!value.state && value.id == 0) local.avoid = local.loop = -1;
    local.current = value;
    local.valid = false;
}
void Follow(TEMPENTITY* temp, float, float now)
{
    const int owner = temp->clientIndex;
    auto* player = owner > 0 && owner <= 32 && engine.GetEntityByIndex ? engine.GetEntityByIndex(owner) : nullptr;
    if (!player || !player->model || (player->curstate.effects & EF_NODRAW) ||
        unsigned(temp->entity.curstate.iuser2) != generation[owner] ||
        (temp->entity.curstate.iuser1 > 0 && temp->entity.curstate.iuser1 > charges[owner]))
    {
        temp->die = now;
        temp->flags |= FTENT_NOMODEL;
        return;
    }
    std::copy_n(player->origin, 3, temp->entity.origin);
    if (const int slot = temp->entity.curstate.iuser1)
    {
        const float angle = (player->angles[1] + 180 + (slot-2)*50) * .01745329252f;
        temp->entity.origin[0] += 25.f * std::cos(angle);
        temp->entity.origin[1] += 25.f * std::sin(angle);
        temp->entity.origin[2] += 28.f;
    }
    else std::copy_n(player->angles, 3, temp->entity.angles);
}
constexpr float MetresPerUnit = .025400051847100258f;
constexpr float BeamMetres = s::StrikeRadius * MetresPerUnit;
constexpr float SegmentLength = float(double(BeamMetres) * 2. * double(s::Metre));
constexpr float SegmentScale = float(double(BeamMetres) * (12. / 7.));
constexpr int LastSegment = int(s::StrikeRange / SegmentLength + .5f);
static_assert(LastSegment == 6);
struct Ray
{
    Point direction{}, up{}, angles{};
    float distance{};
};
Ray Direction(int owner, const Point& start, const Point& end)
{
    Ray result{};
    const float x = end[0]-start[0], y = end[1]-start[1], z = end[2]-start[2];
    const float xy = std::sqrt(x*x + y*y);
    const float length = std::sqrt(x*x + y*y + z*z);
    if (length == 0) return result;
    const float h = xy / length, v = z / length;
    float yaw = std::atan2(y,x);
    if (xy == 0 && engine.GetEntityByIndex)
        if (const auto* player = engine.GetEntityByIndex(owner)) yaw = player->angles[1] * .01745329252f;
    const float c = xy ? x / xy : std::cos(yaw), sine = xy ? y / xy : std::sin(yaw);
    result.direction = {x / length, y / length, v};
    result.up = {-v*c, -v*sine, h};
    // Studio expects the opposite pitch sign from the engine's view angles.
    constexpr float degrees = 57.29577951308232f;
    result.angles = {std::atan2(z,xy)*degrees, yaw*degrees, 0.f};
    result.distance = length;
    return result;
}
bool Model(s::Visual which, Point origin, const Point& angles, float life, float scale, int frames)
{
    auto* fx = engine.pEfxAPI;
    auto* model = visuals[which];
    if (!model || model->type != mod_studio || !fx || !fx->CL_TempEntAlloc) return false;
    auto* temp = fx->CL_TempEntAlloc(origin.data(), model);
    if (!temp) return false;
    auto& ent = temp->entity;
    auto& state = ent.curstate;
    temp->flags = FTENT_PERSIST;
    temp->frameMax = float(frames);
    std::copy_n(origin.data(), 3, ent.origin);
    std::copy_n(origin.data(), 3, state.origin);
    std::copy_n(angles.data(), 3, ent.angles);
    std::copy_n(angles.data(), 3, state.angles);
    state.frame = state.sequence = 0;
    state.framerate = 1;
    state.renderamt = 255;
    state.scale = scale;
    state.animtime = Time();
    state.rendermode = kRenderTransTexture;
    temp->die = state.animtime + life;
    if (which == s::Ring)
    {
        temp->flags |= FTENT_SPRANIMATELOOP | FTENT_FADEOUT;
        ent.baseline.renderamt = 255;
        temp->fadeSpeed = 5;
    }
    else if (which == s::Fan) temp->flags |= FTENT_SPRANIMATE;
    else if (which == s::Pillar || which == s::PillarSecond) temp->flags |= FTENT_SPRANIMATELOOP;
    RegisterWeaponEffect(temp);
    return !(temp->flags & FTENT_NOMODEL);
}
void Strike(int owner, bool self, Point from, Point to)
{
    const auto ray = Direction(owner, from, to);
    if (ray.distance == 0) return;
    const float length = std::min(ray.distance, s::StrikeRange);
    if (length < ray.distance)
        for (int j = 0; j < 3; ++j) to[j] = from[j] + ray.direction[j] * length;
    if (self && !CameraIsThirdPerson())
    {
        auto* vm = engine.GetViewModel ? engine.GetViewModel() : nullptr;
        if (vm && vm->model && !_stricmp(vm->model->name, s::View) &&
            std::any_of(std::begin(vm->attachment[0]), std::end(vm->attachment[0]), [](float v){return v != 0;}))
            std::copy_n(vm->attachment[0], 3, from.begin());
    }
    else
    {
        // All recorded EX strikes are phase zero. The first-shot bit on
        // our transport only identifies the once-per-activation damage ring.
        for (int j = 0; j < 3; ++j)
        {
            from[j] += 40.f*ray.direction[j] - .5f*ray.up[j];
            to[j] = from[j] + ray.direction[j] * length;
        }
    }
    QueueWeaponBeam(visuals[s::Laser], from, to, 20, .6f, 128, 30);
    const int last = std::min(LastSegment, int(length / SegmentLength + .5f));
    for (int i = 0; i <= last; ++i)
    {
        Point pos;
        for (int j = 0; j < 3; ++j) pos[j] = from[j] + ray.direction[j]*SegmentLength*i;
        if (!Model(i ? s::PillarSecond : s::Pillar, pos, ray.angles, .97f, SegmentScale, 31)) break;
        ++stats.segments;
    }
}
void Sprite(int owner, s::Visual which, Point p, float life, float scale, int slot = 0, Point velocity = {})
{
    auto* fx = engine.pEfxAPI;
    if (!models[which] || !fx || !fx->R_TempSprite) return;
    const int flags = FTENT_PERSIST | FTENT_SPRANIMATE | (slot ? FTENT_CLIENTCUSTOM | FTENT_SPRANIMATELOOP : 0);
    auto* temp = fx->R_TempSprite(p.data(), velocity.data(), scale, models[which], kRenderTransAdd,
        kRenderFxNone, 1, life, flags);
    if (!temp) return;
    temp->entity.curstate.framerate = 30;
    if (slot)
    {
        temp->clientIndex = owner;
        temp->entity.curstate.iuser1 = slot;
        temp->entity.curstate.iuser2 = int(generation[owner]);
        temp->callback = Follow;
    }
}
void Sound(int owner, int which, Point origin, int channel = CHAN_WEAPON)
{
    if (engine.pEventAPI && engine.pEventAPI->EV_PlaySound)
    {
        const bool shot = which == 0 || which == 2;
        const int pitch = shot && engine.pfnRandomLong ? 94 + engine.pfnRandomLong(0,15) : 100;
        engine.pEventAPI->EV_PlaySound(owner, origin.data(), channel, s::Sounds[which], 1, shot ? .64f : .52f, 0, pitch);
    }
}
void Orbs(int owner, int jade, const Point& origin, bool firstPerson, float now, bool gained = true)
{
    const int count = jade / s::JadeCost;
    if (count > charges[owner])
    {
        if (gained)
        {
            if (firstPerson) local.orb = now;
            Sound(owner, 4, origin, CHAN_ITEM);
        }
        for (int i = charges[owner]; i < count; ++i)
        {
            Sprite(owner, s::Sphere, origin, 60, .12f, i+1);
            if (gained) Sprite(owner, s::SphereB, origin, .6f, .12f, i+1);
        }
    }
    charges[owner] = count;
    if (firstPerson) local.jade = jade;
}
int Effect(const char*, int size, void* bytes)
{
    if (!bytes || size != s::EventBytes) { ++stats.rejected; return 0; }
    const auto* data = static_cast<const unsigned char*>(bytes);
    const int owner = data[0], jade = data[2], flags = data[3];
    const auto event = static_cast<Event>(data[1]);
    if (owner < 1 || owner > 32 || event > Event::State || jade > s::MaxJade || flags > s::AllowedFlags(event))
        { ++stats.rejected; return 0; }
    Point from{}, to{};
    for (int i = 0; i < 6; ++i)
    {
        std::int16_t coord;
        std::memcpy(&coord, data + 4 + 2*i, 2);
        (i < 3 ? from : to)[i % 3] = float(coord) / s::PositionScale(event, i >= 3);
    }
    ++stats.received;
    const auto* player = engine.GetLocalPlayer ? engine.GetLocalPlayer() : nullptr;
    const bool self = player && owner == player->index;
    const float now = Time();
    switch (event)
    {
    case Event::Fire:
        Sound(owner, 0, from);
        Model(s::Fan, from, Direction(owner, from, to).angles, .35f, s::FanRange * MetresPerUnit / 5.f, 21);
        Orbs(owner, jade, from, self, now);
        break;
    case Event::Launch:
    {
        ++stats.launches;
        Orbs(owner, jade, from, self, now);
        if (!flags) Sound(owner, 1, from);
        Point velocity{};
        float d2 = 0;
        for (int j=0; j<3; ++j) { velocity[j] = to[j] - from[j]; d2 += velocity[j]*velocity[j]; }
        const float duration = std::sqrt(d2) / s::OrbSpeed;
        if (duration > 0)
        {
            for (float& v : velocity) v /= duration;
            Sprite(owner, s::Orb, from, duration, .17f, 0, velocity);
        }
        break;
    }
    case Event::Explode:
        Sprite(owner, s::Impact, from, .7f, .5f);
        Sound(owner, 3, from, CHAN_AUTO);
        break;
    case Event::Activate:
        if (self) local.striking = true;
        from[2] -= flags ? 16.f : 32.f;
        Model(s::Ring, from, {}, .5f, 1.f, 27);
        break;
    case Event::Strike:
        ++stats.casts;
        Sound(owner, 2, from);
        Strike(owner, self, from, to);
        break;
    case Event::Draw:
        ++generation[owner]; charges[owner] = 0;
        if (self)
        {
            local.striking = (flags & s::DrawStrike) != 0;
            local.loop = flags & s::DrawShield ? now : -1;
            local.model = 0;
        }
        Orbs(owner, jade, from, self, now, false);
        break;
    case Event::Holster:
        ++generation[owner]; charges[owner] = 0;
        if (self) ClearPresentation();
        break;
    case Event::Charge: Orbs(owner, jade, from, self, now); break;
    case Event::Bonus: Sprite(owner, s::Charging, from, .5f, .2f); break;
    case Event::Protect:
        ++stats.counters;
        Model(s::Guard, from, {}, 2.f, 1.f, 0);
        if (self) { local.loop = -1; local.avoid = now; }
        break;
    case Event::ShieldReady: if (self) local.loop = now; break;
    case Event::ShieldLost: if (self) local.loop = local.avoid = -1; break;
    case Event::State:
        if (self) local.striking = false;
        if (flags)
        {
            ++generation[owner]; charges[owner] = 0;
            if (self) ClearPresentation();
        }
        break;
    default: break;
    }
    return 1;
}
void Initialize() { engine.pfnHookUserMsg(s::Message, Effect); }
bool Predict(local_state_t* from, local_state_t* to, usercmd_t* cmd, int run, double time, unsigned seed)
{
    const auto& initial = from->weapondata[ActiveWeaponSlot];
    if (from->client.m_iId != s::Id || initial.m_iId != s::Id || !FindWeaponDefinition(s::Id))
    {
        if (run) { local.valid = false; local.model = 0; }
        return false;
    }
    const auto src = from->client;
    auto data = initial;
    auto value = s::Read(data);
    from->client.m_iId = 0;
    downstream.HUD_PostRunCmd(from, to, cmd, run, time, seed);
    from->client.m_iId = to->client.m_iId = s::Id;
    auto& out = to->client;
    out.viewmodel = src.viewmodel;
    out.weaponanim = src.weaponanim;
    out.m_flNextAttack = src.m_flNextAttack;
    out.iuser3 = src.iuser3;
    std::copy_n(src.vuser4, 3, out.vuser4);
    to->playerstate.oldbuttons = cmd->buttons;
    const bool alive = src.health > 0 && !src.deadflag;
    int animation = -1;
    if (alive && src.m_flNextAttack <= 0)
    {
        if (value.reloading) { value.clip = s::Clip; value.reloading = false; }
        if ((src.iuser3 & 1) && !(src.iuser3 & 2))
        {
            const auto step = value.Input(cmd->buttons & IN_ATTACK, cmd->buttons & IN_ATTACK2, cmd->buttons & IN_RELOAD);
            animation = step.animation;
            if (step.action == s::Action::Reload)
            {
                out.m_flNextAttack = MasteryReloadTime(data, 2.f);
                value.idle = out.m_flNextAttack + .03f;
            }
        }
    }
    const float dt = cmd->msec * .001f;
    value.primary = s::Countdown(value.primary, dt);
    value.secondary = s::Countdown(value.secondary, dt);
    value.idle = s::Countdown(value.idle, dt);
    out.m_flNextAttack = s::Countdown(out.m_flNextAttack, dt);
    if (alive)
    {
        const auto expiry = value.Advance(dt);
        if (expiry.animation >= 0) animation = expiry.animation;
    }
    if (animation >= 0) out.weaponanim = animation;
    s::Write(value, data);
    to->weapondata[ActiveWeaponSlot] = data;
    if (!run) return true;
    ++stats.predicted;
    if (!alive || !WeaponPresentationAllowed(s::Id))
    {
        local.valid = false;
        local.model = 0;
        return true;
    }
    const int sequence = out.weaponanim;
    // A freeze can end before the first live command. That shot is already
    // in the snapshot, with both timers running and no local action to play.
    // Compare with what we submitted, not the studio entity (committed later).
    if (sequence >= s::Idle && sequence <= s::ChangeCA &&
        (animation >= 0 || local.model != src.viewmodel || local.presentedSequence != sequence))
    {
        auto* vm = engine.GetViewModel ? engine.GetViewModel() : nullptr;
        ReconcileWeaponAnimation(s::Id, src.viewmodel, sequence, vm ? vm->curstate.body : 0, animation >= 0);
        local.presentedSequence = sequence;
    }
    local.valid = true;
    local.model = src.viewmodel;
    local.predicted = value;
    return true;
}
void HudState(hud_style::WeaponState& state)
{
    if (state.id != s::Id || !Selected() || !Predicted()) return;
    state.clip = local.predicted.clip;
    state.secondary = local.predicted.energy;
}
void Draw(int hidden, int intermission, bool)
{
    if (!prepared || !screen.iWidth || !screen.iHeight || (hidden & 5) || intermission ||
        view.health <= 0 || view.spectator || engine.pfnGetCvarFloat("hud_draw") == 0) return;
    const float now = Time();
    const bool active = Selected();
    if (!active && local.avoid < 0 && local.loop < 0) return;
    const auto elapsed = [now](float start, float end)
    { return start < 0 || now < start || now >= start + end ? -1.f : now - start; };
    SoulHud hud;
    hud.jade = active ? (Predicted() ? local.predicted.jade : local.jade) : -1;
    if (active) hud.orb = elapsed(local.orb, .6f);
    hud.avoid = elapsed(local.avoid, .96f);
    if (local.avoid >= 0 && hud.avoid < 0) local.avoid = -1;
    if (local.loop >= 0 && now >= local.loop) hud.loop = std::fmod(now - local.loop, .8f);
    if (active || hud.avoid >= 0 || hud.loop >= 0)
    {
        DrawSoulHud(hud, screen.iWidth, screen.iHeight);
        ++stats.draws;
    }
}
void Diagnostics(std::ostream& out)
{
    out << ",\"soul\":{\"active\":" << int(Selected()) << ",\"clip\":" << local.current.clip
        << ",\"energy\":" << local.current.secondary << ",\"jade\":" << local.jade
        << ",\"striking\":" << int(local.striking) << ",\"predicted\":" << stats.predicted
        << ",\"messages\":" << stats.received << ",\"rejected\":" << stats.rejected
        << ",\"hud\":" << stats.draws << ",\"casts\":" << stats.casts
        << ",\"orbs\":" << stats.launches << ",\"guards\":" << stats.counters
        << ",\"presented\":" << (local.model ? local.presentedSequence : -1)
        << ",\"segments\":" << stats.segments << '}';
}
constexpr int Ids[]{s::Id};
constinit const WeaponModule Module{
    .ids=Ids, .order=11, .initialize=Initialize, .reset=Reset, .videoInit=Video, .shutdown=Reset,
    .nativeWeaponChanged=Native, .receive=Receive, .predict=Predict, .diagnostics=Diagnostics,
    .ammoKind=hud_style::AmmoKind::Magazine, .ammoSprite=s::Atlas, .ammoRect={1,25,231,255},
    .hudState=HudState, .drawHud=Draw};
const WeaponModuleRegistration Registration{Module};
}
void SoulFrame()
{
    if (prepared || !FindWeaponDefinition(s::Id)) return;
    screen.iSize = sizeof(screen);
    if (!engine.pfnGetScreenInfo(&screen) || !screen.iWidth || !screen.iHeight) return;
    for (std::size_t i=0; i<models.size(); ++i)
    {
        int index{};
        if (engine.CL_LoadModel) visuals[i] = engine.CL_LoadModel(s::Visuals[i], &index);
        if (visuals[i]) models[i] = index;
    }
    PrepareSoulHud({visuals.data(),s::Guard + 1});
    prepared = true;
}
int SoulViewSkin(const cl_entity_t* entity)
{
    if (!entity || !entity->model || !Selected() || _stricmp(entity->model->name, s::View)) return -1;
    // The C skin binds its transparent attachment only on sequences 5..8.
    // Keep stone and skin together with the actual studio action even when
    // prediction, reliable events and drawing straddle different frames.
    const int sequence = entity->curstate.sequence;
    if (sequence >= s::ThrowC && sequence <= s::ReloadC) return 1;
    const int energy = Predicted() ? local.predicted.energy : local.current.secondary;
    return sequence >= s::Idle && sequence <= s::ChangeCA && energy >= s::Threshold ? 2 : 0;
}
}
