// SPDX-License-Identifier: GPL-3.0-or-later
#include "../../runtime.hpp"
#include "../../camera.hpp"
#include "../../weapons/beamgun.hpp"
#include <event_api.h>
#include <pmtrace.h>
#include <r_efx.h>
#include <beamdef.h>
#include <cmath>
#include "../../../scenario/custom/death_ray.hpp"
#include "../../../scenario/custom/enchant_stage_files.hpp"
#include "particle_effects.hpp"
#include "death_ray_smoke.hpp"
#include "../../resource_refresh.hpp"
#include "../../weapons/enchant_prediction.hpp"
#include "enchant_cache.hpp"
#include "enchant_glint.hpp"
#include "enchant_preview.hpp"
#include "siren_shock.hpp"
#include "studio_pixel_transfer.hpp"
#include <IMetaRendererStudioEnchant.h>
#include <IMetaRendererStudioStain.h>
#include <chrono>
#include <cstring>
#include <ostream>

namespace csol::client
{
namespace
{
namespace wire = scenario::enchant;
using Clock = std::chrono::steady_clock;
static_assert(MetaRendererStudioStainTextureUnit != MetaRendererStudioEnchantTextureUnit);
// Host model indices are stable within one map. Only resolve indices
// already present on the engine's own camera or weapon snapshot.
struct ModelRef
{
    const model_t* model{};
    int index{};

    void Resolve(int next) noexcept
    {
        if (next == index && (model || next <= 0)) return;
        index = next;
        model = next > 0 ? studio.GetModelByIndex(next) : nullptr;
    }
};

struct DrawState
{
    MetaRendererStudioEnchant effect{};
    const cl_entity_t* player{};
    ModelRef held;
    double phase{};
};
struct Counters
{
    unsigned messages{}, rejects{}, preparations{}, failures{}, nativeDraws{}, sceneDraws{}, armSkips{}, heldDraws{};
};
EnchantCache cache;
preview::Playback audition;
DrawState previewDraw;
unsigned previews{}, previewAudio{}, previewModels{};
std::array<unsigned, wire::Count> previewSoundsById{};
unsigned previewSampleMask{};
static_assert(wire::audio::SampleCount <= 32);
int lastPreview{}, lastMode{}, lastSoundPitch{};
Counters counts;
std::array<DrawState, 33> draws{};
IMetaRendererStudioEnchant* renderer{};
const cl_entity_t* viewEntity{};
const model_t* viewBase{};
ModelRef viewModel;
Clock::time_point lastFrame{};
double elapsed{};
HGLRC context{};
GLuint texture{};
int generation{-1};
bool attempted{};

model_t* laserSprite{};
bool laserChecked{};

#include "death_ray.inl"

void PrepareLaser() noexcept
{
    if (laserChecked || !engine.pEventAPI || !engine.pEventAPI->EV_FindModelIndex ||
        !engine.hudGetModelByIndex || !engine.GetEntityByIndex || !ResourceReadsAllowed()) return;
    const auto* world = engine.GetEntityByIndex(0);
    if (!world || !world->model) return;
    laserChecked = true;
    death_ray::Prepare();
    const int index = engine.pEventAPI->EV_FindModelIndex(wire::LaserSprite);
    auto* model = index > 0 ? engine.hudGetModelByIndex(index) : nullptr;
    if (model && model->type == mod_sprite && model->numframes == 20 &&
        !std::strcmp(model->name, wire::LaserSprite)) laserSprite = model;
}

void ReceiveLaser(const wire::Packet& ray) noexcept
{
    if (!cache.enabled || !laserSprite || !ResourceReadsAllowed()) return;
    std::array<float, 3> start{}, end{};
    for (int i = 0; i < 3; ++i)
    {
        start[i] = ray.beam[i] * .5f;
        end[i] = ray.beam[i + 3] * .5f;
    }
    const auto* local = engine.GetLocalPlayer ? engine.GetLocalPlayer() : nullptr;
    const bool own = local && local->index == ray.player;
    if (!ray.split)
    {
        const auto* entity = own && engine.GetViewModel && !CameraIsThirdPerson() ?
            engine.GetViewModel() : engine.GetEntityByIndex(ray.player);
        if (entity && entity->model)
        {
            const auto& muzzle = entity->attachment[0];
            const float x = muzzle[0] - start[0], y = muzzle[1] - start[1], z = muzzle[2] - start[2];
            if ((muzzle[0] || muzzle[1] || muzzle[2]) && x*x + y*y + z*z < 128.f * 128.f)
                std::copy_n(muzzle, 3, start.begin());
        }
    }
    QueueLaserBeam(laserSprite, start, end, ray.width * .25f, own || cache.owner == ray.player);
}

void ClearLaser(bool retire = false) noexcept
{
    death_ray::Clear(retire);
    laserSprite = nullptr;
    laserChecked = false;
    ResetLaserBeams();
}

void InvalidateModels() noexcept
{
    viewModel = {};
    viewEntity = nullptr;
    viewBase = nullptr;
    for (auto& draw : draws) draw.held = {};
}

GLuint PrepareTexture()
{
    if (!EnsureGraphics() || !glCreateTextures || !glTextureStorage2D ||
        !glTextureSubImage2D || !glGenerateTextureMipmap || !glGetTextureLevelParameteriv)
        return 0;
    auto pixels = std::make_unique_for_overwrite<glint::Pixels>();
    glint::Fibres(*pixels);
    GLuint name{};
    glCreateTextures(GL_TEXTURE_2D, 1, &name);
    if (!name) return 0;
    glTextureStorage2D(name, std::bit_width(glint::Side), GL_R8, glint::Side, glint::Side);
    GLint width{};
    glGetTextureLevelParameteriv(name, 0, GL_TEXTURE_WIDTH, &width);
    if (width != glint::Side) { glDeleteTextures(1, &name); return 0; }
    glTextureParameteri(name, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTextureParameteri(name, GL_TEXTURE_WRAP_T, GL_REPEAT);
    glTextureParameteri(name, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTextureParameteri(name, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    PixelTransfer unpack(GL_PIXEL_UNPACK_BUFFER, GL_PIXEL_UNPACK_BUFFER_BINDING, UnpackFields);
    glTextureSubImage2D(name, 0, 0, 0, glint::Side, glint::Side, GL_RED, GL_UNSIGNED_BYTE, pixels->data());
    glGenerateTextureMipmap(name);
    return name;
}

bool Query(const cl_entity_t* entity, const model_t* model, int material, const char* name,
    MetaRendererStudioEnchant& output) noexcept
{
    if (material < 0 || !name) return false;
    const auto* effect = AmmoEnchantForModel(entity, model);
    if (!effect) return false;
    const std::string_view textureName{name, strnlen(name, 64)};
    const std::string_view modelName{model->name, strnlen(model->name, sizeof(model->name))};
    if (glint::Arm(modelName, textureName)) { ++counts.armSkips; return false; }
    if (glint::Effect(textureName)) return false;
    output = *effect;
    ++counts.nativeDraws;
    return true;
}

void Visible(bool active) noexcept
{
    if (ammoEnchantVisible == active) return;
    ammoEnchantVisible = active;
    if (renderer) renderer->SetQuery(active ? Query : nullptr);
}

void UpdatePrediction() noexcept
{
    enchantPrediction = {};
    if (!cache.enabled || !cache.owner || cache.observing || cache.weapon <= 0 || cache.viewmodel <= 0) return;
    const auto* current = &cache.players[cache.owner];
    if (!current->detailed || current->viewmodel != cache.viewmodel ||
        (!current->active && current->hud.weapon != cache.weapon)) return;
    const auto& hud = current->hud;
    const bool matches = hud.weapon == cache.weapon;
    enchantPrediction = {cache.weapon, matches ? hud.shotTime : 1.f,
        matches ? hud.reloadTime : 1.f, current->Current().id == 8};
}

int Receive(const char*, int size, void* payload)
{
    if (payload && size > 0 && *static_cast<const std::byte*>(payload) == wire::ray::ImpactMessage)
    {
        wire::ray::ImpactFx hit;
        if (!wire::ray::DecodeImpact({static_cast<const std::byte*>(payload), std::size_t(size)}, hit))
        {
            ++counts.rejects;
            return 0;
        }
        SynchronizeSession();
        ++counts.messages;
        death_ray::Impact(hit);
        return 1;
    }
    if (payload && size > 0 && *static_cast<const std::byte*>(payload) == wire::ray::Message)
    {
        wire::ray::Volley volley;
        if (!wire::ray::Decode({static_cast<const std::byte*>(payload), std::size_t(size)}, volley))
        {
            ++counts.rejects;
            return 0;
        }
        SynchronizeSession();
        ++counts.messages;
        death_ray::Receive(volley);
        return 1;
    }
    wire::Packet packet;
    if (!payload || size <= 0 || !wire::Decode({static_cast<const std::byte*>(payload),
        static_cast<std::size_t>(size)}, packet))
    {
        ++counts.rejects;
        return 0;
    }
    SynchronizeSession();
    ++counts.messages;
    if (packet.kind == wire::Kind::Laser)
    {
        ReceiveLaser(packet);
        return 1;
    }
    if (packet.kind == wire::Kind::Reset)
    {
        ClearLaser(true);
        death_ray::dual = packet.dual;
        Visible(false);
        draws = {};
        audition = {};
        previewDraw = {};
        InvalidateModels();
        elapsed = 0;
        lastFrame = {};
    }
    if (packet.kind == wire::Kind::Preview)
    {
        if (cache.enabled && cache.owner && !cache.observing)
        {
            audition.Start(packet, cache.viewmodel, cache.glint);
            previewDraw = {};
            lastPreview = packet.id;
            lastMode = packet.previewMode;
            ++previews;
        }
        return 1;
    }
    if ((packet.kind == wire::Kind::Peer || packet.kind == wire::Kind::Self) &&
        (death_ray::active & death_ray::Bit(packet.player)))
    {
        const auto& previous = cache.players[packet.player];
        if (!packet.active || packet.slots[packet.active - 1].id != death_ray::HeldId() ||
            (previous.active && (previous.active != packet.active || previous.viewmodel != packet.viewmodel ||
                previous.weaponmodel != packet.weaponmodel)))
            death_ray::End(packet.player);
    }
    cache.Apply(packet);
    if (cache.enabled && packet.kind == wire::Kind::Tip && packet.tip == wire::Cleanse)
        ClearSirenShockImpact();
    if (!cache.armed && !audition.OnGun(cache.viewmodel)) Visible(false);
    UpdatePrediction();
    return 1;
}
}

void InitializeAmmoEnchant() noexcept
{
    if (!engine.pfnHookUserMsg || !engine.pfnRegisterVariable ||
        !engine.pfnGetCvarPointer || !engine.Cvar_SetValue) return;
    engine.pfnHookUserMsg(wire::Message, Receive);
    for (const char* name : {wire::Capability, wire::LaserCapability, wire::ray::Capability, wire::ray::DualCapability})
    {
        auto* key = engine.pfnGetCvarPointer(name);
        if (!key) key = engine.pfnRegisterVariable(name, "1", FCVAR_USERINFO);
        if (key && (key->flags & FCVAR_USERINFO)) engine.Cvar_SetValue(name, 1);
    }
    if (renderer || !api || !api->GetPluginModuleHandleByBaseFileName) return;
    auto module = api->GetPluginModuleHandleByBaseFileName("Renderer");
    if (!module) module = api->GetPluginModuleHandleByBaseFileName("Renderer_AVX2");
    const auto factory = module ? Sys_GetFactory(module) : nullptr;
    if (factory) renderer = static_cast<IMetaRendererStudioEnchant*>(
        factory(METARENDERER_STUDIO_ENCHANT_INTERFACE_VERSION, nullptr));
}

void ResetAmmoEnchant() noexcept
{
    ClearLaser();
    death_ray::dual = false;
    Visible(false);
    cache = {};
    audition = {};
    previewDraw = {};
    draws = {};
    enchantPrediction = {};
    InvalidateModels();
    generation = -1;
    lastFrame = {};
}

void AmmoEnchantVideoInit() noexcept
{
    ClearLaser();
    Visible(false);
    // A GL name is meaningful only in the context that created it.
    if (texture && context == wglGetCurrentContext()) glDeleteTextures(1, &texture);
    context = {};
    texture = 0;
    attempted = false;
    audition = {};
    previewDraw = {};
    generation = -1;
    InvalidateModels();
}

void ShutdownAmmoEnchant() noexcept
{
    ResetAmmoEnchant();
    AmmoEnchantVideoInit();
    renderer = nullptr;
}

void AmmoEnchantInput(bool pressing) noexcept
{
    death_ray::pressing = pressing;
    death_ray::inputKnown = true;
}

void ReadLocalAmmoEnchant(const clientdata_t* data) noexcept
{
    const int previous = cache.observing ? 0 : cache.owner;
    const int model = cache.viewmodel, weapon = cache.weapon;
    const auto* local = engine.GetLocalPlayer ? engine.GetLocalPlayer() : nullptr;
    if (data && !data->deadflag)
        cache.Observe(local ? local->index : 0, data->iuser1, data->iuser2,
            data->health, data->viewmodel, data->m_iId);
    else cache.Observe(0, 0, 0, 0, 0, 0);
    if (previous && (previous != cache.owner || cache.observing ||
        model != cache.viewmodel || weapon != cache.weapon))
        death_ray::End(previous);
    if (audition.id)
    {
        if (!cache.owner || cache.observing) audition = {};
        else if (cache.viewmodel != audition.model) audition.model = 0;
    }
    UpdatePrediction();
}

void AmmoEnchantFrame() noexcept
{
    if (!cache.enabled) return;
    PrepareLaser();
    death_ray::Frame();
    const auto now = Clock::now();
    const float dt = lastFrame == Clock::time_point{} ? 0.f : std::chrono::duration<float>(now - lastFrame).count();
    lastFrame = now;
    elapsed += dt;
    cache.Tick(dt);
    const bool accessible = (cache.glint || audition.id) && ResourceReadsAllowed();
    if (audition.id)
    {
        if (!accessible || !cache.owner || cache.observing) audition = {};
        const auto sound = audition.Tick(dt);
        if (sound.path && engine.pfnPlaySoundByNameAtPitch)
        {
            // A sound callback may dispatch another preview. Attribute this
            // cue to its original owner even if the selection has changed.
            const int id = audition.id;
            engine.pfnPlaySoundByNameAtPitch(sound.path, sound.volume / 255.f, sound.pitch);
            ++previewAudio;
            lastSoundPitch = sound.pitch;
            ++previewSoundsById[id - 1];
            previewSampleMask |= 1u << sound.sample;
        }
    }
    if (!cache.glint || !accessible)
    {
        if (ammoEnchantVisible) InvalidateModels();
        Visible(false);
        return;
    }
    const auto current = wglGetCurrentContext();
    if (!current) { Visible(false); return; }
    const int map = renderer ? renderer->MapGeneration() : 0;
    if (context != current || generation != map)
    {
        Visible(false);
        if (context != current) texture = 0;
        context = current;
        generation = map;
        attempted = false;
        InvalidateModels();
    }
    if (!texture && !attempted)
    {
        attempted = true;
        try { texture = PrepareTexture(); }
        catch (const std::exception&) { texture = 0; }
        if (texture) ++counts.preparations;
        else ++counts.failures;
    }
    const bool showcase = audition.OnGun(cache.viewmodel);
    if (!texture || (!cache.armed && !showcase) || !studio.GetModelByIndex || !engine.GetEntityByIndex)
    {
        Visible(false);
        return;
    }
    viewEntity = engine.GetViewModel ? engine.GetViewModel() : nullptr;
    viewModel.Resolve((showcase || cache.Equipped()) ? cache.viewmodel : 0);
    if (showcase)
    {
        // Keep the real player's phase and prediction running independently.
        const auto& style = cache.styles[audition.id];
        const wire::Slot sample{audition.id, 4, 1};
        wire::Hud status;
        if (sample.id == 21) status.stacks = 15;
        if (sample.id == 20) status.flags = wire::FinalClip;
        previewDraw.phase += dt * glint::Speed(sample, status, style);
        glint::Prepare(previewDraw.effect.params, sample, status, style, float(previewDraw.phase),
            audition.seconds, sample.id == 22 ? 1.f : 0.f);
        previewDraw.effect.texture = texture;
    }
    for (auto mask = cache.armed; mask; mask &= mask - 1)
    {
        const int player = 1 + std::countr_zero(mask);
        const auto& entry = cache.players[player];
        auto& draw = draws[player];
        draw.player = engine.GetEntityByIndex(player);
        // Never index the engine's model array with untrusted UserMsg data.
        const int held = draw.player ? draw.player->curstate.weaponmodel : 0;
        draw.held.Resolve(held > 0 && held == entry.weaponmodel ? held : 0);
        const auto& slot = entry.Current();
        const auto& style = cache.styles[slot.id];
        const bool local = player == cache.owner;
        const auto hud = local && (!cache.weapon || entry.hud.weapon == cache.weapon) ? entry.hud : wire::Hud{};
        draw.phase += dt * glint::Speed(slot, hud, style);
        glint::Prepare(draw.effect.params, slot, hud, style, float(draw.phase), float(elapsed),
            local ? entry.chargedFor : 0.f);
        draw.effect.texture = texture;
    }
    Visible(true);
}

AmmoEnchantViewScope::AmmoEnchantViewScope(const cl_entity_t* view) noexcept : previous_(viewBase)
{
    if (view && view == viewEntity) viewBase = view->model;
}
AmmoEnchantViewScope::~AmmoEnchantViewScope() { viewBase = previous_; }

const MetaRendererStudioEnchant* AmmoEnchantForModel(const cl_entity_t* entity, const model_t* model) noexcept
{
    if (!ammoEnchantVisible || !entity || !model || (entity->curstate.effects & EF_NODRAW)) return nullptr;
    int player = entity->index;
    if (entity == viewEntity)
    {
        player = cache.owner;
        if (model != entity->model ||
            (viewBase ? viewBase : entity->model) != viewModel.model) return nullptr;
        if (audition.OnGun(cache.viewmodel) && previewDraw.effect.texture == texture)
        {
            ++previewModels;
            return &previewDraw.effect;
        }
        if (!cache.Equipped()) return nullptr;
    }
    else
    {
        if (!entity->player || !EnchantCache::Player(player) || model == entity->model ||
            draws[player].player != entity || draws[player].held.model != model ||
            entity->curstate.weaponmodel != cache.players[player].weaponmodel ||
            !cache.players[player].Current().id) return nullptr;
        ++counts.heldDraws;
    }
    const auto& effect = draws[player].effect;
    return effect.texture == texture ? &effect : nullptr;
}

void RecordEnchantMaterial(bool drawn, bool arm) noexcept
{
    counts.sceneDraws += drawn;
    counts.armSkips += arm;
}

EnchantHudView AmmoEnchantHud() noexcept
{
    auto sample = cache.HudView();
    if (cache.enabled && cache.owner && !cache.observing && audition.Visible())
    {
        sample.previewId = audition.id;
        sample.previewTime = audition.seconds;
        sample.previewStyle = cache.styles[audition.id];
    }
    return sample;
}

void AmmoEnchantDiagnostics(std::ostream& out)
{
    const auto state = AmmoEnchantHud();
    out << "enchantPreview id=" << lastPreview << " mode=" << lastMode << " active=" << audition.id
        << " started=" << previews << " sounds=" << previewAudio << " pitch=" << lastSoundPitch
        << " modelQueries=" << previewModels << " soundsById=";
    for (int i = 0; i < wire::Count; ++i)
    {
        if (i) out << ',';
        out << previewSoundsById[i];
    }
    out << " sampleMask=" << previewSampleMask << '\n';
    out << "deathRay active=" << std::popcount(death_ray::active) << " created=" << death_ray::created
        << " traces=" << death_ray::traces << " late=" << death_ray::rejectedRefresh
        << " dual=" << death_ray::dual << " hex=" << death_ray::hexHits
        << " spokes=" << death_ray::spokes << " bursts=" << death_ray::bursts
        << " smokeMask=" << bool(ray_particles::smokeMask.texture)
        << " smokeDraws=" << ray_particles::smokeMask.draws << '\n';
    out << "ammoEnchant enabled=" << cache.enabled << " glint=" << cache.glint
        << " renderer=" << bool(renderer) << " ready=" << ammoEnchantVisible
        << " owner=" << cache.owner << " observing=" << cache.observing << " active=" << state.active
        << " id=" << state.slot.id << " level=" << state.slot.level << " branch=" << state.slot.branch
        << " xp=" << state.slot.xp << '/' << state.slot.need << " weapon=" << state.hud.weapon
        << " stacks=" << state.hud.stacks << " charge=" << state.hud.charge << " flags=" << state.hud.flags
        << " shot=" << state.hud.shotTime << " reload=" << state.hud.reloadTime << " tip=" << state.tip
        << " messages=" << counts.messages << " rejected=" << counts.rejects
        << " textures=" << counts.preparations << " failures=" << counts.failures
        << " nativeDraws=" << counts.nativeDraws << " sceneDraws=" << counts.sceneDraws
        << " armSkips=" << counts.armSkips << " heldDraws=" << counts.heldDraws << '\n';
}
}
